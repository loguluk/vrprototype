#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
ELLIC. Режим «Босс против зала» — локальный офлайн-сервер (только стандартная библиотека + qrcode/PIL).
Запуск:  python server.py --port 8080 --wifi-ssid ELLIC-Arena --wifi-password elllic12345
Страницы: /play (телефоны), /hall (экран зала + панель оператора), /pilot (симулятор пилота, ПК).
"""
import argparse, base64, copy, io, json, math, os, random, re, socket, subprocess, sys, threading, time, urllib.parse
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

try:
    import qrcode
    import qrcode.image.svg
    HAS_QR = True
except Exception:
    HAS_QR = False

try:
    from PIL import Image
    HAS_PIL = True
except Exception:
    HAS_PIL = False

BASE = os.path.dirname(os.path.abspath(__file__))
WEB = os.path.join(BASE, 'web')
UPLOADS = os.environ.get('BOSS_UPLOADS') or os.path.join(BASE, 'uploads')
CONFIG_PATH = os.environ.get('BOSS_CONFIG') or os.path.join(BASE, 'boss_config.json')
HOTSPOT_SCRIPT = os.path.join(BASE, 'hotspot_windows.ps1')
os.makedirs(WEB, exist_ok=True)
os.makedirs(UPLOADS, exist_ok=True)

# ---------------------------------------------------------------------------
# Метаданные клиента
# ---------------------------------------------------------------------------
AVATARS = [
    {'id': 's1', 'emoji': '🦅', 'name': 'Сокол', 'color': '#3b82f6'},
    {'id': 's2', 'emoji': '🦊', 'name': 'Лиса', 'color': '#f97316'},
    {'id': 's3', 'emoji': '🦉', 'name': 'Сова', 'color': '#8b5cf6'},
    {'id': 's4', 'emoji': '🐯', 'name': 'Тигр', 'color': '#eab308'},
    {'id': 's5', 'emoji': '🦝', 'name': 'Енот', 'color': '#64748b'},
    {'id': 's6', 'emoji': '🐺', 'name': 'Волк', 'color': '#94a3b8'},
    {'id': 's7', 'emoji': '🦈', 'name': 'Акула', 'color': '#06b6d4'},
    {'id': 's8', 'emoji': '🐼', 'name': 'Панда', 'color': '#e2e8f0'},
    {'id': 's9', 'emoji': '🐰', 'name': 'Заяц', 'color': '#f472b6'},
    {'id': 's10', 'emoji': '🐻', 'name': 'Медведь', 'color': '#b45309'},
    {'id': 's11', 'emoji': '🐱', 'name': 'Кот', 'color': '#f59e0b'},
    {'id': 's12', 'emoji': '🐲', 'name': 'Дракон', 'color': '#22c55e'},
]
AVATAR_MAP = {a['id']: a for a in AVATARS}
HEROES = [
    {'id': 'iskra', 'name': 'Стрелок', 'role': 'Пеший стрелок', 'color': '#ff8a3d', 'weapon': 'Орудие'},
]
HERO_MAP = {h['id']: h for h in HEROES}

# ---------------------------------------------------------------------------
# Конфигурация (сохраняется между запусками)
# ---------------------------------------------------------------------------
DEFAULT_CONFIG = {
    'wifi_ssid': 'ELLIC-Arena', 'wifi_password': 'ellic12345', 'wifi_security': 'WPA',
    'advertise_address': '', 'mode': 'timed', 'round_seconds': 180.0,
    'crew_goal_override': 0, 'armor_per_hunter': 2.0, 'hull_base': 10.0,
    'hull_turret_penalty': 1.0, 'hull_min_per_hunter': 4.0, 'crew_goal_per_hunter': 10.0,
    'hunter_hp': 2, 'hunter_ammo_start': 1, 'hunter_ammo_max': 1,
    'crew_ammo_start': 2, 'crew_ammo_max': 2, 'fire_interval': 0.4,
    'ammo_defaults_version': 1,
    'hunter_respawn': 10.0, 'hunter_protect': 2.0, 'pickup_cooldown': 8.0,
    'box_cooldown': 5.0, 'box_ammo': 3, 'armor_regen_delay': 3.0, 'armor_regen_rate': 1.0,
    'boss_speed': 3.2, 'boss_turn_speed': 90.0, 'hunter_speed': 3.2, 'hunter_turn_speed': 120.0,
    'turret_count': 2, 'move_window': 0.5, 'move_threshold': 0.35,
    'custom_avatars_enabled': True, 'sim_pilot_enabled': True,
}
BOOL_KEYS = {'custom_avatars_enabled', 'sim_pilot_enabled'}
STRING_KEYS = {'wifi_ssid', 'wifi_password', 'wifi_security', 'advertise_address', 'mode'}
INT_KEYS = {'hunter_hp', 'hunter_ammo_start', 'hunter_ammo_max', 'crew_ammo_start', 'crew_ammo_max',
            'crew_goal_override', 'box_ammo', 'turret_count', 'ammo_defaults_version'}

def clamp(v, lo, hi):
    return max(lo, min(hi, v))

def coerce_config(cfg):
    out = dict(DEFAULT_CONFIG)
    for k, v in (cfg or {}).items():
        if k not in DEFAULT_CONFIG:
            continue
        try:
            if k in BOOL_KEYS:
                out[k] = bool(v)
            elif k in STRING_KEYS:
                out[k] = '' if v is None else str(v)
            elif k in INT_KEYS:
                out[k] = int(round(float(v)))
            else:
                out[k] = float(v)
        except Exception:
            pass
    out['mode'] = 'to_win' if out.get('mode') == 'to_win' else 'timed'
    out['wifi_ssid'] = out.get('wifi_ssid', '')[:64]
    out['wifi_password'] = out.get('wifi_password', '')[:128]
    addr = (out.get('advertise_address') or '').strip()[:64]
    out['advertise_address'] = addr if re.fullmatch(r'[0-9A-Za-z.\-]{1,64}', addr or '') else ''
    out['round_seconds'] = clamp(out['round_seconds'], 10.0, 3600.0)
    out['armor_per_hunter'] = clamp(out['armor_per_hunter'], 0.0, 20.0)
    out['hull_base'] = clamp(out['hull_base'], 1.0, 100.0)
    out['hull_turret_penalty'] = clamp(out['hull_turret_penalty'], 0.0, 20.0)
    out['hull_min_per_hunter'] = clamp(out['hull_min_per_hunter'], 1.0, 100.0)
    out['crew_goal_per_hunter'] = clamp(out['crew_goal_per_hunter'], 0.0, 100.0)
    out['crew_goal_override'] = int(clamp(out['crew_goal_override'], 0, 10000))
    out['hunter_hp'] = int(clamp(out['hunter_hp'], 1, 20))
    out['hunter_ammo_start'] = int(clamp(out['hunter_ammo_start'], 0, 50))
    out['hunter_ammo_max'] = int(clamp(out['hunter_ammo_max'], max(1, out['hunter_ammo_start']), 50))
    out['crew_ammo_start'] = int(clamp(out['crew_ammo_start'], 0, 50))
    out['crew_ammo_max'] = int(clamp(out['crew_ammo_max'], max(1, out['crew_ammo_start']), 50))
    out['fire_interval'] = clamp(out['fire_interval'], 0.05, 10.0)
    out['hunter_respawn'] = clamp(out['hunter_respawn'], 0.2, 30.0)
    out['hunter_protect'] = clamp(out['hunter_protect'], 0.0, 10.0)
    out['pickup_cooldown'] = clamp(out['pickup_cooldown'], 0.5, 60.0)
    out['box_cooldown'] = clamp(out['box_cooldown'], 0.5, 60.0)
    out['box_ammo'] = int(clamp(out['box_ammo'], 1, 50))
    out['armor_regen_delay'] = clamp(out['armor_regen_delay'], 0.0, 30.0)
    out['armor_regen_rate'] = clamp(out['armor_regen_rate'], 0.0, 10.0)
    out['boss_speed'] = clamp(out['boss_speed'], 0.5, 10.0)
    out['boss_turn_speed'] = clamp(out['boss_turn_speed'], 20.0, 360.0)
    out['hunter_speed'] = clamp(out['hunter_speed'], 0.5, 10.0)
    out['hunter_turn_speed'] = clamp(out['hunter_turn_speed'], 20.0, 360.0)
    out['turret_count'] = int(clamp(out['turret_count'], 1, 6))
    out['move_window'] = clamp(out['move_window'], 0.2, 5.0)
    out['move_threshold'] = clamp(out['move_threshold'], 0.05, 5.0)
    out['wifi_security'] = out.get('wifi_security') if out.get('wifi_security') in ('WPA', 'WEP', 'nopass') else 'WPA'
    return out

def load_config():
    cfg = dict(DEFAULT_CONFIG)
    try:
        with open(CONFIG_PATH, 'r', encoding='utf-8') as f:
            saved = json.load(f)
            # Upgrade only the old default 3/6 magazines, once; keep operator-customised values.
            if not saved.get('ammo_defaults_version'):
                for prefix, size in (('crew', 2), ('hunter', 1)):
                    if (saved.get(prefix + '_ammo_start'), saved.get(prefix + '_ammo_max')) == (3, 6):
                        saved[prefix + '_ammo_start'] = size
                        saved[prefix + '_ammo_max'] = size
                saved['ammo_defaults_version'] = 1
            cfg = coerce_config(saved)
    except Exception:
        pass
    return cfg

def save_config():
    try:
        with open(CONFIG_PATH, 'w', encoding='utf-8') as f:
            json.dump(STATE['config'], f, ensure_ascii=False, indent=2)
    except Exception:
        pass

# ---------------------------------------------------------------------------
# Круглая арена — точная копия старой круглой VR-карты vrPrototype (/Game/tester):
# AEllicArenaVisuals::BuildArena: золотое кольцо радиусом 10 м (20 м диаметр),
# центральная медальон-звезда радиусом 1.15 м, ёлки на (0, ±15.5 м) от центра.
# Координаты HTML/сервера: 1 единица = 1 м; центр круга = (16, 12); мировые
# координаты Unreal (см) = ((x-16)*100, (y-12)*100).
# ---------------------------------------------------------------------------
ARENA_CX, ARENA_CY = 16.0, 12.0
ARENA_RADIUS = 10.0           # EllicArenaConst::ArenaRadius = 1000 см
ARENA_RING_WIDTH = 0.14       # ширина золотого кольца, м
CENTER_RADIUS = 1.15          # InnerR медальона, м
PLAY_RADIUS = 9.0             # предел движения босса (как ArenaRadiusForPilot = 900 см в Unreal)
HUNTER_PLAY_RADIUS = 9.45     # предел движения охотников (внутри кольца)
HUNTER_TURN_ACCEL_TIME = 0.45  # разгон поворота охотника до максимума, с
HUNTER_TURN_STOP_TIME = 0.10   # торможение/реверс поворота охотника, с
PICKUP_RADIUS = 0.8
BOX_RADIUS = 0.85
BOSS_RADIUS = 0.80            # уменьшенный габарит ELLIC (было 1.05): сложнее попасть, меньше силуэт
HUNTER_RADIUS = 0.36
MAX_SHOT_RANGE = 45.0
BOSS_START = (ARENA_CX, ARENA_CY)
TREES = [(ARENA_CX, ARENA_CY - 15.5), (ARENA_CX, ARENA_CY + 15.5)]

# Припасы не расставляются вручную: сервер сам генерирует их на круге при старте
# каждого раунда (и при инициализации/завершении мероприятия). Координаты попадают
# в HTML-карту, обзор зала, виды с телефонов и мост Unreal (там они отрисовываются).
CREW_BOXES = []
PICKUPS = []
CREW_BOX_COUNT = 12
PICKUPS_PER_TYPE = 6

def clamp_to_radius(x, y, max_r):
    dx, dy = x - ARENA_CX, y - ARENA_CY
    d = math.hypot(dx, dy)
    if d > max_r and d > 1e-9:
        k = max_r / d
        return ARENA_CX + dx * k, ARENA_CY + dy * k
    return x, y

def dist_to_center(x, y):
    return math.hypot(x - ARENA_CX, y - ARENA_CY)

def generate_supplies(seed=None):
    """12 коробок ELLIC и 12 точек патронов пеших стрелков, с общим видимым респауном."""
    rng = random.Random(seed) if seed is not None else random.Random()

    def place(rmin, rmax, min_other, others, extra_checks=None):
        for _ in range(400):
            ang = rng.uniform(0.0, 2.0 * math.pi)
            r = rng.uniform(rmin, rmax)
            x = round(ARENA_CX + math.cos(ang) * r, 2)
            y = round(ARENA_CY + math.sin(ang) * r, 2)
            if any(math.hypot(x - ox, y - oy) < min_other for ox, oy in others):
                continue
            if extra_checks and any(not fn(x, y) for fn in extra_checks):
                continue
            others.append((x, y))
            return x, y
        # Крайний случай — детерминированная точка на окружности rmin
        ang = rng.uniform(0.0, 2.0 * math.pi)
        x = round(ARENA_CX + math.cos(ang) * rmin, 2)
        y = round(ARENA_CY + math.sin(ang) * rmin, 2)
        others.append((x, y))
        return x, y

    placed = []
    boxes = []
    for i in range(CREW_BOX_COUNT):
        name = chr(ord('A') + i)
        x, y = place(4.0, 7.7, 1.8, placed)
        boxes.append({'id': 'b%d' % i, 'name': 'Коробка %s' % name, 'x': x, 'y': y})
    pickups = []
    # +1 (зелёные) — ближе к краю круга; +3 (голубые) — ближе к центру/боссу.
    for i in range(PICKUPS_PER_TYPE):
        x, y = place(6.4, 8.7, 1.4, placed)
        pickups.append({'id': 'p%d' % i, 'type': 'safe', 'amount': 1, 'label': '+1', 'x': x, 'y': y})
    for i in range(PICKUPS_PER_TYPE):
        x, y = place(2.6, 5.4, 1.4, placed)
        pickups.append({'id': 'p%d' % (PICKUPS_PER_TYPE + i), 'type': 'open', 'amount': 3, 'label': '+3', 'x': x, 'y': y})
    CREW_BOXES[:] = boxes
    PICKUPS[:] = pickups
    return boxes, pickups

# Точки возрождения охотников — на окружности 8.5 м; первая ровно на юге (16, 20.5),
# чтобы охотник смотрел на центр (yaw 270) — совместимо с мостом Unreal и тестами.
HUNTER_SPAWNS = []
for _i in range(14):
    _a = math.radians(90.0 + _i * 360.0 / 14.0)
    HUNTER_SPAWNS.append((round(ARENA_CX + math.cos(_a) * 8.5, 4), round(ARENA_CY + math.sin(_a) * 8.5, 4)))

generate_supplies(20261225)

def ray_to_wall(x, y, ang_deg, maxd=MAX_SHOT_RANGE):
    """Расстояние до золотого кольца круглой арены (радиус 10 м) вдоль луча."""
    ang = math.radians(ang_deg)
    dx, dy = math.cos(ang), math.sin(ang)
    ox, oy = x - ARENA_CX, y - ARENA_CY
    b = ox * dx + oy * dy
    c = ox * ox + oy * oy - ARENA_RADIUS * ARENA_RADIUS
    disc = b * b - c
    if disc <= 0.0:
        return maxd
    t = -b + math.sqrt(disc)
    if t < 0.0:
        return maxd
    return min(maxd, t)

def normalize_deg(a):
    a = a % 360.0
    if a > 180.0:
        a -= 360.0
    return a

def angle_diff(a, b):
    return normalize_deg(a - b)

# ---------------------------------------------------------------------------
# Состояние
# ---------------------------------------------------------------------------
STATE = {
    'lock': threading.RLock(),
    'config': load_config(),
    'profiles': {}, 'order_next': 1, 'pid_next': 1,
    'machines': [], 'machine_next': 1, 'headsets': {},
    'phase': 'lobby', 'countdown': 0.0, 'round': 0,
    'round_start': None, 'roles_open': True,
    'pre_round': None, 'combat': None, 'results': None, 'history': [],
    'events': [], 'event_next': 1, 'shots': [], 'shot_next': 1,
    'notice': '', 'notice_until': 0.0,
    'custom_avatars': {}, 'std_used': {},
    'piloted_cycle': set(), 'next_pilot': None, 'next_pilot_mode': 'queue', 'skipped': set(),
    'sim': {'connected': False, 'last_cmd': 0.0, 'streams': 0, 'source': 'sim', 'forward': 0.0, 'turn': 0.0,
            'fire': False, 'pose_x': BOSS_START[0], 'pose_y': BOSS_START[1], 'pose_yaw': 0.0, 'pose_ts': 0.0},
    'hunter_inputs': {}, 'turret_inputs': {},
    'paused': False, 'pause_reason': '',
    'hotspot': {'active': False, 'ssid': '', 'password': '', 'ip': '', 'clients': 0, 'max_clients': 0, 'message': '', 'error': ''},
}
OP_KEY = ''
PORT = 8080
PRIMARY_IP = '127.0.0.1'
ALLOW_REMOTE_OP = False  # панель оператора и симулятор пилота — только с localhost, если не включён флаг

def now_t():
    return time.time()

def set_notice(text, seconds=4.0):
    STATE['notice'] = text
    STATE['notice_until'] = now_t() + seconds

def add_event(text, kind='info', team=None):
    ev = {'id': STATE['event_next'], 't': round(now_t(), 2), 'text': text, 'kind': kind, 'team': team}
    STATE['event_next'] += 1
    STATE['events'].append(ev)
    if len(STATE['events']) > 80:
        STATE['events'] = STATE['events'][-80:]
    return ev

def add_shot(x1, y1, x2, y2, color, hit):
    sh = {'id': STATE['shot_next'], 't': now_t(), 'x1': x1, 'y1': y1, 'x2': x2, 'y2': y2, 'color': color, 'hit': hit}
    STATE['shot_next'] += 1
    STATE['shots'].append(sh)
    if len(STATE['shots']) > 40:
        STATE['shots'] = STATE['shots'][-40:]

def new_machine(name=None, pilot='sim'):
    n = STATE['machine_next']; STATE['machine_next'] += 1
    cfg = STATE['config']
    return {
        'id': 'm%d' % n, 'name': name or ('ELLIC № %d' % n),
        'connected': True, 'pilot': pilot, 'turrets': [None] * int(cfg['turret_count']),
        'x': BOSS_START[0], 'y': BOSS_START[1], 'yaw': 0.0,
    }

def find_machine(mid):
    for m in STATE['machines']:
        if m['id'] == mid:
            return m
    return None

def find_profile(pid):
    return STATE['profiles'].get(pid)

def active_machine():
    for m in STATE['machines']:
        if m.get('headset_id') and pilot_link_ok(m):
            return m
    for m in STATE['machines']:
        if m.get('pilot'):
            return m
    return STATE['machines'][0] if STATE['machines'] else None

def machine_link(m):
    if m and m.get('headset_id'):
        return STATE['headsets'].get(m['headset_id'], {})
    return STATE['sim']

def combat_machines(c):
    return c.get('machines', [c['machine']])

def machine_context(c, m):
    """A weapon/movement view; shared hunters, supplies and ranking belong to the round."""
    return dict(c, machine=m, _root=c.get('_root', c))

def headset_pose(data, bounds=None):
    """Called only by the local Unreal host. Device IDs survive travel and reconnect."""
    hid = str(data.get('headset_id', ''))[:64]
    if not hid or not all(ch.isalnum() or ch in '-_' for ch in hid):
        raise ValueError('bad headset id')
    number = int(data.get('headset_number', 0))
    if not 1 <= number <= 1024:
        raise ValueError('bad headset number')
    link = STATE['headsets'].get(hid)
    if not link:
        m = next((m for m in STATE['machines'] if not m.get('headset_id') and m.get('pilot') in (None, 'sim')), None)
        if not m:
            m = new_machine(pilot=None)
            STATE['machines'].append(m)
        link = {'machine_id': m['id'], 'streams': 0}
        STATE['headsets'][hid] = link
        m['headset_id'] = hid
        m['pilot'] = 'headset:' + hid
        add_event('Шлем № %d → %s' % (number, m['name']), 'info')
    m = find_machine(link['machine_id'])
    if not m:
        raise ValueError('headset machine removed')
    link.update(number=number, connected=bool(data.get('connected', True)), source='unreal',
                last_cmd=now_t(), pose_ts=now_t(), pose_x=float(data.get('x', m['x'])),
                pose_y=float(data.get('y', m['y'])), pose_yaw=float(data.get('yaw', 0.0)),
                fire=bool(data.get('fire', False)), body_bounds=bounds, forward=0.0, turn=0.0)
    m['headset_number'] = number
    m['connected'] = link['connected']
    # A restarted Unreal host can assign numbers in a different join order. Retired
    # slots must not shadow a live pilot's cabin state or appear as a duplicate number.
    if link['connected']:
        for other_id, other in STATE['headsets'].items():
            if other_id != hid and other.get('number') == number:
                other.update(connected=False, fire=False, number=0)
                old_machine = find_machine(other['machine_id'])
                if old_machine:
                    old_machine.update(connected=False, headset_number=0)
                for round_state in (STATE.get('combat'), STATE.get('pre_round')):
                    if round_state:
                        for old in combat_machines(round_state):
                            if old['mid'] == other['machine_id']:
                                old['headset_number'] = 0
    if link['connected'] and m.get('pilot') in (None, 'sim'):
        m['pilot'] = 'headset:' + hid
    cur = STATE['combat'] if STATE['phase'] in ('playing', 'paused') else STATE['pre_round']
    if cur:
        entry = next((x for x in combat_machines(cur) if x['mid'] == m['id']), None)
        if entry is None and link['connected']:
            entry = make_combat_machine(m, cur['startup']['cfg'], cur['startup']['P'])
            cur.setdefault('machines', [cur['machine']]).append(entry)
        if entry:
            old_pilot = entry['pilot']
            if old_pilot == 'sim' and not cur['startup']['damage'].get(old_pilot, 0):
                cur['startup']['participants'] = [p for p in cur['startup']['participants'] if p['pid'] != old_pilot]
                cur['startup']['order'].pop(old_pilot, None)
                cur['startup']['damage'].pop(old_pilot, None)
            entry['pilot'] = m['pilot']
            entry['pilot_profile'] = pilot_public(m)
            entry['headset_number'] = number
            add_machine_participants(cur, entry)
    return m

def pick_std_avatar():
    for a in AVATARS:
        pid = None
        used = sum(1 for p in STATE['profiles'].values() if p.get('std_avatar') == a['id'])
        if used == 0:
            return a['id']
    counts = {a['id']: 0 for a in AVATARS}
    for p in STATE['profiles'].values():
        sid = p.get('std_avatar', 's1')
        counts[sid] = counts.get(sid, 0) + 1
    return min(counts, key=lambda k: counts[k])

def make_profile(pid=None, name=None, avatar=None, hero=None):
    if not pid:
        pid = 'p%d' % STATE['pid_next']; STATE['pid_next'] += 1
    order = STATE['order_next']; STATE['order_next'] += 1
    sid = avatar if avatar in AVATAR_MAP else pick_std_avatar()
    prof = {
        'id': pid, 'name': (name or ('Игрок %d' % order))[:18], 'std_avatar': sid, 'avatar': 'std',
        'hero': hero if hero in HERO_MAP else 'iskra', 'order': order, 'role': None,
        'online': True, 'last_seen': now_t(), 'offline_since': None, 'grace_done': False,
        'custom_ver': 0, 'custom_avatar': False,
    }
    STATE['profiles'][pid] = prof
    return prof

def ensure_profile(pid=None):
    p = find_profile(pid) if pid else None
    if p:
        return p
    return make_profile(pid=None)

def profile_public(p):
    if p == 'sim' or p is None:
        return None
    av = p.get('std_avatar', 's1')
    custom = p.get('custom_avatar') and p['id'] in STATE['custom_avatars']
    return {
        'id': p['id'], 'name': p['name'], 'num': p['order'],
        'avatar': ('custom' if custom else av),
        'std_avatar': av,
        'avatar_url': ('/avatar/%s?v=%d' % (p['id'], p.get('custom_ver', 0))) if custom else '',
        'hero': p.get('hero', 'iskra'),
        'online': bool(p.get('online')), 'role': copy.deepcopy(p.get('role')),
        'disabled': bool(p.get('role') and p['role'].get('type') == 'pilot'),
        'std_info': AVATAR_MAP.get(av, AVATARS[0]),
    }

def sim_profile_public(m):
    source = STATE['sim'].get('source', 'sim')
    is_unreal = (source == 'unreal')
    return {
        'id': 'sim', 'name': ('Пилот vrPrototype (Unreal)' if is_unreal else 'Симулятор пилота (ПК)'),
        'num': 0, 'avatar': 'std', 'std_avatar': 's12',
        'avatar_url': '', 'hero': 'grom', 'online': bool(STATE['sim']['connected']),
        'role': {'type': 'pilot', 'machine_id': m['id']} if m else None,
        'is_sim': not is_unreal, 'is_unreal': is_unreal, 'source': source, 'std_info': AVATAR_MAP['s12'],
    }

def pilot_public(m):
    if not m or not m.get('pilot'):
        return None
    if m.get('headset_id'):
        link = machine_link(m)
        person = find_profile(m['pilot'])
        if person:
            public = profile_public(person)
            public.update(is_unreal=True, source='unreal', headset_number=link.get('number', 0))
            return public
        return dict(sim_profile_public(m), id=m['pilot'], name='Пилот · шлем № %d' % link.get('number', 0),
                    num=link.get('number', 0), online=bool(link.get('connected')), is_sim=False,
                    is_unreal=True, source='unreal')
    if m['pilot'] == 'sim':
        return sim_profile_public(m)
    p = find_profile(m['pilot'])
    return profile_public(p) if p else None

def clear_role(p):
    if not p:
        return
    role = p.get('role')
    if role:
        if role.get('type') == 'turret':
            m = find_machine(role.get('machine_id'))
            if m:
                s = role.get('seat')
                if isinstance(s, int) and 0 <= s < len(m['turrets']) and m['turrets'][s] == p['id']:
                    m['turrets'][s] = None
        elif role.get('type') == 'pilot':
            m = find_machine(role.get('machine_id'))
            if m and m.get('pilot') == p['id']:
                m['pilot'] = None
    p['role'] = None

def free_seat_refs(pid, keep_pilot=False):
    for m in STATE['machines']:
        for i, t in enumerate(m['turrets']):
            if t == pid:
                m['turrets'][i] = None
        if not keep_pilot and m.get('pilot') == pid:
            m['pilot'] = None

def count_hunters(online_only=True):
    n = 0
    for p in STATE['profiles'].values():
        r = p.get('role') or {}
        if r.get('type') == 'hunter' and (p.get('online') or not online_only):
            n += 1
    return n

def preview_health(m=None):
    cfg = STATE['config']
    m = m or active_machine()
    P = count_hunters(True)
    T = 0
    if m:
        for t in m['turrets']:
            if t:
                p = find_profile(t)
                if p and p.get('online'):
                    T += 1
    armor = cfg['armor_per_hunter'] * P
    hull_per = max(cfg['hull_min_per_hunter'], cfg['hull_base'] - cfg['hull_turret_penalty'] * T)
    hull = P * hull_per
    goal = cfg['crew_goal_override'] or cfg['crew_goal_per_hunter'] * P
    return {'P': P, 'T': T, 'armor': armor, 'hull': hull, 'total': armor + hull, 'goal': goal,
            'hull_per_hunter': hull_per}

def _downgrade_result_avatar(pid):
    """Заменить пользовательское фото на стандартный аватар во всех сохранённых итогах."""
    for res in ([STATE.get('results')] + list(STATE.get('history') or [])):
        if not res:
            continue
        for row in res.get('ranking') or []:
            if row.get('pid') == pid and row.get('avatar') == 'custom':
                row['avatar'] = row.get('std_avatar') or 's1'
                row['avatar_url'] = ''

def _downgrade_all_result_avatars():
    for res in ([STATE.get('results')] + list(STATE.get('history') or [])):
        if not res:
            continue
        for row in res.get('ranking') or []:
            if row.get('avatar') == 'custom':
                row['avatar'] = row.get('std_avatar') or 's1'
                row['avatar_url'] = ''

def _active_phase():
    return STATE['phase'] in ('countdown', 'playing', 'paused')

def _reconcile_machines():
    """Применить число турелей и запрет симулятора из настроек к списку машин (между раундами)."""
    cfg = STATE['config']
    n = int(cfg['turret_count'])
    for m in STATE['machines']:
        if len(m['turrets']) < n:
            m['turrets'].extend([None] * (n - len(m['turrets'])))
        elif len(m['turrets']) > n:
            for i in range(n, len(m['turrets'])):
                pid = m['turrets'][i]
                if pid:
                    pp = find_profile(pid)
                    if pp and (pp.get('role') or {}).get('type') == 'turret' and pp['role'].get('seat') == i:
                        pp['role'] = None
            m['turrets'] = m['turrets'][:n]
        if not cfg.get('sim_pilot_enabled', True) and m.get('pilot') == 'sim':
            m['pilot'] = None

def _sim_allowed():
    """Симулятор пилота можно выключить в лобби; текущий раунд доигрывается со старым набором настроек."""
    phase = STATE['phase']
    cur = STATE.get('combat') if phase in ('playing', 'paused', 'results') else (STATE.get('pre_round') if phase == 'countdown' else None)
    if cur and (cur.get('startup') or {}).get('cfg', {}).get('sim_pilot_enabled', True):
        return True
    return bool(STATE['config'].get('sim_pilot_enabled', True))

# ---------------------------------------------------------------------------
# Сеть / QR / точка доступа Windows
# ---------------------------------------------------------------------------
_iface_cache = {'t': 0.0, 'ips': []}

def hotspot_supported():
    return sys.platform == 'win32' and os.path.isfile(HOTSPOT_SCRIPT)

def hotspot_error_text(code):
    code = str(code or '')
    mapping = {
        'PASS_LENGTH': 'Пароль точки доступа Windows должен быть 8–63 символа',
        'SSID_EMPTY': 'Укажите имя Wi-Fi сети',
        'NO_ACTIVE_PROFILE': 'На ПК нет активного сетевого подключения: подключите Wi-Fi/Ethernet или раздайте сеть с телефона',
        'DisabledByHardware': 'Wi-Fi адаптер ПК не поддерживает точку доступа — раздайте сеть с телефона',
        'DisabledByGroupPolicy': 'Создание точки доступа запрещено политикой Windows — раздайте сеть с телефона',
        'DisabledByOperator': 'Точка доступа отключена оператором или драйвером',
        'UnknownFailure': 'Windows не смогла включить точку доступа (проверьте драйвер Wi-Fi)',
        'ClientAssociationLimitReached': 'Достигнут лимит клиентов точки доступа',
    }
    for k, v in mapping.items():
        if k in code:
            return v + ((' (' + code + ')') if code != k else '')
    return code or 'Не удалось выполнить операцию с точкой доступа'

def run_hotspot_script(action, ssid='', password=''):
    if not hotspot_supported():
        return {'ok': False, 'error': 'Точка доступа на ПК доступна только в Windows (нужен hotspot_windows.ps1)'}
    exe = os.path.join(os.environ.get('SystemRoot', r'C:\Windows'), 'System32', 'WindowsPowerShell', 'v1.0', 'powershell.exe')
    if not os.path.isfile(exe):
        exe = 'powershell'
    args = [exe, '-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', HOTSPOT_SCRIPT,
            '-Action', action, '-Ssid', ssid or '', '-Pass', password or '']
    flags = getattr(subprocess, 'CREATE_NO_WINDOW', 0) if sys.platform == 'win32' else 0
    try:
        r = subprocess.run(args, capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=25, creationflags=flags)
    except subprocess.TimeoutExpired:
        return {'ok': False, 'error': 'Точка доступа Windows не ответила за 25 с'}
    except Exception as e:
        return {'ok': False, 'error': str(e)}
    kv = {}
    for line in ((r.stdout or '') + '\n' + (r.stderr or '')).splitlines():
        line = line.strip()
        if '=' in line:
            k, v = line.split('=', 1)
            kv[k.strip()] = v.strip()
    if r.returncode != 0 or kv.get('ERR'):
        err = kv.get('ERR') or kv.get('MSG') or ('код выхода %s' % r.returncode)
        return {'ok': False, 'error': hotspot_error_text(err), 'kv': kv}
    return {'ok': True, 'kv': kv}

def hotspot_public():
    hs = STATE.get('hotspot') or {}
    cfg = STATE['config']
    active = bool(hs.get('active'))
    return {
        'supported': hotspot_supported(),
        'active': active,
        'ssid': hs.get('ssid') or cfg.get('wifi_ssid', ''),
        'ip': hs.get('ip', ''),
        'clients': int(hs.get('clients') or 0),
        'max_clients': int(hs.get('max_clients') or 0),
        'message': hs.get('message', ''),
        'error': hs.get('error', ''),
        'needs_restart': bool(active and (hs.get('ssid', '') != cfg.get('wifi_ssid', '') or hs.get('password', '') != cfg.get('wifi_password', ''))),
    }

def hotspot_command(action, ssid='', password=''):
    global PRIMARY_IP
    res = run_hotspot_script(action, ssid, password)
    hs = STATE.setdefault('hotspot', {})
    if res.get('kv') is not None:
        kv = res['kv']
        state_s = kv.get('STATE', '')
        if state_s:
            hs['active'] = (state_s == 'On')
            if not hs['active']:
                hs['ssid'] = ''; hs['password'] = ''; hs['ip'] = ''; hs['clients'] = 0
        if kv.get('SSID') is not None and kv.get('STATE') == 'On':
            hs['ssid'] = kv.get('SSID', '')
            hs['password'] = kv.get('PASS', '')
        if 'IP' in kv:
            hs['ip'] = kv.get('IP', '')
        if 'CLIENTS' in kv:
            try: hs['clients'] = int(kv.get('CLIENTS') or 0)
            except Exception: pass
        if 'MAX' in kv:
            try: hs['max_clients'] = int(kv.get('MAX') or 0)
            except Exception: pass
        if kv.get('MSG'):
            hs['message'] = kv['MSG']
    if res.get('ok'):
        hs['error'] = ''
        kv = res.get('kv', {})
        if action == 'start':
            hs['active'] = True
            hs['ssid'] = kv.get('SSID') or ssid
            hs['password'] = kv.get('PASS') or password
            hs['ip'] = kv.get('IP', '') or hs.get('ip', '')
            hs['message'] = 'Точка доступа включена: ' + hs['ssid'] + ((' · ' + hs['ip']) if hs.get('ip') else '')
        elif action == 'stop':
            hs['active'] = False
            hs['ssid'] = ''; hs['password'] = ''; hs['ip'] = ''; hs['clients'] = 0
            hs['message'] = 'Точка доступа на ПК остановлена'
        _iface_cache['t'] = 0.0
        try: PRIMARY_IP = primary_ip()
        except Exception: pass
        return True, ''
    err = res.get('error') or 'Ошибка точки доступа'
    hs['error'] = err
    hs['message'] = err
    return False, err

def list_interfaces():
    # ipconfig — небыстрый внешний процесс; кэшируем на 10 с, чтобы 20-Гц мост из Unreal
    # и опрос /api/hall не запускали его на каждый запрос.
    now = time.time()
    if _iface_cache['ips'] and now - _iface_cache['t'] < 10.0:
        return list(_iface_cache['ips'])
    ips = []

    def add_ip(ip):
        if not ip or ip in ips:
            return
        if ip.startswith('127.') or ip.startswith('169.254.') or ip.startswith('255.') or ip == '0.0.0.0' or ':' in ip:
            return
        ips.append(ip)

    # Чистый Python без внешних процессов (ipconfig из pythonw мог зависать): список адресов
    # из локального разрешения имени и адрес исходящего интерфейса через UDP-сокет.
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            add_ip(info[4][0])
    except Exception:
        pass
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            s.connect(('10.255.255.255', 1))
            add_ip(s.getsockname()[0])
        finally:
            s.close()
    except Exception:
        pass
    try:
        hs = STATE.get('hotspot') or {}
        if hs.get('active') and hs.get('ip'):
            add_ip(hs['ip'])
    except Exception:
        pass
    _iface_cache['t'] = now
    _iface_cache['ips'] = list(ips)
    return ips

def primary_ip():
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            s.connect(('10.255.255.255', 1))
            ip = s.getsockname()[0]
            if ip and not ip.startswith('127.'):
                return ip
        finally:
            s.close()
    except Exception:
        pass
    ips = [ip for ip in list_interfaces() if not ip.startswith('26.')]
    return ips[0] if ips else '127.0.0.1'

def current_address():
    a = (STATE['config'].get('advertise_address') or '').strip()
    if a and not a.startswith(('127.', '0.0.0.0')) and a.lower() != 'localhost':
        return a
    hs = STATE.get('hotspot') or {}
    if hs.get('active') and hs.get('ip') and not str(hs.get('ip')).startswith('127.'):
        return hs['ip']
    # Живой адрес ПК (не кэш со старта): при переходе на точку доступа телефона IP меняется.
    return primary_ip()

def wifi_qr_text():
    cfg = STATE['config']
    sec = cfg.get('wifi_security', 'WPA')
    def esc(s):
        return re.sub(r'([\\;,":])', r'\\\1', str(s))
    if sec == 'nopass':
        return 'WIFI:T:nopass;S:%s;;' % esc(cfg.get('wifi_ssid', ''))
    return 'WIFI:T:%s;S:%s;P:%s;;' % (sec, esc(cfg.get('wifi_ssid', '')), esc(cfg.get('wifi_password', '')))

def game_url():
    return 'http://%s:%d/play' % (current_address(), PORT)

_qr_cache = {}
def qr_svg(text):
    if text in _qr_cache:
        return _qr_cache[text]
    if HAS_QR:
        qr = qrcode.QRCode(border=2, box_size=12, error_correction=qrcode.constants.ERROR_CORRECT_M)
        qr.add_data(text); qr.make(fit=True)
        img = qr.make_image(image_factory=qrcode.image.svg.SvgPathImage)
        buf = io.BytesIO(); img.save(buf)
        data = buf.getvalue()
    else:
        data = ('<svg xmlns="http://www.w3.org/2000/svg" width="200" height="200"><rect width="200" height="200" fill="#fff"/>'
                '<text x="10" y="100" font-size="10">No QR module</text></svg>').encode('utf-8')
    _qr_cache[text] = data
    if len(_qr_cache) > 64:
        _qr_cache.clear()
    return data

# ---------------------------------------------------------------------------
# Бой: старт, тик, выстрелы
# ---------------------------------------------------------------------------
def make_combat_machine(machine, cfg, P, turrets=None):
    if turrets is None:
        turrets = [{'seat': i, 'pid': pid, 'profile': profile_public(find_profile(pid)), 'yaw': machine['yaw'],
                    'mag': cfg['crew_ammo_start'], 'max_mag': cfg['crew_ammo_max'],
                    'fire': False, 'last_shot': -99.0, 'need_release': False, 'active': True}
                   for i, pid in enumerate(machine['turrets']) if pid and find_profile(pid) and find_profile(pid).get('online')]
    armor = cfg['armor_per_hunter'] * P
    hull = P * max(cfg['hull_min_per_hunter'], cfg['hull_base'] - cfg['hull_turret_penalty'] * len(turrets))
    return {
        'mid': machine['id'], 'name': machine['name'], 'x': machine['x'], 'y': machine['y'], 'yaw': machine['yaw'],
        'headset_number': machine.get('headset_number', 0),
        'moving': False, 'armor': armor, 'max_armor': armor, 'hull': hull, 'max_hull': hull,
        'pilot': machine['pilot'], 'pilot_profile': pilot_public(machine),
        'pilot_mag': cfg['crew_ammo_start'], 'pilot_max_mag': cfg['crew_ammo_max'],
        'pilot_last_shot': -99.0, 'pilot_fire': False, 'pilot_need_release': False,
        'turrets': turrets, 'boxes_cd': {}, 'last_damage_time': -99.0, 'regen_acc': 0.0,
        'move_hist': [(now_t(), machine['x'], machine['y'])], 'armor_broken_alerted': False,
    }

def add_machine_participants(c, m):
    startup = c['startup']
    people = [(m['pilot'], 'pilot', 'Пилот · ' + m['name'], m['pilot_profile'])]
    people += [(t['pid'], 'turret', '%s · турель %d' % (m['name'], t['seat'] + 1), t['profile']) for t in m['turrets']]
    for pid, role, label, profile in people:
        if not profile or any(p['pid'] == pid for p in startup['participants']):
            continue
        startup['participants'].append({'pid': pid, 'team': 'crew', 'role': role, 'label': label, 'profile': profile})
        startup['order'][pid] = profile.get('num', 0)
        startup['damage'].setdefault(pid, 0)

def build_round_start(machine):
    cfg = STATE['config']
    hunters = []
    for p in sorted(STATE['profiles'].values(), key=lambda x: x['order']):
        r = p.get('role') or {}
        if r.get('type') == 'hunter' and p.get('online'):
            hunters.append(p)
    P = len(hunters)
    if P < 1:
        return None, 'Нужен хотя бы один подключённый пеший стрелок'
    if not machine or not machine.get('pilot'):
        return None, 'Нужен пилот (назначьте симулятор пилота или участника)'
    if not pilot_link_ok(machine):
        return None, 'Пилот не на связи (откройте симулятор пилота на ПК)'
    # Припасы появляются на круглой арене сами: новые позиции на каждый раунд.
    generate_supplies()
    turrets = []
    T = 0
    for i, pid in enumerate(machine['turrets']):
        p = find_profile(pid) if pid else None
        if p and p.get('online'):
            T += 1
            turrets.append({'seat': i, 'pid': p['id'], 'profile': profile_public(p), 'yaw': machine['yaw'],
                            'mag': cfg['crew_ammo_start'], 'max_mag': cfg['crew_ammo_max'],
                            'fire': False, 'last_shot': -99.0, 'need_release': False, 'active': True})
    armor = cfg['armor_per_hunter'] * P
    hull_per = max(cfg['hull_min_per_hunter'], cfg['hull_base'] - cfg['hull_turret_penalty'] * T)
    hull = P * hull_per
    goal = cfg['crew_goal_override'] or cfg['crew_goal_per_hunter'] * P
    pilot = machine.get('pilot')
    pilot_prof = None
    pilot_prof = pilot_public(machine)
    if not pilot_prof:
        return None, 'Пилот не найден'
    damage = {}
    order = {}
    participants = []
    if pilot != 'sim':
        order[pilot] = find_profile(pilot)['order'] if find_profile(pilot) else 1
    else:
        order['sim'] = 0
    participants.append({'pid': pilot, 'team': 'crew', 'role': 'pilot', 'label': 'Пилот', 'profile': pilot_prof})
    for t in turrets:
        order[t['pid']] = find_profile(t['pid'])['order']
        participants.append({'pid': t['pid'], 'team': 'crew', 'role': 'turret', 'label': 'Турель %d' % (t['seat'] + 1), 'profile': t['profile']})
    for p in hunters:
        order[p['id']] = p['order']
        participants.append({'pid': p['id'], 'team': 'hunters', 'role': 'hunter', 'label': 'Пеший стрелок', 'profile': profile_public(p)})
    for part in participants:
        damage[part['pid']] = 0
    # стартовые позиции охотников
    used_spawn = set()
    combat_hunters = []
    for idx, p in enumerate(hunters):
        sx, sy = HUNTER_SPAWNS[idx % len(HUNTER_SPAWNS)]
        combat_hunters.append({
            'pid': p['id'], 'name': p['name'], 'num': p['order'], 'avatar': profile_public(p)['avatar'],
            'avatar_url': profile_public(p)['avatar_url'], 'std_avatar': p['std_avatar'], 'hero': p['hero'],
            'x': sx, 'y': sy, 'yaw': 270.0, 'hp': cfg['hunter_hp'], 'max_hp': cfg['hunter_hp'],
            'ammo': cfg['hunter_ammo_start'], 'max_ammo': cfg['hunter_ammo_max'],
            'alive': True, 'respawn_at': 0.0, 'protect_until': 0.0, 'last_shot': -99.0,
            'inactive': False, 'in_zone': [], 'input': {'fwd': 0.0, 'turn': 0.0, 'fire': False},
            'input_ts': 0.0, 'pickup_ready': [0.0] * len(PICKUPS), 'respawn_spawn': None,
            'need_release': False, 'moving': False, 'turn_vel': 0.0,
        })
    machine_entry = make_combat_machine(machine, cfg, P, turrets)
    startup = {
        'mode': cfg['mode'], 'duration': cfg['round_seconds'], 'goal': goal,
        'armor': armor, 'hull': hull, 'armor_per_hunter': cfg['armor_per_hunter'],
        'hull_per_hunter': hull_per, 'P': P, 'T': T,
        'participants': participants, 'order': order, 'damage': damage,
        'cfg': copy.deepcopy(cfg),
    }
    result = {'machine': machine_entry, 'machines': [machine_entry], 'hunters': combat_hunters, 'startup': startup,
            'boxes_ready': [0.0] * len(CREW_BOXES), 'pickups_ready': [0.0] * len(PICKUPS),
            'crew_score': 0, 'hunter_score': 0, 'time_left': cfg['round_seconds'],
            'paused': False, 'pause_reason': '', 'goal': goal, 'mode': cfg['mode'],
            'round': STATE['round'] + 1}
    for other in STATE['machines']:
        if other is not machine and other.get('headset_id') and pilot_link_ok(other):
            entry = make_combat_machine(other, cfg, P)
            result['machines'].append(entry)
            add_machine_participants(result, entry)
    return result, None

def pilot_link_ok(machine):
    if not machine or not machine.get('pilot'):
        return False
    if machine.get('headset_id'):
        link = machine_link(machine)
        return bool(link.get('connected')) and now_t() - link.get('last_cmd', 0.0) <= 5.0
    if not STATE['config'].get('sim_pilot_enabled', True):
        # без симулятора считаем пилота на связи, если телефон онлайн (для реального клиента)
        if machine['pilot'] == 'sim':
            return bool(STATE['sim']['connected'])
        p = find_profile(machine['pilot'])
        return bool(p and p.get('online'))
    if not STATE['sim']['connected']:
        return False
    if machine['pilot'] == 'sim':
        return True
    p = find_profile(machine['pilot'])
    return bool(p and p.get('online'))

def start_countdown(allow_results=False):
    with STATE['lock']:
        if STATE['phase'] != 'lobby' and not (allow_results and STATE['phase'] == 'results'):
            set_notice('Старт возможен только из лобби')
            return False, 'Старт возможен только из лобби'
        _reconcile_machines()
        m = active_machine()
        if m:
            # каждый раунд начинается из стартовой точки; дальше позицию ведёт пилот/симулятор
            m['x'], m['y'], m['yaw'] = BOSS_START[0], BOSS_START[1], 0.0
        pre, err = build_round_start(m)
        if err:
            set_notice(err)
            return False, err
        STATE['combat'] = None
        STATE['results'] = None
        STATE['next_pilot'] = None
        STATE['skipped'] = set()
        STATE['hunter_inputs'] = {}; STATE['turret_inputs'] = {}
        STATE['sim']['fire'] = False
        STATE['sim']['forward'] = 0.0; STATE['sim']['turn'] = 0.0
        STATE['pre_round'] = pre
        STATE['phase'] = 'countdown'
        STATE['countdown'] = 3.0
        STATE['paused'] = False
        STATE['pause_reason'] = ''
        STATE['round_start'] = None
        add_event('Отсчёт 3…2…1… Состав зафиксирован', 'start')
        return True, ''

def start_playing():
    pre = STATE['pre_round']
    if not pre:
        return
    STATE['round'] += 1
    pre['round'] = STATE['round']
    STATE['combat'] = pre
    STATE['pre_round'] = None
    STATE['phase'] = 'playing'
    STATE['round_start'] = now_t()
    STATE['paused'] = False
    STATE['pause_reason'] = ''
    STATE['hunter_inputs'] = {}
    STATE['turret_inputs'] = {}
    # сброс ввода симулятора, чтобы после старта не было залипшего огня
    STATE['sim']['fire'] = False
    STATE['sim']['forward'] = 0.0
    STATE['sim']['turn'] = 0.0
    for h in STATE['combat']['hunters']:
        h['input'] = {'fwd': 0.0, 'turn': 0.0, 'fire': False}
        h['need_release'] = False
        h['turn_vel'] = 0.0
    for cm in combat_machines(STATE['combat']):
        for t in cm['turrets']:
            t['fire'] = False
            t['need_release'] = False
        cm['pilot_need_release'] = False
    for link in STATE['headsets'].values():
        link['fire'] = False
    add_event('Бой начался! Раунд %d' % STATE['round'], 'start')

def cancel_countdown(reason='Отсчёт отменён'):
    if STATE['phase'] != 'countdown':
        return
    STATE['phase'] = 'lobby'
    STATE['pre_round'] = None
    STATE['countdown'] = 0.0
    set_notice(reason)
    add_event(reason, 'warn')

def set_pause(reason):
    c = STATE['combat']
    if not c or STATE['phase'] != 'playing':
        return
    STATE['paused'] = True
    STATE['pause_reason'] = reason
    STATE['phase'] = 'paused'
    c['paused'] = True
    c['pause_reason'] = reason
    c['supplies_paused_at'] = now_t()
    for h in c['hunters']:
        h['input'] = {'fwd': 0.0, 'turn': 0.0, 'fire': False}
        h['need_release'] = True
        h['turn_vel'] = 0.0
    for cm in combat_machines(c):
        for t in cm['turrets']:
            t['fire'] = False
            t['need_release'] = True
        cm['pilot_fire'] = False
        cm['pilot_need_release'] = True
    for link in STATE['headsets'].values():
        link['fire'] = False
    STATE['hunter_inputs'] = {}
    STATE['turret_inputs'] = {}
    STATE['sim']['fire'] = False
    set_notice(reason, 5.0)
    add_event('Пауза: ' + reason, 'warn')

def resume_game():
    if STATE['phase'] != 'paused' or not STATE['combat']:
        return False, 'Игра не на паузе'
    m = active_machine()
    if not any(pilot_link_ok(find_machine(cm['mid'])) for cm in combat_machines(STATE['combat']) if cm['hull'] > 0):
        return False, 'Пилоты ещё не на связи'
    c = STATE['combat']
    if not any((not h['inactive'] and STATE['profiles'].get(h['pid'], {}).get('online', False)) for h in c['hunters']):
        return False, 'Ни один пеший стрелок не на связи'
    STATE['paused'] = False
    STATE['pause_reason'] = ''
    c['paused'] = False
    c['pause_reason'] = ''
    STATE['phase'] = 'playing'
    paused_at = c.pop('supplies_paused_at', None)
    if paused_at is not None:
        shift = max(0.0, now_t() - paused_at)
        for field in ('boxes_ready', 'pickups_ready'):
            c[field] = [t + shift if t > paused_at else t for t in c.get(field, [])]
        for cm in combat_machines(c):
            cm['boxes_cd'] = {key: t + shift if t > paused_at else t for key, t in cm['boxes_cd'].items()}
        for h in c['hunters']:
            h['pickup_ready'] = [t + shift if t > paused_at else t for t in h['pickup_ready']]
    STATE['sim']['fire'] = False
    for h in c['hunters']:
        h['input'] = {'fwd': 0.0, 'turn': 0.0, 'fire': False}
        h['need_release'] = True
        h['turn_vel'] = 0.0
    for cm in combat_machines(c):
        for t in cm['turrets']:
            t['fire'] = False
            t['need_release'] = True
        cm['pilot_need_release'] = True
    for link in STATE['headsets'].values():
        link['fire'] = False
    add_event('Игра продолжена', 'info')
    return True, ''

def finish_round(winner, reason):
    c = STATE['combat']
    if not c or STATE['phase'] not in ('playing', 'paused'):
        return
    startup = c['startup']
    # раунд завершён: отмечаем пилота-участника в круге
    for machine in combat_machines(c):
        pilot = machine['pilot']
        if pilot and find_profile(pilot):
            STATE['piloted_cycle'].add(pilot)
    # рейтинг
    parts = startup['participants']
    rows = []
    for part in parts:
        pid = part['pid']
        order = startup['order'].get(pid, 999)
        base = part['profile']
        prof = find_profile(pid)
        # фото могло быть снято оператором во время раунда — в итогах показываем стандартный аватар
        custom_ok = bool(prof and prof.get('custom_avatar') and pid in STATE['custom_avatars'] and base.get('avatar') == 'custom')
        std_av = base.get('std_avatar') or (prof or {}).get('std_avatar') or 's1'
        rows.append({'pid': pid, 'name': base['name'], 'num': base.get('num', 0),
                     'avatar': ('custom' if custom_ok else std_av), 'std_avatar': std_av,
                     'avatar_url': ('/avatar/%s?v=%d' % (pid, prof.get('custom_ver', 0))) if custom_ok else '',
                     'hero': base.get('hero', 'iskra'),
                     'role': part['label'], 'role_type': part['role'], 'team': part['team'],
                     'damage': int(round(startup['damage'].get(pid, 0))), '_order': order})
    rows.sort(key=lambda r: (-r['damage'], r['_order']))
    rank = 0; prev_dmg = None
    for i, r in enumerate(rows):
        if prev_dmg is None or r['damage'] != prev_dmg:
            rank = i + 1; prev_dmg = r['damage']
        r['rank'] = rank
        r.pop('_order', None)
    res = {
        'round': STATE['round'], 'winner': winner, 'reason': reason,
        'crew_score': int(round(c['crew_score'])), 'hunters_score': int(round(c['hunter_score'])),
        'mode': startup['mode'], 'goal': startup['goal'], 'ranking': rows,
        'time_left': round(c['time_left'], 1),
    }
    STATE['results'] = res
    STATE['history'].append(copy.deepcopy(res))
    STATE['phase'] = 'results'
    STATE['paused'] = False
    STATE['pause_reason'] = ''
    c['paused'] = False
    STATE['skipped'] = set()
    STATE['next_pilot_mode'] = 'queue'
    _reconcile_machines()  # изменения баланса, сделанные в бою, вступают в силу между раундами
    STATE['next_pilot'] = compute_next_pilot('queue')
    add_event('Раунд %d завершён: %s' % (STATE['round'], reason), 'result')
    STATE['sim']['fire'] = False

def compute_next_pilot(mode='queue'):
    # кандидаты — онлайн-участники с телефоном, ещё не пилотировавшие в текущем круге
    cands = [p for p in STATE['profiles'].values() if p.get('online') and p['id'] not in STATE['piloted_cycle']]
    current_pilot = None
    m = active_machine()
    if m and m.get('pilot') and m['pilot'] != 'sim':
        current_pilot = m['pilot']
    if not cands:
        # все желающие побывали пилотами — начинаем новый круг с чистого списка
        STATE['piloted_cycle'] = set()
        cands = [p for p in STATE['profiles'].values() if p.get('online')]
        if not cands:
            return None
    cands_all = sorted(cands, key=lambda p: p['order'])
    pool = cands_all
    if mode == 'best' and STATE['results'] and STATE['results']['winner'] in ('crew', 'hunters'):
        team = 'crew' if STATE['results']['winner'] == 'crew' else 'hunters'
        dmg = {p['pid']: p['damage'] for p in STATE['results']['ranking']}
        team_cands = []
        # определяем команду кандидата по результату прошлого раунда
        team_of = {p['pid']: p['team'] for p in STATE['results']['ranking']}
        team_cands = [p for p in cands_all if team_of.get(p['id']) == team]
        if team_cands:
            team_cands.sort(key=lambda p: (-dmg.get(p['id'], 0), p['order']))
            pool = team_cands
    skipped = STATE['skipped']
    remaining = [p for p in pool if p['id'] not in skipped]
    if not remaining:
        STATE['skipped'] = set()
        remaining = pool
    if current_pilot and len(remaining) > 1:
        remaining = [p for p in remaining if p['id'] != current_pilot] or remaining
    p = remaining[0]
    return profile_public(p)

def apply_confirm_next_pilot(pid=None):
    if STATE['phase'] != 'results':
        return False, 'Пересадка пилота доступна после завершённого раунда'
    _reconcile_machines()
    m = active_machine()
    if not m:
        return False, 'Нет машины ELLIC'
    chosen = None
    if pid:
        chosen = find_profile(pid)
    elif STATE['next_pilot']:
        chosen = find_profile(STATE['next_pilot']['id'])
    if not chosen:
        return False, 'Нет кандидата в пилоты'
    old = m.get('pilot')
    if old == 'sim':
        pass
    elif old:
        op = find_profile(old)
        if op:
            op['role'] = None
    clear_role(chosen)
    m['pilot'] = chosen['id']
    chosen['role'] = {'type': 'pilot', 'machine_id': m['id']}
    # предыдущий пилот (если был телефоном) может снова выбрать роль
    STATE['phase'] = 'lobby'
    STATE['results'] = None
    STATE['next_pilot'] = None
    STATE['skipped'] = set()
    STATE['combat'] = None
    STATE['pre_round'] = None
    STATE['paused'] = False
    STATE['pause_reason'] = ''
    STATE['hunter_inputs'] = {}
    STATE['turret_inputs'] = {}
    STATE['notice'] = 'Новый пилот: %s' % chosen['name']
    STATE['notice_until'] = now_t() + 4.0
    add_event('Пересадка пилота: %s' % chosen['name'], 'start')
    return True, ''

def abort_round():
    with STATE['lock']:
        if STATE['phase'] == 'countdown':
            cancel_countdown('Бой прерван оператором')
            _reconcile_machines()
            return True, ''
        if STATE['phase'] in ('playing', 'paused'):
            STATE['phase'] = 'lobby'
            STATE['combat'] = None
            STATE['pre_round'] = None
            STATE['paused'] = False
            STATE['pause_reason'] = ''
            STATE['results'] = None
            STATE['skipped'] = set()
            STATE['sim']['fire'] = False
            STATE['sim']['forward'] = 0.0
            STATE['sim']['turn'] = 0.0
            STATE['hunter_inputs'] = {}
            STATE['turret_inputs'] = {}
            _reconcile_machines()
            STATE['notice'] = 'Бой прерван оператором (без результата)'
            STATE['notice_until'] = now_t() + 4.0
            add_event('Бой прерван оператором', 'warn')
            return True, ''
        return False, 'Сейчас нечего прерывать'

def finish_event():
    with STATE['lock']:
        for p in STATE['profiles'].values():
            clear_role(p)
        STATE['profiles'] = {}
        STATE['order_next'] = 1
        STATE['pid_next'] = 1
        STATE['custom_avatars'] = {}
        try:
            for f in os.listdir(UPLOADS):
                try:
                    os.remove(os.path.join(UPLOADS, f))
                except Exception:
                    pass
        except Exception:
            pass
        STATE['phase'] = 'lobby'
        STATE['combat'] = None
        STATE['pre_round'] = None
        STATE['results'] = None
        STATE['history'] = []
        STATE['events'] = []
        STATE['shots'] = []
        STATE['round'] = 0
        STATE['round_start'] = None
        STATE['roles_open'] = True
        STATE['piloted_cycle'] = set()
        STATE['skipped'] = set()
        STATE['next_pilot'] = None
        STATE['next_pilot_mode'] = 'queue'
        STATE['hunter_inputs'] = {}
        STATE['turret_inputs'] = {}
        STATE['paused'] = False
        STATE['pause_reason'] = ''
        STATE['sim']['fire'] = False
        STATE['sim']['forward'] = 0.0
        STATE['sim']['turn'] = 0.0
        STATE['machine_next'] = 1
        STATE['machines'] = [new_machine()]
        STATE['headsets'] = {}
        generate_supplies()
        STATE['notice'] = 'Мероприятие завершено. Профили, аватары и результаты очищены.'
        STATE['notice_until'] = now_t() + 5.0

def weapon_mag_get(c, key):
    if key == 'pilot':
        return c['machine']['pilot_mag']
    for t in c['machine']['turrets']:
        if ('t%d' % t['seat']) == key:
            return t['mag']
    return 0

def weapon_mag_set(c, key, val):
    if key == 'pilot':
        c['machine']['pilot_mag'] = val
    else:
        for t in c['machine']['turrets']:
            if ('t%d' % t['seat']) == key:
                t['mag'] = val

def crew_mag_get(c, weapon_key):
    m = c['machine']
    if weapon_key == 'pilot':
        return m['pilot_mag'], m['pilot_max_mag']
    t = next((tt for tt in m['turrets'] if ('t%d' % tt['seat']) == weapon_key), None)
    if not t:
        return None, None
    return t['mag'], t['max_mag']

def crew_mag_set(c, weapon_key, val):
    m = c['machine']
    if weapon_key == 'pilot':
        m['pilot_mag'] = val
    else:
        t = next((tt for tt in m['turrets'] if ('t%d' % tt['seat']) == weapon_key), None)
        if t:
            t['mag'] = val

def supply_time(c):
    return c.get('supplies_paused_at', now_t())

def supply_ready(c, field, idx):
    return supply_time(c) >= c[field][idx]

def supplies_for_map(items, c, field):
    now = supply_time(c) if c else now_t()
    deadlines = c[field] if c else [0.0] * len(items)
    return [dict(item, ready=now >= deadlines[i], respawn_in=round(max(0.0, deadlines[i] - now), 2))
            for i, item in enumerate(items)]

def crew_refill_box(c, weapon_key, owner_name, bi, consume=True):
    """После пополнения коробка исчезает у всех до респауна."""
    cfg = c['startup']['cfg']
    m = c['machine']
    if not (0 <= bi < len(CREW_BOXES)) or not supply_ready(c, 'boxes_ready', bi):
        return False
    mag, max_mag = crew_mag_get(c, weapon_key)
    if mag is None or mag >= max_mag:
        return False
    key = '%s:%d' % (weapon_key, bi)
    now = now_t()
    if now >= m['boxes_cd'].get(key, 0.0):
        new_mag = min(max_mag, mag + cfg['box_ammo'])
        crew_mag_set(c, weapon_key, new_mag)
        m['boxes_cd'][key] = now + cfg['box_cooldown']
        if consume:
            c['boxes_ready'][bi] = now + cfg['box_cooldown']
        add_event('%s: коробка → %d/%d патронов' % (owner_name, new_mag, max_mag), 'refill', 'crew')
        return True
    return False

def crew_collect_boxes(c, bounds):
    """Наезд мешем ELLIC на ящик: пополняет орудия без выстрела, один раз за въезд."""
    m = c['machine']
    inside = set()
    if bounds is not None:
        x0, y0, x1, y1 = bounds
        # Корпус ящика в Unreal: 46x46 см. Проверяем его проекцию на пол, а не камеру шлема.
        for bi, box in enumerate(CREW_BOXES):
            if x0 <= box['x'] + 0.23 and x1 >= box['x'] - 0.23 and y0 <= box['y'] + 0.23 and y1 >= box['y'] - 0.23:
                inside.add(bi)
    entered = inside - set(m.get('body_boxes_inside', []))
    m['body_boxes_inside'] = sorted(inside)
    weapons = [('pilot', m['pilot_profile']['name'] if m['pilot_profile'] else 'Пилот')]
    weapons += [('t%d' % t['seat'], (t.get('profile') or {}).get('name', 'Турель'))
                for t in m['turrets'] if t.get('active', True) and t.get('pid')]
    for bi in sorted(entered):
        if not supply_ready(c, 'boxes_ready', bi):
            continue
        collected = False
        for key, name in weapons:
            mag, max_mag = crew_mag_get(c, key)
            if mag is not None and mag < max_mag and now_t() >= m['boxes_cd'].get('%s:%d' % (key, bi), 0.0):
                collected = crew_refill_box(c, key, name, bi, consume=False) or collected
        if collected:
            c['boxes_ready'][bi] = now_t() + c['startup']['cfg']['box_cooldown']

def crew_hit_hunter(c, h, owner_pid, owner_name):
    """Попадание орудия экипажа в охотника: защита, урон 1 (не больше текущего HP), события."""
    cfg = c['startup']['cfg']
    now = now_t()
    if now < h['protect_until']:
        add_event('%s: щит пешего стрелка %s держит удар' % (owner_name, h['name']), 'shield', 'crew')
        return False
    if h['hp'] > 0 and h['alive']:
        dealt = min(1, h['hp'])
        h['hp'] -= dealt
        c.get('_root', c)['crew_score'] += dealt
        c['startup']['damage'][owner_pid] = c['startup']['damage'].get(owner_pid, 0) + dealt
        if h['hp'] <= 0:
            h['alive'] = False
            h['respawn_at'] = now + cfg['hunter_respawn']
            h['input'] = {'fwd': 0.0, 'turn': 0.0, 'fire': False}
            h['need_release'] = True
            h['turn_vel'] = 0.0
            add_event('%s сбил %s (возрождение через %.1f с)' % (owner_name, h['name'], cfg['hunter_respawn']), 'hit', 'crew')
        else:
            add_event('%s попал в %s (HP %d)' % (owner_name, h['name'], h['hp']), 'hit', 'crew')
        return True
    return False

def crew_fire(c, weapon_key, owner_pid, owner_name, x, y, yaw):
    m = c['machine']
    mag, max_mag = crew_mag_get(c, weapon_key)
    if mag is None:
        return
    ammo_before = mag
    if mag > 0:
        mag -= 1
        crew_mag_set(c, weapon_key, mag)
    ang = math.radians(yaw)
    dx, dy = math.cos(ang), math.sin(ang)
    best_kind = None; best_obj = None; best_dist = 1e9
    for h in c['hunters']:
        if h['inactive'] or not h['alive']:
            continue
        prof = STATE['profiles'].get(h['pid'])
        if not (prof and prof.get('online')):
            continue
        vx, vy = h['x'] - x, h['y'] - y
        ahead = vx * dx + vy * dy
        if ahead < 0.2:
            continue
        perp = abs(-vx * dy + vy * dx)
        if perp <= 0.62 and ahead < best_dist:
            best_dist = ahead; best_kind = 'hunter'; best_obj = h
    for bi, box in enumerate(CREW_BOXES):
        if not supply_ready(c, 'boxes_ready', bi):
            continue
        vx, vy = box['x'] - x, box['y'] - y
        ahead = vx * dx + vy * dy
        if ahead < 0.2:
            continue
        perp = abs(-vx * dy + vy * dx)
        if perp <= BOX_RADIUS and ahead < best_dist:
            best_dist = ahead; best_kind = 'box'; best_obj = (bi, box)
    wall_d = ray_to_wall(x, y, yaw)
    if best_kind is None or (best_dist > wall_d + 0.05):
        add_shot(x, y, x + dx * wall_d, y + dy * wall_d, '#38bdf8', False)
        return
    if best_kind == 'box':
        bi, box = best_obj
        add_shot(x, y, box['x'], box['y'], '#facc15', True)
        crew_refill_box(c, weapon_key, owner_name, bi)
        return
    h = best_obj
    add_shot(x, y, h['x'], h['y'], '#38bdf8', True)
    if ammo_before <= 0:
        add_event('%s: пустой магазин — попади по коробке' % owner_name, 'empty', 'crew')
        return
    crew_hit_hunter(c, h, owner_pid, owner_name)

def pilot_shot(data):
    """Выстрел пилота из Unreal (реальный снаряд-«шарик»): списывает патрон, добавляет трассу и применяет попадание.
    Вызывается мостом /api/pilot/shot, когда снаряд VRPawn попал в охотника/коробку или завершил полёт."""
    with STATE['lock']:
        if STATE['phase'] != 'playing' or not STATE['combat']:
            return False, 'Сейчас не идёт бой', None
        c = STATE['combat']
        hid = str(data.get('headset_id', ''))
        if hid:
            link = STATE['headsets'].get(hid)
            m = next((m for m in combat_machines(c) if link and m['mid'] == link['machine_id']), None)
            if not m or not pilot_link_ok(find_machine(m['mid'])):
                return False, 'Шлем не зарегистрирован в раунде', None
            c = machine_context(c, m)
        m = c['machine']
        kind = data.get('hit') if data.get('hit') in ('hunter', 'box', 'miss') else 'miss'
        if m['hull'] <= 0:
            return True, '', {'fired': False, 'empty': True, 'ammo': 0, 'hit': False, 'kind': kind}
        try:
            x1 = float(data.get('x1', m['x'])); y1 = float(data.get('y1', m['y']))
            x2 = float(data.get('x2', m['x'])); y2 = float(data.get('y2', m['y']))
            if not all(math.isfinite(v) for v in (x1, y1, x2, y2)):
                raise ValueError('nan')
        except Exception:
            x1, y1, x2, y2 = m['x'], m['y'], m['x'], m['y']
        x1 = clamp(x1, -5.0, 37.0); y1 = clamp(y1, -5.0, 29.0)
        x2 = clamp(x2, -5.0, 37.0); y2 = clamp(y2, -5.0, 29.0)
        if m['pilot_mag'] <= 0:
            return True, '', {'fired': False, 'empty': True, 'ammo': 0, 'hit': False, 'kind': kind}
        m['pilot_mag'] -= 1
        m['pilot_last_shot'] = now_t()
        pname = m['pilot_profile']['name'] if m['pilot_profile'] else 'Пилот'
        owner_pid = m['pilot']
        add_shot(x1, y1, x2, y2, '#38bdf8', kind != 'miss')
        res = {'fired': True, 'empty': False, 'ammo': m['pilot_mag'], 'hit': False, 'kind': kind}
        if kind == 'hunter':
            hid = data.get('pid')
            h = next((hh for hh in c['hunters'] if hh['pid'] == hid), None)
            if h and not h['inactive'] and h['alive']:
                res['hit'] = crew_hit_hunter(c, h, owner_pid, pname)
        elif kind == 'box':
            try:
                bi = int(data.get('box', -1))
            except Exception:
                bi = -1
            if 0 <= bi < len(CREW_BOXES):
                res['hit'] = crew_refill_box(c, 'pilot', pname, bi)
        res['ammo'] = m['pilot_mag']
        return True, '', res

def hunter_fire(c, h, cfg):
    now = now_t()
    if not h['alive'] or h['inactive']:
        return
    if h['ammo'] <= 0:
        add_event('%s: пусто — ищи точку подбора' % h['name'], 'empty', 'hunters')
        return
    h['ammo'] -= 1
    h['last_shot'] = now
    h['protect_until'] = 0.0
    ang = math.radians(h['yaw'])
    dx, dy = math.cos(ang), math.sin(ang)
    wall_d = ray_to_wall(h['x'], h['y'], h['yaw'])
    targets = []
    for candidate in combat_machines(c):
        if candidate['hull'] <= 0:
            continue
        vx, vy = candidate['x'] - h['x'], candidate['y'] - h['y']
        ahead = vx * dx + vy * dy
        perp = abs(-vx * dy + vy * dx)
        if ahead > 0.2 and perp <= BOSS_RADIUS and ahead <= wall_d + 0.1:
            targets.append((ahead, candidate))
    hit = bool(targets)
    if not hit:
        add_shot(h['x'], h['y'], h['x'] + dx * min(wall_d, MAX_SHOT_RANGE), h['y'] + dy * min(wall_d, MAX_SHOT_RANGE), '#fb923c', False)
        return
    m = min(targets, key=lambda x: x[0])[1]
    add_shot(h['x'], h['y'], m['x'], m['y'], '#f87171', True)
    # урон 1: сначала броня, затем корпус; избыток не считается
    armor_before = m['armor']; hull_before = m['hull']
    dmg_left = 1.0
    dmg_armor = min(dmg_left, m['armor'])
    m['armor'] -= dmg_armor; dmg_left -= dmg_armor
    dmg_hull = min(dmg_left, m['hull'])
    m['hull'] -= dmg_hull; dmg_left -= dmg_hull
    dealt = dmg_armor + dmg_hull
    if dealt > 0:
        c['hunter_score'] += dealt
        c['startup']['damage'][h['pid']] = c['startup']['damage'].get(h['pid'], 0) + dealt
        m['last_damage_time'] = now
        m['regen_acc'] = 0.0
        if m['armor'] > 0 or dmg_armor == 0:
            add_event('%s попал в %s (броня %.0f, корпус %.0f)' % (h['name'], m['name'], m['armor'], m['hull']), 'hit', 'hunters')
        if hull_before > 0 and m['hull'] <= 0:
            add_event('%s: корпус разрушен' % m['name'], 'hit', 'hunters')
            if all(cm['hull'] <= 0 for cm in combat_machines(c)):
                finish_round('hunters', 'Корпус ELLIC разрушен' if len(combat_machines(c)) == 1 else 'Корпуса всех ELLIC разрушены')
                return
        if armor_before > 0 and m['armor'] <= 0 and not m['armor_broken_alerted']:
            m['armor_broken_alerted'] = True
            add_event('Броня пробита!', 'alert', 'hunters')

# ---------------------------------------------------------------------------
# Тик игры
# ---------------------------------------------------------------------------
def tick_machine_motion(c, m, sim, dt):
    cfg = c['startup']['cfg']
    now = now_t()
    pose_fresh = bool(sim.get('pose_ts')) and now - sim['pose_ts'] <= 0.75 and bool(sim.get('connected'))
    if pose_fresh:
        m['x'], m['y'] = clamp_to_radius(sim['pose_x'], sim['pose_y'], PLAY_RADIUS)
        m['yaw'] = normalize_deg(sim['pose_yaw'])
    elif sim.get('connected') and sim.get('source') != 'unreal':
        fwd = clamp(float(sim.get('forward', 0.0)), -1.0, 1.0)
        m['yaw'] = normalize_deg(m['yaw'] + clamp(float(sim.get('turn', 0.0)), -1.0, 1.0) * cfg['boss_turn_speed'] * dt)
        ang = math.radians(m['yaw'])
        m['x'], m['y'] = clamp_to_radius(m['x'] + math.cos(ang) * fwd * cfg['boss_speed'] * dt,
                                       m['y'] + math.sin(ang) * fwd * cfg['boss_speed'] * dt, PLAY_RADIUS)
    hist = m['move_hist']
    hist.append((now, m['x'], m['y']))
    while len(hist) > 2 and now - hist[0][0] > cfg['move_window'] + 1.0:
        hist.pop(0)
    old = next((p for p in hist if now - p[0] <= cfg['move_window']), hist[0])
    m['moving'] = math.hypot(m['x'] - old[1], m['y'] - old[2]) >= cfg['move_threshold']
    lobby = find_machine(m['mid'])
    if lobby:
        lobby['x'], lobby['y'], lobby['yaw'] = m['x'], m['y'], m['yaw']
    bounds = sim.get('body_bounds') if pose_fresh else None
    if sim.get('source') != 'unreal':
        bounds = (m['x'] - BOSS_RADIUS, m['y'] - BOSS_RADIUS, m['x'] + BOSS_RADIUS, m['y'] + BOSS_RADIUS)
    crew_collect_boxes(machine_context(c, m), bounds)
    if m['moving'] and m['armor'] < m['max_armor'] and now - m['last_damage_time'] >= cfg['armor_regen_delay']:
        m['regen_acc'] += cfg['armor_regen_rate'] * dt
        while m['regen_acc'] >= 1.0 and m['armor'] < m['max_armor']:
            m['armor'] = min(m['max_armor'], m['armor'] + 1.0)
            m['regen_acc'] -= 1.0
    elif not m['moving']:
        m['regen_acc'] = 0.0

def tick_machine_weapons(c, m, sim, dt):
    if m['hull'] <= 0 or not pilot_link_ok(find_machine(m['mid'])):
        return
    now = now_t()
    cfg = c['startup']['cfg']
    view = machine_context(c, m)
    pilot_fire = bool(sim.get('fire', False)) and bool(sim.get('connected')) and now - sim.get('last_cmd', 0.0) <= 0.75
    if m.get('pilot_need_release'):
        if not pilot_fire:
            m['pilot_need_release'] = False
    elif pilot_fire and now - m['pilot_last_shot'] >= cfg['fire_interval']:
        m['pilot_last_shot'] = now
        crew_fire(view, 'pilot', m['pilot'], m['pilot_profile']['name'], m['x'], m['y'], m['yaw'])
    for t in m['turrets']:
        prof = find_profile(t['pid'])
        if not t.get('active', True) or not (prof and prof.get('online')):
            t['fire'] = False
            continue
        ti = STATE['turret_inputs'].get(t['pid'])
        if ti:
            t['fire'] = bool(ti.get('fire')) and now - ti.get('ts', 0.0) <= 0.8
        if t.get('need_release'):
            if not t['fire']:
                t['need_release'] = False
        elif t['fire'] and now - t.get('last_shot', -99.0) >= cfg['fire_interval']:
            t['last_shot'] = now
            crew_fire(view, 't%d' % t['seat'], t['pid'], prof['name'], m['x'], m['y'], t['yaw'])

def tick(dt):
    now = now_t()
    # связь с симулятором пилота
    sim = STATE['sim']
    sim_was = sim['connected']
    # активное потоковое соединение страницы /pilot держит связь даже в фоновой вкладке,
    # когда браузер троттлит таймеры отправки команд
    sim['connected'] = (now - sim['last_cmd'] <= 2.0) or (int(sim.get('streams', 0)) > 0)
    for link in STATE['headsets'].values():
        if now - link.get('last_cmd', 0.0) > 5.0:
            link['connected'] = False
            link['fire'] = False
        lm = find_machine(link['machine_id'])
        if lm:
            lm['connected'] = bool(link['connected'])
    if sim_was and not sim['connected'] and not any(pilot_link_ok(m) for m in STATE['machines']) and STATE['phase'] in ('playing', 'paused'):
        if STATE['phase'] == 'playing':
            set_pause('Потеря связи с пилотом')
        elif STATE['phase'] == 'paused':
            STATE['pause_reason'] = 'Потеря связи с пилотом'
    # связь с телефонами
    for p in list(STATE['profiles'].values()):
        online = (now - p['last_seen'] <= 3.0)
        if p['online'] and not online:
            p['online'] = False
            p['offline_since'] = p.get('last_seen') or now
            p['grace_done'] = False
            add_event('Игрок отключился: %s' % p['name'], 'warn')
            if STATE['phase'] == 'countdown' and STATE['pre_round']:
                ids = [x['pid'] for x in STATE['pre_round']['startup']['participants']]
                if p['id'] in ids:
                    cancel_countdown('Участник отключился — отсчёт отменён')
            if STATE['phase'] in ('playing', 'paused') and STATE['combat']:
                c = STATE['combat']
                if c['machine']['pilot'] == p['id']:
                    if STATE['phase'] == 'playing':
                        set_pause('Потеря связи с пилотом')
                    else:
                        STATE['pause_reason'] = 'Потеря связи с пилотом'
                # все охотники офлайн?
                hunters_left = 0
                for h in c['hunters']:
                    hp = STATE['profiles'].get(h['pid'])
                    if hp and hp.get('online'):
                        hunters_left += 1
                if hunters_left == 0 and STATE['phase'] == 'playing':
                    set_pause('Все пешие стрелки потеряли связь')
                for h in c['hunters']:
                    if h['pid'] == p['id']:
                        h['input'] = {'fwd': 0.0, 'turn': 0.0, 'fire': False}
                        h['need_release'] = True
                        h['turn_vel'] = 0.0
        elif not p['online'] and online:
            p['online'] = True
            p['offline_since'] = None
            p['grace_done'] = False
            add_event('Игрок вернулся: %s' % p['name'], 'info')
        # истечение 15 секунд
        if not p['online'] and p.get('offline_since') and not p.get('grace_done'):
            if now - p['offline_since'] > 15.0:
                p['grace_done'] = True
                role = p.get('role') or {}
                if STATE['phase'] in ('lobby', 'results'):
                    clear_role(p)
                elif STATE['phase'] in ('playing', 'paused') and STATE['combat']:
                    c = STATE['combat']
                    if role.get('type') == 'hunter':
                        free_seat_refs(p['id'])
                        p['role'] = None
                        for h in c['hunters']:
                            if h['pid'] == p['id']:
                                h['inactive'] = True
                    elif role.get('type') == 'turret':
                        free_seat_refs(p['id'])
                        p['role'] = None
                        # турель в бою продолжает считаться занятой? освобождаем для следующего раунда
                        for t in [tt for mm in combat_machines(c) for tt in mm['turrets']]:
                            if t['pid'] == p['id']:
                                t['active'] = False
                        for t in [tt for mm in combat_machines(c) for tt in mm['turrets']]:
                            if t['pid'] == p['id']:
                                t['fire'] = False
                    elif role.get('type') == 'pilot':
                        # пилот остаётся на паузе до решения оператора
                        pass
                    add_event('Время возврата истекло: %s (место освобождено)' % p['name'], 'warn')
                    # если в бою не осталось ни одного охотника на связи — подсказать оператору выход в лобби
                    if STATE['phase'] in ('playing', 'paused') and STATE['combat']:
                        cc = STATE['combat']
                        if not any((STATE['profiles'].get(hh['pid']) and STATE['profiles'][hh['pid']].get('online')) for hh in cc['hunters']):
                            set_notice('Все пешие стрелки отключились дольше 15 с. Нажмите «Прервать без победы», чтобы вернуться в лобби.', 15.0)

    if STATE['phase'] == 'countdown' and STATE['pre_round']:
        # проверяем связь участников; в отсчёте важна свежесть последнего опроса, а не только 3-секундный порог
        pre = STATE['pre_round']
        ok = pilot_link_ok(active_machine())
        if ok:
            for part in pre['startup']['participants']:
                pid = part['pid']
                if pid == 'sim' or pid.startswith('headset:'):
                    continue
                p = find_profile(pid)
                if not (p and p.get('online') and (now - p.get('last_seen', 0.0) <= 2.0)):
                    ok = False; break
        if not ok:
            cancel_countdown('Участник отключился — отсчёт отменён')
            STATE['countdown'] = 0.0
        else:
            STATE['countdown'] -= dt
            if STATE['countdown'] <= 0.0:
                STATE['countdown'] = 0.0
                start_playing()
        return

    if STATE['phase'] == 'results':
        # кандидат мог отключиться или подключиться, пока показаны итоги — освежаем предложение
        np = STATE['next_pilot']
        np_prof = find_profile(np['id']) if np else None
        if not np_prof or not np_prof.get('online'):
            STATE['next_pilot'] = compute_next_pilot(STATE['next_pilot_mode'])
        return

    if STATE['phase'] not in ('playing', 'paused') or not STATE['combat']:
        return
    c = STATE['combat']
    if STATE['phase'] == 'paused':
        return
    cfg = c['startup']['cfg']
    m = c['machine']
    # таймер
    if c['mode'] == 'timed':
        c['time_left'] = max(0.0, c['time_left'] - dt)
        if c['time_left'] <= 0.0:
            crew = c['crew_score']; hun = c['hunter_score']
            if crew > hun:
                finish_round('crew', 'Время вышло: экипаж нанёс больше урона')
            elif hun > crew:
                finish_round('hunters', 'Время вышло: пешие стрелки нанесли больше урона')
            else:
                finish_round('draw', 'Время вышло: ничья по урону')
            return
    # проверка потери пилота / охотников
    if not any(pilot_link_ok(find_machine(cm['mid'])) for cm in combat_machines(c) if cm['hull'] > 0):
        set_pause('Потеря связи с пилотом')
        return
    if not any((STATE['profiles'].get(h['pid']) and STATE['profiles'][h['pid']].get('online')) for h in c['hunters']):
        set_pause('Все пешие стрелки потеряли связь')
        return
    for cm in combat_machines(c):
        if cm['hull'] > 0:
            tick_machine_motion(c, cm, machine_link(find_machine(cm['mid'])), dt)
    # --- охотники ---
    for h in c['hunters']:
        prof = STATE['profiles'].get(h['pid'])
        if h['inactive'] or not (prof and prof.get('online')):
            h['input'] = {'fwd': 0.0, 'turn': 0.0, 'fire': False}
            h['moving'] = False
            h['turn_vel'] = 0.0
            continue
        if not h['alive']:
            h['input'] = {'fwd': 0.0, 'turn': 0.0, 'fire': False}
            h['moving'] = False
            h['turn_vel'] = 0.0
            if now >= h['respawn_at']:
                # выбираем свободную точку возрождения рядом с маршрутом к патронам
                spawn = None
                for sx, sy in HUNTER_SPAWNS:
                    if dist_to_center(sx, sy) > HUNTER_PLAY_RADIUS:
                        continue
                    if any((hh is not h and hh['alive'] and math.hypot(hh['x'] - sx, hh['y'] - sy) < 1.0) for hh in c['hunters']):
                        continue
                    if any(cm['hull'] > 0 and math.hypot(cm['x'] - sx, cm['y'] - sy) < 2.5 for cm in combat_machines(c)):
                        continue
                    spawn = (sx, sy); break
                if spawn is None:
                    spawn = HUNTER_SPAWNS[0]
                h['x'], h['y'] = spawn
                h['hp'] = cfg['hunter_hp']
                h['alive'] = True
                h['protect_until'] = now + cfg['hunter_protect']
                h['in_zone'] = []
                h['input'] = {'fwd': 0.0, 'turn': 0.0, 'fire': False}
                h['need_release'] = True
                h['turn_vel'] = 0.0
                add_event('%s возродился' % h['name'], 'info', 'hunters')
            continue
        inp = h.get('input') or {'fwd': 0.0, 'turn': 0.0, 'fire': False}
        if now - h.get('input_ts', 0.0) > 0.8:
            inp = {'fwd': 0.0, 'turn': 0.0, 'fire': False}
            h['input'] = inp
        if h.get('need_release') and not inp.get('fire', False):
            h['need_release'] = False
        # Плавный поворот: угловая скорость разгоняется до hunter_turn_speed за ~0.45 с,
        # а при отпускании/смене направления гасится быстро (~0.1 с), без рывков.
        turn_in = clamp(inp.get('turn', 0.0), -1.0, 1.0)
        max_turn = cfg['hunter_turn_speed']
        target_vel = turn_in * max_turn
        vel = float(h.get('turn_vel', 0.0))
        if abs(turn_in) < 0.01 or vel * turn_in < 0.0:
            turn_rate = max_turn / HUNTER_TURN_STOP_TIME
        else:
            turn_rate = max_turn / HUNTER_TURN_ACCEL_TIME
        if vel < target_vel:
            vel = min(target_vel, vel + turn_rate * dt)
        elif vel > target_vel:
            vel = max(target_vel, vel - turn_rate * dt)
        h['turn_vel'] = vel
        h['yaw'] = normalize_deg(h['yaw'] + vel * dt)
        f = clamp(inp.get('fwd', 0.0), -1.0, 1.0)
        h['moving'] = abs(f) > 0.05  # для анимации шага/снега в HTML (игрок не «летает», а идёт)
        if abs(f) > 0.05:
            ang = math.radians(h['yaw'])
            step = f * cfg['hunter_speed'] * dt
            nx = h['x'] + math.cos(ang) * step; ny = h['y'] + math.sin(ang) * step
            # Круглая арена: охотник может двигаться внутри кольца радиуса 10 м (с запасом 0.55 м).
            h['x'], h['y'] = clamp_to_radius(nx, ny, HUNTER_PLAY_RADIUS)
        # подбор патронов
        in_zone = set(h.get('in_zone') or [])
        new_in_zone = set()
        for pi, pk in enumerate(PICKUPS):
            inside = math.hypot(h['x'] - pk['x'], h['y'] - pk['y']) <= PICKUP_RADIUS
            if inside:
                new_in_zone.add(pi)
                if pi not in in_zone:
                    if h['ammo'] < h['max_ammo'] and now >= h['pickup_ready'][pi] and supply_ready(c, 'pickups_ready', pi):
                        gain = min(pk['amount'], h['max_ammo'] - h['ammo'])
                        if gain > 0:
                            h['ammo'] += gain
                            h['pickup_ready'][pi] = now + cfg['pickup_cooldown']
                            c['pickups_ready'][pi] = now + cfg['pickup_cooldown']
                            add_event('%s подобрал %+d (патроны %d/%d)' % (h['name'], gain, h['ammo'], h['max_ammo']), 'pickup', 'hunters')
        h['in_zone'] = sorted(new_in_zone)
        # защита после возрождения
        if h['protect_until'] and now >= h['protect_until']:
            h['protect_until'] = 0.0
        # выстрел (после паузы/возрождения/возврата связи нужно заново нажать «Огонь»)
        if inp.get('fire', False) and not h.get('need_release') and now - h['last_shot'] >= cfg['fire_interval']:
            if h['ammo'] > 0:
                hunter_fire(c, h, cfg)
                if STATE['phase'] != 'playing':
                    return
            else:
                # не спамим событие чаще раза в секунду
                if now - h.get('last_empty_log', -99.0) > 1.0:
                    h['last_empty_log'] = now
                    add_event('%s: пусто — ищи точку подбора' % h['name'], 'empty', 'hunters')
    for cm in combat_machines(c):
        tick_machine_weapons(c, cm, machine_link(find_machine(cm['mid'])), dt)
    # --- победа в режиме «До победы» ---
    if STATE['phase'] == 'playing' and c['mode'] == 'to_win' and c['goal'] > 0 and c['crew_score'] >= c['goal'] and any(cm['hull'] > 0 for cm in combat_machines(c)):
        finish_round('crew', 'Экипаж достиг цели по урону')

def loop_worker():
    last = now_t()
    while True:
        time.sleep(0.05)
        now = now_t()
        dt = min(0.2, max(0.0, now - last))
        last = now
        if dt <= 0:
            continue
        with STATE['lock']:
            try:
                tick(dt)
            except Exception as e:
                # не валим сервер из-за ошибки в тике
                try:
                    add_event('Ошибка сервера: %s' % e, 'warn')
                except Exception:
                    pass

# ---------------------------------------------------------------------------
# Снимок состояния
# ---------------------------------------------------------------------------
def combat_machine_public(mc, ammo_now):
    lobby = find_machine(mc['mid'])
    return {
        'id': mc['mid'], 'name': mc['name'], 'x': round(mc['x'], 2), 'y': round(mc['y'], 2), 'yaw': round(mc['yaw'], 1),
        'headset_number': mc.get('headset_number', 0), 'connected': pilot_link_ok(lobby),
        'moving': bool(mc['moving']), 'armor': mc['armor'], 'max_armor': mc['max_armor'],
        'hull': mc['hull'], 'max_hull': mc['max_hull'], 'pilot': mc['pilot_profile'],
        'pilot_mag': mc['pilot_mag'], 'pilot_max_mag': mc['pilot_max_mag'],
        'turrets': [{'seat': t['seat'], 'pid': t['pid'], 'profile': t.get('profile'),
                     'yaw': round(t.get('yaw', mc['yaw']), 1), 'mag': t.get('mag', 0), 'max_mag': t.get('max_mag', 0),
                     'active': t.get('active', True)} for t in mc['turrets']],
        'boxes_cd': {k: max(0.0, round(v - ammo_now, 2)) for k, v in mc['boxes_cd'].items() if v > ammo_now},
    }

def building_state(viewer_pid=None, op=False):
    now = now_t()
    cfg = STATE['config']
    combat = STATE['combat'] if STATE['phase'] in ('playing', 'paused', 'results') else STATE['pre_round']
    ammo_now = supply_time(combat) if combat else now
    # машины для лобби/зала
    machines_out = []
    for m in STATE['machines']:
        machine_out = {
            'id': m['id'], 'name': m['name'], 'connected': m['connected'],
            'headset_number': m.get('headset_number', 0),
            'pilot': pilot_public(m),
            'turrets': [],
        }
        for i, pid in enumerate(m['turrets']):
            p = find_profile(pid) if pid else None
            machine_out['turrets'].append({'seat': i, 'name': 'Турель %d' % (i + 1),
                                           'player': profile_public(p) if p else None})
        prev = None
        if not STATE['combat'] or STATE['phase'] in ('lobby', 'countdown'):
            prev = preview_health(m)
        machine_out['preview'] = prev
        machines_out.append(machine_out)
    # бой
    combat_out = None
    if combat:
        c = combat
        mc = c['machine']
        cm = combat_machine_public(mc, ammo_now)
        hunters_out = []
        for h in c['hunters']:
            prof = STATE['profiles'].get(h['pid'])
            online = bool(prof and prof.get('online'))
            hunters_out.append({
                'pid': h['pid'], 'name': h['name'], 'num': h['num'], 'avatar': h['avatar'],
                'avatar_url': h['avatar_url'], 'std_avatar': h['std_avatar'], 'hero': h['hero'],
                'x': round(h['x'], 2), 'y': round(h['y'], 2), 'yaw': round(h['yaw'], 1),
                'hp': h['hp'], 'max_hp': h['max_hp'], 'ammo': h['ammo'], 'max_ammo': h['max_ammo'],
                'alive': bool(h['alive']), 'respawn_in': max(0.0, round(h['respawn_at'] - now, 1)) if not h['alive'] else 0.0,
                'protect_in': max(0.0, round(h['protect_until'] - now, 1)) if h['protect_until'] > now else 0.0,
                'inactive': bool(h['inactive']) or not online,
                'online': online, 'moving': bool(h.get('moving', False)) and bool(h['alive']) and not h['inactive'] and online,
            })
        combat_out = {
            'round': c.get('round', STATE['round']), 'mode': c['mode'], 'time_left': round(c['time_left'], 1),
            'goal': c['goal'], 'crew_score': c['crew_score'], 'hunter_score': c['hunter_score'],
            'machine': cm, 'machines': [combat_machine_public(mm, ammo_now) for mm in combat_machines(c)], 'hunters': hunters_out,
            'paused': bool(STATE['paused']), 'pause_reason': STATE['pause_reason'],
            'countdown': round(STATE['countdown'], 2) if STATE['phase'] == 'countdown' else 0.0,
            'participants': [{'pid': p['pid'], 'team': p['team'], 'label': p['label'], 'profile': p['profile']} for p in c['startup']['participants']] if c.get('startup') else [],
        }
        if STATE['phase'] == 'countdown' and c.get('startup'):
            combat_out['mode'] = c['startup']['mode']
            combat_out['goal'] = c['startup']['goal']
    # личные данные
    me = None
    if viewer_pid:
        prof = find_profile(viewer_pid)
        if prof:
            me = profile_public(prof)
            me['role'] = copy.deepcopy(prof.get('role'))
            if combat_out:
                c = STATE['combat'] if STATE['phase'] in ('playing', 'paused', 'results') else STATE['pre_round']
                role = prof.get('role') or {}
                if c and STATE['phase'] in ('playing', 'paused'):
                    m = next((mm for mm in combat_machines(c) if mm['mid'] == role.get('machine_id')), c['machine'])
                    if role.get('type') == 'pilot':
                        me['mag'] = m['pilot_mag']; me['max_mag'] = m['pilot_max_mag']; me['weapon'] = 'pilot'
                    elif role.get('type') == 'turret':
                        t = next((tt for tt in m['turrets'] if tt['pid'] == viewer_pid), None)
                        if t:
                            me['mag'] = t['mag']; me['max_mag'] = t['max_mag']; me['weapon'] = 't%d' % t['seat']
                            me['aim_yaw'] = t['yaw']
                    elif role.get('type') == 'hunter':
                        h = next((hh for hh in c['hunters'] if hh['pid'] == viewer_pid), None)
                        if h:
                            me['hp'] = h['hp']; me['max_hp'] = h['max_hp']; me['ammo'] = h['ammo']; me['max_ammo'] = h['max_ammo']
                            me['alive'] = h['alive']; me['x'] = h['x']; me['y'] = h['y']; me['yaw'] = h['yaw']
                            me['protect_in'] = combat_out['hunters'][[hh['pid'] for hh in c['hunters']].index(viewer_pid)]['protect_in']
                            me['respawn_in'] = combat_out['hunters'][[hh['pid'] for hh in c['hunters']].index(viewer_pid)]['respawn_in']
                            me['in_zone'] = list(h.get('in_zone') or [])
                            # подсказка по подбору
                            ready = []
                            cooling = []
                            for pi, pk in enumerate(PICKUPS):
                                rdy = max(h['pickup_ready'][pi], c['pickups_ready'][pi])
                                if ammo_now >= rdy:
                                    ready.append(pi)
                                else:
                                    cooling.append((rdy - ammo_now, pi))
                            me['pickups_ready'] = ready
                            me['pickups_cooling'] = [{'idx': pi, 'in': round(max(0.0, rdy - now), 1)} for rdy, pi in cooling]
                            if h['ammo'] <= 0:
                                cand = [pi for pi in ready if pi not in (h.get('in_zone') or [])]
                                if cand:
                                    pi = min(cand, key=lambda i: math.hypot(h['x'] - PICKUPS[i]['x'], h['y'] - PICKUPS[i]['y']))
                                    pk = PICKUPS[pi]
                                    me['nearest_pickup'] = {'idx': pi, 'x': pk['x'], 'y': pk['y'], 'amount': pk['amount'],
                                                            'dist': round(math.hypot(h['x'] - pk['x'], h['y'] - pk['y']), 1),
                                                            'rel_angle': round(angle_diff(math.degrees(math.atan2(pk['y'] - h['y'], pk['x'] - h['x'])), h['yaw']), 0)}
                                elif cooling:
                                    cooling.sort()
                                    me['pickup_wait'] = round(cooling[0][0], 1)
                    if role.get('type') in ('pilot', 'turret'):
                        me['machine_stopped'] = not m['moving']
                        me['armor'] = m['armor']; me['max_armor'] = m['max_armor']; me['hull'] = m['hull']; me['max_hull'] = m['max_hull']
                        wk = 'pilot' if role.get('type') == 'pilot' else ('t%d' % role.get('seat', 0))
                        boxes = []
                        for bi, box in enumerate(CREW_BOXES):
                            cd = max(m['boxes_cd'].get('%s:%d' % (wk, bi), 0.0), c['boxes_ready'][bi])
                            boxes.append({'idx': bi, 'ready': ammo_now >= cd, 'cd': round(max(0.0, cd - ammo_now), 1)})
                        me['boxes'] = boxes
                        if me.get('mag', 0) <= 0:
                            avail = [b for b in boxes if b['ready']]
                            if avail:
                                bi = min(avail, key=lambda b: math.hypot(m['x'] - CREW_BOXES[b['idx']]['x'], m['y'] - CREW_BOXES[b['idx']]['y']))['idx']
                                bx = CREW_BOXES[bi]
                                heading = m['yaw'] if role.get('type') == 'pilot' else me.get('aim_yaw', m['yaw'])
                                me['nearest_box'] = {'idx': bi, 'x': bx['x'], 'y': bx['y'], 'dist': round(math.hypot(m['x'] - bx['x'], m['y'] - bx['y']), 1),
                                                     'rel_angle': round(angle_diff(math.degrees(math.atan2(bx['y'] - m['y'], bx['x'] - m['x'])), heading), 0)}
                            else:
                                w = [b['cd'] for b in boxes if b['cd'] > 0]
                                if w:
                                    me['box_wait'] = round(min(w), 1)
    if combat and combat.get('mode'):
        pmode = combat.get('mode', 'timed'); pgoal = combat.get('goal', 0)
    else:
        pmode = STATE['config']['mode']; pgoal = preview_health(active_machine())['goal']
    state = {
        'now': round(now, 2), 'phase': STATE['phase'], 'round': STATE['round'], 'countdown': round(STATE['countdown'], 2),
        'game_mode': pmode, 'game_goal': pgoal, 'next_pilot': STATE['next_pilot'],
        'hunter_turn_speed': cfg['hunter_turn_speed'],
        'roles_open': bool(STATE['roles_open']), 'notice': STATE['notice'] if now < STATE['notice_until'] else '',
        'custom_avatars_enabled': bool(cfg.get('custom_avatars_enabled', True)),
        'paused': bool(STATE['paused']), 'pause_reason': STATE['pause_reason'],
        'players': [profile_public(p) for p in sorted(STATE['profiles'].values(), key=lambda x: x['order'])],
        'machines': machines_out, 'combat': combat_out,
        'results': STATE['results'], 'events': STATE['events'][-25:],
        'shots': [{'id': s['id'], 'x1': round(s['x1'], 2), 'y1': round(s['y1'], 2), 'x2': round(s['x2'], 2), 'y2': round(s['y2'], 2),
                   'color': s['color'], 'hit': s['hit'],
                   'age': round(now - s['t'], 2)} for s in STATE['shots'][-30:]],
        'map': {'shape': 'circle', 'w': 32, 'h': 24, 'cx': ARENA_CX, 'cy': ARENA_CY,
                'radius': ARENA_RADIUS, 'ring_width': ARENA_RING_WIDTH, 'center_radius': CENTER_RADIUS,
                'play_radius': PLAY_RADIUS, 'hunter_play_radius': HUNTER_PLAY_RADIUS,
                'trees': TREES,
                'boxes': supplies_for_map(CREW_BOXES, combat, 'boxes_ready'),
                'pickups': supplies_for_map(PICKUPS, combat, 'pickups_ready')},
        'meta': {'avatars': AVATARS, 'heroes': HEROES},
        'me': me,
    }
    if op:
        hs_pub = hotspot_public()
        auto_ip = hs_pub.get('ip') if hs_pub.get('active') and hs_pub.get('ip') else primary_ip()
        addr = current_address()
        state['op'] = {
            'config': STATE['config'], 'preview': preview_health(active_machine()),
            'network': {'address': addr, 'port': PORT, 'primary_ip': auto_ip, 'interfaces': list_interfaces(),
                        'hotspot': hs_pub,
                        'game_url': game_url(), 'wifi_qr': wifi_qr_text(),
                        'wifi_qr_url': '/qr.svg?d=' + urllib.parse.quote(wifi_qr_text(), safe=''),
                        'game_qr_url': '/qr.svg?d=' + urllib.parse.quote(game_url(), safe='')},
            'sim_connected': bool(STATE['sim']['connected']) or any(pilot_link_ok(m) for m in STATE['machines'] if m.get('headset_id')),
            'sim_enabled': bool(STATE['config'].get('sim_pilot_enabled', True)),
            'sim_source': 'unreal' if any(pilot_link_ok(m) for m in STATE['machines'] if m.get('headset_id')) else STATE['sim'].get('source', 'sim'),
            'next_pilot': STATE['next_pilot'], 'next_pilot_mode': STATE['next_pilot_mode'],
            'piloted_cycle': sorted(STATE['piloted_cycle']), 'skipped': sorted(STATE['skipped']),
            'history_count': len(STATE['history']), 'history': STATE['history'],
            'has_custom_avatars': len(STATE['custom_avatars']),
            'uploads_dir': UPLOADS,
        }
    return state

# ---------------------------------------------------------------------------
# Действия игроков
# ---------------------------------------------------------------------------
def player_action(pid, data):
    now = now_t()
    typ = data.get('type')
    p = find_profile(pid)
    if not p:
        return False, 'Профиль не найден'
    p['last_seen'] = now
    if not p.get('online'):
        # восстановление связи обрабатывается в tick; здесь просто обновим last_seen
        p['last_seen'] = now
    if typ == 'set_profile':
        name = (data.get('name') or '').strip()[:18]
        if name:
            p['name'] = name
        if data.get('std_avatar') in AVATAR_MAP:
            p['std_avatar'] = data['std_avatar']
            if not p.get('custom_avatar') or not p.get('avatar') == 'custom':
                p['avatar'] = 'std'
        p['hero'] = 'iskra'  # один общий вид стрелка, выбора класса больше нет
        return True, ''
    if typ == 'use_std_avatar':
        if data.get('std_avatar') in AVATAR_MAP:
            p['std_avatar'] = data['std_avatar']
        p['custom_avatar'] = False
        p['avatar'] = 'std'
        STATE['custom_avatars'].pop(pid, None)
        try: os.remove(os.path.join(UPLOADS, pid + '.png'))
        except Exception: pass
        _downgrade_result_avatar(pid)
        return True, ''
    if typ == 'upload_avatar':
        if not STATE['config'].get('custom_avatars_enabled', True):
            return False, 'Загрузка своих аватаров отключена оператором'
        data_url = data.get('data') or ''
        try:
            if ',' not in data_url:
                raise ValueError('bad data')
            head, b64 = data_url.split(',', 1)
            raw = base64.b64decode(b64, validate=True)
            if len(raw) > 600000:
                raise ValueError('too big')
            if not HAS_PIL:
                raise ValueError('PIL missing')
            im = Image.open(io.BytesIO(raw))
            if im.format not in ('PNG', 'JPEG', 'WEBP', 'GIF', 'BMP'):
                raise ValueError('unsupported format')
            im.verify()
            im = Image.open(io.BytesIO(raw)).convert('RGBA')
            w, h = im.size
            if w < 16 or h < 16:
                raise ValueError('small')
            if w > 8192 or h > 8192:
                raise ValueError('too large')
            # центр-кроп до квадрата, 256x256, без метаданных
            side = min(w, h)
            left = (w - side) // 2; top = (h - side) // 2
            im = im.crop((left, top, left + side, top + side)).resize((256, 256), Image.LANCZOS)
            out = io.BytesIO()
            im.save(out, format='PNG', optimize=True)
            if out.tell() > 200000:
                raise ValueError('big result')
            png = out.getvalue()
        except Exception as e:
            return False, 'Некорректное изображение: %s' % e
        STATE['custom_avatars'][pid] = png
        try:
            with open(os.path.join(UPLOADS, pid + '.png'), 'wb') as f:
                f.write(png)
        except Exception:
            pass
        p['custom_avatar'] = True; p['avatar'] = 'custom'
        p['custom_ver'] = int(p.get('custom_ver', 0)) + 1
        return True, ''
    if typ == 'set_role':
        if STATE['phase'] not in ('lobby', 'results'):
            return False, 'Сейчас нельзя менять роль'
        if not STATE['roles_open']:
            return False, 'Набор ролей закрыт оператором'
        if not p.get('online'):
            return False, 'Нет связи'
        if (p.get('role') or {}).get('type') == 'pilot':
            return False, 'Пилота меняет оператор'
        rtype = data.get('role')
        if rtype == 'hunter':
            clear_role(p)
            p['role'] = {'type': 'hunter'}
            return True, ''
        if rtype == 'turret':
            mid = data.get('machine_id'); seat = data.get('seat')
            m = find_machine(mid)
            if not m or not m.get('connected'):
                return False, 'Машина недоступна'
            try: seat = int(seat)
            except Exception: return False, 'Неверное место'
            if seat < 0 or seat >= len(m['turrets']):
                return False, 'Место не существует'
            occ = m['turrets'][seat]
            if occ and occ != pid:
                op = find_profile(occ)
                if op and (op.get('online') or not op.get('grace_done')):
                    return False, 'Место занято'
                m['turrets'][seat] = None
            if m.get('pilot') == pid:
                return False, 'Вы пилот — управление в штатном клиенте'
            clear_role(p)
            m['turrets'][seat] = pid
            p['role'] = {'type': 'turret', 'machine_id': mid, 'seat': seat}
            return True, ''
        if rtype == 'none':
            role = p.get('role') or {}
            if role.get('type') == 'pilot':
                return False, 'Пилота меняет оператор'
            clear_role(p)
            return True, ''
        return False, 'Неизвестная роль'
    if typ == 'hunter_input':
        if STATE['phase'] != 'playing':
            return False, ''
        r = p.get('role') or {}
        if r.get('type') != 'hunter':
            return False, ''
        c = STATE['combat']
        if not c:
            return False, ''
        h = next((hh for hh in c['hunters'] if hh['pid'] == pid), None)
        if h:
            h['input'] = {'fwd': clamp(float(data.get('fwd', 0.0)), -1.0, 1.0),
                          'turn': clamp(float(data.get('turn', 0.0)), -1.0, 1.0),
                          'fire': bool(data.get('fire', False))}
            h['input_ts'] = now
        return True, ''
    if typ == 'turret_input':
        if STATE['phase'] != 'playing':
            return False, ''
        r = p.get('role') or {}
        if r.get('type') != 'turret':
            return False, ''
        c = STATE['combat']
        if not c:
            return False, ''
        t = next((tt for mm in combat_machines(c) for tt in mm['turrets'] if tt['pid'] == pid), None)
        if t:
            if 'yaw' in data:
                t['yaw'] = normalize_deg(float(data.get('yaw', 0.0)))
            t['fire'] = bool(data.get('fire', False))
            STATE['turret_inputs'][pid] = {'fire': t['fire'], 'ts': now}
        return True, ''
    return False, 'Неизвестное действие'

# ---------------------------------------------------------------------------
# Действия оператора
# ---------------------------------------------------------------------------
def operator_action(data):
    global PRIMARY_IP
    now = now_t()
    typ = data.get('type')
    if typ == 'hotspot_start':
        cfg = STATE['config']
        ssid = cfg.get('wifi_ssid', '')
        pw = cfg.get('wifi_password', '')
        if cfg.get('wifi_security') == 'nopass':
            return False, 'Точка доступа Windows требует пароль WPA2 (8–63 символа). Задайте пароль или раздайте сеть с телефона.'
        ok, err = hotspot_command('start', ssid, pw)
        if ok:
            add_event('Сеть Wi-Fi на ПК включена: %s' % ssid, 'start')
        return ok, err
    if typ == 'hotspot_stop':
        ok, err = hotspot_command('stop')
        if ok:
            add_event('Сеть Wi-Fi на ПК остановлена', 'warn')
        return ok, err
    if typ == 'refresh_network':
        _iface_cache['t'] = 0.0
        PRIMARY_IP = primary_ip()
        return True, ''
    if typ == 'set_config':
        cfg_in = data.get('config') or {}
        if 'sim_pilot_enabled' in cfg_in and _active_phase() and bool(cfg_in.get('sim_pilot_enabled')) != bool(STATE['config'].get('sim_pilot_enabled', True)):
            return False, 'Переключатель симулятора пилота меняется в лобби или между раундами'
        new_cfg = dict(STATE['config'])
        for k, v in cfg_in.items():
            if k in DEFAULT_CONFIG:
                new_cfg[k] = v
        STATE['config'] = coerce_config(new_cfg)
        save_config()
        if not STATE['config'].get('custom_avatars_enabled', True):
            clear_all_custom_avatars()
        # число турелей и запрет симулятора применяем сразу только вне активного раунда;
        # в бою/отсчёте это сделает _reconcile_machines() при завершении раунда
        if not _active_phase():
            _reconcile_machines()
        return True, ''
    if typ == 'set_roles_open':
        STATE['roles_open'] = bool(data.get('value', True))
        return True, ''
    if typ == 'add_machine':
        if STATE['phase'] in ('playing', 'paused', 'countdown'):
            return False, 'Нельзя во время боя'
        m = new_machine(pilot=None)
        STATE['machines'].append(m)
        return True, ''
    if typ == 'remove_machine':
        if STATE['phase'] in ('playing', 'paused', 'countdown'):
            return False, 'Нельзя во время боя'
        mid = data.get('id')
        if len(STATE['machines']) <= 1:
            return False, 'Должна остаться хотя бы одна машина'
        m = find_machine(mid)
        if not m:
            return False, 'Машина не найдена'
        if m.get('headset_id') and pilot_link_ok(m):
            return False, 'Сначала отключите шлем этой машины'
        for i, pid in enumerate(m['turrets']):
            if pid:
                pp = find_profile(pid)
                if pp: pp['role'] = None
        if m.get('pilot') and m['pilot'] != 'sim':
            pp = find_profile(m['pilot'])
            if pp: pp['role'] = None
        STATE['machines'].remove(m)
        if m.get('headset_id'):
            STATE['headsets'].pop(m['headset_id'], None)
        return True, ''
    if typ == 'set_pilot':
        if STATE['phase'] in ('playing', 'paused', 'countdown'):
            return False, 'Нельзя во время боя'
        m = find_machine(data.get('machine_id')) or active_machine()
        if not m:
            return False, 'Нет машины'
        target = data.get('pid')
        old = m.get('pilot')
        if old == 'sim':
            pass
        elif old:
            op = find_profile(old)
            if op:
                op['role'] = None
        if target in (None, '', 'none'):
            m['pilot'] = None
            return True, ''
        if target == 'sim':
            m['pilot'] = 'sim'
            return True, ''
        p = find_profile(target)
        if not p:
            return False, 'Игрок не найден'
        clear_role(p)
        m['pilot'] = p['id']
        p['role'] = {'type': 'pilot', 'machine_id': m['id']}
        STATE['results'] = None if STATE['phase'] == 'results' else STATE['results']
        return True, ''
    if typ == 'free_role':
        if _active_phase():
            return False, 'Роли меняются до отсчёта и между раундами'
        p = find_profile(data.get('pid'))
        if not p:
            return False, 'Игрок не найден'
        role = p.get('role') or {}
        if role.get('type') == 'pilot':
            m = find_machine(role.get('machine_id'))
            if m and m.get('pilot') == p['id']:
                m['pilot'] = None
        else:
            clear_role(p)
        p['role'] = None
        return True, ''
    if typ == 'assign_role':
        if _active_phase():
            return False, 'Роли меняются до отсчёта и между раундами'
        p = find_profile(data.get('pid'))
        if not p:
            return False, 'Игрок не найден'
        rtype = data.get('role')
        if rtype == 'hunter':
            clear_role(p); p['role'] = {'type': 'hunter'}
            return True, ''
        if rtype == 'turret':
            m = find_machine(data.get('machine_id')) or active_machine()
            try: seat = int(data.get('seat'))
            except Exception: return False, 'Неверное место'
            if not m or seat < 0 or seat >= len(m['turrets']):
                return False, 'Место не существует'
            oldp = m['turrets'][seat]
            if oldp:
                op = find_profile(oldp)
                if op: op['role'] = None
            clear_role(p)
            m['turrets'][seat] = p['id']
            p['role'] = {'type': 'turret', 'machine_id': m['id'], 'seat': seat}
            return True, ''
        if rtype == 'pilot':
            m = find_machine(data.get('machine_id')) or active_machine()
            if not m: return False, 'Нет машины'
            return operator_action({'type': 'set_pilot', 'machine_id': m['id'], 'pid': p['id']})
        return False, 'Неверная роль'
    if typ == 'clear_custom_avatar':
        p = find_profile(data.get('pid'))
        if p:
            p['custom_avatar'] = False
            p['avatar'] = 'std'
            STATE['custom_avatars'].pop(p['id'], None)
            try: os.remove(os.path.join(UPLOADS, p['id'] + '.png'))
            except Exception: pass
            _downgrade_result_avatar(p['id'])
        return True, ''
    if typ == 'clear_all_custom_avatars':
        clear_all_custom_avatars()
        return True, ''
    if typ == 'start':
        return start_countdown()
    if typ == 'restart_round':
        if STATE['phase'] != 'results':
            return False, 'Новый раунд доступен после результатов'
        # Проверяет состав до снятия результатов; история, профили и роли сохраняются.
        return start_countdown(allow_results=True)
    if typ == 'pause':
        if STATE['phase'] == 'playing':
            set_pause(data.get('reason') or 'Пауза оператора')
            return True, ''
        return False, 'Игра не идёт'
    if typ == 'resume':
        return resume_game()
    if typ == 'abort':
        return abort_round()
    if typ == 'finish_event':
        finish_event()
        return True, ''
    if typ == 'confirm_next_pilot':
        ok, err = apply_confirm_next_pilot(data.get('pid') or None)
        if ok:
            add_event('Оператор подтвердил пересадку пилота', 'start')
        return ok, err
    if typ == 'skip_next_pilot':
        if STATE['next_pilot']:
            STATE['skipped'].add(STATE['next_pilot']['id'])
        STATE['next_pilot'] = compute_next_pilot(STATE['next_pilot_mode'])
        return True, ''
    if typ == 'choose_next_mode':
        mode = 'best' if data.get('mode') == 'best' else 'queue'
        STATE['next_pilot_mode'] = mode
        STATE['skipped'] = set()
        STATE['next_pilot'] = compute_next_pilot(mode)
        return True, ''
    if typ == 'back_to_lobby':
        if STATE['phase'] == 'results':
            STATE['phase'] = 'lobby'; STATE['results'] = None; STATE['next_pilot'] = None
            STATE['combat'] = None; STATE['pre_round'] = None
            STATE['paused'] = False; STATE['pause_reason'] = ''
            STATE['hunter_inputs'] = {}; STATE['turret_inputs'] = {}
            STATE['sim']['fire'] = False
            STATE['sim']['forward'] = 0.0; STATE['sim']['turn'] = 0.0
            _reconcile_machines()
            return True, ''
        return False, 'Сейчас не экран результатов'
    if typ == 'sim_cmd':
        if not _sim_allowed():
            return False, 'Симулятор пилота отключён'
        sim = STATE['sim']
        # Если подключён пилот vrPrototype (Unreal), ПК-симулятор не перехватывает управление.
        if sim.get('source') == 'unreal' and sim.get('pose_ts') and (now - float(sim['pose_ts']) <= 0.75):
            return False, 'Управление у пилота vrPrototype (Unreal)'
        sim['source'] = 'sim'
        sim['pose_ts'] = 0.0
        sim['connected'] = True
        sim['last_cmd'] = now
        sim['forward'] = clamp(float(data.get('forward', 0.0)), -1.0, 1.0)
        sim['turn'] = clamp(float(data.get('turn', 0.0)), -1.0, 1.0)
        sim['fire'] = bool(data.get('fire', False))
        return True, ''
    if typ == 'reset_defaults':
        STATE['config'] = coerce_config(dict(DEFAULT_CONFIG))
        save_config()
        if not _active_phase():
            _reconcile_machines()
        return True, ''
    if typ == 'recompute_next_pilot':
        if STATE['phase'] == 'results':
            STATE['next_pilot'] = compute_next_pilot(STATE['next_pilot_mode'])
        return True, ''
    return False, 'Неизвестное действие оператора'

def clear_all_custom_avatars():
    for p in STATE['profiles'].values():
        p['custom_avatar'] = False
        p['avatar'] = 'std'
    _downgrade_all_result_avatars()
    STATE['custom_avatars'] = {}
    try:
        for f in os.listdir(UPLOADS):
            try: os.remove(os.path.join(UPLOADS, f))
            except Exception: pass
    except Exception:
        pass

# ---------------------------------------------------------------------------
# HTTP
# ---------------------------------------------------------------------------
class BossHTTPServer(ThreadingHTTPServer):
    # Windows' SO_REUSEADDR permits two listeners with unrelated in-memory rounds on one port.
    allow_reuse_address = os.name != 'nt'
    request_queue_size = 128  # Headset pose bursts must not crowd out phone polls.

    def server_bind(self):
        if os.name == 'nt' and hasattr(socket, 'SO_EXCLUSIVEADDRUSE'):
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()


class Handler(BaseHTTPRequestHandler):
    server_version = 'EllicBoss/1.0'

    def log_message(self, fmt, *args):
        pass

    def _send(self, code, body, ctype='application/json; charset=utf-8', extra=None):
        if isinstance(body, str):
            body = body.encode('utf-8')
        self.send_response(code)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        if extra:
            for k, v in extra.items():
                self.send_header(k, v)
        self.end_headers()
        try:
            self.wfile.write(body)
        except Exception:
            pass

    def _json(self, obj, code=200):
        self._send(code, json.dumps(obj, ensure_ascii=False), 'application/json; charset=utf-8')

    def _read_json(self):
        try:
            ln = int(self.headers.get('Content-Length') or 0)
            if ln > 4_000_000:
                return None
            raw = self.rfile.read(ln) if ln > 0 else b'{}'
            return json.loads(raw.decode('utf-8'))
        except Exception:
            return None

    def _op_allowed(self):
        """Панель оператора, экран зала и симулятор пилота доступны только с ПК сервера (localhost)."""
        if ALLOW_REMOTE_OP:
            return True
        host = (self.client_address or ('',))[0]
        return host in ('127.0.0.1', '::1', '::ffff:127.0.0.1')

    def _op_denied(self):
        msg = ('Панель оператора и симулятор пилота доступны только на ПК сервера (localhost). '
               'Для второго экрана запустите сервер с флагом --allow-remote-op.')
        if self.path.startswith('/api/'):
            return self._json({'ok': False, 'error': msg}, 403)
        return self._send(403, msg.encode('utf-8'), 'text/plain; charset=utf-8')

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        qs = urllib.parse.parse_qs(parsed.query)
        if path == '/favicon.ico':
            return self._send(204, b'', 'image/x-icon')
        if path == '/':
            self.send_response(302); self.send_header('Location', '/play'); self.end_headers(); return
        if path in ('/play', '/index.html'):
            return self._serve_file('play.html', inject=True)
        if path == '/hall':
            if not self._op_allowed():
                return self._op_denied()
            return self._serve_file('hall.html', inject=True)
        if path == '/pilot':
            if not self._op_allowed():
                return self._op_denied()
            return self._serve_file('pilot.html', inject=True)
        if path.startswith('/static/'):
            return self._serve_file(os.path.basename(path), inject=False)
        if path == '/qr.svg':
            text = (qs.get('d') or [''])[0]
            if not text or len(text) > 512:
                return self._send(400, b'bad qr payload', 'text/plain; charset=utf-8')
            data = qr_svg(text)
            return self._send(200, data, 'image/svg+xml')
        if path.startswith('/avatar/'):
            pid = path[len('/avatar/'):]
            data = STATE['custom_avatars'].get(pid)
            if not data:
                try:
                    with open(os.path.join(UPLOADS, os.path.basename(pid) + '.png'), 'rb') as f:
                        data = f.read()
                except Exception:
                    data = None
            if not data:
                return self._send(404, b'not found', 'text/plain')
            return self._send(200, data, 'image/png')
        if path == '/api/hall':
            if not self._op_allowed():
                return self._op_denied()
            with STATE['lock']:
                st = building_state(None, op=True)
            return self._json({'ok': True, 'state': st})
        if path == '/api/poll':
            pid = (qs.get('pid') or [''])[0]
            with STATE['lock']:
                p = find_profile(pid)
                if not p:
                    return self._json({'ok': False, 'error': 'profile_not_found'}, 404)
                p['last_seen'] = now_t()
                st = building_state(pid, op=False)
            return self._json({'ok': True, 'state': st})
        if path == '/api/sim_stream':
            # Долгоживущий поток присутствия симулятора пилота: пока вкладка /pilot открыта,
            # соединение держит sim_connected=true, даже если браузер усыпил таймеры вкладки.
            if not self._op_allowed():
                return self._op_denied()
            self.send_response(200)
            self.send_header('Content-Type', 'text/event-stream; charset=utf-8')
            self.send_header('Cache-Control', 'no-cache')
            self.send_header('Connection', 'close')
            self.end_headers()
            with STATE['lock']:
                sim = STATE['sim']
                sim['streams'] = int(sim.get('streams', 0)) + 1
                sim['connected'] = True
            try:
                self.wfile.write(b': connected\n\n')
                self.wfile.flush()
                while True:
                    time.sleep(1.5)
                    self.wfile.write(b': ping\n\n')
                    self.wfile.flush()
            except Exception:
                pass
            finally:
                with STATE['lock']:
                    sim = STATE['sim']
                    sim['streams'] = max(0, int(sim.get('streams', 0)) - 1)
                    if sim['streams'] == 0:
                        sim['last_cmd'] = 0.0
            return
        if path == '/api/sim_state':
            # для страницы симулятора пилота (только состояние арены)
            if not self._op_allowed():
                return self._op_denied()
            with STATE['lock']:
                st = building_state(None, op=True)
            return self._json({'ok': True, 'state': {'phase': st['phase'], 'combat': st['combat'],
                                                     'map': st['map'], 'round': st['round'], 'meta': st['meta'],
                                                     'shots': st['shots'],
                                                     'sim_connected': st['op']['sim_connected'],
                                                     'sim_enabled': st['op']['sim_enabled'],
                                                     'sim_source': st['op'].get('sim_source', 'sim')}})
        return self._send(404, b'not found', 'text/plain')

    def do_POST(self):
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        data = self._read_json()
        if data is None:
            return self._json({'ok': False, 'error': 'bad json'}, 400)
        if path == '/api/join':
            with STATE['lock']:
                pid = data.get('pid')
                p = find_profile(pid) if pid else None
                if not p:
                    p = make_profile(pid=None)
                p['last_seen'] = now_t()
                if data.get('name') and not p.get('name'):
                    p['name'] = str(data['name'])[:18]
                st = building_state(p['id'], op=False)
                prof = profile_public(p)
            return self._json({'ok': True, 'pid': prof['id'], 'profile': prof, 'state': st})
        if path == '/api/action':
            pid = data.get('pid')
            with STATE['lock']:
                ok, err = player_action(pid, data)
                st = building_state(pid, op=False) if ok or True else None
            return self._json({'ok': ok, 'error': err, 'state': st})
        if path == '/api/pilot/pose':
            # Мост из Unreal (AEllicBossGameMode): абсолютная поза пилота в координатах сетки 32x24.
            if not self._op_allowed():
                return self._op_denied()
            try:
                px = float(data.get('x')); py = float(data.get('y')); yaw = float(data.get('yaw', 0.0))
                if not (math.isfinite(px) and math.isfinite(py) and math.isfinite(yaw)):
                    raise ValueError('nan')
            except Exception:
                return self._json({'ok': False, 'error': 'bad pose'}, 400)
            bounds = None
            if 'body_bounds' in data:
                try:
                    bounds = [float(v) for v in data['body_bounds']]
                    x0, y0, x1, y1 = bounds
                    if (not all(math.isfinite(v) for v in bounds)
                            or not (0.01 <= x1 - x0 <= 4.0 and 0.01 <= y1 - y0 <= 4.0)
                            or max(abs(x0 - px), abs(x1 - px), abs(y0 - py), abs(y1 - py)) > 3.0):
                        raise ValueError('bad bounds')
                except Exception:
                    return self._json({'ok': False, 'error': 'bad body bounds'}, 400)
            with STATE['lock']:
                if data.get('headset_id'):
                    try:
                        m = headset_pose(data, bounds)
                    except (ValueError, TypeError) as exc:
                        return self._json({'ok': False, 'error': str(exc)}, 400)
                    return self._json({'ok': True, 'phase': STATE['phase'], 'machine_id': m['id'], 'name': m['name']})
                sim = STATE['sim']
                tnow = now_t()
                sim['source'] = 'unreal'
                sim['pose_x'] = px; sim['pose_y'] = py; sim['pose_yaw'] = yaw
                sim['pose_ts'] = tnow; sim['last_cmd'] = tnow
                sim['body_bounds'] = bounds
                sim['connected'] = True
                sim['fire'] = bool(data.get('fire', False))
                sim['forward'] = 0.0; sim['turn'] = 0.0
                cur = STATE['phase']
            return self._json({'ok': True, 'phase': cur})
        if path == '/api/pilot/shot':
            # Снаряд-«шарик» мехбота из Unreal (VRPawn ServerFire) долетел до цели/пола:
            # списываем патрон пилота в HTML, добавляем трассу и событие попадания.
            if not self._op_allowed():
                return self._op_denied()
            with STATE['lock']:
                ok, err, res = pilot_shot(data)
            if not ok:
                return self._json({'ok': False, 'error': err}, 409)
            out = {'ok': True}
            out.update(res or {})
            return self._json(out)
        if path == '/api/unreal/control':
            # Нативные кнопки ПК-хоста. Не разрешаем браузерные/удалённые запросы.
            if self.client_address[0] not in ('127.0.0.1', '::1', '::ffff:127.0.0.1') or self.headers.get('Origin'):
                return self._op_denied()
            if data.get('type') not in ('start', 'restart_round', 'back_to_lobby', 'abort'):
                return self._json({'ok': False, 'error': 'unsupported control'}, 400)
            with STATE['lock']:
                ok, err = operator_action(data)
            return self._json({'ok': ok, 'error': err})
        if path == '/api/op':
            if not self._op_allowed():
                return self._op_denied()
            if not OP_KEY or data.get('key') != OP_KEY:
                return self._json({'ok': False, 'error': 'forbidden'}, 403)
            with STATE['lock']:
                ok, err = operator_action(data)
                st = building_state(None, op=True)
            return self._json({'ok': ok, 'error': err, 'state': st})
        if path == '/api/op_state':
            if not self._op_allowed():
                return self._op_denied()
            if not OP_KEY or data.get('key') != OP_KEY:
                return self._json({'ok': False, 'error': 'forbidden'}, 403)
            with STATE['lock']:
                st = building_state(None, op=True)
            return self._json({'ok': True, 'state': st})
        return self._send(404, b'not found', 'text/plain')

    def _serve_file(self, name, inject=False):
        safe = os.path.basename(name)
        p = os.path.join(WEB, safe)
        if not os.path.isfile(p):
            return self._send(404, b'not found', 'text/plain')
        with open(p, 'rb') as f:
            data = f.read()
        ctype = 'text/html; charset=utf-8'
        if safe.endswith('.css'): ctype = 'text/css; charset=utf-8'
        elif safe.endswith('.js'): ctype = 'application/javascript; charset=utf-8'
        elif safe.endswith('.svg'): ctype = 'image/svg+xml'
        if inject:
            s = data.decode('utf-8').replace('"__OP_KEY__"', json.dumps(OP_KEY))
            data = s.encode('utf-8')
        return self._send(200, data, ctype)

def main():
    global OP_KEY, PORT, PRIMARY_IP, ALLOW_REMOTE_OP
    ap = argparse.ArgumentParser()
    ap.add_argument('--port', type=int, default=int(os.environ.get('BOSS_PORT', '8080')))
    ap.add_argument('--host', default='0.0.0.0')
    ap.add_argument('--wifi-ssid', default=None)
    ap.add_argument('--wifi-password', default=None)
    ap.add_argument('--wifi-security', default=None, choices=['WPA', 'WEP', 'nopass'])
    ap.add_argument('--address', default=None)
    ap.add_argument('--allow-remote-op', action='store_true',
                    help='разрешить /hall, /pilot и /api/op не только с localhost (например, для второго экрана зала)')
    ap.add_argument('--open-browser', action='store_true', help='открыть экран зала в браузере после запуска')
    args = ap.parse_args()
    PORT = args.port
    ALLOW_REMOTE_OP = bool(args.allow_remote_op)
    # Bind before saving config or starting workers: a duplicate launch must not change a live event.
    try:
        srv = BossHTTPServer((args.host, args.port), Handler)
    except OSError as exc:
        print('BossMode: cannot listen on port %d: %s' % (args.port, exc))
        return
    PRIMARY_IP = primary_ip()
    OP_KEY = base64.urlsafe_b64encode(os.urandom(18)).decode().rstrip('=')
    cfg = STATE['config']
    if args.wifi_ssid is not None: cfg['wifi_ssid'] = args.wifi_ssid
    if args.wifi_password is not None: cfg['wifi_password'] = args.wifi_password
    if args.wifi_security is not None: cfg['wifi_security'] = args.wifi_security
    if args.address is not None: cfg['advertise_address'] = args.address
    STATE['config'] = coerce_config(cfg)
    save_config()
    STATE['machines'] = [new_machine()]
    threading.Thread(target=loop_worker, daemon=True).start()
    if hotspot_supported():
        threading.Thread(target=lambda: hotspot_command('status'), daemon=True).start()
    srv.daemon_threads = True
    addr = current_address()
    print('=' * 64)
    print('ELLIC. Босс против зала — локальный сервер запущен')
    print('  Экран зала и панель оператора: http://127.0.0.1:%d/hall' % PORT)
    print('  Симулятор пилота (ПК):          http://127.0.0.1:%d/pilot' % PORT)
    print('  Для телефонов (QR):              http://%s:%d/play' % (addr, PORT))
    print('  Wi-Fi для QR: %s (%s)' % (cfg['wifi_ssid'], cfg['wifi_security']))
    print('=' * 64)
    if addr.startswith('127.'):
        print('  ВНИМАНИЕ: не найден сетевой адрес ПК — QR содержит localhost и не откроется на телефоне.')
        print('  Подключите ПК к Wi-Fi/локальной сети или укажите адрес в панели оператора.')
    if args.open_browser:
        def _open_hall():
            time.sleep(0.8)
            try:
                import webbrowser
                webbrowser.open('http://127.0.0.1:%d/hall' % PORT)
            except Exception:
                pass
        threading.Thread(target=_open_hall, daemon=True).start()
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass

if __name__ == '__main__':
    main()
