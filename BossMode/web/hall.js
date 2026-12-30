(function () {
  'use strict';
  const B = window.Boss, $ = id => document.getElementById(id);
  let state = null, pollBusy = false, opKey = window.OP_KEY || '';
  let opBuilt = false, pollTimer = null, lastQRKey = '';
  let historyViewRound = null;
  let opMsgText = '', opMsgUntil = 0;
  let cache = {};
  let canvas, ctx, rafRun = false;
  let cfgTimers = {};
  let hallBossVis = null;

  const MATCH_FIELDS = [
    ['mode', 'Вариант боя', 'select', [['timed', 'На время'], ['to_win', 'До победы']]],
    ['round_seconds', 'Длительность раунда, с', 'number'],
    ['crew_goal_override', 'Цель экипажа вручную (0 = авто)', 'number'],
  ];
  const BALANCE_FIELDS = [
    ['armor_per_hunter', 'Броня на пешего стрелка'],
    ['hull_base', 'Прочность ELLIC на пешего стрелка'],
    ['hull_turret_penalty', 'Поправка за турель'],
    ['hull_min_per_hunter', 'Минимум корпуса на пешего стрелка'],
    ['crew_goal_per_hunter', 'Цель ELLIC на пешего стрелка'],
    ['hunter_hp', 'Здоровье пешего стрелка'],
    ['hunter_ammo_start', 'Патроны пешего стрелка на старте'],
    ['hunter_ammo_max', 'Магазин пешего стрелка'],
    ['crew_ammo_start', 'Патроны орудия на старте'],
    ['crew_ammo_max', 'Вместимость магазина орудия'],
    ['fire_interval', 'Интервал между выстрелами, с'],
    ['hunter_respawn', 'Возрождение пешего стрелка, с'],
    ['hunter_protect', 'Защита после возрождения, с'],
    ['pickup_cooldown', 'Перезарядка точки подбора, с'],
    ['box_cooldown', 'Перезарядка коробки для орудия, с'],
    ['box_ammo', 'Патронов за коробку (наезд / попадание)'],
    ['armor_regen_delay', 'Задержка регенерации брони, с'],
    ['armor_regen_rate', 'Регенерация брони в секунду'],
    ['boss_speed', 'Скорость ELLIC, м/с'],
    ['boss_turn_speed', 'Поворот ELLIC, °/с'],
    ['hunter_speed', 'Скорость пешего стрелка, м/с'],
    ['hunter_turn_speed', 'Поворот пешего стрелка, °/с'],
    ['turret_count', 'Число турелей на ELLIC'],
    ['move_window', 'Окно подтверждения движения, с'],
    ['move_threshold', 'Порог движения корпуса, м'],
  ];

  async function opAction(body) {
    try {
      const payload = Object.assign({ key: opKey }, body);
      const r = await B.postJSON('/api/op', payload);
      if (r.state) { state = r.state; renderAll(); }
      if (!r.ok) showOpMsg(r.error || 'Ошибка действия', true);
      return r;
    } catch (e) { showOpMsg('Нет связи с сервером', true); return { ok: false }; }
  }
  function showOpMsg(text, isErr) {
    opMsgText = text; opMsgUntil = Date.now() + 4500;
    const el = $('opMsg');
    if (el) { el.textContent = text; el.className = 'msg' + (isErr ? '' : ' ok'); el.classList.remove('hidden'); }
  }
  function setHTML(id, html) {
    if (cache[id] === html) return;
    cache[id] = html;
    const el = $(id); if (el) el.innerHTML = html;
  }
  function myName(p) { return p ? `${p.name}${p.num ? ' #' + p.num : ''}` : '—'; }
  function playerById(id) { return (state.players || []).find(p => p.id === id) || null; }
  function previewState() {
    const op = state.op; return op ? op.preview : { P: 0, T: 0, armor: 0, hull: 0, total: 0, goal: 0 };
  }

  // ---------------------------------------------------------------- boot/poll
  function schedule(ms) { clearTimeout(pollTimer); pollTimer = setTimeout(poll, ms); }
  async function poll() {
    if (pollBusy) return;
    pollBusy = true;
    try {
      const r = await B.getJSON('/api/hall');
      if (r.ok) { state = r.state; if (!opBuilt) buildOpUI(); renderAll(); }
    } catch (e) { $('hallTitle').textContent = 'Нет связи с сервером…'; }
    pollBusy = false;
    schedule(state && (state.phase === 'playing' || state.phase === 'paused') ? 100 : 220);
  }
  function renderAll() {
    if (!state) return;
    renderHeader();
    renderMain();
    renderOpDynamic();
    if (!rafRun) { rafRun = true; requestAnimationFrame(frame); }
    const el = $('opMsg');
    if (el) { if (opMsgText && Date.now() > opMsgUntil) el.classList.add('hidden'); }
  }

  // ---------------------------------------------------------------- header
  function renderHeader() {
    const op = state.op; if (!op) return;
    const net = op.network, cfg = op.config;
    const key = net.wifi_qr_url + '|' + net.game_qr_url;
    if (key !== lastQRKey) {
      lastQRKey = key;
      $('qrWifi').src = net.wifi_qr_url; $('qrGame').src = net.game_qr_url;
    }
    $('wifiText').textContent = `Сеть: ${cfg.wifi_ssid} (${cfg.wifi_security === 'nopass' ? 'без пароля' : cfg.wifi_security})`;
    $('wifiPass').textContent = cfg.wifi_security === 'nopass' ? 'Пароль не требуется' : `Пароль: ${cfg.wifi_password}`;
    $('gameUrlText').textContent = net.game_url;
    const ph = state.phase;
    let title = 'Лобби: набор игроков';
    if (ph === 'countdown') title = `Отсчёт: ${Math.ceil(state.countdown || 0)}…`;
    else if (ph === 'playing') title = `Бой · раунд ${state.round}`;
    else if (ph === 'paused') title = `Пауза · раунд ${state.round}`;
    else if (ph === 'results') title = `Раунд ${state.round} завершён`;
    $('hallTitle').textContent = title;
    const connected = (state.players || []).filter(p => p.online).length;
    const headsets = (state.machines || []).filter(m => m.headset_number && m.connected).length;
    $('hallSub').textContent = `Телефонов: ${connected} · Шлемов: ${headsets} · ${B.modeLabel(state.game_mode)}` + (state.phase === 'paused' && state.pause_reason ? ` · ПАУЗА: ${state.pause_reason}` : '');
    const hn = $('hallNotice');
    const loopback = /^(127\.|localhost$|0\.0\.0\.0$)/.test(op.network.address || '');
    if (loopback) {
      hn.textContent = 'QR содержит localhost и не откроется на телефоне: подключите ПК к Wi-Fi/локальной сети и выберите сетевой адрес ПК в панели справа.';
      hn.classList.remove('hidden');
    } else if (state.notice) { hn.textContent = state.notice; hn.classList.remove('hidden'); }
    else hn.classList.add('hidden');
  }

  // ---------------------------------------------------------------- main area
  function renderMain() {
    const ph = state.phase;
    const lobby = $('lobbyArea'), battle = $('battleArea'), overlay = $('resultsOverlay');
    const showLobby = (ph === 'lobby' || ph === 'countdown');
    const showBattle = (ph === 'playing' || ph === 'paused' || ph === 'results');
    lobby.style.display = showLobby ? 'block' : 'none';
    battle.classList.toggle('active', showBattle);
    if (showLobby) renderLobbyHall();
    if (showBattle) renderBattleHud();
    let res = null;
    if (historyViewRound != null && state.op && state.op.history) res = state.op.history.find(r => r.round === historyViewRound);
    else if (ph === 'results') res = state.results;
    if (res) {
      if (!overlay.classList.contains('active')) { const hm = $('hallMain'); if (hm) hm.scrollTop = 0; }
      renderResultsOverlay(res, res !== state.results);
      overlay.classList.add('active');
    } else overlay.classList.remove('active');
  }
  function renderLobbyHall() {
    const op = state.op, prev = previewState(), mech = state.machines || [];
    const unassigned = (state.players || []).filter(p => p.online && !p.role);
    const hunters = (state.players || []).filter(p => p.online && p.role && p.role.type === 'hunter');
    let html = '';
    if (state.phase === 'countdown') {
      html += `<div class="card" style="text-align:center;margin-bottom:12px;border-color:#facc15"><div class="small muted">Отсчёт до старта · раунд ${state.round + 1} · ${B.modeLabel(state.game_mode)}</div><div class="statBig" style="font-size:56px;color:#facc15">${Math.max(1, Math.ceil(state.countdown || 1))}</div></div>`;
    }
    html += `<div class="hallGrid">`;
    // Сервер
    html += `<div class="machineCard"><h2>Сервер: ПК + Unreal</h2>
      <div class="small muted">BossMode/server.py и карта Unreal работают на ПК; телефоны и шлем — только клиенты</div>
      <div class="small">Сеть: <b>${B.esc(op.config.wifi_ssid)}</b> (${B.esc(op.config.wifi_security)})</div>
      <div class="small">Адрес страницы: <b>${B.esc(op.network.game_url)}</b></div>
      <div class="small">Шлемы: ${(state.machines || []).filter(m => m.headset_number).map(m => `<span class="chip ${m.connected ? 'crew' : 'hunters'}">№ ${m.headset_number} → ${B.esc(m.name)} · ${m.connected ? 'на связи' : 'нет связи'}</span>`).join(' ') || 'ждём подключение по Y слева'}</div>
      <div class="small" style="margin-top:4px">Пеших стрелков: <b>${prev.P}</b> · Занятых турелей: <b>${prev.T}</b></div>
      <div class="small">Броня: <b>${prev.armor}</b> · Корпус: <b>${prev.hull}</b> · Всего: <b>${prev.total}</b> · Цель экипажа: <b>${prev.goal}</b></div>
      <div class="small muted" style="margin-top:4px">${B.modeLabel(state.game_mode)} · ${state.game_mode === 'timed' ? 'длительность ' + Math.round(op.config.round_seconds) + ' с' : 'до победы'}</div>
    </div>`;
    // Машины
    for (const m of mech) {
      const pr = m.preview || { armor: 0, hull: 0, total: 0, goal: 0 };
      html += `<div class="machineCard"><h2>${B.esc(m.name)} ${m.connected ? '' : '(отключена)'}</h2>`;
      const pil = m.pilot;
      html += `<div class="crewRow">${pil ? B.avatarHTML(pil, 'crew', '', state.meta) : '<span class="av crew">👤</span>'}<div class="grow"><b>${pil ? B.esc(pil.name) : 'Пилот не назначен'}</b><div class="small muted">Пилот ${pil ? (pil.online ? '· на связи' : '· не на связи') : ''}</div></div></div>`;
      for (const t of m.turrets) {
        const p = t.player;
        html += `<div class="crewRow">${p ? B.avatarHTML(p, 'crew', '', state.meta) : '<span class="av crew">🎯</span>'}<div class="grow"><b>${p ? B.esc(myName(p)) : 'Свободно'}</b><div class="small muted">${B.esc(t.name)}</div></div></div>`;
      }
      if (pr) html += `<div class="small" style="margin-top:6px">Броня <b>${pr.armor}</b> · Корпус <b>${pr.hull}</b> · Всего <b>${pr.total}</b> · Цель <b>${pr.goal}</b></div>`;
      html += `</div>`;
    }
    // Подключились без роли
    html += `<div class="machineCard"><h2>Подключились (без роли): ${unassigned.length}</h2>`;
    if (!unassigned.length) html += `<div class="small muted">Все подключённые уже выбрали роль.</div>`;
    for (const p of unassigned) html += `<span class="hunterChip">${B.avatarHTML(p, null, 'sm', state.meta)}<b>${B.esc(myName(p))}</b></span>`;
    html += `</div>`;
    // Охотники
    html += `<div class="machineCard"><h2>Пешие стрелки: ${hunters.length}</h2>`;
    if (!hunters.length) html += `<div class="small muted">Нужен хотя бы один пеший стрелок.</div>`;
    for (const p of hunters) html += `<span class="hunterChip">${B.avatarHTML(p, 'hunters', 'sm', state.meta)}<b>${B.esc(myName(p))}</b></span>`;
    html += `</div>`;
    html += `</div>`;
    setHTML('lobbyArea', html);
  }
  function renderBattleHud() {
    const c = state.combat; if (!c) return;
    const mode = c.mode || state.game_mode, goal = c.goal || 0;
    let top = '';
    if (mode === 'timed') top += `<div class="battleStat"><div class="k">Осталось времени</div><div class="v">${B.fmtTime(c.time_left)}</div></div>`;
    else top += `<div class="battleStat"><div class="k">Цель экипажа по урону</div><div class="v">${c.crew_score} / ${goal}</div></div>`;
    top += `<div class="battleStat" style="border-color:#38bdf8"><div class="k team-crew">Урон экипажа</div><div class="v team-crew">${c.crew_score}</div></div>`;
    top += `<div class="battleStat" style="border-color:#fb923c"><div class="k team-hunters">Урон пеших стрелков</div><div class="v team-hunters">${c.hunter_score}</div></div>`;
    for (const m of (c.machines || [c.machine])) {
    top += `<div class="battleStat" style="min-width:210px"><div class="k">${B.esc(m.name)} · шлем № ${m.headset_number || '—'}</div><div class="k">Броня</div><div class="hpbar"><i style="width:${Math.max(0, m.armor / Math.max(1, m.max_armor) * 100)}%;background:#38bdf8"></i></div><div class="small">${m.armor} / ${m.max_armor}</div><div class="k" style="margin-top:4px">Корпус</div><div class="hpbar"><i style="width:${Math.max(0, m.hull / Math.max(1, m.max_hull) * 100)}%;background:#f59e0b"></i></div><div class="small">${m.hull} / ${m.max_hull}</div></div>`;
    top += `<div class="battleStat"><div class="k">ELLIC</div><div class="v" style="font-size:18px">${m.moving ? 'едет' : 'стоит'}</div><div class="small muted">${B.esc(m.pilot ? myName(m.pilot) : '—')}</div></div>`;
    // турели
    let tt = `<div class="battleStat"><div class="k">Орудия</div><div class="small">Основное: ${m.pilot_mag}/${m.pilot_max_mag}</div>`;
    for (const t of (m.turrets || [])) {
      const p = t.profile;
      tt += `<div class="small">${p ? B.avatarHTML(p, 'crew', 'sm', state.meta) + ' ' + B.esc(myName(p)) : 'Свободно'} · Турель ${t.seat + 1}: ${t.active !== false && p ? t.mag + '/' + t.max_mag : '—'}</div>`;
    }
    tt += `</div>`;
    top += tt;
    }
    const alive = (c.hunters || []).filter(h => h.alive && !h.inactive).length;
    top += `<div class="battleStat"><div class="k">Пешие стрелки</div><div class="v" style="font-size:18px">${alive} / ${(c.hunters || []).length} живы</div></div>`;
    setHTML('battleTop', top);
    // лента событий
    const evs = (state.events || []).slice(-7).reverse();
    setHTML('hallFeed', evs.map(e => `<div style="padding:2px 0"><span class="muted">${new Date(e.t * 1000).toLocaleTimeString('ru-RU')}</span> <span class="${e.team ? 'team-' + e.team : ''}">${B.esc(e.text)}</span></div>`).join('') || '<span class="muted">Событий пока нет</span>');
    // алерт пауза/броня
    const alertEl = $('hallAlert');
    const now = state.now;
    const alertEv = (state.events || []).find(e => e.kind === 'alert' && now - e.t < 3.0);
    if (state.phase === 'paused') { alertEl.textContent = 'ПАУЗА: ' + (state.pause_reason || ''); alertEl.style.display = 'block'; }
    else if (alertEv) { alertEl.textContent = 'БРОНЯ ПРОБИТА!'; alertEl.style.display = 'block'; }
    else alertEl.style.display = 'none';
  }
  function renderResultsOverlay(res, fromHistory) {
    const rows = (res.ranking || []).map(r => `<tr class="${r.rank <= 3 ? 'prize' : ''}">
      <td>${r.rank}</td><td>${B.avatarHTML(r, r.team, 'sm', state.meta)}</td>
      <td><b>${B.esc(r.name)} #${r.num}</b></td><td class="team-${r.team}">${B.esc(r.role)}</td><td class="dmg"><b>${r.damage}</b></td></tr>`).join('');
    const np = state.next_pilot;
    const html = `<div class="resWrap">
      <div class="row" style="justify-content:space-between">
        <div class="resTitle">${B.winnerLabel(res.winner)}</div>
        ${fromHistory ? `<button id="closeHistory" class="ghost">Закрыть просмотр</button>` : ''}
      </div>
      <div class="resReason">Раунд ${res.round} · ${B.esc(res.reason)}</div>
      <div class="resScore"><span class="team-crew">ELLIC: ${res.crew_score}</span> &nbsp;—&nbsp; <span class="team-hunters">Пешие стрелки: ${res.hunters_score}</span></div>
      ${!fromHistory ? '<div class="opBtnRow"><button data-result-action="restart_round" class="primary">▶ НОВЫЙ РАУНД — тот же состав</button><button data-result-action="back_to_lobby" class="blue">← На начальный экран / изменить состав</button></div><div class="small muted">Новый раунд начнётся с отсчёта 3-2-1. Перезапуск приложения не нужен.</div>' : ''}
      <div class="card"><table class="resTable"><tr><th>Место</th><th>Аватар</th><th>Позывной</th><th>Роль</th><th style="text-align:right">Урон</th></tr>${rows}</table></div>
      <div class="card"><div class="small muted">Следующий пилот</div>${np ? `<div class="row" style="margin-top:6px">${B.avatarHTML(np, 'crew', '', state.meta)}<b style="font-size:18px">${B.esc(myName(np))}</b><span class="small muted">ожидает подтверждения оператора</span></div>` : '<div class="muted">Оператор выберет пилота в панели справа</div>'}</div>
    </div>`;
    const ov = $('resultsOverlay');
    if (cache['results'] !== html) {
      cache['results'] = html; ov.innerHTML = html;
      const btn = $('closeHistory'); if (btn) btn.addEventListener('click', () => { historyViewRound = null; renderAll(); });
      ov.querySelectorAll('[data-result-action]').forEach(el => el.addEventListener('click', () => opAction({ type: el.dataset.resultAction })));
    }
  }
  function esc(s) { return B.esc(s); }

  // ---------------------------------------------------------------- operator panel
  function buildOpUI() {
    const op = state.op;
    const cfgHtml = (list) => list.map(([k, label, type, opts]) => {
      if (type === 'select') return `<label>${B.esc(label)} <select data-cfg="${k}" data-type="string">${opts.map(o => `<option value="${o[0]}">${B.esc(o[1])}</option>`).join('')}</select></label>`;
      return `<label>${B.esc(label)} <input data-cfg="${k}" data-type="number" type="number" step="any" style="width:82px"></label>`;
    }).join('');
    $('opDynamic').innerHTML = `
      <div class="opSection"><h3>УПРАВЛЕНИЕ РАУНДОМ</h3>
        <div class="opBtnRow"><button id="opNewRound" class="primary">▶ НОВЫЙ РАУНД</button><button id="opHome" class="blue">← Начальный экран / состав</button></div>
        <div class="small muted">После окончания: «Новый раунд» — играть тем же составом; «Начальный экран» — изменить роли. Приложение закрывать не нужно.</div>
      </div>
      <div class="opSection"><h3>СЕТЬ И QR</h3>
        <label>Сетевой адрес ПК <select id="cfgAddress"></select></label>
        <label>Wi-Fi сеть <input id="cfgWifiSsid" style="width:150px"></label>
        <label>Пароль <input id="cfgWifiPass" style="width:150px"></label>
        <label>Защита <select id="cfgWifiSec"><option>WPA</option><option>WEP</option><option value="nopass">nopass</option></select></label>
        <div class="small muted" id="opNetInfo"></div>
        <div class="opBtnRow">
          <button id="opHotspotStart" class="primary">Создать сеть на ПК</button>
          <button id="opHotspotStop" class="warn">Остановить сеть ПК</button>
          <button id="opNetRefresh" class="blue">Обновить адрес/QR</button>
        </div>
        <div class="small" id="opHotspotInfo"></div>
        <div class="small muted">HTML сам Wi-Fi не создаёт: кнопка «Создать сеть на ПК» включает точку доступа Windows с SSID и паролем из полей выше (пароль 8–63 символа). Если ПК не раздаёт — включите точку доступа на телефоне, подключите к ней ПК, впишите SSID и пароль телефона в поля Wi-Fi и нажмите «Обновить адрес/QR».</div>
        <div class="opBtnRow"><button id="opCheckPage" class="blue">Проверить страницу</button><span id="opPageCheck" class="small muted"></span></div>
        <div class="small muted">Порт меняется только при запуске: <code>server.py --port N</code></div>
      </div>
      <div class="opSection"><h3>БОЙ И РАУНД</h3>
        <div id="opPhaseLine" class="small" style="margin-bottom:6px"></div>
        <div class="opBtnRow">
          <button id="opStart" class="primary">СТАРТ (отсчёт 3-2-1)</button>
          <button id="opPause" class="warn">Пауза</button>
          <button id="opResume" class="primary">Продолжить</button>
          <button id="opAbort" class="ghost">Прервать без победы</button>
        </div>
        <div class="row" style="margin-top:8px">
          <a href="/pilot" target="_blank"><button type="button" class="blue">ПК-симулятор пилота (резерв)</button></a>
          <span id="opSimStatus" class="small"></span>
        </div>
        <div class="small muted" style="margin-top:4px">Старт: нужен пилот на связи (vrPrototype Unreal или ПК-симулятор) и минимум 1 пеший стрелок. В Unreal откройте карту BossArena — мост подключится сам.</div>
        <div style="margin-top:8px">${cfgHtml(MATCH_FIELDS)}</div>
      </div>
      <div class="opSection"><h3>НАБОР, МАШИНЫ И РОЛИ</h3>
        <label>Набор ролей открыт <input id="opRolesOpen" type="checkbox"></label>
        <div class="row" style="margin:4px 0"><button id="opAddMachine" class="ghost">+ Добавить ELLIC</button><span class="small muted">Бой v1 — на первой машине с пилотом; остальные карточки — для списка машин</span></div>
        <div id="opPreview" class="small" style="color:#fde68a;margin:4px 0"></div>
        <div id="opMachines"></div>
        <div id="opPlayers" style="margin-top:8px"></div>
        <div class="opBtnRow">
          <button id="opClearCustom" class="ghost">Снять все свои фото</button>
          <button id="opFinishEvent" class="danger">Завершить мероприятие</button>
        </div>
      </div>
      <div class="opSection"><h3>ПОСЛЕ РАУНДА / ПЕРЕСАДКА</h3>
        <div id="opNextPilot"></div>
        <div class="opBtnRow">
          <button id="opConfirmPilot" class="primary">Подтвердить пилота</button>
          <button id="opSkipPilot" class="ghost">Пропустить</button>
          <button id="opBestQueue" class="ghost">Лучший из очереди</button>
          <button id="opQueueMode" class="ghost">По очереди</button>
          <button id="opBackLobby" class="ghost">Вернуться в лобби</button>
        </div>
        <div class="small muted" id="opQueueInfo" style="margin-top:4px"></div>
        <label style="margin-top:6px">Таблица завершённого раунда <select id="opHistory"></select></label>
      </div>
      <div class="opSection"><h3>ПАРАМЕТРЫ БАЛАНСА (со след. раунда)</h3>
        <div class="opGrid" id="opConfigBalance">${cfgHtml(BALANCE_FIELDS)}</div>
        <div class="opBtnRow"><button id="opResetDefaults" class="ghost">Восстановить исходные значения</button></div>
        <label>Свои аватары разрешены <input id="cfgCustomAvatars" type="checkbox"></label>
        <label>Симулятор пилота разрешён <input id="cfgSimEnabled" type="checkbox"></label>
      </div>`;
    opBuilt = true;
    // значения конфига
    syncConfigInputs(true);
    // обработчики полей конфига
    const onCfgChange = (ev) => {
      const el = ev.target;
      if (!el || !el.dataset || !el.dataset.cfg) return;
      const key = el.dataset.cfg;
      const val = el.dataset.type === 'number' ? parseFloat(el.value) : el.value;
      if (el.dataset.type === 'number' && !isFinite(val)) return;
      clearTimeout(cfgTimers.t);
      cfgTimers.t = setTimeout(() => opAction({ type: 'set_config', config: { [key]: val } }), 250);
    };
    $('opDynamic').querySelectorAll('[data-cfg]').forEach(el => { el.addEventListener('change', onCfgChange); });
    // сеть
    const sendAddr = () => { const v = $('cfgAddress').value; opAction({ type: 'set_config', config: { advertise_address: v } }); };
    $('cfgAddress').addEventListener('change', sendAddr);
    $('cfgWifiSsid').addEventListener('change', () => opAction({ type: 'set_config', config: { wifi_ssid: $('cfgWifiSsid').value } }));
    $('cfgWifiPass').addEventListener('change', () => opAction({ type: 'set_config', config: { wifi_password: $('cfgWifiPass').value } }));
    $('cfgWifiSec').addEventListener('change', () => opAction({ type: 'set_config', config: { wifi_security: $('cfgWifiSec').value } }));
    $('opHotspotStart').addEventListener('click', () => opAction({ type: 'hotspot_start' }));
    $('opHotspotStop').addEventListener('click', () => opAction({ type: 'hotspot_stop' }));
    $('opNetRefresh').addEventListener('click', async () => { await opAction({ type: 'refresh_network' }); poll(); });
    $('opCheckPage').addEventListener('click', async () => {
      $('opPageCheck').textContent = 'Проверка…';
      try { const r = await fetch(state.op.network.game_url.replace(/\/play$/, '/play'), { cache: 'no-store' }); $('opPageCheck').textContent = r.ok ? 'OK: страница доступна по сетевому адресу' : ('HTTP ' + r.status); }
      catch (e) { $('opPageCheck').textContent = 'С этого ПК адрес не открылся (проверьте адрес/фаервол)'; }
    });
    // кнопки боя
    $('opStart').addEventListener('click', () => opAction({ type: 'start' }));
    $('opNewRound').addEventListener('click', () => opAction({ type: state.phase === 'results' ? 'restart_round' : 'start' }));
    $('opHome').addEventListener('click', () => opAction({ type: 'back_to_lobby' }));
    $('opPause').addEventListener('click', () => opAction({ type: 'pause', reason: 'Пауза оператора' }));
    $('opResume').addEventListener('click', () => opAction({ type: 'resume' }));
    $('opAbort').addEventListener('click', () => { if (confirm('Прервать бой без присуждения победы?')) opAction({ type: 'abort' }); });
    $('opRolesOpen').addEventListener('change', () => opAction({ type: 'set_roles_open', value: $('opRolesOpen').checked }));
    $('opAddMachine').addEventListener('click', () => opAction({ type: 'add_machine' }));
    $('opClearCustom').addEventListener('click', () => opAction({ type: 'clear_all_custom_avatars' }));
    $('opFinishEvent').addEventListener('click', () => { if (confirm('Завершить мероприятие? Будут очищены профили, загруженные фото, результаты и очередь.')) opAction({ type: 'finish_event' }); });
    $('opConfirmPilot').addEventListener('click', () => opAction({ type: 'confirm_next_pilot' }));
    $('opSkipPilot').addEventListener('click', () => opAction({ type: 'skip_next_pilot' }));
    $('opBestQueue').addEventListener('click', () => opAction({ type: 'choose_next_mode', mode: 'best' }));
    $('opQueueMode').addEventListener('click', () => opAction({ type: 'choose_next_mode', mode: 'queue' }));
    $('opBackLobby').addEventListener('click', () => opAction({ type: 'back_to_lobby' }));
    $('opResetDefaults').addEventListener('click', () => { if (confirm('Восстановить исходные параметры боя?')) opAction({ type: 'reset_defaults' }); });
    $('cfgCustomAvatars').addEventListener('change', () => opAction({ type: 'set_config', config: { custom_avatars_enabled: $('cfgCustomAvatars').checked } }));
    $('cfgSimEnabled').addEventListener('change', () => opAction({ type: 'set_config', config: { sim_pilot_enabled: $('cfgSimEnabled').checked } }));
    $('opHistory').addEventListener('change', () => { const v = $('opHistory').value; historyViewRound = v ? parseInt(v, 10) : null; renderAll(); });
    // делегированные обработчики динамических списков
    $('opDynamic').addEventListener('change', (ev) => {
      const el = ev.target; if (!el || !el.dataset) return;
      if (el.dataset.opRole !== undefined) {
        const pid = el.dataset.pid, val = el.value;
        if (val === 'none') opAction({ type: 'free_role', pid: pid });
        else if (val === 'hunter') opAction({ type: 'assign_role', pid: pid, role: 'hunter' });
        else if (val === 'pilot') opAction({ type: 'set_pilot', pid: pid });
        else if (val.startsWith('turret:')) { const parts = val.split(':'); opAction({ type: 'assign_role', pid: pid, role: 'turret', machine_id: parts[1], seat: parseInt(parts[2], 10) }); }
      } else if (el.dataset.opPilot !== undefined) {
        opAction({ type: 'set_pilot', machine_id: el.dataset.mid, pid: el.value });
      } else if (el.dataset.opSeat !== undefined) {
        const mid = el.dataset.mid, seat = parseInt(el.dataset.seat, 10), pid = el.value;
        if (!pid) { const occ = el.dataset.occ; if (occ) opAction({ type: 'free_role', pid: occ }); }
        else opAction({ type: 'assign_role', pid: pid, role: 'turret', machine_id: mid, seat: seat });
      }
    });
    $('opDynamic').addEventListener('click', (ev) => {
      const el = ev.target.closest('[data-op]'); if (!el) return;
      const typ = el.dataset.op;
      if (typ === 'remove_machine') { if (confirm('Удалить машину из списка?')) opAction({ type: 'remove_machine', id: el.dataset.id }); }
      else if (typ === 'clear_avatar') { opAction({ type: 'clear_custom_avatar', pid: el.dataset.pid }); }
    });
    // скрыть панель если clean
    if (location.search.indexOf('clean=1') >= 0) {
      $('opPanel').classList.add('hidden');
      $('opToggle').classList.add('hidden');
    }
  }
  function syncConfigInputs(force) {
    if (!state || !state.op) return;
    const op = state.op, cfg = op.config, net = op.network;
    // адрес
    const addrSel = $('cfgAddress');
    if (addrSel) {
      const cur = cfg.advertise_address || '';
      const opts = [['', 'Авто (' + net.primary_ip + ')']];
      for (const ip of (net.interfaces || [])) if (!opts.some(o => o[0] === ip)) opts.push([ip, ip]);
      if (cur && !opts.some(o => o[0] === cur)) opts.push([cur, cur + ' (текущий)']);
      const key = opts.map(o => o[0]).join('|');
      if (addrSel.dataset.opts !== key) { addrSel.dataset.opts = key; addrSel.innerHTML = opts.map(o => `<option value="${B.esc(o[0])}">${B.esc(o[1])}</option>`).join(''); }
      if (document.activeElement !== addrSel || force) addrSel.value = cur;
    }
    const setIf = (id, val) => { const el = $(id); if (el && (document.activeElement !== el || force)) el.value = val; };
    setIf('cfgWifiSsid', cfg.wifi_ssid); setIf('cfgWifiPass', cfg.wifi_password); setIf('cfgWifiSec', cfg.wifi_security);
    if (force) { $('cfgWifiSsid').value = cfg.wifi_ssid; $('cfgWifiPass').value = cfg.wifi_password; $('cfgWifiSec').value = cfg.wifi_security; }
    document.querySelectorAll('#opDynamic [data-cfg]').forEach(el => {
      const k = el.dataset.cfg;
      if (document.activeElement === el && !force) return;
      if (el.tagName === 'SELECT') el.value = cfg[k]; else el.value = cfg[k];
    });
    const cc = $('cfgCustomAvatars'), se = $('cfgSimEnabled'), ro = $('opRolesOpen');
    if (cc) cc.checked = !!cfg.custom_avatars_enabled;
    if (se) {
      se.checked = !!cfg.sim_pilot_enabled;
      const active = state.phase === 'countdown' || state.phase === 'playing' || state.phase === 'paused';
      se.disabled = active;
      se.title = active ? 'Симулятор пилота можно включить или выключить в лобби / между раундами' : '';
    }
    if (ro) ro.checked = !!state.roles_open;
    const ni = $('opNetInfo');
    if (ni) ni.innerHTML = `Текущий адрес: <b>${B.esc(net.address)}:${net.port}</b> · страница: <b>${B.esc(net.game_url)}</b>`;
    const hs = net.hotspot || {};
    const hsi = $('opHotspotInfo');
    if (hsi) {
      if (!hs.supported) {
        hsi.innerHTML = '<span class="chip hunters">Точка доступа на ПК недоступна</span> <span class="small muted">Используйте точку доступа телефона (SSID/пароль телефона в полях выше).</span>';
      } else if (hs.active) {
        let txt = `<span class="chip crew">Сеть на ПК включена</span> <b>${B.esc(hs.ssid || cfg.wifi_ssid)}</b>`;
        if (hs.ip) txt += ` · <b>${B.esc(hs.ip)}</b>`;
        if (hs.max_clients) txt += ` · клиентов: ${hs.clients || 0}/${hs.max_clients}`;
        if (hs.needs_restart) txt += ' · <span style="color:#fde68a">SSID/пароль изменены — нажмите «Создать сеть на ПК» для перезапуска</span>';
        if (hs.error) txt += ` · <span style="color:#fca5a5">${B.esc(hs.error)}</span>`;
        hsi.innerHTML = txt;
      } else {
        let txt = '<span class="chip hunters">Сеть на ПК выключена</span>';
        if (hs.error) txt += ` · <span style="color:#fca5a5">${B.esc(hs.error)}</span>`;
        else if (hs.message) txt += ` · <span class="small muted">${B.esc(hs.message)}</span>`;
        hsi.innerHTML = txt;
      }
      if (hs.supported && hs.max_clients) {
        const cap = Math.max(0, hs.max_clients - 1);
        hsi.innerHTML += `<div class="small muted" style="margin-top:2px">Точка доступа ПК: до ${hs.max_clients} клиентов — это ${hs.max_clients} участников (1 шлем-пилот + ${cap} телефонов). Для 12 участников нужен Wi-Fi роутер/точка доступа с лимитом ≥12 или точка доступа телефона с достаточным лимитом.</div>`;
      }
    }
    const hsb = $('opHotspotStart'), hst = $('opHotspotStop');
    if (hsb) hsb.disabled = !hs.supported || (hs.active && !hs.needs_restart);
    if (hst) hst.disabled = !hs.supported || !hs.active;
  }
  function renderOpDynamic() {
    if (!state || !state.op) return;
    const op = state.op, cfg = op.config;
    syncConfigInputs(false);
    // фаза
    const ph = state.phase;
    const phaseText = ph === 'lobby' ? 'Лобби' : ph === 'countdown' ? ('Отсчёт ' + Math.ceil(state.countdown || 0)) : ph === 'playing' ? ('Бой, раунд ' + state.round) : ph === 'paused' ? ('ПАУЗА: ' + state.pause_reason) : ('Результаты раунда ' + state.round);
    setHTML('opPhaseLine', `Фаза: <b>${B.esc(phaseText)}</b> · раунд ${state.round} · ${B.modeLabel(state.game_mode)}<br>Пилот на связи: <b>${state.machines.some(m => m.pilot && m.pilot.online) ? 'да' : 'нет'}</b>`);
    setHTML('opSimStatus', op.sim_enabled ? (op.sim_connected ? `<span class="chip crew">${op.sim_source === 'unreal' ? 'пилот vrPrototype (Unreal) на связи' : 'ПК-симулятор на связи'}</span>` : '<span class="chip hunters">пилот не подключён</span>') : '<span class="chip hunters">выключен</span>');
    const btns = { opNewRound: ph === 'lobby' || ph === 'results', opHome: ph === 'results', opStart: ph === 'lobby', opPause: ph === 'playing', opResume: ph === 'paused', opAbort: ph === 'playing' || ph === 'paused' || ph === 'countdown' };
    for (const id in btns) { const el = $(id); if (el) el.disabled = !btns[id]; }
    // preview
    const pv = op.preview;
    setHTML('opPreview', `Предварительный расчёт: пеших стрелков P = <b>${pv.P}</b>, занятых турелей T = <b>${pv.T}</b> → Броня <b>${pv.armor}</b>, Корпус <b>${pv.hull}</b> (${pv.hull_per_hunter} на пешего стрелка), всего <b>${pv.total}</b>, цель ELLIC <b>${pv.goal}</b>`);
    // машины
    const playersOnline = (state.players || []).filter(p => p.online);
    let mh = '';
    for (const m of (state.machines || [])) {
      mh += `<div class="card" style="padding:8px;margin:6px 0;background:#0e1930">`;
      mh += `<div class="row" style="justify-content:space-between"><b>${B.esc(m.name)}</b><button class="ghost small" data-op="remove_machine" data-id="${m.id}">Удалить</button></div>`;
      mh += `<label>Пилот <select data-op-pilot="1" data-mid="${m.id}" ${ph !== 'lobby' && ph !== 'results' ? 'disabled' : ''}>`;
      mh += `<option value="">— нет —</option><option value="sim" ${m.pilot && m.pilot.id === 'sim' ? 'selected' : ''}>Пилот (vrPrototype Unreal / ПК-симулятор)</option>`;
      for (const pl of playersOnline) mh += `<option value="${pl.id}" ${m.pilot && m.pilot.id === pl.id ? 'selected' : ''}>${B.esc(myName(pl))}</option>`;
      mh += `</select></label>`;
      for (const t of m.turrets) {
        const occ = t.player;
        mh += `<label>${B.esc(t.name)} <select data-op-seat="1" data-mid="${m.id}" data-seat="${t.seat}" data-occ="${occ && occ.id !== 'sim' ? occ.id : ''}" ${ph !== 'lobby' && ph !== 'results' ? 'disabled' : ''}>`;
        mh += `<option value="">— свободно —</option>`;
        for (const pl of playersOnline) mh += `<option value="${pl.id}" ${occ && occ.id === pl.id ? 'selected' : ''}>${B.esc(myName(pl))}</option>`;
        mh += `</select></label>`;
      }
      mh += `</div>`;
    }
    setHTML('opMachines', mh);
    // игроки
    let ph2 = '';
    for (const pl of (state.players || [])) {
      const role = pl.role || {};
      let sel = `<select data-op-role="1" data-pid="${pl.id}" ${(ph !== 'lobby' && ph !== 'results') ? 'disabled' : ''}>`;
      const cur = !pl.role ? 'none' : role.type === 'hunter' ? 'hunter' : role.type === 'pilot' ? 'pilot' : ('turret:' + role.machine_id + ':' + role.seat);
      sel += `<option value="none" ${cur === 'none' ? 'selected' : ''}>Без роли</option>`;
      sel += `<option value="hunter" ${cur === 'hunter' ? 'selected' : ''}>Пеший стрелок</option>`;
      sel += `<option value="pilot" ${cur === 'pilot' ? 'selected' : ''}>Пилот</option>`;
      for (const m of (state.machines || [])) for (const t of (m.turrets || [])) {
        const v = `turret:${m.id}:${t.seat}`;
        sel += `<option value="${v}" ${cur === v ? 'selected' : ''}>${B.esc(m.name)} · ${B.esc(t.name)}</option>`;
      }
      sel += `</select>`;
      const customBtn = pl.avatar === 'custom' ? `<button class="ghost small" data-op="clear_avatar" data-pid="${pl.id}">Снять фото</button>` : '';
      ph2 += `<div class="row" style="padding:4px 0;border-bottom:1px dashed #22314e;flex-wrap:nowrap">${B.avatarHTML(pl, B.teamOfRole(pl.role), 'sm', state.meta)}<div class="grow" style="min-width:0"><div style="font-weight:700;overflow:hidden;text-overflow:ellipsis">${B.esc(myName(pl))} ${pl.online ? '' : '<span class="badge">офлайн</span>'}</div></div>${customBtn}${sel}</div>`;
    }
    if (!ph2) ph2 = '<div class="small muted">Пока никто не подключился.</div>';
    setHTML('opPlayers', ph2);
    // следующий пилот / очередь
    const np = op.next_pilot;
    let nx = '';
    if (np) nx = `<div class="row">${B.avatarHTML(np, 'crew', '', state.meta)}<div><b>${B.esc(myName(np))}</b><div class="small muted">предложен по правилу: ${op.next_pilot_mode === 'best' ? 'лучший из очереди' : 'очередь'}</div></div></div>`;
    else nx = `<div class="small muted">${state.phase === 'results' ? 'Кандидатов нет (нужен хотя бы один участник с телефоном)' : 'Появится после завершённого раунда'}</div>`;
    setHTML('opNextPilot', nx);
    const doneNames = (op.piloted_cycle || []).map(id => { const p = playerById(id); return p ? p.name : id; });
    setHTML('opQueueInfo', `Пилотировали в круге: ${doneNames.length ? B.esc(doneNames.join(', ')) : '—'} · пропущены сейчас: ${(op.skipped || []).length ? op.skipped.length : '—'}`);
    setHTML('opButtonsExtra', '');
    const rp = $('opConfirmPilot'), sp = $('opSkipPilot'), bq = $('opBestQueue'), qm = $('opQueueMode'), bl = $('opBackLobby');
    if (rp) rp.disabled = !np;
    if (sp) sp.disabled = !np;
    if (bq) bq.disabled = state.phase !== 'results';
    if (qm) qm.disabled = state.phase !== 'results';
    if (bl) bl.disabled = state.phase !== 'results';
    // история
    const hs = $('opHistory');
    if (hs) {
      const hist = op.history || [];
      const key = hist.map(r => r.round + ':' + r.winner + ':' + r.crew_score + ':' + r.hunters_score).join('|');
      if (hs.dataset.key !== key) {
        hs.dataset.key = key;
        hs.innerHTML = `<option value="">— выберите раунд —</option>` + hist.slice().reverse().map(r => `<option value="${r.round}">Раунд ${r.round} · ${B.winnerLabel(r.winner)} · ${r.crew_score}:${r.hunters_score}</option>`).join('');
      }
      if (historyViewRound != null) hs.value = String(historyViewRound);
      const histCount = hist.length;
      const fin = $('opFinishEvent'); if (fin) fin.disabled = false;
    }
    syncConfigInputs(false);
  }

  // ---------------------------------------------------------------- hall top-down canvas
  function resizeHallCanvas() {
    if (!canvas) return;
    const cw = canvas.clientWidth || 600, ch = canvas.clientHeight || 300;
    if (cw < 10 || ch < 10) return;
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    const nw = Math.round(cw * dpr), nh = Math.round(ch * dpr);
    if (canvas.width !== nw || canvas.height !== nh) { canvas.width = nw; canvas.height = nh; }
  }
  function roundRect(ctx, x, y, w, h, r) {
    r = Math.min(r, w / 2, h / 2);
    ctx.beginPath(); ctx.moveTo(x + r, y); ctx.lineTo(x + w - r, y); ctx.quadraticCurveTo(x + w, y, x + w, y + r);
    ctx.lineTo(x + w, y + h - r); ctx.quadraticCurveTo(x + w, y + h, x + w - r, y + h); ctx.lineTo(x + r, y + h);
    ctx.quadraticCurveTo(x, y + h, x, y + h - r); ctx.lineTo(x, y + r); ctx.quadraticCurveTo(x, y, x + r, y); ctx.closePath();
  }
  function drawHall(ts) {
    if (!ctx || !state || !state.map) return;
    resizeHallCanvas();
    const W = canvas.width, H = canvas.height;
    ctx.setTransform(1, 0, 0, 1, 0, 0); ctx.clearRect(0, 0, W, H);
    const map = state.map, c = state.combat;
    // ??????? ????? = ?????? ??????? VR-????? vrPrototype: ????? (cx,cy), ?????? 10 ?,
    // ???????? 1.15 ?, ???? ?? (cx, cy?15.5). 1 ??????? = 1 ?.
    const cx = map.cx != null ? map.cx : 16, cy = map.cy != null ? map.cy : 12;
    const R = map.radius || 10.0, RC = map.center_radius || 1.15, RW = map.ring_width || 0.14;
    const pad = 8, viewHalfY = 16.6;
    const sc = Math.min((W - pad * 2) / (viewHalfY * 2), (H - pad * 2) / (viewHalfY * 2));
    const ox = W / 2 - cx * sc, oy = H / 2 - cy * sc;
    const X = x => ox + x * sc, Y = y => oy + y * sc;
    // ???: ?????? ???? / ??????? ???? ?????? ?????
    let bg = ctx.createRadialGradient(W / 2, H / 2, 10, W / 2, H / 2, Math.max(W, H) * 0.7);
    bg.addColorStop(0, '#10233d'); bg.addColorStop(1, '#060c17');
    ctx.fillStyle = bg; ctx.fillRect(0, 0, W, H);
    // ???????? (?????????????????, ??? ????????)
    ctx.fillStyle = 'rgba(220,235,255,.28)';
    for (let i = 0; i < 46; i++) {
      const sx = ((i * 197.3) % 1) * W, sy = ((i * 311.7) % 1) * H;
      const px = Math.abs(Math.sin(i * 12.9898) * 43758.5453) % 1, py = Math.abs(Math.sin(i * 78.233) * 12543.123) % 1;
      ctx.beginPath(); ctx.arc(px * W, py * H, 1 + (i % 2) * 0.8, 0, Math.PI * 2); ctx.fill();
    }
    // ??????? ???????-????? (?????? 11 ?) ? ????????, ??? ? AEllicArenaVisuals
    ctx.strokeStyle = 'rgba(250,204,21,.22)'; ctx.lineWidth = 1.2;
    ctx.beginPath(); ctx.arc(X(cx), Y(cy), (R + 1.0) * sc, 0, Math.PI * 2); ctx.stroke();
    const bulbCols = ['#f87171', '#facc15', '#fff7e0'];
    for (let i = 0; i < 48; i++) {
      const a = i / 48 * Math.PI * 2, rr = (R + 1.0) * sc;
      ctx.fillStyle = bulbCols[i % 3]; ctx.globalAlpha = 0.75;
      ctx.beginPath(); ctx.arc(X(cx) + Math.cos(a) * rr, Y(cy) + Math.sin(a) * rr, Math.max(1.2, sc * 0.13), 0, Math.PI * 2); ctx.fill();
    }
    ctx.globalAlpha = 1;
    // ??? ??????? ?????
    let fg = ctx.createRadialGradient(X(cx), Y(cy), 4, X(cx), Y(cy), R * sc);
    fg.addColorStop(0, '#173a63'); fg.addColorStop(0.72, '#102a4b'); fg.addColorStop(1, '#0b1c33');
    ctx.fillStyle = fg; ctx.beginPath(); ctx.arc(X(cx), Y(cy), R * sc, 0, Math.PI * 2); ctx.fill();
    // ??????? ?????? 20 ? (??????? ???????? ?????? ?????)
    ctx.save(); ctx.shadowColor = 'rgba(250,204,21,.75)'; ctx.shadowBlur = 10;
    ctx.strokeStyle = '#facc15'; ctx.lineWidth = Math.max(3, RW * sc * 2.0);
    ctx.beginPath(); ctx.arc(X(cx), Y(cy), R * sc, 0, Math.PI * 2); ctx.stroke(); ctx.restore();
    ctx.strokeStyle = 'rgba(255,236,170,.35)'; ctx.lineWidth = 1;
    ctx.beginPath(); ctx.arc(X(cx), Y(cy), (R - 0.35) * sc, 0, Math.PI * 2); ctx.stroke();
    // ??????????? ???????? ?? ??????? (?????? 1.15 ?)
    ctx.strokeStyle = '#facc15'; ctx.lineWidth = Math.max(2, sc * 0.22);
    ctx.beginPath(); ctx.arc(X(cx), Y(cy), RC * sc, 0, Math.PI * 2); ctx.stroke();
    ctx.strokeStyle = 'rgba(250,204,21,.55)'; ctx.lineWidth = 1.2;
    for (let i = 0; i < 4; i++) {
      const a = i * Math.PI / 4 + Math.PI / 8;
      ctx.beginPath(); ctx.moveTo(X(cx) - Math.cos(a) * RC * sc, Y(cy) - Math.sin(a) * RC * sc);
      ctx.lineTo(X(cx) + Math.cos(a) * RC * sc, Y(cy) + Math.sin(a) * RC * sc); ctx.stroke();
    }
    // ???? ?? (cx, cy?15.5) ? ??? ? ?????? ????? (?? ????????? ??????)
    for (const tr of (map.trees || [])) {
      const tx = Array.isArray(tr) ? tr[0] : tr.x, ty = Array.isArray(tr) ? tr[1] : tr.y;
      const th = Math.max(30, Math.min(58, sc * 5.2));
      const baseY = Math.max(th * 0.55, Math.min(H - th * 0.08, Y(ty) + th * 0.42));
      ctx.save();
      ctx.fillStyle = '#6b4226'; ctx.fillRect(X(tx) - 2.5, baseY - th * 0.12, 5, th * 0.16);
      const tiers = [[0.0, 0.42, 0.34], [0.16, 0.32, 0.28], [0.32, 0.22, 0.22]];
      for (const [dy, hw, hh] of tiers) {
        const by = baseY - th * 0.1 - th * dy;
        ctx.fillStyle = '#15803d'; ctx.beginPath();
        ctx.moveTo(X(tx), by - th * hh * 1.9); ctx.lineTo(X(tx) - th * hw, by); ctx.lineTo(X(tx) + th * hw, by); ctx.closePath(); ctx.fill();
        ctx.fillStyle = 'rgba(255,255,255,.18)'; ctx.beginPath();
        ctx.moveTo(X(tx), by - th * hh * 1.9); ctx.lineTo(X(tx) + th * hw, by); ctx.lineTo(X(tx) + th * hw * 0.25, by); ctx.closePath(); ctx.fill();
      }
      ctx.fillStyle = '#facc15'; ctx.beginPath(); ctx.arc(X(tx), baseY - th * 0.88, Math.max(2, th * 0.06), 0, Math.PI * 2); ctx.fill();
      ctx.restore();
    }
    // ???????, ??????? ?????? ??? ????????? ?? ?????: ?????? ??????? ??????? ? ????? ???????
    (map.boxes || []).forEach((b, bi) => {
      if (b.ready === false) return;
      const s = Math.max(9, sc * 0.62);
      ctx.fillStyle = '#facc15'; roundRect(ctx, X(b.x) - s / 2, Y(b.y) - s / 2, s, s, 2); ctx.fill();
      ctx.strokeStyle = '#7c2d12'; ctx.lineWidth = 1.5; ctx.stroke();
      ctx.fillStyle = '#111827'; ctx.font = `bold ${Math.max(8, Math.round(s * 0.72))}px sans-serif`; ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
      ctx.fillText(String.fromCharCode(65 + bi), X(b.x), Y(b.y) + 0.5);
    });
    const pulse = 0.85 + 0.15 * Math.sin((ts || 0) / 260);
    (map.pickups || []).forEach((p) => {
      if (p.ready === false) return;
      const col = p.type === 'open' ? '#22d3ee' : '#22c55e';
      const rr = Math.max(7, sc * 0.48) * pulse;
      ctx.globalAlpha = 0.28; ctx.fillStyle = col; ctx.beginPath(); ctx.arc(X(p.x), Y(p.y), rr * 1.35, 0, Math.PI * 2); ctx.fill(); ctx.globalAlpha = 1;
      ctx.fillStyle = col; ctx.beginPath(); ctx.arc(X(p.x), Y(p.y), rr, 0, Math.PI * 2); ctx.fill();
      ctx.strokeStyle = '#052e16'; ctx.lineWidth = 1.2; ctx.stroke();
      ctx.fillStyle = '#062016'; ctx.font = `bold ${Math.max(8, Math.round(rr * 0.85))}px sans-serif`; ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
      ctx.fillText(p.label, X(p.x), Y(p.y) + 0.5);
    });
    if (!c) return;
    // ????????
    for (const sh of (state.shots || [])) {
      if (sh.age > 0.28) continue;
      ctx.strokeStyle = sh.color || '#fbbf24'; ctx.globalAlpha = Math.max(0.05, 1 - sh.age / 0.28); ctx.lineWidth = Math.max(1.5, sc * 0.07);
      ctx.beginPath(); ctx.moveTo(X(sh.x1), Y(sh.y1)); ctx.lineTo(X(sh.x2), Y(sh.y2)); ctx.stroke(); ctx.globalAlpha = 1;
    }
    // ????????
    // Охотники (стрелки) — человекоподобные маркеры с цветом героя, аватаром и полосой HP.
    const hunterLabelRects = [];
    for (const h of (c.hunters || [])) {
      const alive = h.alive && !h.inactive && h.online;
      const hero = (state.meta.heroes.find(x => x.id === h.hero) || { color: '#fb923c' });
      const hx = X(h.x), hy = Y(h.y);
      const sz = Math.max(8, sc * 0.62);
      ctx.save();
      ctx.globalAlpha = alive ? 1 : 0.38;
      ctx.fillStyle = 'rgba(0,0,0,.45)'; ctx.beginPath(); ctx.ellipse(hx, hy + sz * 0.52, sz * 0.5, sz * 0.17, 0, 0, Math.PI * 2); ctx.fill();
      if (alive) {
        let gl = ctx.createRadialGradient(hx, hy, 1, hx, hy, sz * 1.4);
        gl.addColorStop(0, 'rgba(251,146,60,.38)'); gl.addColorStop(1, 'rgba(251,146,60,0)');
        ctx.fillStyle = gl; ctx.beginPath(); ctx.arc(hx, hy, sz * 1.4, 0, Math.PI * 2); ctx.fill();
      }
      // походка: ноги шагают по снегу, тело слегка покачивается (игрок идёт, а не летит)
      const walk = alive && h.moving ? Math.sin((ts || 0) / 75 + (h.num || 0)) : 0;
      const bob = alive ? Math.abs(walk) * sz * 0.06 : 0;
      ctx.translate(0, -bob);
      // ноги, корпус-броня, голова-шлем, винтовка
      ctx.fillStyle = '#1e293b';
      ctx.fillRect(hx - sz * 0.26, hy + sz * 0.05, sz * 0.2, sz * 0.42 + walk * sz * 0.09);
      ctx.fillRect(hx + sz * 0.06, hy + sz * 0.05, sz * 0.2, sz * 0.42 - walk * sz * 0.09);
      ctx.fillStyle = alive ? (hero.color || '#fb923c') : '#64748b';
      roundRect(ctx, hx - sz * 0.34, hy - sz * 0.4, sz * 0.68, sz * 0.56, sz * 0.18); ctx.fill();
      ctx.strokeStyle = 'rgba(8,14,26,.6)'; ctx.lineWidth = Math.max(1, sz * 0.07); ctx.stroke();
      ctx.fillStyle = 'rgba(8,14,26,.5)'; roundRect(ctx, hx - sz * 0.2, hy - sz * 0.3, sz * 0.4, sz * 0.18, sz * 0.06); ctx.fill();
      ctx.fillStyle = '#e2e8f0'; ctx.beginPath(); ctx.arc(hx, hy - sz * 0.62, sz * 0.24, 0, Math.PI * 2); ctx.fill();
      ctx.fillStyle = alive ? (hero.color || '#fb923c') : '#64748b'; roundRect(ctx, hx - sz * 0.26, hy - sz * 0.82, sz * 0.52, sz * 0.2, sz * 0.09); ctx.fill();
      ctx.fillStyle = '#0b1220'; ctx.fillRect(hx - sz * 0.16, hy - sz * 0.67, sz * 0.32, sz * 0.09);
      const a = (h.yaw || 0) * Math.PI / 180;
      ctx.strokeStyle = alive ? '#f8fafc' : '#94a3b8'; ctx.lineWidth = Math.max(1.6, sz * 0.14); ctx.lineCap = 'round';
      ctx.beginPath(); ctx.moveTo(hx - Math.cos(a) * sz * 0.1, hy - Math.sin(a) * sz * 0.1); ctx.lineTo(hx + Math.cos(a) * sz * 1.05, hy + Math.sin(a) * sz * 1.05); ctx.stroke();
      ctx.fillStyle = alive ? '#facc15' : '#94a3b8'; ctx.beginPath(); ctx.arc(hx + Math.cos(a) * sz * 1.15, hy + Math.sin(a) * sz * 1.15, Math.max(1.5, sz * 0.12), 0, Math.PI * 2); ctx.fill();
      ctx.restore();
      // аватар и позывной с номером над стрелком
      const r = Math.max(8, Math.min(15, sc * 0.5));
      // аватар сидит прямо на шлеме (не «парит» высоко над игроком) + короткий указатель
      const avY = hy - bob - sz * 0.86 - r - 1;
      ctx.strokeStyle = alive ? 'rgba(251,146,60,.65)' : 'rgba(148,163,184,.45)'; ctx.lineWidth = Math.max(1, sz * 0.08);
      ctx.beginPath(); ctx.moveTo(hx, hy - bob - sz * 0.82); ctx.lineTo(hx, avY + r); ctx.stroke();
      if (walk) {
        ctx.fillStyle = 'rgba(226,242,255,.55)';
        for (let k = 0; k < 3; k++) {
          const ph = ((ts || 0) / 160 + k / 3) % 1;
          ctx.globalAlpha = (1 - ph) * 0.55;
          ctx.beginPath(); ctx.arc(hx + (k - 1) * sz * 0.35, hy + sz * 0.5 - ph * sz * 0.25, Math.max(1, sz * 0.1 * (1 + ph)), 0, Math.PI * 2); ctx.fill();
        }
        ctx.globalAlpha = 1;
      }
      B.drawAvatar(ctx, { avatar: h.avatar, avatar_url: h.avatar_url, std_avatar: h.std_avatar, std_info: B.avatarInfo(h, state.meta), name: h.name }, hx, avY, r, 'hunters', state.meta);
      ctx.font = `bold ${Math.max(10, Math.round(sc * 0.42))}px system-ui,sans-serif`; ctx.textAlign = 'center'; ctx.textBaseline = 'bottom';
      const fullName = `${h.name} #${h.num}`;
      const nm = fullName.length > 14 ? fullName.slice(0, 13) + '…' : fullName;
      const tw = ctx.measureText(nm).width + 10;
      // если подписи двух стрелков рядом перекрываются — разносим по вертикали с коротким указателем
      let plateY = avY - r - 16;
      for (let tries = 0; tries < 4; tries++) {
        const hit = hunterLabelRects.find(q => !(hx + tw / 2 < q.x || hx - tw / 2 > q.x + q.w || plateY + 15 < q.y || plateY > q.y + q.h));
        if (!hit) break;
        plateY = hit.y - 17;
      }
      hunterLabelRects.push({ x: hx - tw / 2, y: plateY, w: tw, h: 15 });
      if (plateY < avY - r - 17) {
        ctx.strokeStyle = 'rgba(226,232,240,.5)'; ctx.lineWidth = 1;
        ctx.beginPath(); ctx.moveTo(hx, avY - r); ctx.lineTo(hx, plateY + 15); ctx.stroke();
      }
      ctx.fillStyle = 'rgba(6,11,22,.82)'; roundRect(ctx, hx - tw / 2, plateY, tw, 15, 5); ctx.fill();
      ctx.fillStyle = '#fff'; ctx.fillText(nm, hx, plateY + 13);
      if (alive) {
        const hpW = sz * 1.25, hpX = hx - hpW / 2, hpY = hy + sz * 0.62;
        const hpH = Math.max(4, sz * 0.2);
        ctx.fillStyle = 'rgba(6,11,22,.75)'; roundRect(ctx, hpX - 1, hpY - 1, hpW + 2, hpH + 2, 3); ctx.fill();
        ctx.fillStyle = h.hp > 1 ? '#22c55e' : '#ef4444';
        roundRect(ctx, hpX, hpY, Math.max(2, hpW * (h.hp / Math.max(1, h.max_hp))), hpH, 2); ctx.fill();
      }
      ctx.globalAlpha = 1;
    }
    // Босс ELLIC — старый VR-игрок (движется из Unreal 20 раз в секунду); уменьшенный значок-мех.
    for (const m of (c.machines || [c.machine])) {
    const vx = m.x, vy = m.y, vyaw = m.yaw;
    const mx = X(vx), my = Y(vy), mr = Math.max(8, sc * 0.62);
    const ma = vyaw * Math.PI / 180;
    ctx.save();
    let mg = ctx.createRadialGradient(mx, my, 1, mx, my, mr * 2.3);
    mg.addColorStop(0, m.moving ? 'rgba(56,189,248,.4)' : 'rgba(56,189,248,.22)'); mg.addColorStop(1, 'rgba(56,189,248,0)');
    ctx.fillStyle = mg; ctx.beginPath(); ctx.arc(mx, my, mr * 2.3, 0, Math.PI * 2); ctx.fill();
    ctx.fillStyle = 'rgba(0,0,0,.4)'; ctx.beginPath(); ctx.ellipse(mx + 1, my + mr * 0.35, mr * 1.15, mr * 0.75, 0, 0, Math.PI * 2); ctx.fill();
    ctx.translate(mx, my); ctx.rotate(ma);
    // опоры и наплечные орудия (вид сверху)
    ctx.fillStyle = '#1e293b';
    roundRect(ctx, -mr * 0.95, -mr * 0.28, mr * 0.48, mr * 0.56, mr * 0.16); ctx.fill();
    roundRect(ctx, mr * 0.47, -mr * 0.28, mr * 0.48, mr * 0.56, mr * 0.16); ctx.fill();
    ctx.fillStyle = '#64748b';
    roundRect(ctx, -mr * 0.35, -mr * 0.98, mr * 0.7, mr * 0.34, mr * 0.12); ctx.fill();
    roundRect(ctx, -mr * 0.35, mr * 0.64, mr * 0.7, mr * 0.34, mr * 0.12); ctx.fill();
    ctx.fillStyle = '#f59e0b';
    ctx.fillRect(mr * 0.95, -mr * 0.13, mr * 0.34, mr * 0.26); ctx.fillRect(-mr * 1.29, -mr * 0.13, mr * 0.34, mr * 0.26); ctx.fill();
    let bg2 = ctx.createLinearGradient(-mr, -mr, mr, mr);
    bg2.addColorStop(0, m.moving ? '#60a5fa' : '#64748b'); bg2.addColorStop(0.55, '#334155'); bg2.addColorStop(1, '#111827');
    ctx.fillStyle = bg2; ctx.beginPath(); ctx.arc(0, 0, mr, 0, Math.PI * 2); ctx.fill();
    ctx.strokeStyle = '#38bdf8'; ctx.lineWidth = Math.max(2, mr * 0.24); ctx.stroke();
    ctx.fillStyle = '#b91c1c'; roundRect(ctx, mr * 0.05, -mr * 0.36, mr * 0.52, mr * 0.72, mr * 0.16); ctx.fill();
    ctx.fillStyle = 'rgba(56,189,248,.95)'; roundRect(ctx, -mr * 0.55, -mr * 0.22, mr * 0.36, mr * 0.44, mr * 0.12); ctx.fill();
    ctx.restore();
    ctx.strokeStyle = '#facc15'; ctx.lineWidth = Math.max(2.5, mr * 0.32); ctx.lineCap = 'round';
    ctx.beginPath(); ctx.moveTo(mx + Math.cos(ma) * mr * 0.9, my + Math.sin(ma) * mr * 0.9); ctx.lineTo(mx + Math.cos(ma) * mr * 2.6, my + Math.sin(ma) * mr * 2.6); ctx.stroke();
    ctx.fillStyle = '#facc15'; ctx.beginPath(); ctx.arc(mx + Math.cos(ma) * mr * 2.6, my + Math.sin(ma) * mr * 2.6, Math.max(2.5, mr * 0.22), 0, Math.PI * 2); ctx.fill();
    const crew = [];
    if (m.pilot) crew.push({ p: m.pilot, text: m.name });
    for (const t of (m.turrets || [])) if (t.active !== false && t.profile) {
      crew.push({ p: t.profile, text: 'Турель ' + (t.seat + 1) });
      const ta = t.yaw * Math.PI / 180;
      ctx.strokeStyle = 'rgba(56,189,248,.5)'; ctx.lineWidth = 2; ctx.setLineDash([6, 4]);
      ctx.beginPath(); ctx.moveTo(mx, my); ctx.lineTo(mx + Math.cos(ta) * mr * 2.6, my + Math.sin(ta) * mr * 2.6); ctx.stroke(); ctx.setLineDash([]);
    }
    const cr = Math.max(8, Math.min(13, sc * 0.42));
    const slot = Math.max(cr * 2.8, Math.min(58, (W - 2 * cr - 24) / Math.max(1, crew.length)));
    const rowY = Math.max(cr + 28, my - mr - cr + 4);
    if (crew.length) {
      ctx.strokeStyle = 'rgba(125,211,252,.45)'; ctx.lineWidth = 1.5;
      crew.forEach((it, i) => {
        const lx = mx + (i - (crew.length - 1) / 2) * slot;
        ctx.beginPath(); ctx.moveTo(mx, my); ctx.lineTo(lx, rowY + cr * 0.6); ctx.stroke();
      });
    }
    crew.forEach((it, i) => {
      const lx = mx + (i - (crew.length - 1) / 2) * slot, ly = rowY;
      ctx.font = `bold ${Math.max(12, Math.round(sc * 0.62))}px system-ui,sans-serif`; ctx.textAlign = 'center'; ctx.textBaseline = 'bottom';
      const lbl = it.text, tw = ctx.measureText(lbl).width + 10;
      ctx.fillStyle = 'rgba(6,11,22,.86)'; ctx.fillRect(lx - tw / 2, ly - cr - 19, tw, 16);
      ctx.fillStyle = '#7dd3fc'; ctx.fillText(lbl, lx, ly - cr - 3);
      B.drawAvatar(ctx, it.p, lx, ly, cr, 'crew', state.meta);
    });
    }
  }
  function frame(ts) {
    if (state && (state.phase === 'playing' || state.phase === 'paused' || state.phase === 'results')) drawHall(ts);
    requestAnimationFrame(frame);
  }

  // ---------------------------------------------------------------- QR / panel toggles
  function setupStatic() {
    canvas = $('hallCanvas'); ctx = canvas.getContext('2d');
    $('qrHeader').addEventListener('click', ev => {
      const exp = ev.target.closest('[data-expand]');
      const img = ev.target.closest('img');
      if (!exp && !img) return;
      openQR(exp ? exp.getAttribute('data-expand') : (img.id === 'qrWifi' ? 'wifi' : 'game'));
    });
    $('qrFull').addEventListener('click', () => $('qrFull').classList.remove('active'));
    window.addEventListener('keydown', ev => { if (ev.key === 'Escape') $('qrFull').classList.remove('active'); });
    $('opToggle').addEventListener('click', () => {
      const p = $('opPanel'); p.classList.toggle('hidden');
      $('opToggle').textContent = p.classList.contains('hidden') ? 'Показать панель' : 'Скрыть панель';
    });
  }
  function openQR(which) {
    if (!state || !state.op) return;
    const op = state.op;
    if (which === 'wifi') {
      $('qrFullImg').src = op.network.wifi_qr_url;
      $('qrFullTitle').textContent = '1. Подключись к Wi-Fi';
      $('qrFullSub').textContent = `Сеть: ${op.config.wifi_ssid} · ${op.config.wifi_security === 'nopass' ? 'без пароля' : 'пароль: ' + op.config.wifi_password}`;
    } else {
      $('qrFullImg').src = op.network.game_qr_url;
      $('qrFullTitle').textContent = '2. Открой игру';
      $('qrFullSub').textContent = op.network.game_url;
    }
    $('qrFull').classList.add('active');
  }
  window.addEventListener('DOMContentLoaded', () => { setupStatic(); poll(); });
})();
