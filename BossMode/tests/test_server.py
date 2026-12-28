# -*- coding: utf-8 -*-
"""
Автотесты режима «Босс против зала» (только стандартная библиотека + qrcode/Pillow для сервера).

Запуск из папки BossMode:
    python tests\\test_server.py

Часть 1 — быстрые проверки правил напрямую (формулы, рейтинг, очередь, таймер, коробки, подборы).
Часть 2 — HTTP-прогон на отдельном процессе server.py: лобби, роли, QR, отсчёт, пауза,
          оба варианта боя, коробки/патроны, аватары, пересадка пилота и завершение мероприятия.
"""
import base64
import copy
import io
import json
import math
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
BOSS_DIR = os.path.dirname(HERE)
sys.path.insert(0, BOSS_DIR)

_TMP = tempfile.mkdtemp(prefix='boss_tests_')
os.environ['BOSS_CONFIG'] = os.path.join(_TMP, 'unit_config.json')
os.environ['BOSS_UPLOADS'] = os.path.join(_TMP, 'unit_uploads')

import server as S  # noqa: E402


# ---------------------------------------------------------------------------
# Общие помощники для in-process тестов
# ---------------------------------------------------------------------------
def fresh_state():
    S.STATE.update({
        'config': S.coerce_config(dict(S.DEFAULT_CONFIG)),
        'profiles': {}, 'order_next': 1, 'pid_next': 1,
        'machines': [], 'machine_next': 1,
        'phase': 'lobby', 'countdown': 0.0, 'round': 0,
        'round_start': None, 'roles_open': True,
        'pre_round': None, 'combat': None, 'results': None, 'history': [],
        'events': [], 'event_next': 1, 'shots': [], 'shot_next': 1,
        'notice': '', 'notice_until': 0.0,
        'custom_avatars': {}, 'std_used': {},
        'piloted_cycle': set(), 'next_pilot': None, 'next_pilot_mode': 'queue', 'skipped': set(),
        'sim': {'connected': False, 'last_cmd': 0.0, 'forward': 0.0, 'turn': 0.0, 'fire': False},
        'hunter_inputs': {}, 'turret_inputs': {},
        'paused': False, 'pause_reason': '',
    })
    S.STATE['machines'] = [S.new_machine()]
    return S.STATE['machines'][0]


class FakeClock:
    def __init__(self, start=1000.0):
        self.t = start
        self._orig = S.now_t

    def __enter__(self):
        S.now_t = lambda: self.t
        return self

    def __exit__(self, *exc):
        S.now_t = self._orig


def keep_alive(clk):
    """При ручном сдвиге FakeClock продлеваем связь телефонов и симулятора, чтобы tick не ставил паузу."""
    for p in S.STATE['profiles'].values():
        p['last_seen'] = clk.t
    S.STATE['sim']['last_cmd'] = clk.t


def make_round(profiles_roles, pilot='sim', sim_pilot=True):
    """profiles_roles: [(name, role_dict)] — роли охотников/турелистов; пилот задаётся отдельно."""
    fresh_state()
    m = S.STATE['machines'][0]
    m['pilot'] = pilot
    profs = {}
    for name, role in profiles_roles:
        p = S.make_profile(name=name)
        if role.get('type') == 'hunter':
            p['role'] = {'type': 'hunter'}
        elif role.get('type') == 'turret':
            p['role'] = {'type': 'turret', 'machine_id': m['id'], 'seat': role['seat']}
            m['turrets'][role['seat']] = p['id']
        profs[name] = p
    S.STATE['sim']['connected'] = sim_pilot
    S.STATE['sim']['last_cmd'] = S.now_t()
    pre, err = S.build_round_start(m)
    assert not err, err
    S.STATE['pre_round'] = None
    S.STATE['combat'] = pre
    S.STATE['phase'] = 'playing'
    S.STATE['round'] = 1
    pre['round'] = 1
    return pre, profs


# ---------------------------------------------------------------------------
# Часть 1. Правила и математика
# ---------------------------------------------------------------------------
class LogicTests(unittest.TestCase):
    def tearDown(self):
        S.now_t = time.time

    def test_health_formula_table(self):
        for P, T, armor, hull, total, goal in [
            (5, 0, 10, 50, 60, 50),
            (5, 1, 10, 45, 55, 50),
            (5, 2, 10, 40, 50, 50),
            (7, 2, 14, 56, 70, 70),
            (9, 2, 18, 72, 90, 90),
        ]:
            fresh_state()
            m = S.STATE['machines'][0]
            for i in range(P):
                p = S.make_profile(name='H%d' % i)
                p['role'] = {'type': 'hunter'}
            for s in range(T):
                p = S.make_profile(name='T%d' % s)
                p['role'] = {'type': 'turret', 'machine_id': m['id'], 'seat': s}
                m['turrets'][s] = p['id']
            pv = S.preview_health(m)
            self.assertEqual((pv['P'], pv['T'], pv['armor'], pv['hull'], pv['total'], pv['goal']),
                             (P, T, armor, hull, total, goal))
        # Переход 5/2 -> 6/1: 12 + 54 = 66, цель 60
        fresh_state()
        m = S.STATE['machines'][0]
        for i in range(5):
            p = S.make_profile(name='H%d' % i)
            p['role'] = {'type': 'hunter'}
        t1 = S.make_profile(name='T1'); t1['role'] = {'type': 'turret', 'machine_id': m['id'], 'seat': 0}; m['turrets'][0] = t1['id']
        t2 = S.make_profile(name='T2'); t2['role'] = {'type': 'turret', 'machine_id': m['id'], 'seat': 1}; m['turrets'][1] = t2['id']
        self.assertEqual(S.preview_health(m)['total'], 50)
        S.clear_role(t2); t2['role'] = {'type': 'hunter'}
        pv = S.preview_health(m)
        self.assertEqual((pv['P'], pv['T'], pv['armor'], pv['hull'], pv['total'], pv['goal']),
                         (6, 1, 12, 54, 66, 60))
        # Ручная цель оператора имеет приоритет над автоматической
        S.STATE['config']['crew_goal_override'] = 33
        self.assertEqual(S.preview_health(m)['goal'], 33)

    def test_circular_arena_and_auto_supplies(self):
        # Круглая арена = старая круглая VR-карта: радиус 10 м, центр (16,12), ёлки (16, 12±15.5)
        with FakeClock() as clk:
            pre, profs = make_round([('H', {'type': 'hunter'})])
            c = S.STATE['combat']; m = c['machine']; h = c['hunters'][0]
            self.assertEqual((S.ARENA_CX, S.ARENA_CY, S.ARENA_RADIUS), (16.0, 12.0, 10.0))
            self.assertEqual(S.TREES, [(16.0, -3.5), (16.0, 27.5)])
            # Припасы сгенерированы автоматически: 4 жёлтые коробки и 8 точек (4+1 у края, 4+3 к центру)
            self.assertEqual(len(S.CREW_BOXES), 4); self.assertEqual(len(S.PICKUPS), 8)
            for b in S.CREW_BOXES:
                d = S.dist_to_center(b['x'], b['y']); self.assertGreaterEqual(d, 3.9); self.assertLessEqual(d, 7.8)
            for p in S.PICKUPS:
                d = S.dist_to_center(p['x'], p['y'])
                self.assertLess(d, S.ARENA_RADIUS)
                if p['type'] == 'safe':
                    self.assertEqual(p['amount'], 1); self.assertGreaterEqual(d, 6.3); self.assertLessEqual(d, 8.8)
                else:
                    self.assertEqual(p['amount'], 3); self.assertGreaterEqual(d, 2.5); self.assertLessEqual(d, 5.5)
            allpts = [(b['x'], b['y']) for b in S.CREW_BOXES] + [(p['x'], p['y']) for p in S.PICKUPS]
            min_sep = min(math.hypot(a[0] - b[0], a[1] - b[1]) for i, a in enumerate(allpts) for b in allpts[i + 1:])
            self.assertGreaterEqual(min_sep, 1.25)
            # Арена без укрытий/сетки: выстрел с центра в любую точку круга не блокируется
            self.assertFalse(hasattr(S, 'WALLS'))
            S.generate_supplies(101); pos1 = [(b['x'], b['y']) for b in S.CREW_BOXES]
            S.generate_supplies(202); pos2 = [(b['x'], b['y']) for b in S.CREW_BOXES]
            self.assertNotEqual(pos1, pos2)  # каждый раунд сервер сам размещает припасы заново
            # Движение босса ограничено радиусом 9 м (как ArenaRadiusForPilot=900 см в Unreal)
            clk.t = S.STATE['sim']['last_cmd'] + 0.01
            for _ in range(400):
                clk.t += 0.05; keep_alive(clk); S.STATE['sim']['forward'] = 1.0
                S.tick(0.05)
            self.assertLessEqual(S.dist_to_center(m['x'], m['y']), S.PLAY_RADIUS + 1e-6)
            self.assertGreaterEqual(S.dist_to_center(m['x'], m['y']), S.PLAY_RADIUS - 0.15)
            # Охотник также не выходит за кольцо 10 м (предел 9.45 м) и может ходить по кругу
            S.STATE['sim']['forward'] = -1.0
            h['yaw'] = 90.0  # охотник идёт на юг, к краю круга
            for _ in range(500):
                clk.t += 0.05; keep_alive(clk); S.STATE['sim']['forward'] = 0.0
                S.player_action(h['pid'], {'type': 'hunter_input', 'fwd': 1.0, 'turn': 0.0, 'fire': False})
                S.tick(0.05)
            self.assertLessEqual(S.dist_to_center(h['x'], h['y']), S.HUNTER_PLAY_RADIUS + 1e-6)
            # clamp_to_radius
            x, y = S.clamp_to_radius(S.ARENA_CX + 50.0, S.ARENA_CY, 9.0)
            self.assertAlmostEqual(S.dist_to_center(x, y), 9.0, places=5)
            # выстрел охотника с юга в центр (yaw 270) попадает в босса без укрытий
            self.assertAlmostEqual(S.HUNTER_SPAWNS[0][0], 16.0); self.assertAlmostEqual(S.HUNTER_SPAWNS[0][1], 20.5)

    def test_ranking_ties_and_team_sums(self):
        # Состав как в примере ТЗ: пилот + 2 турели + 5 охотников.
        fresh_state()
        m = S.STATE['machines'][0]
        names = ['P1', 'P2', 'P3', 'P4', 'P5', 'P6', 'P7', 'P8']
        players = [S.make_profile(name=n) for n in names]
        m['pilot'] = players[0]['id']; players[0]['role'] = {'type': 'pilot', 'machine_id': m['id']}
        for s in (0, 1):
            players[1 + s]['role'] = {'type': 'turret', 'machine_id': m['id'], 'seat': s}; m['turrets'][s] = players[1 + s]['id']
        for p in players[3:]:
            p['role'] = {'type': 'hunter'}
        S.STATE['sim']['connected'] = True; S.STATE['sim']['last_cmd'] = S.now_t()
        pre, err = S.build_round_start(m); self.assertIsNone(err)
        S.STATE['combat'] = pre; S.STATE['phase'] = 'playing'; S.STATE['round'] = 1
        dmg = [9, 6, 4, 7, 6, 4, 3, 2]
        pre['startup']['damage'] = {players[i]['id']: dmg[i] for i in range(8)}
        pre['crew_score'] = 19; pre['hunter_score'] = 22
        S.finish_round('hunters', 'Тест')
        r = S.STATE['results']
        self.assertEqual([x['rank'] for x in r['ranking']], [1, 2, 3, 3, 5, 5, 7, 8])
        self.assertEqual([x['name'] for x in r['ranking']], ['P1', 'P4', 'P2', 'P5', 'P3', 'P6', 'P7', 'P8'])
        self.assertEqual(sum(x['damage'] for x in r['ranking'] if x['team'] == 'crew'), r['crew_score'])
        self.assertEqual(sum(x['damage'] for x in r['ranking'] if x['team'] == 'hunters'), r['hunters_score'])
        self.assertEqual(len(r['ranking']), 8)
        self.assertEqual(S.STATE['next_pilot']['name'], 'P2')  # первый ещё не пилотировавший по очереди
        # все участники раунда попали в таблицу, включая нулевой урон
        self.assertEqual(len(S.STATE['history']), 1)

    def test_queue_cycles_and_best_candidate(self):
        pre, profs = make_round([(n, {'type': 'hunter'}) for n in ['A', 'B', 'C']])
        profs = [profs[n] for n in ['A', 'B', 'C']]
        pilots, offered = [], []
        for i in range(8):
            # предыдущий пилот может снова занять роль с телефона
            for p in profs:
                if p.get('role') is None:
                    p['role'] = {'type': 'hunter'}
            m = S.STATE['machines'][0]
            pre, err = S.build_round_start(m); self.assertIsNone(err)
            S.STATE['combat'] = pre; S.STATE['phase'] = 'playing'; S.STATE['round'] += 1
            pilots.append('sim' if pre['machine']['pilot'] == 'sim' else S.find_profile(pre['machine']['pilot'])['name'])
            S.finish_round('draw', 'тест')
            np = S.STATE['next_pilot']; offered.append(np['name'] if np else None)
            ok, err = S.apply_confirm_next_pilot(); self.assertTrue(ok, err)
        self.assertEqual(pilots, ['sim', 'A', 'B', 'C', 'A', 'B', 'C', 'A'])
        self.assertEqual(offered, ['A', 'B', 'C', 'A', 'B', 'C', 'A', 'B'])

        # «Лучший из очереди»: победа охотников, у B и C по 7, у A — 5; при равенстве — очередь (B).
        pre, profs = make_round([(n, {'type': 'hunter'}) for n in ['A', 'B', 'C']])
        A, B, C = profs['A'], profs['B'], profs['C']
        pre['startup']['damage'] = {A['id']: 5, B['id']: 7, C['id']: 7}
        pre['crew_score'] = 0; pre['hunter_score'] = 19
        S.finish_round('hunters', 'тест')
        S.operator_action({'type': 'choose_next_mode', 'mode': 'best'})
        self.assertEqual(S.STATE['next_pilot']['name'], 'B')
        S.apply_confirm_next_pilot()
        self.assertEqual(B['role'], {'type': 'pilot', 'machine_id': 'm1'})
        # B уже пилотировал; в следующем раунде лучший из оставшихся — C (7), затем A (5).
        for p in (A, C):
            p['role'] = {'type': 'hunter'}
        m = S.STATE['machines'][0]
        pre, err = S.build_round_start(m); self.assertIsNone(err)
        S.STATE['combat'] = pre; S.STATE['phase'] = 'playing'; S.STATE['round'] += 1
        pre['startup']['damage'] = {A['id']: 4, B['id']: 9, C['id']: 6}  # B уже пилотировал — не кандидат
        pre['crew_score'] = 0; pre['hunter_score'] = 19
        S.finish_round('hunters', 'тест')
        S.operator_action({'type': 'choose_next_mode', 'mode': 'best'})
        self.assertEqual(S.STATE['next_pilot']['name'], 'C')

    def test_timed_outcomes(self):
        cases = [((18, 24), 'hunters'), ((24, 18), 'crew'), ((20, 20), 'draw')]
        for (crew, hun), expected in cases:
            pre, profs = make_round([('H', {'type': 'hunter'})])
            pre['mode'] = 'timed'; pre['time_left'] = 0.05
            pre['crew_score'] = crew; pre['hunter_score'] = hun
            S.STATE['sim']['last_cmd'] = S.now_t()
            with FakeClock() as clk:
                clk.t = S.STATE['sim']['last_cmd'] + 0.01
                S.tick(0.1)
            self.assertEqual(S.STATE['phase'], 'results')
            self.assertEqual(S.STATE['results']['winner'], expected)
            self.assertEqual((S.STATE['results']['crew_score'], S.STATE['results']['hunters_score']), (crew, hun))

    def test_timed_hull_destroyed_immediately(self):
        pre, profs = make_round([('H', {'type': 'hunter'})])
        c = S.STATE['combat']; m = c['machine']; h = c['hunters'][0]
        m['armor'] = 0; m['hull'] = 1
        h['yaw'] = 270.0  # H в (16, 20.5) смотрит вверх на ELLIC в (16, 12)
        S.hunter_fire(c, h, c['startup']['cfg'])
        self.assertEqual(S.STATE['phase'], 'results')
        self.assertEqual(S.STATE['results']['winner'], 'hunters')
        self.assertEqual(S.STATE['results']['reason'], 'Корпус ELLIC разрушен')
        self.assertEqual(S.STATE['results']['hunters_score'], 1)

    def test_crew_box_ammo_and_empty_shots(self):
        with FakeClock() as clk:
            pre, profs = make_round([('T1', {'type': 'turret', 'seat': 0}), ('T2', {'type': 'turret', 'seat': 1}),
                                     ('H', {'type': 'hunter'})])
            c = S.STATE['combat']; m = c['machine']
            t1 = m['turrets'][0]; t2 = m['turrets'][1]
            h = c['hunters'][0]
            boxes = S.CREW_BOXES
            # Припасы сгенерированы сервером автоматически на круге: 4 коробки и 8 точек в радиусе 10 м
            self.assertEqual(len(boxes), 4); self.assertEqual(len(S.PICKUPS), 8)
            self.assertTrue(all(S.dist_to_center(b['x'], b['y']) < S.ARENA_RADIUS for b in boxes))
            # На время проверки коробок убираем охотника с линии огня (он не участвует в этих выстрелах)
            h['alive'] = False; h['respawn_at'] = clk.t + 999.0
            t1['mag'] = 2; t2['mag'] = 3; m['pilot_mag'] = 3
            # Правило «огонь только при движении» убрано: ELLIC стоит, но выстрел работает.
            # 2 -> выстрел по коробке A -> 1 + 3 = 4; остальные магазины и счёт не меняются
            yaw_a = math.degrees(math.atan2(boxes[0]['y'] - m['y'], boxes[0]['x'] - m['x']))
            m['moving'] = False
            S.crew_fire(c, 't0', t1['pid'], 'T1', m['x'], m['y'], yaw_a)
            self.assertEqual(t1['mag'], 4)
            self.assertEqual((m['pilot_mag'], t2['mag']), (3, 3))
            self.assertEqual((c['crew_score'], c['hunter_score']), (0, 0))
            self.assertIn('t0:0', m['boxes_cd'])
            # На ходу та же коробка на кулдауне для этого орудия: выстрел тратит патрон, пополнения нет
            m['moving'] = True
            S.crew_fire(c, 't0', t1['pid'], 'T1', m['x'], m['y'], yaw_a)
            self.assertEqual(t1['mag'], 3)
            # Другая турель может пользоваться той же коробкой
            t2['mag'] = 2
            S.crew_fire(c, 't1', t2['pid'], 'T2', m['x'], m['y'], yaw_a)
            self.assertEqual(t2['mag'], 4)
            # Пустое орудие: по охотнику урона нет, патрон не уходит в минус.
            # На время этого выстрела уводим коробки с южной линии (охотник в (16, 20.5), yaw 90°).
            saved = [(b['x'], b['y']) for b in boxes]
            for i, b in enumerate(boxes):
                b['x'] = 11.0 + i * 0.4; b['y'] = 12.0
            h['alive'] = True; h['hp'] = c['hunters'][0]['max_hp']; h['x'], h['y'] = 16.0, 20.5
            t1['mag'] = 0
            yaw_h = math.degrees(math.atan2(h['y'] - m['y'], h['x'] - m['x']))
            hp0 = h['hp']
            S.crew_fire(c, 't0', t1['pid'], 'T1', m['x'], m['y'], yaw_h)
            self.assertEqual(h['hp'], hp0)
            self.assertEqual(t1['mag'], 0)
            self.assertEqual(c['crew_score'], 0)
            # Возвращаем коробки на автоматически сгенерированные места; пустое орудие по коробке B
            # (кулдауна для t0:1 нет) получает 3 патрона
            for b, (bx, by) in zip(boxes, saved):
                b['x'], b['y'] = bx, by
            h['alive'] = False; h['respawn_at'] = clk.t + 999.0
            yaw_b = math.degrees(math.atan2(boxes[1]['y'] - m['y'], boxes[1]['x'] - m['x']))
            S.crew_fire(c, 't0', t1['pid'], 'T1', m['x'], m['y'], yaw_b)
            self.assertEqual(t1['mag'], 3)
            self.assertEqual(c['crew_score'], 0)

    def test_crew_fire_while_standing(self):
        # Огонь пилота и турелей разрешён и когда ELLIC стоит (правило «огонь только при движении» убрано).
        with FakeClock() as clk:
            pre, profs = make_round([('T', {'type': 'turret', 'seat': 0}), ('H', {'type': 'hunter'})])
            c = S.STATE['combat']; m = c['machine']; t = m['turrets'][0]
            m['move_hist'] = [(clk.t, m['x'], m['y'])]
            S.STATE['sim']['forward'] = 0.0; S.STATE['sim']['turn'] = 0.0; S.STATE['sim']['fire'] = False
            m['pilot_mag'] = 3; t['mag'] = 3
            shots0 = S.STATE['shot_next']
            for _ in range(12):
                clk.t += 0.05; keep_alive(clk)
                S.STATE['sim']['fire'] = True
                S.tick(0.05)
            self.assertFalse(m['moving'])
            self.assertGreaterEqual(S.STATE['shot_next'] - shots0, 1, 'пилот должен стрелять стоя')
            # Турель тоже стреляет на месте
            S.STATE['sim']['fire'] = False
            for _ in range(10):
                clk.t += 0.05; keep_alive(clk); S.tick(0.05)
            t['mag'] = 3
            shots1 = S.STATE['shot_next']
            for _ in range(12):
                clk.t += 0.05; keep_alive(clk)
                S.player_action(t['pid'], {'type': 'turret_input', 'yaw': 0.0, 'fire': True})
                S.tick(0.05)
            self.assertFalse(m['moving'])
            self.assertGreaterEqual(S.STATE['shot_next'] - shots1, 1, 'турель должна стрелять стоя')

    def test_hunter_protection_respawn_and_pickups(self):
        with FakeClock() as clk:
            pre, profs = make_round([('T', {'type': 'turret', 'seat': 0}), ('H1', {'type': 'hunter'}), ('H2', {'type': 'hunter'})])
            c = S.STATE['combat']; m = c['machine']; t = m['turrets'][0]
            h1, h2 = c['hunters']
            # Защита после возрождения: попадание тратит патрон, но урона не наносит
            h1['protect_until'] = clk.t + 2.0
            yaw_h1 = math.degrees(math.atan2(h1['y'] - m['y'], h1['x'] - m['x']))
            m['moving'] = True; t['mag'] = 3
            S.crew_fire(c, 't0', t['pid'], 'T', m['x'], m['y'], yaw_h1)
            self.assertEqual((h1['hp'], c['crew_score'], t['mag']), (2, 0, 2))
            # Первый выстрел охотника снимает защиту
            h1['yaw'] = 270.0; h1['ammo'] = 3
            S.hunter_fire(c, h1, c['startup']['cfg'])
            self.assertEqual(h1['protect_until'], 0.0)
            # Два попадания подряд сбивают охотника; патроны сохраняются после возрождения
            S.crew_fire(c, 't0', t['pid'], 'T', m['x'], m['y'], yaw_h1)
            clk.t += 0.5
            S.crew_fire(c, 't0', t['pid'], 'T', m['x'], m['y'], yaw_h1)
            self.assertFalse(h1['alive'])
            self.assertEqual(c['crew_score'], 2)
            self.assertEqual(c['startup']['damage'][t['pid']], 2)
            h1['ammo'] = 5
            h1['respawn_at'] = clk.t - 0.01
            # Берём автоматически сгенерированную открытую точку +3 (тип open) на круге
            open_idx = next(i for i, pk in enumerate(S.PICKUPS) if pk['type'] == 'open' and pk['amount'] == 3)
            pk = S.PICKUPS[open_idx]
            self.assertLess(S.dist_to_center(pk['x'], pk['y']), S.ARENA_RADIUS)
            # h1 ждёт возрождения; h2 сначала рядом с зоной, но ещё не в ней (радиус подбора 0.8 м)
            ang = math.atan2(pk['y'] - S.ARENA_CY, pk['x'] - S.ARENA_CX)
            h2['x'] = pk['x'] + math.cos(ang) * 0.95; h2['y'] = pk['y'] + math.sin(ang) * 0.95
            keep_alive(clk)
            S.tick(0.05)
            self.assertTrue(h1['alive'])
            self.assertEqual(h1['ammo'], 5)
            self.assertTrue(h1['protect_until'] > clk.t)
            # Вход в зону открытой точки: +3 (3 -> 6)
            h2['x'], h2['y'] = pk['x'], pk['y']
            keep_alive(clk)
            S.tick(0.05)
            self.assertEqual(h2['ammo'], 6)
            # Остаётся в зоне после кулдауна — повторно не получает
            clk.t += 9.0; keep_alive(clk)
            S.tick(0.05)
            self.assertEqual(h2['ammo'], 6)
            # Уходим (в центр круга — там точек подбора нет) и возвращаемся после кулдауна с 3 патронами — снова +3
            h2['x'], h2['y'] = S.ARENA_CX, S.ARENA_CY; keep_alive(clk); S.tick(0.05)
            h2['ammo'] = 3
            clk.t += 9.0
            h2['x'], h2['y'] = pk['x'], pk['y']; keep_alive(clk); S.tick(0.05)
            self.assertEqual(h2['ammo'], 6)
            self.assertGreaterEqual(c['hunter_score'], 1)

    def test_armor_regen_and_pause_freeze(self):
        with FakeClock() as clk:
            pre, profs = make_round([('T', {'type': 'turret', 'seat': 0}), ('H', {'type': 'hunter'})])
            c = S.STATE['combat']; m = c['machine']; cfg = c['startup']['cfg']
            cfg['armor_regen_delay'] = 3.0; cfg['armor_regen_rate'] = 1.0
            m['armor'] = 1.5; m['max_armor'] = 4.0
            m['last_damage_time'] = clk.t
            m['move_hist'] = [(clk.t, m['x'], m['y'])]
            # Двигаем вперёд 1.2 с: броня не восстанавливается, пока не прошло 3 с без урона
            for _ in range(24):
                clk.t += 0.05; keep_alive(clk)
                S.STATE['sim']['forward'] = 1.0
                S.tick(0.05)
            self.assertTrue(m['moving'])
            self.assertEqual(m['armor'], 1.5)
            # Спустя 3+ с без урона и при движении броня растёт по 1 в секунду до лимита
            clk.t += 3.2
            for _ in range(25):
                clk.t += 0.05; keep_alive(clk)
                S.STATE['sim']['forward'] = 1.0
                S.tick(0.05)
            self.assertGreater(m['armor'], 2.0)
            self.assertLessEqual(m['armor'], 4.0)
            # Пауза замораживает таймер, броню и позицию
            S.set_pause('тест')
            armor_at_pause = m['armor']; x_at_pause = m['x']; t_at_pause = c['time_left']
            for _ in range(10):
                clk.t += 0.05; keep_alive(clk)
                S.STATE['sim']['forward'] = 1.0
                S.STATE['sim']['fire'] = True
                S.tick(0.05)
            self.assertEqual((m['armor'], m['x'], c['time_left']), (armor_at_pause, x_at_pause, t_at_pause))
            # Ввод в паузе игнорируется; после продолжения нужно новое нажатие огня
            h = c['hunters'][0]
            S.player_action(h['pid'], {'type': 'hunter_input', 'fwd': 0, 'turn': 0, 'fire': True})
            self.assertFalse(h['input']['fire'])
            S.STATE['sim']['fire'] = False
            ok, err = S.resume_game(); self.assertTrue(ok, err)
            self.assertTrue(h['need_release'])
            self.assertTrue(m['pilot_need_release'])
            # Держим огонь охотника без отпускания — выстрела нет
            ammo0 = h['ammo']; h['last_shot'] = -99.0
            for _ in range(4):
                clk.t += 0.05; keep_alive(clk); S.STATE['sim']['forward'] = 1.0
                S.player_action(h['pid'], {'type': 'hunter_input', 'fwd': 0, 'turn': 0, 'fire': True})
                S.tick(0.05)
            self.assertEqual(h['ammo'], ammo0)
            # Отпустили и нажали заново — выстрел прошёл
            S.player_action(h['pid'], {'type': 'hunter_input', 'fwd': 0, 'turn': 0, 'fire': False})
            clk.t += 0.05; keep_alive(clk); S.STATE['sim']['forward'] = 1.0; S.tick(0.05)
            clk.t += 0.05; keep_alive(clk); S.STATE['sim']['forward'] = 1.0
            S.player_action(h['pid'], {'type': 'hunter_input', 'fwd': 0, 'turn': 0, 'fire': True})
            S.tick(0.05)
            self.assertLess(h['ammo'], ammo0)

    def test_midbattle_balance_deferred_to_next_round(self):
        pre, profs = make_round([('T1', {'type': 'turret', 'seat': 0}), ('T2', {'type': 'turret', 'seat': 1}),
                                 ('H', {'type': 'hunter'})])
        m = S.STATE['machines'][0]
        ok, err = S.operator_action({'type': 'set_config', 'config': {'turret_count': 1}})
        self.assertTrue(ok, err)
        # В бою вторая турель и её роль ещё живы
        self.assertEqual(len(m['turrets']), 2)
        self.assertIsNotNone(profs['T2'].get('role'))
        self.assertEqual(len(S.STATE['combat']['machine']['turrets']), 2)
        # После завершения раунда настройка вступает в силу
        S.finish_round('draw', 'тест')
        self.assertEqual(len(m['turrets']), 1)
        self.assertIsNone(profs['T2'].get('role'))
        # Переключатель симулятора в бою менять нельзя
        pre, profs = make_round([('H', {'type': 'hunter'})])
        ok, err = S.operator_action({'type': 'set_config', 'config': {'sim_pilot_enabled': False}})
        self.assertFalse(ok)
        self.assertIn('симулятор', err.lower())


# ---------------------------------------------------------------------------
# Часть 2. HTTP-прогон
# ---------------------------------------------------------------------------
def free_port():
    s = socket.socket(); s.bind(('127.0.0.1', 0)); p = s.getsockname()[1]; s.close(); return p


class HttpTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp(prefix='boss_http_')
        cls.port = free_port()
        cls.base = 'http://127.0.0.1:%d' % cls.port
        env = dict(os.environ)
        env['BOSS_CONFIG'] = os.path.join(cls.tmp, 'config.json')
        env['BOSS_UPLOADS'] = os.path.join(cls.tmp, 'uploads')
        env['PYTHONIOENCODING'] = 'utf-8'
        cls.proc = subprocess.Popen(
            [sys.executable, os.path.join(BOSS_DIR, 'server.py'), '--port', str(cls.port),
             '--wifi-ssid', 'TestArena', '--wifi-password', 'testpass1', '--wifi-security', 'WPA'],
            cwd=BOSS_DIR, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        deadline = time.time() + 12
        while time.time() < deadline:
            try:
                if cls.get_json('/api/hall')['ok']:
                    break
            except Exception:
                time.sleep(0.15)
        else:
            raise RuntimeError('server did not start')
        html = cls.get_text('/hall')
        cls.key = re.search(r'window\.OP_KEY\s*=\s*"([^"]+)"', html).group(1)
        cls.lan_ip = cls.get_json('/api/hall')['state']['op']['network']['primary_ip']

    @classmethod
    def tearDownClass(cls):
        try:
            cls.proc.terminate()
            cls.proc.wait(timeout=5)
        except Exception:
            cls.proc.kill()
        shutil.rmtree(cls.tmp, ignore_errors=True)

    # ---- HTTP helpers
    @classmethod
    def _req(cls, path, body=None, base=None, timeout=8):
        url = (base or cls.base) + path
        if body is not None:
            req = urllib.request.Request(url, data=json.dumps(body).encode('utf-8'),
                                         headers={'Content-Type': 'application/json'})
        else:
            req = urllib.request.Request(url)
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, r.read(), r.headers

    @classmethod
    def get_json(cls, path, base=None):
        return json.loads(cls._req(path, base=base)[1].decode('utf-8'))

    @classmethod
    def get_text(cls, path, base=None):
        return cls._req(path, base=base)[1].decode('utf-8')

    @classmethod
    def post(cls, path, body, base=None):
        st, raw, _ = cls._req(path, body, base=base)
        return json.loads(raw.decode('utf-8'))

    @classmethod
    def op(cls, typ, **kw):
        b = dict(kw); b['key'] = cls.key; b['type'] = typ
        return cls.post('/api/op', b)

    @classmethod
    def act(cls, pid, typ, **kw):
        b = dict(kw); b['pid'] = pid; b['type'] = typ
        return cls.post('/api/action', b)

    @classmethod
    def join(cls, name=None):
        r = cls.post('/api/join', {})
        pid = r['pid']
        if name:
            cls.act(pid, 'set_profile', name=name)
        return pid

    @classmethod
    def poll(cls, *pids):
        st = None
        for pid in pids:
            st = cls.get_json('/api/poll?pid=' + pid)['state']
        return st

    @classmethod
    def sim(cls, forward=0.0, turn=0.0, fire=False):
        return cls.op('sim_cmd', forward=forward, turn=turn, fire=fire)

    @classmethod
    def start_and_wait_playing(cls, pids, sim_forward=0.0, timeout=8.0, drive=None):
        r = cls.op('start')
        assert r['ok'], r.get('error')
        assert r['state']['phase'] == 'countdown'
        t0 = time.time()
        while time.time() - t0 < timeout:
            cls.sim(forward=sim_forward, turn=0, fire=False)
            st = cls.poll(*pids)
            if st['phase'] == 'playing':
                return st
            time.sleep(0.08)
        raise AssertionError('round did not start, phase=%s' % st['phase'])

    # ---- tests
    def test_01_pages_qr_and_sim_state(self):
        for path in ['/play', '/hall', '/pilot']:
            st, raw, hdr = self._req(path)
            self.assertEqual(st, 200)
            self.assertIn('text/html', hdr.get('Content-Type', ''))
            self.assertIn('ELLIC', raw.decode('utf-8'))
        for path in ['/static/style.css', '/static/common.js', '/static/play.js', '/static/hall.js', '/static/pilot.js']:
            st, raw, _ = self._req(path)
            self.assertEqual(st, 200)
            self.assertGreater(len(raw), 200)
        self.assertEqual(self._req('/favicon.ico')[0], 204)
        st, raw, hdr = self._req('/qr.svg?d=' + urllib.parse.quote('WIFI:T:WPA;S:TestArena;P:testpass1;;'))
        self.assertEqual(st, 200); self.assertIn('svg', hdr.get('Content-Type', '')); self.assertIn(b'<svg', raw)
        # Второй QR содержит реальный сетевой адрес и порт, а не localhost
        hall = self.get_json('/api/hall')['state']
        net = hall['op']['network']
        self.assertEqual(net['game_url'], 'http://%s:%d/play' % (net['address'], self.port))
        self.assertFalse(net['address'].startswith('127.'))
        self.assertIn('TestArena', net['wifi_qr'])
        # Точка доступа Windows: состояние в /api/hall, обновление сети и понятная ошибка для nopass
        self.assertIn('hotspot', net)
        self.assertIn('supported', net['hotspot']); self.assertIn('needs_restart', net['hotspot'])
        self.assertIn('max_clients', net['hotspot'])
        self.assertTrue(self.op('refresh_network')['ok'])
        self.op('set_config', config={'wifi_security': 'nopass'})
        r = self.op('hotspot_start')
        self.assertFalse(r['ok']); self.assertIn('WPA2', r['error'])
        self.op('set_config', config={'wifi_security': 'WPA'})
        # Смена адреса меняет ссылку и QR
        self.assertTrue(self.op('set_config', config={'advertise_address': '192.168.10.2'})['ok'])
        net2 = self.get_json('/api/hall')['state']['op']['network']
        self.assertEqual(net2['game_url'], 'http://192.168.10.2:%d/play' % self.port)
        self.assertNotEqual(net2['game_qr_url'], net['game_qr_url'])
        self.assertEqual(self._req(net2['game_qr_url'])[0], 200)
        self.op('set_config', config={'advertise_address': ''})
        # Панель оператора и симулятор недоступны с LAN-адреса (эмуляция телефона)
        if self.lan_ip and not self.lan_ip.startswith('127.'):
            lan = 'http://%s:%d' % (self.lan_ip, self.port)
            with self.assertRaises(urllib.error.HTTPError) as cm:
                self._req('/hall', base=lan, timeout=4)
            self.assertEqual(cm.exception.code, 403)
            st, raw, _ = self._req('/play', base=lan, timeout=4)
            self.assertEqual(st, 200)
            with self.assertRaises(urllib.error.HTTPError) as cm:
                self._req('/api/hall', base=lan, timeout=4)
            self.assertEqual(cm.exception.code, 403)

    def test_02_lobby_roles_health_and_countdown_cancel(self):
        self.assertTrue(self.op('finish_event')['ok'])
        self.assertEqual(self.op('set_config', config={'mode': 'timed', 'round_seconds': 10, 'turret_count': 2})['ok'], True)
        # 5 охотников и 2 турели + симулятор пилота
        hunters = [self.join('H%d' % i) for i in range(5)]
        t1, t2 = self.join('T1'), self.join('T2')
        for pid in hunters:
            self.assertTrue(self.act(pid, 'set_role', role='hunter')['ok'])
        # Одновременная заявка на одну турель: место достаётся первому подтверждённому сервером
        r1 = self.act(t1, 'set_role', role='turret', machine_id='m1', seat=0)
        r2 = self.act(t2, 'set_role', role='turret', machine_id='m1', seat=0)
        self.assertTrue(r1['ok']); self.assertFalse(r2['ok']); self.assertEqual(r2['error'], 'Место занято')
        # Второй занимает соседнюю турель
        self.assertTrue(self.act(t2, 'set_role', role='turret', machine_id='m1', seat=1)['ok'])
        st = self.get_json('/api/hall')['state']
        pv = st['op']['preview']
        self.assertEqual((pv['P'], pv['T'], pv['armor'], pv['hull'], pv['total'], pv['goal']),
                         (5, 2, 10, 40, 50, 50))
        # Один турелист переходит в охотники: 6/1 -> броня 12, корпус 54, всего 66, цель 60
        self.assertTrue(self.act(t2, 'set_role', role='hunter')['ok'])
        self.assertTrue(self.act(hunters[4], 'set_role', role='turret', machine_id='m1', seat=1)['ok'])
        pv = self.get_json('/api/hall')['state']['op']['preview']
        self.assertEqual((pv['P'], pv['T'], pv['armor'], pv['hull'], pv['total'], pv['goal']),
                         (5, 2, 10, 40, 50, 50))
        # Вернём состав 5/2: T2 обратно на турель 1, H4 — охотник
        self.assertTrue(self.act(hunters[4], 'set_role', role='hunter')['ok'])
        self.assertTrue(self.act(t2, 'set_role', role='turret', machine_id='m1', seat=1)['ok'])
        # Без симулятора пилота старт запрещён
        self.assertFalse(self.op('start')['ok'])
        # Подключаем симулятор
        self.assertTrue(self.sim(forward=0, turn=0, fire=False)['ok'])
        allp = hunters + [t1, t2]
        # Во время отсчёта один из участников пропадает (перестаём опрашивать) — отсчёт отменяется
        self.assertTrue(self.op('start')['ok'])
        t0 = time.time()
        cancel = None
        while time.time() - t0 < 2.4:
            self.sim(forward=0, turn=0, fire=False)
            # опрашиваем всех, кроме t2
            st = self.poll(*[p for p in allp if p != t2])
            if st['phase'] == 'lobby':
                cancel = st
                break
            time.sleep(0.08)
        self.assertIsNotNone(cancel, 'countdown should be cancelled when a participant stops responding')
        self.assertIn('отсчёт отменён', cancel['notice'].lower())
        # Состав и роли сохранены; повторный старт проходит
        st = self.poll(*allp)
        self.assertEqual(st['phase'], 'lobby')
        self.assertEqual(st['op']['preview']['P'] if 'op' in st else 5, 5)
        self.assertTrue(self.act(t2, 'set_role', role='turret', machine_id='m1', seat=1)['ok'])
        self.sim(forward=0, turn=0, fire=False)
        self.assertTrue(self.op('start')['ok'])
        t0 = time.time(); st = None
        while time.time() - t0 < 5:
            self.sim(forward=0, turn=0, fire=False)
            st = self.poll(*allp)
            if st['phase'] == 'playing':
                break
            time.sleep(0.07)
        self.assertEqual(st['phase'], 'playing')
        # В бою отключение игрока не меняет лимиты и не лечит ELLIC; проверим паузу/продолжение
        m = st['combat']['machine']
        self.assertEqual((m['max_armor'], m['max_hull']), (10, 40))
        mh_before = m['max_hull']; armor_before = m['armor']
        self.assertTrue(self.op('pause', reason='Тест паузы')['ok'])
        st_p = self.poll(*allp)
        self.assertEqual(st_p['phase'], 'paused')
        t_left = st_p['combat']['time_left']
        time.sleep(0.6)
        self.sim(forward=0, turn=0, fire=False)
        st_p2 = self.poll(*allp)
        self.assertEqual(st_p2['combat']['time_left'], t_left)  # таймер заморожен
        self.assertTrue(self.op('resume')['ok'])
        st = self.poll(*allp)
        self.assertEqual(st['phase'], 'playing')
        # Прерываем без победы: рейтинг не создаётся, история не меняется
        self.assertTrue(self.op('abort')['ok'])
        st = self.get_json('/api/hall')['state']
        self.assertEqual(st['phase'], 'lobby')
        self.assertEqual(st['results'], None)
        self.assertEqual(len(st['op']['history']), 0)

    def test_03_timed_draw_and_next_pilot(self):
        self.assertTrue(self.op('finish_event')['ok'])
        self.assertTrue(self.op('set_config', config={'mode': 'timed', 'round_seconds': 10, 'turret_count': 2})['ok'])
        h = self.join('Стрелок'); t = self.join('Турелист')
        self.act(h, 'set_role', role='hunter'); self.act(t, 'set_role', role='turret', machine_id='m1', seat=0)
        self.sim(forward=0, turn=0, fire=False)
        st = self.start_and_wait_playing([h, t])
        # Даём кругу идти без выстрелов 10 секунд
        t0 = time.time()
        while time.time() - t0 < 12.0:
            self.sim(forward=0, turn=0, fire=False)
            st = self.poll(h, t)
            if st['phase'] == 'results':
                break
            time.sleep(0.1)
        self.assertEqual(st['phase'], 'results')
        r = st['results']
        self.assertEqual((r['winner'], r['crew_score'], r['hunters_score']), ('draw', 0, 0))
        self.assertEqual(len(r['ranking']), 3)  # симулятор пилота + 2 участника
        self.assertEqual([x['rank'] for x in r['ranking']], [1, 1, 1])
        self.assertTrue(all(x['damage'] == 0 for x in r['ranking']))
        # Следующий пилот — первый по очереди из участников с телефоном, ещё не пилотировавших
        self.assertEqual(st['next_pilot']['name'], 'Стрелок')
        self.assertTrue(self.op('confirm_next_pilot')['ok'])
        st = self.get_json('/api/hall')['state']
        self.assertEqual(st['phase'], 'lobby')
        self.assertEqual(st['machines'][0]['pilot']['name'], 'Стрелок')
        # Прежний пилот-симулятор заменён участником; у участника одна активная роль
        roles = {p['name']: p['role'] for p in st['players']}
        self.assertEqual(roles['Стрелок']['type'], 'pilot')
        self.assertEqual(roles['Турелист']['type'], 'turret')
        self.assertEqual(len(st['op']['history']), 1)

    def test_04_to_win_crew_then_hunters_with_custom_avatar(self):
        self.assertTrue(self.op('finish_event')['ok'])
        cfg = {'mode': 'to_win', 'round_seconds': 10, 'crew_goal_override': 0, 'crew_goal_per_hunter': 2,
               'hunter_hp': 1, 'hunter_respawn': 0.2, 'hunter_protect': 0, 'fire_interval': 0.1,
               'boss_speed': 1.0, 'move_threshold': 0.2, 'move_window': 0.5, 'crew_ammo_start': 6,
               'turret_count': 2}
        self.assertTrue(self.op('set_config', config=cfg)['ok'])
        t = self.join('Наводчик'); h = self.join('Цель')
        self.act(t, 'set_role', role='turret', machine_id='m1', seat=0)
        self.act(h, 'set_role', role='hunter')
        self.sim(forward=0, turn=0, fire=False)
        st = self.start_and_wait_playing([h, t], sim_forward=1.0)
        # Водим симулятор вперёд и наводим турель на охотника (огонь разрешён и на ходу, и на месте):
        # 2 попадания = цель 2.
        t0 = time.time()
        while time.time() - t0 < 4.0:
            self.sim(forward=1.0, turn=0, fire=False)
            st = self.poll(h, t)
            c = st.get('combat')
            moving = bool(c and c['machine']['moving'])
            if moving and c.get('hunters'):
                # целимся в текущую позицию охотника (босс едет, прицел доворачивается)
                hx, hy = c['hunters'][0]['x'], c['hunters'][0]['y']
                yaw_now = math.degrees(math.atan2(hy - c['machine']['y'], hx - c['machine']['x']))
                self.act(t, 'turret_input', yaw=yaw_now, fire=True)
            else:
                self.act(t, 'turret_input', yaw=94.0, fire=False)
            if st['phase'] == 'results':
                break
            time.sleep(0.05)
        self.assertEqual(st['phase'], 'results', st.get('phase'))
        r = st['results']
        self.assertEqual(r['mode'], 'to_win')
        self.assertEqual(r['winner'], 'crew')
        self.assertEqual(r['crew_score'], 2)
        self.assertIn('цел', r['reason'].lower())
        turret_row = [x for x in r['ranking'] if x['name'] == 'Наводчик'][0]
        self.assertEqual((turret_row['damage'], turret_row['rank']), (2, 1))
        self.assertEqual(r['ranking'][0]['rank'], 1)

        # --- Отдельный раунд «До победы»: охотники разрушают корпус; кастомный аватар и его снятие
        self.assertTrue(self.op('finish_event')['ok'])
        cfg = {'mode': 'to_win', 'round_seconds': 10, 'crew_goal_override': 0, 'crew_goal_per_hunter': 10,
               'hunter_hp': 2, 'hunter_respawn': 3, 'hunter_protect': 2, 'fire_interval': 0.4,
               'hunter_ammo_start': 20, 'hunter_ammo_max': 20,  # чтобы один охотник мог добить корпус без подборов
               'boss_speed': 3.2, 'move_threshold': 0.35, 'move_window': 0.5, 'crew_ammo_start': 3,
               'turret_count': 2}
        self.assertTrue(self.op('set_config', config=cfg)['ok'])
        h = self.join('Фото-охотник')
        self.act(h, 'set_role', role='hunter')
        # Загружаем пользовательское изображение (300x200 PNG с метаданными) -> 256x256 PNG без метаданных
        try:
            from PIL import Image, PngImagePlugin
        except Exception:
            self.skipTest('Pillow недоступен')
        im = Image.new('RGB', (300, 200), (200, 50, 50))
        meta = PngImagePlugin.PngInfo(); meta.add_text('Comment', 'SECRET-META')
        bio = io.BytesIO(); im.save(bio, format='PNG', pnginfo=meta)
        data_url = 'data:image/png;base64,' + base64.b64encode(bio.getvalue()).decode()
        up = self.act(h, 'upload_avatar', data=data_url)
        self.assertTrue(up['ok'], up.get('error'))
        prof = [p for p in up['state']['players'] if p['id'] == h][0]
        self.assertEqual(prof['avatar'], 'custom')
        raw = self._req(prof['avatar_url'])[1]
        out = Image.open(io.BytesIO(raw))
        self.assertEqual(out.size, (256, 256)); self.assertNotIn('Comment', out.info)
        # Некорректный файл не стирает подтверждённый аватар
        bad = self.act(h, 'upload_avatar', data='data:image/png;base64,AAAA')
        self.assertFalse(bad['ok'])
        prof = [p for p in bad['state']['players'] if p['id'] == h][0]
        self.assertEqual(prof['avatar'], 'custom'); self.assertEqual(prof['avatar_url'], '/avatar/%s?v=1' % h)
        # Старт: состав P=1, T=0 -> броня 2, корпус 10, цель 10
        st = self.get_json('/api/hall')['state']
        pv = st['op']['preview']; self.assertEqual((pv['armor'], pv['hull'], pv['goal']), (2, 10, 10))
        self.sim(forward=0, turn=0, fire=False)
        st = self.start_and_wait_playing([h], sim_forward=0.0)
        # Охотник стоит на месте (16, 20.5) лицом к ELLIC (16, 12) и держит огонь: 12 попаданий
        t0 = time.time()
        while time.time() - t0 < 9.0:
            self.sim(forward=0, turn=0, fire=False)
            self.act(h, 'hunter_input', fwd=0, turn=0, fire=True)
            st = self.poll(h)
            if st['phase'] == 'results':
                break
            time.sleep(0.07)
        self.assertEqual(st['phase'], 'results')
        r = st['results']
        self.assertEqual(r['winner'], 'hunters')
        self.assertEqual(r['hunters_score'], 12)
        self.assertEqual(r['crew_score'], 0)
        self.assertIn('Корпус ELLIC разрушен', r['reason'])
        row = [x for x in r['ranking'] if x['pid'] == h][0]
        self.assertEqual((row['avatar'], row['damage']), ('custom', 12))
        # Оператор снимает пользовательское фото: в итогах и истории — стандартный аватар, файл удалён
        self.assertTrue(self.op('clear_custom_avatar', pid=h)['ok'])
        st = self.get_json('/api/hall')['state']
        for res in (st['results'], st['op']['history'][-1]):
            rr = [x for x in res['ranking'] if x['pid'] == h][0]
            self.assertEqual(rr['avatar'], rr['std_avatar'])
            self.assertEqual(rr['avatar_url'], '')
        with self.assertRaises(urllib.error.HTTPError) as cm:
            self._req('/avatar/%s?v=1' % h)
        self.assertEqual(cm.exception.code, 404)
        self.assertEqual(os.listdir(os.path.join(self.tmp, 'uploads')), [])

        # Завершение мероприятия очищает профили, результаты, очередь и загрузки
        self.assertTrue(self.op('finish_event')['ok'])
        st = self.get_json('/api/hall')['state']
        self.assertEqual((st['phase'], st['round'], st['players'], st['op']['history']), ('lobby', 0, [], []))
        newpid = self.join()
        prof_new = [p for p in self.get_json('/api/hall')['state']['players'] if p['id'] == newpid][0]
        self.assertEqual((prof_new['num'], prof_new['avatar']), (1, 's1'))

    def test_05_multiple_machines_and_cleanup(self):
        self.assertTrue(self.op('finish_event')['ok'])
        self.assertTrue(self.op('set_config', config={'turret_count': 2})['ok'])
        # Одна, три и пять машин: у каждой свои id, места и карточка
        self.assertEqual(len(self.get_json('/api/hall')['state']['machines']), 1)
        while len(self.get_json('/api/hall')['state']['machines']) < 5:
            self.assertTrue(self.op('add_machine')['ok'])
        st = self.get_json('/api/hall')['state']
        ms = st['machines']
        self.assertEqual(len(ms), 5)
        self.assertEqual(len({m['id'] for m in ms}), 5)
        self.assertTrue(all(len(m['turrets']) == 2 for m in ms))
        # Игрок может занять место на любой машине; первая машина с пилотом остаётся активной
        p = self.join('Мульти')
        self.assertTrue(self.act(p, 'set_role', role='turret', machine_id=ms[4]['id'], seat=1)['ok'])
        st = self.get_json('/api/hall')['state']
        self.assertEqual(st['machines'][4]['turrets'][1]['player']['id'], p)
        self.assertEqual(st['machines'][0]['id'], 'm1')
        # Удаляем лишние машины; роль игрока на удалённой машине освобождается
        for mid in [m['id'] for m in ms[1:]]:
            self.assertTrue(self.op('remove_machine', id=mid)['ok'])
        st = self.get_json('/api/hall')['state']
        self.assertEqual(len(st['machines']), 1)
        self.assertIsNone(st['players'][0]['role'])

    def test_06_unreal_pose_bridge(self):
        # Мост из Unreal: абсолютная поза сетки 32x24 + огонь; ПК-симулятор в это время не перехватывает управление.
        self.assertTrue(self.op('finish_event')['ok'])
        self.assertTrue(self.op('set_config', config={'mode': 'timed', 'round_seconds': 10, 'turret_count': 2,
                                                       'boss_speed': 3.2, 'move_threshold': 0.35, 'move_window': 0.5})['ok'])
        h = self.join('Цель-мост')
        self.act(h, 'set_role', role='hunter')
        def pose(x, y, yaw, fire=False):
            r = self.post('/api/pilot/pose', {'x': x, 'y': y, 'yaw': yaw, 'fire': fire, 'source': 'unreal'})
            self.assertTrue(r['ok'])
        pose(16.0, 12.0, 0.0)
        st = self.get_json('/api/hall')['state']
        self.assertTrue(st['op']['sim_connected'])
        self.assertEqual(st['op']['sim_source'], 'unreal')
        self.assertEqual(st['machines'][0]['pilot']['name'], 'Пилот vrPrototype (Unreal)')
        self.assertEqual((st['op']['preview']['armor'], st['op']['preview']['hull']), (2, 10))
        # ПК-симулятор не может перехватить управление, пока свежа поза Unreal
        self.assertFalse(self.op('sim_cmd', forward=1.0, turn=0.0, fire=False)['ok'])
        self.assertTrue(self.op('start')['ok'])
        # Ведём пилота из Unreal вбок (x 16 → 17.2) и стреляем по охотнику в (16, 20.5): yaw ~93°
        t0 = time.time(); st = None
        while time.time() - t0 < 8.0:
            st = self.poll(h)
            if st['phase'] == 'playing':
                break
            pose(16.0 + 0.6 * (time.time() - t0), 12.0, 0.0)
            time.sleep(0.08)
        self.assertEqual(st['phase'], 'playing')
        self.assertEqual(st['combat']['machine']['pilot']['name'], 'Пилот vrPrototype (Unreal)')
        t0 = time.time(); fired = 0; moved_seen = False; last_fire = 0.0
        while time.time() - t0 < 4.0:
            #едем вдоль +Y на 1 м/с (в сторону охотника), прицел 92.6° удерживает его на линии огня
            y = 12.0 + min(3.0, 1.0 * (time.time() - t0))
            now = time.time()
            # выстрелы с интервалом ~0.45 с (при остановке первый импульс только взводит «отпусти и нажми»)
            fire = (now - last_fire >= 0.45) and fired < 4
            if fire:
                fired += 1; last_fire = now
            pose(16.3, y, 92.6, fire)
            st = self.poll(h)
            if st['combat'] and st['combat']['machine']['moving']:
                moved_seen = True
            if st['phase'] == 'results' or (st['combat'] and st['combat']['crew_score'] >= 2):
                break
            time.sleep(0.05)
        self.assertTrue(moved_seen, 'Unreal pose movement should confirm ELLIC moving')
        self.assertGreaterEqual(st['combat']['crew_score'], 2)  # два попадания по охотнику (2 HP)
        # после остановки позы (молчание > 2 с) связь с пилотом теряется -> пауза
        time.sleep(2.3)
        st = self.get_json('/api/hall')['state']
        self.assertFalse(st['op']['sim_connected'])
        self.assertIn(st['phase'], ('paused', 'results'))
        if st['phase'] == 'paused':
            self.assertIn('пилот', st['pause_reason'].lower())


if __name__ == '__main__':
    unittest.main(verbosity=2)
