(function () {
  'use strict';
  const B = window.Boss;
  const $ = id => document.getElementById(id);
  // ?slot=N — необязательный слот для нескольких тестовых вкладок на одном браузере (телефону не нужен)
  const SLOT = (new URLSearchParams(location.search).get('slot') || '').replace(/[^a-zA-Z0-9_-]/g, '').slice(0, 16);
  const PID_KEY = 'ellic_boss_pid' + (SLOT ? '_' + SLOT : '');
  let pid = localStorage.getItem(PID_KEY) || null;
  // Комната ожидания: игрок сам нажимает «Войти в комнату ожидания» после выбора персонажа и роли.
  const WAIT_KEY = 'ellic_boss_waiting' + (SLOT ? '_' + SLOT : '');
  let waitingRoom = false;
  try { waitingRoom = sessionStorage.getItem(WAIT_KEY) === '1'; } catch (e) { waitingRoom = false; }
  let state = null, meta = { avatars: [], heroes: [] }, joined = false;
  let pollTimer = null, pollBusy = false, lastEventId = 0;
  let noticeMsg = '', noticeOk = false, noticeUntil = 0;
  let stateAt = 0;
  let input = { up: false, down: false, left: false, right: false, fire: false };
  let keyInput = { up: false, down: false, left: false, right: false };
  const keysHeld = new Set();
  let btnPtrs = { up: new Set(), down: new Set(), left: new Set(), right: new Set(), fire: new Set() };
  let turret = { yaw: 0, fire: false, init: false, dragId: null, lastX: 0, turning: 0 };
  let avatarUploadBusy = false;
  let resultsHomeRound = -1;
  let lastPhase = '', lastRound = 0;
  let alertUntil = 0, lastHp = null, lastHull = null, lastArmor = null, lastAmmo = null;
  let canvas = null, ctx = null, viewW = 0, viewH = 0, rafRun = false, lastRaf = 0;
  let localMe = null;
  let hunterYaw = null, hunterTurnVel = 0;
  let lastInputSent = 0, lastTurretSent = 0;

  function saveWaiting(v) {
    waitingRoom = !!v;
    try { if (v) sessionStorage.setItem(WAIT_KEY, '1'); else sessionStorage.removeItem(WAIT_KEY); } catch (e) {}
  }
  function enterWaitingRoom() {
    const p = myProfile();
    if (!p || !p.role) { msg('Сначала выберите роль', false); return; }
    if (!state || !['lobby', 'results'].includes(state.phase)) return;
    saveWaiting(true);
    B.playBeep(780, 0.06);
    applyState();
  }
  function leaveWaitingRoom() {
    saveWaiting(false);
    applyState();
  }
  function msg(text, ok) { noticeMsg = text || ''; noticeOk = !!ok; noticeUntil = Date.now() + 4000; renderLobbyNotice(); }
  function renderLobbyNotice() {
    const el = $('lobbyNotice');
    if (!el) return;
    if (!noticeMsg || Date.now() > noticeUntil) { el.classList.add('hidden'); return; }
    el.textContent = noticeMsg; el.className = 'msg' + (noticeOk ? ' ok' : ''); el.classList.remove('hidden');
  }
  function myProfile() {
    if (!state) return null;
    return (state.players || []).find(p => p.id === pid) || null;
  }
  function myRole() {
    const p = myProfile();
    return p ? p.role : null;
  }
  function heroInfo() { return { id: 'iskra', color: '#ff8a3d' }; }
  function publicMode() { return state ? (state.game_mode || (state.combat && state.combat.mode) || 'timed') : 'timed'; }
  function publicGoal() { return state ? (state.game_goal != null ? state.game_goal : (state.combat && state.combat.goal) || 0) : 0; }

  function goalText(role, mode, goal) {
    const isHunter = role && role.type === 'hunter';
    if (mode === 'to_win') {
      return isHunter ? `Цель пеших стрелков: разрушить ELLIC раньше, чем он нанесёт ${goal} урона.`
                      : `Цель ELLIC: нанести пешим стрелкам ${goal} урона и сохранить корпус.`;
    }
    return isHunter ? 'Бой на время: разрушьте корпус ELLIC или нанесите больше урона к концу раунда.'
                     : 'Бой на время: сохраните корпус ELLIC и нанесите больше урона, чем пешие стрелки.';
  }

  // ---------------------------------------------------------------- boot/poll
  async function boot() {
    try {
      const body = {};
      if (pid) body.pid = pid;
      const r = await B.postJSON('/api/join', body);
      if (!r.ok) throw new Error('join');
      pid = r.pid; localStorage.setItem(PID_KEY, pid);
      state = r.state; meta = state.meta || meta; joined = true;
      buildStaticUI();
      applyState();
      schedulePoll(40);
    } catch (e) {
      $('lobbyPhaseText').textContent = 'Сервер недоступен, переподключение…';
      setTimeout(boot, 1500);
    }
  }
  function schedulePoll(ms) {
    clearTimeout(pollTimer);
    pollTimer = setTimeout(poll, ms);
  }
  async function poll() {
    if (pollBusy) return;
    pollBusy = true;
    try {
      const r = await B.getJSON('/api/poll?pid=' + encodeURIComponent(pid));
      if (!r.ok) {
        if (r.error === 'profile_not_found') { pid = null; joined = false; localStorage.removeItem(PID_KEY); pollBusy = false; return boot(); }
      } else {
        state = r.state; meta = state.meta || meta;
        $('conn').textContent = 'На связи';
        applyState();
      }
    } catch (e) {
      $('conn').textContent = 'Связь потеряна, переподключение…';
      clearInputs(true);
    }
    pollBusy = false;
    schedulePoll(90);
  }
  async function action(data) {
    if (!pid) return { ok: false, error: 'no pid' };
    try {
      const r = await B.postJSON('/api/action', Object.assign({ pid: pid }, data));
      if (r.state) { state = r.state; applyState(); }
      if (!r.ok && r.error) msg(r.error, false);
      return r;
    } catch (e) { return { ok: false, error: 'network' }; }
  }

  // ---------------------------------------------------------------- build static UI
  function buildStaticUI() {
    canvas = $('viewCanvas'); ctx = canvas.getContext('2d');
    // avatars
    const grid = $('avatarGrid');
    grid.innerHTML = (meta.avatars || []).map(a =>
      `<div class="avatar-opt" data-av="${a.id}"><span class="av" style="background:${a.color}">${a.emoji}</span><span>${B.esc(a.name)}</span></div>`).join('');
    grid.addEventListener('click', ev => {
      const el = ev.target.closest('[data-av]'); if (!el) return;
      action({ type: 'use_std_avatar', std_avatar: el.getAttribute('data-av') });
    });
    $('nameInput').addEventListener('change', () => action({ type: 'set_profile', name: $('nameInput').value.trim() }));
    $('btnStd').addEventListener('click', () => { const p = myProfile(); if (p) action({ type: 'use_std_avatar', std_avatar: p.std_avatar || 's1' }); });
    $('btnUpload').addEventListener('click', () => $('avatarFile').click());
    $('avatarFile').addEventListener('change', async ev => {
      const f = ev.target.files && ev.target.files[0]; ev.target.value = '';
      if (!f || avatarUploadBusy) return;
      if (!/^image\//.test(f.type)) { $('avatarMsg').textContent = 'Это не изображение'; return; }
      avatarUploadBusy = true;
      $('avatarMsg').textContent = 'Отправка…';
      $('btnUpload').disabled = true;
      const url = URL.createObjectURL(f);
      try {
        const img = new Image();
        await new Promise((resolve, reject) => { img.onload = resolve; img.onerror = reject; img.src = url; });
        const c = document.createElement('canvas'); c.width = c.height = 256;
        const side = Math.min(img.naturalWidth, img.naturalHeight);
        c.getContext('2d').drawImage(img, (img.naturalWidth - side) / 2, (img.naturalHeight - side) / 2, side, side, 0, 0, 256, 256);
        const r = await action({ type: 'upload_avatar', data: c.toDataURL('image/png') });
        $('avatarMsg').textContent = r.ok ? 'Аватар сохранён' : ('Ошибка: ' + (r.error || 'не удалось'));
      } catch (e) {
        $('avatarMsg').textContent = 'Не удалось открыть файл. Прежний аватар сохранён.';
      } finally {
        URL.revokeObjectURL(url);
        avatarUploadBusy = false;
        $('btnUpload').disabled = state.custom_avatars_enabled === false;
      }
    });
    $('roleList').addEventListener('click', ev => {
      const el = ev.target.closest('[data-role]'); if (!el) return;
      const role = el.getAttribute('data-role');
      if (role === 'hunter') action({ type: 'set_role', role: 'hunter' });
      else if (role === 'turret') action({ type: 'set_role', role: 'turret', machine_id: el.getAttribute('data-mid'), seat: parseInt(el.getAttribute('data-seat'), 10) });
    });
    $('btnLeaveRole').addEventListener('click', () => action({ type: 'set_role', role: 'none' }));
    $('btnEnterWait').addEventListener('click', enterWaitingRoom);
    $('btnLeaveWait').addEventListener('click', leaveWaitingRoom);
    $('btnResultsHome').addEventListener('click', () => {
      resultsHomeRound = state.round;
      saveWaiting(false);
      applyState();
    });
    $('lobbyPhaseText').textContent = 'Готово';
    setupTouch();
    setupZoomGuard();
  }

  // ---------------------------------------------------------------- state apply
  function applyState() {
    if (!state) return;
    stateAt = performance.now();
    const ph = state.phase;
    // события
    if (state.events && state.events.length) {
      for (const ev of state.events) {
        if (ev.id > lastEventId) {
          lastEventId = ev.id;
          onEvent(ev);
        }
      }
    }
    // переходы фаз
    if (ph !== lastPhase) {
      if (ph === 'playing') {
        resultsHomeRound = -1;
        clearInputs(false); turret.fire = false; turret.init = false; lastHp = lastHull = lastArmor = lastAmmo = null;
        B.playBeep(880, 0.08); setTimeout(() => B.playBeep(1100, 0.1), 110);
        if (!rafRun) { rafRun = true; requestAnimationFrame(frame); }
      } else {
        clearInputs(true);
      }
      // После экрана результатов в лобби игрок снова подтверждает вход в комнату ожидания.
      if (ph === 'lobby' && lastPhase === 'results') saveWaiting(false);
      lastPhase = ph;
    }
    // Если роль освободили (оператор/таймаут) — выходим из комнаты ожидания в лобби.
    if (waitingRoom && (!myProfile() || !myRole())) saveWaiting(false);
    if (ph === 'playing' && state.round !== lastRound) { lastRound = state.round; lastHp = lastHull = lastArmor = lastAmmo = null; }

    const lobby = $('lobbyScreen'), waitRoom = $('waitRoomScreen'), game = $('gameView'), res = $('resultsScreen'), cd = $('countdownOverlay');
    lobby.classList.remove('active'); waitRoom.classList.remove('active'); game.classList.remove('active'); res.classList.remove('active');
    cd.style.display = 'none';
    // В бою/паузе канвас и сенсорные кнопки занимают весь экран устройства (без верхней полосы).
    document.body.classList.toggle('in-game', ph === 'playing' || ph === 'paused');
    document.body.classList.toggle('portrait', window.innerHeight > window.innerWidth);
    if (ph === 'lobby' || ph === 'countdown' || (ph === 'results' && resultsHomeRound === state.round)) {
      if (waitingRoom && myRole()) {
        waitRoom.classList.add('active');
        renderWaitingRoom();
      } else {
        if (waitingRoom) saveWaiting(false);
        lobby.classList.add('active');
        renderLobby();
      }
      if (ph === 'countdown') {
        cd.style.display = 'flex';
        const role = myRole();
        $('cdNum').textContent = String(Math.max(1, Math.ceil(state.countdown || 1)));
        $('cdRound').textContent = `Раунд ${state.round + 1} · ${B.modeLabel(publicMode())}`;
        $('cdRole').textContent = role ? B.roleLabel(role) : 'Роль не выбрана';
        $('cdGoal').textContent = role ? goalText(role, publicMode(), publicGoal()) : 'Выберите роль до старта следующего раунда';
      }
    } else if (ph === 'playing' || ph === 'paused') {
      game.classList.add('active');
      if (!rafRun) { rafRun = true; requestAnimationFrame(frame); }
      renderGameHUD();
      // После смены класса/ориентации пересчитываем размер canvas под весь экран.
      requestAnimationFrame(() => { resizeCanvas(); });
    } else if (ph === 'results') {
      res.classList.add('active');
      renderResults();
    }
    renderTopNotice();
  }
  function renderTopNotice() {
    // notice отображается в лобби и как тост в бою
    if (!state || !state.notice) return;
    if (Date.now() > noticeUntil - 3500 && noticeMsg !== state.notice) { /* не трогаем */ }
    if (state.phase === 'lobby' || state.phase === 'countdown') {
      const el = $('lobbyNotice');
      if (state.notice) { el.textContent = state.notice; el.className = 'msg'; el.classList.remove('hidden'); }
      else renderLobbyNotice();
    }
  }
  function onEvent(ev) {
    if (state.phase === 'playing' || state.phase === 'paused') {
      const box = $('toasts');
      const t = document.createElement('div'); t.className = 'toast'; t.textContent = ev.text; box.appendChild(t);
      setTimeout(() => t.remove(), 2600);
      while (box.children.length > 4) box.firstChild.remove();
      if (ev.kind === 'alert') {
        const a = $('alertBanner'); a.style.display = 'block'; alertUntil = performance.now() + 2600;
        B.playBeep(220, 0.3);
      } else if (ev.kind === 'hit') B.playBeep(520, 0.05);
      else if (ev.kind === 'refill' || ev.kind === 'pickup') B.playBeep(780, 0.07);
      else if (ev.kind === 'empty') B.playBeep(160, 0.05);
    }
  }

  // ---------------------------------------------------------------- lobby render
  let lastRoleHTML = '';
  function renderLobby() {
    const p = myProfile(); if (!p) return;
    $('lobbyPhaseText').textContent = state.phase === 'countdown' ? 'Идёт отсчёт…' : `Лобби · раунд ${state.round} · ${B.modeLabel(publicMode())}`;
    if (document.activeElement !== $('nameInput')) $('nameInput').value = p.name;
    $('myNum').textContent = '#' + p.num;
    $('myAvatarBig').innerHTML = B.avatarHTML(p, null, 'lg', meta);
    document.querySelectorAll('#avatarGrid .avatar-opt').forEach(el => el.classList.toggle('sel', p.avatar !== 'custom' && el.getAttribute('data-av') === p.std_avatar));
    const role = p.role || null;
    const isPilot = role && role.type === 'pilot';
    const open = state.roles_open && ['lobby', 'results'].includes(state.phase) && !isPilot;
    const rs = $('roleStatus');
    if (isPilot) rs.innerHTML = '<span style="color:#fde68a">Вы пилот. Управление на телефоне отключено — играйте в штатном клиенте (для теста — симулятор пилота на ПК).</span>';
    else if (!state.roles_open) rs.innerHTML = '<span style="color:#fda4af">Набор ролей закрыт оператором.</span>';
    else if (state.phase === 'countdown') rs.textContent = 'Состав зафиксирован на раунд.';
    else rs.innerHTML = '<span class="muted">Выберите роль. Место закрепляется за первым подтвердившим сервером.</span>';
    let html = '';
    html += `<button class="role-btn ${role && role.type === 'hunter' ? 'sel' : ''}" data-role="hunter" ${open ? '' : 'disabled'}><span class="em">🏃</span><span><div>Пеший стрелок</div><div class="small muted">Пеший бой · вид от первого лица</div></span></button>`;
    for (const m of (state.machines || [])) {
      if (!m.connected) continue;
      for (const t of (m.turrets || [])) {
        const occ = t.player;
        const mine = occ && occ.id === pid;
        const occupied = occ && !mine;
        html += `<button class="role-btn ${mine ? 'sel' : ''} ${occupied ? 'occupied' : ''}" data-role="turret" data-mid="${m.id}" data-seat="${t.seat}" ${open ? '' : 'disabled'}>
          <span class="em">🎯</span><span><div>${B.esc(m.name)} · ${B.esc(t.name)}</div>
          <div class="small ${occupied ? '' : 'muted'}">${occupied ? 'Занято: ' + B.esc(occ.name) + ' #' + occ.num : (mine ? 'Ваше место' : 'Свободно')} · экипаж</div></span></button>`;
      }
    }
    if (html !== lastRoleHTML) { $('roleList').innerHTML = html; lastRoleHTML = html; }
    $('btnLeaveRole').classList.toggle('hidden', !role || isPilot);
    const upBtn = $('btnUpload');
    if (upBtn) {
      const allowed = state.custom_avatars_enabled !== false;
      upBtn.disabled = !allowed || avatarUploadBusy;
      upBtn.title = allowed ? '' : 'Загрузка своих аватаров отключена оператором';
      if (!allowed && $('avatarMsg').textContent === '') $('avatarMsg').textContent = 'Загрузка своих аватаров отключена оператором';
    }
    // Кнопка входа в комнату ожидания: активна только когда выбрана роль.
    const enterBtn = $('btnEnterWait'), enterHint = $('enterWaitHint');
    if (enterBtn) enterBtn.disabled = !role || !['lobby', 'results'].includes(state.phase);
    if (enterHint) {
      enterHint.textContent = role
        ? `Ваша роль: ${B.roleLabel(role)}. Войдите в комнату ожидания — раунд запустит оператор.`
        : 'Укажите имя, выберите аватар и роль: пеший стрелок или турель.';
    }
    // crop avatar message
    if ($('avatarMsg').textContent === 'Отправка…') { /* ждём ответ */ }
  }

  // ---------------------------------------------------------------- waiting room render
  function renderWaitingRoom() {
    const p = myProfile(); if (!p) return;
    const role = p.role || null;
    const cd = state.phase === 'countdown';
    $('waitRoomStatus').textContent = cd
      ? `Идёт отсчёт · раунд ${state.round + 1} — игра вот-вот начнётся!`
      : `Ожидание начала игры · лобби · раунд ${state.round + 1} · ${B.modeLabel(publicMode())}`;
    $('waitAvatar').innerHTML = B.avatarHTML(p, B.teamOfRole(role), 'lg', meta);
    $('waitName').textContent = B.displayName(p);
    const wr = $('waitRole');
    wr.textContent = B.roleLabel(role); wr.className = 'chip ' + (B.teamOfRole(role) || '');
    $('waitGoal').textContent = role ? goalText(role, publicMode(), publicGoal()) : '';
    $('waitJoin').textContent = cd ? 'Игра начинается…' : 'Вы в комнате ожидания. Оператор запустит отсчёт — бой начнётся автоматически.';
    $('waitRoomHint').textContent = cd
      ? 'Приготовьтесь: после отсчёта откроется арена и управление.'
      : 'Ждите в этой вкладке. Когда оператор запустит раунд, игра начнётся автоматически.';
    const list = (state.players || []).filter(x => x.online && x.role);
    const roster = $('waitRoster');
    if (!list.length) {
      roster.innerHTML = '<div class="small muted">Пока никто не выбрал роль. Вы будете первым.</div>';
    } else {
      roster.innerHTML = list.map(x => {
        const me = x.id === pid;
        return `<div class="waitRow ${me ? 'me' : ''}">${B.avatarHTML(x, B.teamOfRole(x.role), 'sm', meta)}<span class="nm">${B.esc(x.name)} #${x.num}${me ? ' <span class="badge">ВЫ</span>' : ''}</span><span class="rl">${B.esc(B.roleLabel(x.role))}${x.online ? '' : ' · нет связи'}</span></div>`;
      }).join('');
    }
    // если открыт оверлей отсчёта — обновим и его
    if (cd) {
      $('cdNum').textContent = String(Math.max(1, Math.ceil(state.countdown || 1)));
      $('cdRound').textContent = `Раунд ${state.round + 1} · ${B.modeLabel(publicMode())}`;
      $('cdRole').textContent = role ? B.roleLabel(role) : 'Роль не выбрана';
      $('cdGoal').textContent = role ? goalText(role, publicMode(), publicGoal()) : '';
    }
  }

  // ---------------------------------------------------------------- results render
  function renderResults() {
    const r = state.results; if (!r) return;
    $('resTitle').textContent = B.winnerLabel(r.winner);
    $('resReason').textContent = `Раунд ${r.round} · ${r.reason}`;
    $('resScore').innerHTML = `<span class="team-crew">ELLIC: ${r.crew_score}</span> &nbsp;—&nbsp; <span class="team-hunters">Пешие стрелки: ${r.hunters_score}</span>`;
    const rows = (r.ranking || []).map(row => {
      const meRow = row.pid === pid;
      const prize = row.rank <= 3 ? 'prize' : '';
      return `<tr class="${meRow ? 'me' : ''} ${prize}">
        <td>${row.rank}</td>
        <td>${B.avatarHTML(row, row.team, 'sm', meta)}</td>
        <td>${B.esc(row.name)} #${row.num} ${meRow ? '<span class="badge">ВЫ</span>' : ''}</td>
        <td class="team-${row.team}">${B.esc(row.role)}</td>
        <td class="dmg">${row.damage}</td></tr>`;
    }).join('');
    $('resTable').innerHTML = `<tr><th>Место</th><th>Аватар</th><th>Позывной</th><th>Роль</th><th style="text-align:right">Урон</th></tr>${rows}`;
    const nx = state.op && state.op.next_pilot ? state.op.next_pilot : null;
    // для телефона next_pilot может не приходить в state без op; покажем общую фразу
    let nextHtml = '<div class="small muted">Следующий пилот</div>';
    const cand = state.next_pilot || nx;
    if (cand) nextHtml += `<div class="row" style="margin-top:6px">${B.avatarHTML(cand, 'crew', 'sm', meta)}<b>${B.esc(cand.name)} #${cand.num}</b><span class="small muted">предложен оператору</span></div>`;
    else nextHtml += '<div class="muted" style="margin-top:4px">Оператор выберет следующего пилота</div>';
    $('resNext').innerHTML = nextHtml;
  }

  // ---------------------------------------------------------------- game HUD
  function currentRole() { const p = myProfile(); return p ? p.role : null; }
  function ownMachine() {
    const c = state && state.combat, role = currentRole();
    return c && ((c.machines || [c.machine]).find(m => role && m.id === role.machine_id) || c.machine);
  }
  function findHunterState(role) {
    if (!state || !state.combat || !state.combat.hunters) return null;
    if (!role || role.type !== 'hunter') return null;
    return state.combat.hunters.find(h => h.pid === pid) || null;
  }
  function findTurretState(role) {
    if (!state || !state.combat || !state.combat.machine) return null;
    if (!role || role.type !== 'turret') return null;
    return (ownMachine().turrets || []).find(t => t.pid === pid) || null;
  }
  function renderGameHUD() {
    if (!state || !state.combat) return;
    const c = Object.assign({}, state.combat, { machine: ownMachine() }), meP = myProfile(), p = meP, role = p ? p.role : null;
    const comp = { paused: state.phase === 'paused', playing: state.phase === 'playing' };
    if (!role) { showWaitOverlay('Бой идёт', 'Вы ждёте следующего раунда. Профиль и роль сохранятся.'); hideControls(); return; }
    const isHunter = role.type === 'hunter', isTurret = role.type === 'turret', isPilot = role.type === 'pilot';
    let view = null;
    if (isHunter) {
      const h = findHunterState(role);
      if (!h || h.inactive) { showWaitOverlay('Бой идёт', h ? 'Нет связи с вашим персонажем. Переподключение…' : 'Вы ждёте следующего раунда.'); hideControls(); return; }
      view = { x: h.x, y: h.y, yaw: (hunterYaw != null ? hunterYaw : h.yaw), side: 'hunters', h: h };
    } else if (isTurret) {
      const t = findTurretState(role);
      if (!t) { showWaitOverlay('Бой идёт', 'Турель не активна в этом раунде.'); hideControls(); return; }
      if (!turret.init) { turret.yaw = (state.me && state.me.aim_yaw != null) ? state.me.aim_yaw : t.yaw; turret.init = true; }
      view = { x: c.machine.x, y: c.machine.y, yaw: turret.yaw, side: 'crew', t: t };
    } else if (isPilot) {
      view = { x: c.machine.x, y: c.machine.y, yaw: c.machine.yaw, side: 'crew', pilot: true };
    }
    localMe = { p, role, view, hunter: isHunter ? findHunterState(role) : null, turret: isTurret ? findTurretState(role) : null };
    hideWaitOverlay();
    // Если раньше показывался оверлей ожидания, контейнер управления мог остаться скрытым —
    // при появлении роли/активного бойца возвращаем кнопки (dpad/огонь/турель).
    $('touchControls').classList.remove('hidden');
    // overlays
    const pause = $('pauseOverlay'); pause.classList.toggle('active', !!comp.paused);
    if (comp.paused) $('pauseReason').textContent = c.pause_reason || state.pause_reason || '';
    const dead = $('deadOverlay');
    const h = localMe.hunter;
    if (isHunter && h && !h.alive) {
      dead.classList.add('active');
      $('deadText').textContent = `Возрождение через ${Math.max(0, h.respawn_in || 0).toFixed(1)} с · патроны сохранятся`;
      dead.querySelector('.title').textContent = 'Вы сбиты';
      if (input.up || input.down || input.left || input.right || input.fire) clearInputs(true);
    } else dead.classList.remove('active');
    // HUD self
    const team = B.teamOfRole(role);
    $('hudSelf').innerHTML = `${B.avatarHTML(p, team, 'sm', meta)}<div><div class="who">${B.esc(p.name)} <span class="badge">ВЫ</span></div><div class="lbl">${B.roleLabel(role)}${isTurret || isPilot ? ' · ' + B.esc(c.machine.name) : ''}</div></div>`;
    // mid
    const mode = c.mode || 'timed', goal = c.goal || 0;
    let mid = `<div>Раунд ${c.round}</div>`;
    if (mode === 'timed') mid += `<div style="font-size:18px;font-weight:900">⏱ ${B.fmtTime(c.time_left)}</div>`;
    else mid += `<div style="font-weight:800">Цель экипажа: ${c.crew_score} / ${goal}</div>`;
    mid += `<div class="small"><span class="team-crew">ELLIC ${c.crew_score}</span> · <span class="team-hunters">Пешие стрелки ${c.hunter_score}</span></div>`;
    $('hudMid').innerHTML = mid;
    // right: machine or hunter state
    let right = '';
    if (isHunter && h) {
      const hearts = Array.from({ length: h.max_hp }, (_, i) => i < h.hp ? '❤️' : '🖤').join('');
      right += `<div class="hudCard"><div class="small muted">Здоровье</div><div style="font-size:17px">${hearts}</div></div>`;
      right += `<div class="hudCard"><div class="small muted">Патроны</div><div style="font-size:18px;font-weight:900">${h.ammo} / ${h.max_ammo}</div></div>`;
      if (h.protect_in > 0) right += `<div class="hudCard" style="color:#7dd3fc">🛡 Защита ${h.protect_in.toFixed(1)} с</div>`;
    } else if ((isTurret || isPilot) && c.machine) {
      const m = c.machine;
      right += `<div class="hudCard"><div class="small muted">Броня ELLIC</div><div class="bar"><i style="width:${Math.max(0, m.armor / Math.max(1, m.max_armor) * 100)}%"></i></div><div class="small">${m.armor} / ${m.max_armor}</div></div>`;
      right += `<div class="hudCard"><div class="small muted">Корпус ELLIC</div><div class="bar hull"><i style="width:${Math.max(0, m.hull / Math.max(1, m.max_hull) * 100)}%"></i></div><div class="small">${m.hull} / ${m.max_hull}</div></div>`;
      const st = m.moving ? '🚀 ELLIC движется' : 'ELLIC стоит';
      right += `<div class="hudCard" style="font-weight:800">${st}</div>`;
    }
    $('hudRight').innerHTML = right;
    // bottom left
    let bl = '';
    if (isHunter && h) {
      bl += `<div class="hudCard" style="font-size:18px;font-weight:900">🔫 ${h.ammo} / ${h.max_ammo}</div>`;
    } else if ((isTurret || isPilot)) {
      const mag = isPilot ? c.machine.pilot_mag : (localMe.turret ? localMe.turret.mag : 0);
      const max = isPilot ? c.machine.pilot_max_mag : (localMe.turret ? localMe.turret.max_mag : 0);
      bl += `<div class="hudCard"><div class="small muted">${isPilot ? 'Основное орудие' : 'Турель ' + (role.seat + 1)}</div><div style="font-size:18px;font-weight:900">🔫 ${mag} / ${max}</div></div>`;
    }
    $('hudBottomLeft').innerHTML = bl;
    // bottom right + hint
    let br = '', hint = '';
    if (isHunter && h) {
      if (h.ammo <= 0) {
        if (h.respawn_in > 0) hint = 'Вы сбиты…';
        else if (h.nearest_pickup) hint = `Пусто · ближайший запас ${arrowFor(h.nearest_pickup.rel_angle)} ${h.nearest_pickup.dist} м (+${h.nearest_pickup.amount})`;
        else if (h.pickup_wait != null) hint = `Пусто · все запасы перезаряжаются, ближайший через ${Number(h.pickup_wait).toFixed(1)} с`;
        else hint = 'Пусто · найди точку подбора патронов';
      } else {
        hint = '';
        br += `<div class="hudCard small muted">+1 у края круга · +3 ближе к центру</div>`;
      }
    } else if ((isTurret || isPilot) && c.machine) {
      if (isPilot) hint = '';
      else if (localMe.turret && localMe.turret.mag <= 0) {
        if (state.me && state.me.nearest_box) hint = `Пусто. Попади по коробке ${arrowFor(state.me.nearest_box.rel_angle)} ${state.me.nearest_box.dist} м`;
        else if (state.me && state.me.box_wait != null) hint = `Пусто · коробки перезаряжаются, ближайшая через ${Number(state.me.box_wait).toFixed(1)} с`;
        else hint = 'Пусто. Попади по коробке';
      }
      if (state.me && state.me.boxes && isTurret) {
        const bx = state.me.boxes.map(b => `<span class="chip ${b.ready ? 'crew' : ''}">Коробка ${String.fromCharCode(65 + b.idx)}: ${b.ready ? 'готова' : b.cd.toFixed(1) + ' с'}</span>`).join(' ');
        br += `<div class="hudCard"><div class="small muted">Коробки (только ваше орудие)</div><div class="row" style="justify-content:flex-end">${bx}</div></div>`;
      }
    }
    $('hudBottomRight').innerHTML = br;
    const fh = $('fireHint'); fh.style.display = hint ? 'block' : 'none'; fh.textContent = hint;
    // controls visibility
    const tc = $('touchControls');
    const dpad = $('dpad'), tt = $('turretTurn'), fire = $('btnFire');
    const canControl = !isPilot && !comp.paused && !(isHunter && h && !h.alive);
    dpad.classList.toggle('hidden', !(isHunter && canControl));
    tt.classList.toggle('hidden', !(isTurret && canControl));
    fire.classList.toggle('hidden', !(canControl && (isHunter || isTurret)));
    $('aimDragHint').classList.toggle('hidden', !(isTurret && canControl));
    if (isPilot) {
      showWaitOverlay('Ты пилот', 'Управление на телефоне отключено. Играй в штатном клиенте ELLIC (для теста — симулятор пилота на ПК).');
    }
  }
  function arrowFor(rel) {
    const a = ((rel + 540) % 360) - 180;
    if (Math.abs(a) <= 22) return '↑';
    if (a > 0) return a <= 70 ? '↗' : (a <= 115 ? '→' : '↘');
    return a >= -70 ? '↖' : (a >= -115 ? '←' : '↙');
  }
  function showWaitOverlay(title, text) {
    const el = $('waitRoundOverlay'); el.classList.add('active');
    el.querySelector('.title').textContent = title; el.querySelector('.muted').textContent = text;
  }
  function hideWaitOverlay() { $('waitRoundOverlay').classList.remove('active'); }
  function hideControls() { $('touchControls').classList.add('hidden'); }

  // ---------------------------------------------------------------- touch input
  function setupTouch() {
    const map = { up: 'btnUp', down: 'btnDown', left: 'btnLeft', right: 'btnRight', fire: 'btnFire' };
    const pressBtn = (act, token, el) => {
      btnPtrs[act].add(token); el.classList.add('on');
      if (act === 'fire') {
        const r = currentRole();
        if (r && r.type === 'turret') turret.fire = true; else input.fire = true;
      } else input[act] = true;
      onInputChanged();
    };
    const releaseBtn = (act, token, el) => {
      btnPtrs[act].delete(token);
      if (btnPtrs[act].size === 0) {
        el.classList.remove('on');
        if (act === 'fire') { input.fire = false; turret.fire = false; } else input[act] = false;
      }
      onInputChanged();
    };
    Object.keys(map).forEach(act => {
      const el = $(map[act]); if (!el) return;
      // Касания обрабатываем через touch-события (с preventDefault), а мышь/перо — через pointer/mouse.
      // Так удержание кнопки не срывается браузером на телефоне (скролл/контекстное меню/pointercancel).
      const tdown = ev => {
        if (ev.cancelable) ev.preventDefault();
        for (const t of ev.changedTouches) pressBtn(act, 't' + t.identifier, el);
      };
      const tup = ev => {
        for (const t of ev.changedTouches) releaseBtn(act, 't' + t.identifier, el);
      };
      el.addEventListener('touchstart', tdown, { passive: false });
      el.addEventListener('touchend', tup);
      el.addEventListener('touchcancel', tup);
      el.addEventListener('contextmenu', ev => ev.preventDefault());
      if (window.PointerEvent) {
        const pdown = ev => {
          if (ev.pointerType === 'touch') return;
          ev.preventDefault();
          try { el.setPointerCapture(ev.pointerId); } catch (e) {}
          pressBtn(act, 'p' + ev.pointerId, el);
        };
        const pup = ev => {
          if (ev.pointerType === 'touch') return;
          releaseBtn(act, 'p' + ev.pointerId, el);
        };
        el.addEventListener('pointerdown', pdown);
        el.addEventListener('pointerup', pup);
        el.addEventListener('pointercancel', pup);
        el.addEventListener('lostpointercapture', pup);
      } else {
        const mdown = ev => {
          if (ev.button != null && ev.button !== 0) return;
          ev.preventDefault();
          pressBtn(act, 'm', el);
        };
        const mup = () => releaseBtn(act, 'm', el);
        el.addEventListener('mousedown', mdown);
        el.addEventListener('mouseup', mup);
        el.addEventListener('mouseleave', mup);
      }
    });
    // Клавиатура на ПК (HTML-страница в браузере): WASD / стрелки — идти и поворачивать.
    const keyMap = { ArrowUp: 'up', KeyW: 'up', ArrowDown: 'down', KeyS: 'down',
                     ArrowLeft: 'left', KeyA: 'left', ArrowRight: 'right', KeyD: 'right' };
    const isTyping = ev => {
      const t = ev.target && ev.target.tagName ? ev.target.tagName.toLowerCase() : '';
      return t === 'input' || t === 'textarea' || t === 'select' || (ev.target && ev.target.isContentEditable);
    };
    window.addEventListener('keydown', ev => {
      const act = keyMap[ev.code]; if (!act || isTyping(ev)) return;
      const role = currentRole();
      if (!state || state.phase !== 'playing' || !role || role.type !== 'hunter') return;
      ev.preventDefault();
      if (keysHeld.has(ev.code)) return;
      keysHeld.add(ev.code);
      keyInput[act] = true;
      onInputChanged();
    });
    window.addEventListener('keyup', ev => {
      const act = keyMap[ev.code]; if (!act) return;
      keysHeld.delete(ev.code);
      if (![...keysHeld].some(k => keyMap[k] === act)) keyInput[act] = false;
      onInputChanged();
    });
    // turret turn buttons
    const tl = $('tLeft'), tr = $('tRight');
    const tdown = (dir) => ev => { ev.preventDefault(); try { ev.currentTarget.setPointerCapture(ev.pointerId); } catch (e) {} turret.turning = dir; ev.currentTarget.classList.add('on'); };
    const tup = ev => { turret.turning = 0; ev.currentTarget.classList.remove('on'); sendTurretInput(); };
    if (tl) { tl.addEventListener('pointerdown', tdown(-1)); tl.addEventListener('pointerup', tup); tl.addEventListener('pointercancel', tup); }
    if (tr) { tr.addEventListener('pointerdown', tdown(1)); tr.addEventListener('pointerup', tup); tr.addEventListener('pointercancel', tup); }
    // drag on canvas for turret
    canvas.addEventListener('pointerdown', ev => {
      if (!localMe || !localMe.role || localMe.role.type !== 'turret') return;
      ev.preventDefault(); turret.dragId = ev.pointerId; turret.lastX = ev.clientX;
      try { canvas.setPointerCapture(ev.pointerId); } catch (e) {}
    });
    canvas.addEventListener('pointermove', ev => {
      if (turret.dragId !== ev.pointerId) return;
      const dx = ev.clientX - turret.lastX; turret.lastX = ev.clientX;
      turret.yaw = norm(turret.yaw + dx * 0.22);
      sendTurretInput();
    });
    const endDrag = ev => { if (turret.dragId === ev.pointerId) turret.dragId = null; };
    canvas.addEventListener('pointerup', endDrag);
    canvas.addEventListener('pointercancel', endDrag);
    // periodic inputs
    setInterval(() => {
      if (!state) return;
      const role = currentRole();
      if (!role) return;
      if (state.phase === 'playing' && role.type === 'hunter') sendHunterInput();
      if (state.phase === 'playing' && role.type === 'turret') sendTurretInput();
    }, 110);
    const updateOrientation = () => document.body.classList.toggle('portrait', window.innerHeight > window.innerWidth);
    document.addEventListener('visibilitychange', () => { if (document.hidden) clearInputs(true); });
    window.addEventListener('blur', () => clearInputs(true));
    window.addEventListener('resize', () => { resizeCanvas(); updateOrientation(); });
    window.addEventListener('orientationchange', () => {
      updateOrientation();
      scheduleResize();
    });
    if (window.visualViewport) {
      window.visualViewport.addEventListener('resize', () => { updateOrientation(); scheduleResize(); });
      window.visualViewport.addEventListener('scroll', () => { try { window.scrollTo(0, 0); } catch (e) {} scheduleResize(); });
    }
    updateOrientation();
    document.body.addEventListener('touchstart', () => {}, { passive: true });
  }
  // После поворота телефона некоторые браузеры сообщают старые размеры — пересчитываем несколько раз.
  function scheduleResize() {
    requestAnimationFrame(() => resizeCanvas());
    setTimeout(() => { try { window.scrollTo(0, 0); } catch (e) {} resizeCanvas(); }, 120);
    setTimeout(() => resizeCanvas(), 350);
  }
  // Полный запрет самостоятельного масштабирования страницы на телефоне:
  // щипок двумя пальцами, двойное касание и «жест» iOS Safari. Арена всегда вписана в экран
  // в текущей ориентации (портрет/ландшафт), управление не теряется.
  // Важно: в игре двухпальцевые нажатия (поворот + огонь) — это штатное управление, поэтому
  // в in-game масштаб блокируется через CSS touch-action:none на слоях игры, а не отменой касаний.
  function setupZoomGuard() {
    const block = ev => { if (ev.cancelable) ev.preventDefault(); };
    // iOS Safari pinch (gesture*), Chrome/Android double-tap zoom (dblclick), Ctrl+wheel на ПК.
    document.addEventListener('gesturestart', block, { passive: false });
    document.addEventListener('gesturechange', block, { passive: false });
    document.addEventListener('gestureend', block, { passive: false });
    document.addEventListener('dblclick', block, { passive: false });
    document.addEventListener('wheel', ev => { if (ev.ctrlKey) block(ev); }, { passive: false });
    // Вне боя (лобби/комната ожидания) щипок двумя пальцами тоже не масштабирует страницу:
    // вертикальная прокрутка одним пальцем при этом работает.
    document.addEventListener('touchmove', ev => {
      if (document.body.classList.contains('in-game')) return;
      if (ev.touches && ev.touches.length > 1) block(ev);
    }, { passive: false });
    // Safari: не даём «залипнуть» увеличенному виду после смены ориентации/возврата к вкладке.
    window.addEventListener('pageshow', () => { try { window.scrollTo(0, 0); } catch (e) {} scheduleResize(); });
  }
  function norm(a) { a = a % 360; if (a > 180) a -= 360; if (a < -180) a += 360; return a; }
  function onInputChanged() {
    const role = currentRole();
    if (!state || state.phase !== 'playing' || !role) return;
    if (role.type === 'hunter') sendHunterInput();
    else if (role.type === 'turret') sendTurretInput();
  }
  function sendHunterInput() {
    if (!pid || !state || state.phase !== 'playing') return;
    lastInputSent = Date.now();
    const fwd = ((input.up || keyInput.up) ? 1 : 0) - ((input.down || keyInput.down) ? 1 : 0);
    const turn = ((input.right || keyInput.right) ? 1 : 0) - ((input.left || keyInput.left) ? 1 : 0);
    fetch('/api/action', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ pid: pid, type: 'hunter_input', fwd: fwd, turn: turn, fire: !!input.fire }) }).catch(() => {});
  }
  function sendTurretInput() {
    if (!pid || !state || state.phase !== 'playing') return;
    lastTurretSent = Date.now();
    fetch('/api/action', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ pid: pid, type: 'turret_input', yaw: turret.yaw, fire: !!turret.fire }) }).catch(() => {});
    if (state.me && localMe && localMe.role && localMe.role.type === 'turret') { /* оптимистично */ }
  }
  function clearInputs(sendNeutral) {
    Object.keys(btnPtrs).forEach(k => btnPtrs[k].clear());
    input = { up: false, down: false, left: false, right: false, fire: false };
    keyInput = { up: false, down: false, left: false, right: false };
    keysHeld.clear();
    turret.turning = 0; turret.fire = false; turret.dragId = null;
    ['btnUp', 'btnDown', 'btnLeft', 'btnRight', 'btnFire', 'tLeft', 'tRight'].forEach(id => { const e = $(id); if (e) e.classList.remove('on'); });
    if (sendNeutral && pid && state && state.phase === 'playing') {
      const role = currentRole();
      fetch('/api/action', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ pid: pid, type: 'hunter_input', fwd: 0, turn: 0, fire: false }) }).catch(() => {});
      if (role && role.type === 'turret') fetch('/api/action', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ pid: pid, type: 'turret_input', yaw: turret.yaw, fire: false }) }).catch(() => {});
    }
  }

  // ---------------------------------------------------------------- raycaster rendering
  function resizeCanvas() {
    if (!canvas) return;
    const vv = window.visualViewport;
    const cw = canvas.clientWidth || (vv ? vv.width : window.innerWidth) || window.innerWidth;
    const ch = canvas.clientHeight || (vv ? vv.height : window.innerHeight) || window.innerHeight;
    if (cw <= 0 || ch <= 0) return;
    viewW = cw; viewH = ch;
    // Повышенное внутреннее разрешение (до 1080 px по ширине): графика на телефоне и ПК заметно чётче.
    // Верхний предел щадит батарею/CPU при 8–12 телефонах; при необходимости снижается через ?q=low.
    const lowQ = /[?&]q=low\b/.test(location.search);
    const iw = lowQ ? Math.max(320, Math.min(480, Math.round(cw * 0.55))) : Math.max(560, Math.min(1080, Math.round(cw * 0.95)));
    const ih = Math.max(240, Math.min(1200, Math.round(iw * ch / cw)));
    if (canvas.width !== iw || canvas.height !== ih) { canvas.width = iw; canvas.height = ih; }
  }
  function cellSolid(walls, x, y) {
    if (x < 0 || y < 0 || x >= (walls[0] ? walls[0].length : 0) || y >= walls.length) return true;
    const c = walls[y][x]; return c === '#' || c === 'C';
  }
  function castRay(walls, px, py, ang) {
    const dx = Math.cos(ang), dy = Math.sin(ang);
    let mapX = Math.floor(px), mapY = Math.floor(py);
    const deltaX = Math.abs(1 / (dx || 1e-9)), deltaY = Math.abs(1 / (dy || 1e-9));
    let stepX, stepY, sideDistX, sideDistY, side = 0;
    if (dx < 0) { stepX = -1; sideDistX = (px - mapX) * deltaX; } else { stepX = 1; sideDistX = (mapX + 1 - px) * deltaX; }
    if (dy < 0) { stepY = -1; sideDistY = (py - mapY) * deltaY; } else { stepY = 1; sideDistY = (mapY + 1 - py) * deltaY; }
    let hit = false, cell = '#', iter = 0;
    while (!hit && iter++ < 80) {
      if (sideDistX < sideDistY) { sideDistX += deltaX; mapX += stepX; side = 0; }
      else { sideDistY += deltaY; mapY += stepY; side = 1; }
      if (mapX < 0 || mapY < 0 || mapX >= walls[0].length || mapY >= walls.length) { hit = true; cell = '#'; break; }
      const c = walls[mapY][mapX];
      if (c === '#' || c === 'C') { hit = true; cell = c; }
    }
    const dist = side === 0 ? (mapX - px + (1 - stepX) / 2) / (dx || 1e-9) : (mapY - py + (1 - stepY) / 2) / (dy || 1e-9);
    return { dist: Math.max(0.05, dist), side, cell };
  }
  // Плавный локальный поворот охотника между опросами сервера (кадры rAF, не рывки по 15°):
  // повторяет разгон/торможение сервера и мягко подтягивается к его yaw.
  function updateHunterView(dt) {
    const h = localMe && localMe.hunter;
    if (!h || !localMe.view) return;
    const playing = state && state.phase === 'playing';
    if (!playing || !h.alive) {
      hunterYaw = h.yaw; hunterTurnVel = 0;
      localMe.view.yaw = h.yaw;
      return;
    }
    if (hunterYaw == null || Math.abs(norm(h.yaw - hunterYaw)) > 45) {
      hunterYaw = h.yaw; hunterTurnVel = 0;
    }
    const turnIn = ((input.right || keyInput.right) ? 1 : 0) - ((input.left || keyInput.left) ? 1 : 0);
    const maxTurn = state.hunter_turn_speed || 120;
    const targetVel = turnIn * maxTurn;
    const turnRate = (!turnIn || hunterTurnVel * turnIn < 0) ? maxTurn / 0.10 : maxTurn / 0.45;
    if (hunterTurnVel < targetVel) hunterTurnVel = Math.min(targetVel, hunterTurnVel + turnRate * dt);
    else if (hunterTurnVel > targetVel) hunterTurnVel = Math.max(targetVel, hunterTurnVel - turnRate * dt);
    hunterYaw = norm(hunterYaw + hunterTurnVel * dt);
    const err = norm(h.yaw - hunterYaw);
    const gain = Math.abs(err) > 8 ? 14 : 6;
    hunterYaw = norm(hunterYaw + err * Math.min(1, dt * gain));
    localMe.view.yaw = hunterYaw;
  }
  function frame(ts) {
    if (!rafRun) return;
    const dt = Math.min(0.1, (ts - lastRaf) / 1000 || 0);
    lastRaf = ts;
    if (state && (state.phase === 'playing' || state.phase === 'paused')) {
      if (localMe && localMe.role && localMe.role.type === 'hunter') updateHunterView(dt);
      if (turret.turning && localMe && localMe.role && localMe.role.type === 'turret') {
        turret.yaw = norm(turret.yaw + turret.turning * 110 * dt);
        if (Math.floor(ts / 110) !== Math.floor((ts - dt * 1000) / 110)) sendTurretInput();
      }
      renderWorld(ts);
      if (alertUntil && ts > alertUntil) { $('alertBanner').style.display = 'none'; alertUntil = 0; }
    }
    requestAnimationFrame(frame);
  }
  function renderWorld(ts) {
    if (!ctx || !state || !state.map) return;
    resizeCanvas();
    const W = canvas.width, H = canvas.height;
    if (W < 10 || H < 10) return;
    const map = state.map, c = state.combat;
    const viewer = localMe && localMe.view;
    ctx.clearRect(0, 0, W, H);
    if (!viewer) { ctx.fillStyle = '#050a14'; ctx.fillRect(0, 0, W, H); return; }
    const px = viewer.x, py = viewer.y, yawDeg = viewer.yaw;
    const yaw = yawDeg * Math.PI / 180;
    const fovDeg = 78, halfFov = fovDeg * Math.PI / 360;
    const tanHalf = Math.tan(halfFov);
    const focal = (W * 0.5) / tanHalf;
    // ??????? ????? ?????? VR-????? vrPrototype: ????? (cx,cy), ?????? 10 ?, ???????? 1.15 ?, ???? (cx, cy?15.5)
    const cx = map.cx != null ? map.cx : 16, cy = map.cy != null ? map.cy : 12;
    const R = map.radius || 10.0, RC = map.center_radius || 1.15;
    const role = localMe.role;
    const isHunterView = role && role.type === 'hunter';
    const eye = isHunterView ? 1.6 : 1.72;
    // Прицел (центр экрана) должен смотреть на врага, а не над ним. Камера чуть наклонена вниз:
    // центральный луч проходит через корпус цели (≈0.8 м) на средней дистанции боя. Горизонт
    // поднимается на focal*tan(pitch), поэтому ступни/спрайты остаются на полу, а перекрестие
    // оказывается на уровне груди врага на любой разумной дистанции (вертикального прицела нет).
    const aimTargetZ = 0.8;
    const aimRefDist = isHunterView ? 7.5 : 8.0;
    const pitchTan = Math.max(0, (eye - aimTargetZ) / aimRefDist);
    const horizon = H * 0.5 - focal * pitchTan;
    const cosY = Math.cos(yaw), sinY = Math.sin(yaw);
    // ???? ? ??????? ???
    let g = ctx.createLinearGradient(0, 0, 0, horizon);
    g.addColorStop(0, '#060d1c'); g.addColorStop(0.72, '#12294d'); g.addColorStop(1, '#274c80');
    ctx.fillStyle = g; ctx.fillRect(0, 0, W, horizon);
    g = ctx.createLinearGradient(0, horizon, 0, H);
    g.addColorStop(0, '#2a4e7c'); g.addColorStop(0.25, '#193454'); g.addColorStop(1, '#070f1d');
    ctx.fillStyle = g; ctx.fillRect(0, horizon, W, H - horizon);
    // мягкое свечение над горизонтом (зимняя дымка)
    let hg = ctx.createRadialGradient(W * 0.5, horizon, 8, W * 0.5, horizon, W * 0.62);
    hg.addColorStop(0, 'rgba(125,211,252,.24)'); hg.addColorStop(0.45, 'rgba(56,189,248,.07)'); hg.addColorStop(1, 'rgba(0,0,0,0)');
    ctx.save(); ctx.beginPath(); ctx.rect(0, Math.max(0, horizon - 110), W, 220); ctx.clip();
    ctx.fillStyle = hg; ctx.fillRect(0, Math.max(0, horizon - 110), W, 220); ctx.restore();
    // ????????????? ???????? ????? ???? (?????) ?? ?????
    const project = (wx, wy, wz) => {
      const dx = wx - px, dy = wy - py;
      const fwd = dx * cosY + dy * sinY;
      if (fwd <= 0.12) return null;
      const right = -dx * sinY + dy * cosY;
      return { x: W * 0.5 + (right / fwd) * focal, y: horizon - ((wz - eye) / fwd) * focal, d: fwd };
    };
    const drawGroundCircle = (radius, z, color, width, dash) => {
      ctx.save(); ctx.strokeStyle = color; ctx.lineWidth = width; if (dash) ctx.setLineDash(dash);
      ctx.beginPath(); let started = false;
      const N = 144;
      for (let i = 0; i <= N; i++) {
        const a = i / N * Math.PI * 2;
        const pr = project(cx + Math.cos(a) * radius, cy + Math.sin(a) * radius, z);
        if (!pr) { started = false; continue; }
        if (!started) { ctx.moveTo(pr.x, pr.y); started = true; } else ctx.lineTo(pr.x, pr.y);
      }
      ctx.stroke(); ctx.restore();
    };
    // ??????? ?????-?????? 11 ? ?? ?????? 6.36 ? ? ???????? (??? ? ?????? ??????? ?????)
    drawGroundCircle(R + 1.0, 6.36, 'rgba(250,204,21,.25)', Math.max(1, H * 0.004), [6, 5]);
    const bulbCols = ['#f87171', '#facc15', '#fff7e0'];
    for (let i = 0; i < 48; i++) {
      const a = i / 48 * Math.PI * 2;
      const pr = project(cx + Math.cos(a) * (R + 1.0), cy + Math.sin(a) * (R + 1.0), 6.26);
      if (!pr || pr.x < -10 || pr.x > W + 10 || pr.y < -10 || pr.y > horizon + 40) continue;
      ctx.fillStyle = bulbCols[i % 3]; ctx.globalAlpha = 0.85;
      ctx.beginPath(); ctx.arc(pr.x, pr.y, Math.max(1.5, H * 0.006 * (5 / Math.max(2, pr.d))), 0, Math.PI * 2); ctx.fill();
    }
    ctx.globalAlpha = 1;
    // ??????? ?????? 20 ? ? ??????????? ????????
    drawGroundCircle(R, 0.03, '#facc15', Math.max(2, H * 0.014));
    drawGroundCircle(R - 0.25, 0.03, 'rgba(255,236,170,.4)', Math.max(1, H * 0.004));
    drawGroundCircle(RC, 0.035, '#facc15', Math.max(1.5, H * 0.008));
    ctx.save(); ctx.strokeStyle = 'rgba(250,204,21,.6)'; ctx.lineWidth = Math.max(1, H * 0.005);
    for (let i = 0; i < 4; i++) {
      const a = i * Math.PI / 4 + Math.PI / 8;
      const p1 = project(cx - Math.cos(a) * RC, cy - Math.sin(a) * RC, 0.035);
      const p2 = project(cx + Math.cos(a) * RC, cy + Math.sin(a) * RC, 0.035);
      if (p1 && p2) { ctx.beginPath(); ctx.moveTo(p1.x, p1.y); ctx.lineTo(p2.x, p2.y); ctx.stroke(); }
    }
    ctx.restore();
    // ????
    ctx.fillStyle = 'rgba(230,242,255,.55)';
    for (let i = 0; i < 34; i++) {
      const sx = ((i * 173.3 + (ts || 0) * 0.012 * (1 + i % 3)) % W + W) % W;
      const sy = ((i * 97.7 + (ts || 0) * 0.03 * (1 + i % 4)) % (H * 0.9) + 10) % (H * 0.9) + 10;
      ctx.fillRect(sx, sy, 1.6, 1.6);
    }
    if (!c) return;
    const m = c.machine;
    const sprites = [];
    const add = (x, y, dist, kind, data, radius) => sprites.push({ x, y, dist, kind, data, radius });
    for (const tr of (map.trees || [])) {
      const tx = Array.isArray(tr) ? tr[0] : tr.x, ty = Array.isArray(tr) ? tr[1] : tr.y;
      add(tx, ty, Math.hypot(tx - px, ty - py), 'tree', {}, 2.2);
    }
    // ???????, ????????????? ??????????? ???????? ?? ?????
    for (const b of (map.boxes || [])) if (b.ready !== false) add(b.x, b.y, Math.hypot(b.x - px, b.y - py), 'box', b, 0.62);
    for (const pk of (map.pickups || [])) if (pk.ready !== false) add(pk.x, pk.y, Math.hypot(pk.x - px, pk.y - py), 'pickup', pk, 0.55);
    if (isHunterView) {
      for (const machine of (c.machines || [m])) {
        if (machine.hull > 0) add(machine.x, machine.y, Math.hypot(machine.x - px, machine.y - py), 'machine', machine, 1.5);
      }
      for (const h of (c.hunters || [])) {
        if (h.pid === pid || !h.alive || h.inactive) continue;
        add(h.x, h.y, Math.hypot(h.x - px, h.y - py), 'hunter', h, 0.55);
      }
    } else if (role.type === 'turret' || role.type === 'pilot') {
      for (const machine of (c.machines || [m])) {
        if (machine.id !== ownMachine().id && machine.hull > 0) add(machine.x, machine.y, Math.hypot(machine.x - px, machine.y - py), 'machine', machine, 1.5);
      }
      for (const h of (c.hunters || [])) {
        if (!h.alive || h.inactive || !h.online) continue;
        add(h.x, h.y, Math.hypot(h.x - px, h.y - py), 'hunter', h, 0.55);
      }
    }
    sprites.sort((a, b) => b.dist - a.dist);
    for (const sp of sprites) {
      const dxw = sp.x - px, dyw = sp.y - py;
      const rel = norm(Math.atan2(dyw, dxw) * 180 / Math.PI - yawDeg);
      if (Math.abs(rel) > fovDeg * 0.62 + 20) continue;
      const relRad = rel * Math.PI / 180;
      const cam = Math.tan(relRad) / tanHalf;
      const sx = (cam + 1) * 0.5 * W;
      if (sx < -W * 0.45 || sx > W * 1.45) continue;
      // Единая проекция с полом: ступни на полу (horizon + eye*focal/dist), размер = focal/dist.
      // Раньше размер и низ спрайта считались от H*0.45 и не совпадали с проекцией пола — игроки «парили».
      const scale = focal / Math.max(0.3, sp.dist);
      const bottom = horizon + (eye * focal) / Math.max(0.3, sp.dist);
      if (sp.kind === 'tree') { drawTreeSprite(ctx, sx, bottom, scale); continue; }
      if (sp.kind === 'machine') drawMachine(ctx, sx, bottom, scale, sp.data, meta, (role.type === 'hunter'));
      else if (sp.kind === 'hunter') drawHunterSprite(ctx, sx, bottom, scale, sp.data, meta, ts);
      else if (sp.kind === 'box') drawBoxSprite(ctx, sx, bottom, scale, sp.data, ts, state);
      else if (sp.kind === 'pickup') drawPickupSprite(ctx, sx, bottom, scale, sp.data, ts, state, localMe);
      drawLabelsForSprite(ctx, sp, sx, bottom, scale, W, H, meta, role, state, ts);
    }
    // трассировки выстрелов (игрок видит свои и чужие очереди/попадания)
    drawShotTracers(ctx, W, H, project, focal, eye, role, state, px, py, yawDeg, meta);
    // лёгкая виньетка для глубины кадра
    let vg = ctx.createRadialGradient(W * 0.5, H * 0.5, Math.min(W, H) * 0.36, W * 0.5, H * 0.5, Math.max(W, H) * 0.72);
    vg.addColorStop(0, 'rgba(0,0,0,0)'); vg.addColorStop(1, 'rgba(0,0,0,.4)');
    ctx.fillStyle = vg; ctx.fillRect(0, 0, W, H);
    drawViewModel(ctx, W, H, role, meta, state, localMe, ts);
  }
  const TRACER_LIFE = 0.24;
  function colorA(hex, a) {
    const h = String(hex || '#38bdf8').replace('#', '');
    const v = h.length === 3 ? h.split('').map(c => c + c).join('') : h.padEnd(6, '0').slice(0, 6);
    const n = parseInt(v, 16);
    if (!isFinite(n)) return `rgba(125,211,252,${a})`;
    return `rgba(${(n >> 16) & 255},${(n >> 8) & 255},${n & 255},${a})`;
  }
  function drawShotTracers(ctx, W, H, project, focal, eye, role, state, px, py, yawDeg, meta) {
    const shots = (state && state.shots) || [];
    if (!shots.length) return;
    const nowMs = performance.now();
    const ageExtra = Math.max(0, Math.min(0.35, (nowMs - stateAt) / 1000));
    const map = state.map || {};
    const boxes = map.boxes || [], hunters = (state.combat && state.combat.hunters) || [];
    const machines = state.combat ? (state.combat.machines || [state.combat.machine]) : [];
    const isHunterView = role && role.type === 'hunter';
    ctx.save();
    for (const sh of shots) {
      const age = (Number(sh.age) || 0) + ageExtra;
      if (age < 0 || age > TRACER_LIFE) continue;
      const fade = Math.max(0, 1 - age / TRACER_LIFE);
      const x1 = Number(sh.x1), y1 = Number(sh.y1), x2 = Number(sh.x2), y2 = Number(sh.y2);
      if (!isFinite(x1) || !isFinite(y1) || !isFinite(x2) || !isFinite(y2)) continue;
      const own = Math.hypot(x1 - px, y1 - py) < 0.35;
      // высота конца трассы: коробка/охотник/ELLIC/стена
      let z2 = 0.95;
      if (sh.hit) {
        z2 = 0.8;
        if (boxes.some(b => Math.hypot(b.x - x2, b.y - y2) < 0.9)) z2 = 0.45;
        else if (machines.some(machine => Math.hypot(machine.x - x2, machine.y - y2) < 0.9)) z2 = 0.72;
        else if (!hunters.some(h => Math.hypot(h.x - x2, h.y - y2) < 0.8)) z2 = 0.65;
      }
      const pe = project(x2, y2, z2);
      if (!pe) continue;
      let ps = null;
      if (own) {
        // собственный выстрел: начало — у ствола внизу экрана (проекция собственной позиции не видна)
        const muzzleX = isHunterView ? W * 0.66 : (role.type === 'turret' ? W * (sh.id % 2 ? 0.90 : 0.10) : W * 0.5);
        ps = { x: muzzleX, y: H * 0.9 };
      } else {
        // чужой выстрел: начало в мире (из ствола стрелка)
        const fromMachine = machines.some(machine => Math.hypot(machine.x - x1, machine.y - y1) < 0.5);
        const z1 = fromMachine ? 0.95 : 1.25;
        ps = project(x1, y1, z1);
        if (ps) {
          // если начало чуть позади камеры — подтягиваем к границе экрана
          if (ps.x < -40 || ps.x > W + 40) continue;
        }
      }
      if (!ps) continue;
      ctx.save();
      ctx.globalCompositeOperation = 'lighter';
      // дымчатый след + яркое ядро
      ctx.strokeStyle = colorA(sh.color, 0.28 * fade); ctx.lineWidth = Math.max(3, H * 0.014); ctx.lineCap = 'round';
      ctx.beginPath(); ctx.moveTo(ps.x, ps.y); ctx.lineTo(pe.x, pe.y); ctx.stroke();
      ctx.strokeStyle = colorA(sh.color, 0.85 * fade); ctx.lineWidth = Math.max(1.5, H * 0.0045);
      ctx.beginPath(); ctx.moveTo(ps.x, ps.y); ctx.lineTo(pe.x, pe.y); ctx.stroke();
      ctx.strokeStyle = `rgba(255,255,255,${(0.7 * fade).toFixed(2)})`; ctx.lineWidth = Math.max(1, H * 0.0018);
      ctx.beginPath(); ctx.moveTo(ps.x, ps.y); ctx.lineTo(pe.x, pe.y); ctx.stroke();
      if (sh.hit) {
        // вспышка попадания в точке конца
        const r = Math.max(4, H * 0.012 * (0.7 + (1 - fade) * 0.8));
        const g = ctx.createRadialGradient(pe.x, pe.y, 0, pe.x, pe.y, r * 2.4);
        g.addColorStop(0, `rgba(255,255,255,${(0.95 * fade).toFixed(2)})`);
        g.addColorStop(0.35, colorA(sh.color, 0.75 * fade));
        g.addColorStop(1, colorA(sh.color, 0));
        ctx.fillStyle = g; ctx.beginPath(); ctx.arc(pe.x, pe.y, r * 2.4, 0, Math.PI * 2); ctx.fill();
      }
      ctx.restore();
    }
    ctx.restore();
  }
  function drawTreeSprite(ctx, sx, bottom, scale) {
    const u = scale;
    const h = 4.6 * u, w = 1.9 * u;
    if (h < 6 || sx < -w * 2 || sx > ctx.canvas.width + w * 2) return;
    ctx.save();
    ctx.fillStyle = 'rgba(0,0,0,.3)'; ctx.beginPath(); ctx.ellipse(sx, bottom, w * 0.55, h * 0.045, 0, 0, Math.PI * 2); ctx.fill();
    ctx.fillStyle = '#6b4226'; ctx.fillRect(sx - w * 0.09, bottom - h * 0.18, w * 0.18, h * 0.18);
    const tiers = [[0.12, 0.52, 0.34], [0.32, 0.42, 0.30], [0.52, 0.30, 0.27]];
    for (const [y0, hw, hh] of tiers) {
      const by = bottom - h * y0;
      ctx.fillStyle = '#15803d'; ctx.beginPath(); ctx.moveTo(sx, by - h * hh); ctx.lineTo(sx - w * hw, by); ctx.lineTo(sx + w * hw, by); ctx.closePath(); ctx.fill();
      ctx.fillStyle = 'rgba(255,255,255,.16)'; ctx.beginPath(); ctx.moveTo(sx, by - h * hh); ctx.lineTo(sx + w * hw, by); ctx.lineTo(sx + w * hw * 0.2, by); ctx.closePath(); ctx.fill();
    }
    ctx.fillStyle = '#facc15'; ctx.beginPath(); ctx.arc(sx, bottom - h * 0.86, Math.max(1.5, h * 0.035), 0, Math.PI * 2); ctx.fill();
    ctx.fillStyle = '#ef4444'; ctx.beginPath(); ctx.arc(sx - w * 0.22, bottom - h * 0.36, Math.max(1.2, h * 0.022), 0, Math.PI * 2); ctx.fill();
    ctx.fillStyle = '#fde68a'; ctx.beginPath(); ctx.arc(sx + w * 0.2, bottom - h * 0.48, Math.max(1.2, h * 0.022), 0, Math.PI * 2); ctx.fill();
    ctx.restore();
  }
  function drawLabelsForSprite(ctx, sp, sx, bottom, scale, W, H, meta, role, state, ts) {
    if (sp.kind === 'hunter') {
      const h = sp.data;
      const r = Math.max(9, Math.min(17, scale * 0.22));
      const topY = bottom - 1.5 * scale;
      const ay = Math.max(r + 2, topY - r - 4);
      if (ay + r > H * 0.92) return;
      const fullName = `${h.name} #${h.num}`;
      const lbl = fullName.length > 15 ? fullName.slice(0, 14) + '…' : fullName;
      ctx.save();
      // короткий указатель от шлема к аватару: аватар над головой, а не «парит» отдельно
      ctx.strokeStyle = 'rgba(251,146,60,.7)'; ctx.lineWidth = 1.5;
      ctx.beginPath(); ctx.moveTo(sx, topY); ctx.lineTo(sx, ay + r); ctx.stroke();
      B.drawAvatar(ctx, { avatar: h.avatar, avatar_url: h.avatar_url, std_avatar: h.std_avatar, std_info: B.avatarInfo(h, meta), name: h.name }, sx, ay, r, 'hunters', meta);
      ctx.font = 'bold 10px system-ui,sans-serif'; ctx.textAlign = 'center'; ctx.textBaseline = 'bottom';
      const tw = ctx.measureText(lbl).width + 10;
      ctx.fillStyle = 'rgba(6,11,22,.78)';
      roundRect(ctx, sx - tw / 2, ay - r - 17, tw, 14, 4); ctx.fill();
      ctx.fillStyle = '#fff'; ctx.fillText(lbl, sx, ay - r - 4);
      ctx.restore();
    } else if (sp.kind === 'machine') {
      const m = sp.data;
      const r = Math.max(10, Math.min(19, scale * 0.17));
      const cabTop = bottom - 1.34 * scale;
      const ay = Math.max(r + 4, cabTop - r - 14);
      const items = [];
      if (m.pilot) items.push({ p: m.pilot, team: 'crew', text: m.name || 'ELLIC' });
      for (const t of (m.turrets || [])) { if (t.active !== false && t.profile) items.push({ p: t.profile, team: 'crew', text: 'Турель ' + (t.seat + 1) }); }
      const gap = r * 2 + 22;
      ctx.save(); ctx.textAlign = 'center';
      const n = items.length;
      items.forEach((it, i) => {
        const x = sx + (i - (n - 1) / 2) * gap;
        if (x < -20 || x > W + 20) return;
        // указатель от кабины ELLIC к аватару члена экипажа
        ctx.strokeStyle = 'rgba(125,211,252,.55)'; ctx.lineWidth = 1.5;
        ctx.beginPath(); ctx.moveTo(sx + (i - (n - 1) / 2) * Math.min(gap, 26), cabTop); ctx.lineTo(x, ay + r); ctx.stroke();
        B.drawAvatar(ctx, it.p, x, ay, r, it.team, meta);
        ctx.font = 'bold 10px system-ui,sans-serif'; ctx.textBaseline = 'bottom';
        const lbl = it.text, tw = Math.max(ctx.measureText(lbl).width + 10, r * 2 + 4);
        ctx.fillStyle = 'rgba(6,11,22,.78)'; roundRect(ctx, x - tw / 2, ay - r - 16, tw, 14, 4); ctx.fill();
        ctx.fillStyle = '#fff'; ctx.fillText(lbl, x, ay - r - 3);
      });
      ctx.restore();
    }
  }
  function roundRect(ctx, x, y, w, h, r) {
    ctx.beginPath(); ctx.moveTo(x + r, y); ctx.lineTo(x + w - r, y); ctx.quadraticCurveTo(x + w, y, x + w, y + r);
    ctx.lineTo(x + w, y + h - r); ctx.quadraticCurveTo(x + w, y + h, x + w - r, y + h); ctx.lineTo(x + r, y + h);
    ctx.quadraticCurveTo(x, y + h, x, y + h - r); ctx.lineTo(x, y + r); ctx.quadraticCurveTo(x, y, x + r, y); ctx.closePath();
  }
  function drawMachine(ctx, sx, bottom, scale, m, meta, withLabels) {
    // ELLIC (????) ? ??????????? ? ???????????????? ?????: ~1.25 ? ? ??????, 0.72 ? ? ??????.
    const u = scale;
    const bodyW = 0.72 * u, bodyH = 0.62 * u;
    const legH = 0.36 * u;
    const cy = bottom - legH - bodyH * 0.5;
    const topY = cy - bodyH * 0.5 - 0.34 * u;
    ctx.save();
    // ???? ?? ?????
    const sh = ctx.createRadialGradient(sx, bottom, 1, sx, bottom, 0.62 * u);
    sh.addColorStop(0, 'rgba(0,0,0,.55)'); sh.addColorStop(1, 'rgba(0,0,0,0)');
    ctx.fillStyle = sh; ctx.beginPath(); ctx.ellipse(sx, bottom, 0.62 * u, 0.14 * u, 0, 0, Math.PI * 2); ctx.fill();
    // ???? ? ???????? ? ????????
    for (const sgn of [-1, 1]) {
      const lx = sx + sgn * 0.2 * u;
      let lg = ctx.createLinearGradient(lx - 0.1 * u, 0, lx + 0.1 * u, 0);
      lg.addColorStop(0, '#1a2438'); lg.addColorStop(0.55, '#3b4a63'); lg.addColorStop(1, '#141c2b');
      ctx.fillStyle = lg; roundRect(ctx, lx - 0.095 * u, bottom - legH, 0.19 * u, legH - 0.05 * u, 0.05 * u); ctx.fill();
      ctx.fillStyle = '#0b1220'; roundRect(ctx, lx - 0.13 * u + sgn * 0.015 * u, bottom - 0.085 * u, 0.26 * u, 0.085 * u, 0.035 * u); ctx.fill();
      ctx.fillStyle = '#64748b'; ctx.beginPath(); ctx.arc(lx, bottom - legH * 0.55, 0.075 * u, 0, Math.PI * 2); ctx.fill();
      ctx.fillStyle = '#f59e0b'; ctx.beginPath(); ctx.arc(lx, bottom - legH * 0.55, 0.032 * u, 0, Math.PI * 2); ctx.fill();
      // ????????????
      ctx.strokeStyle = '#94a3b8'; ctx.lineWidth = Math.max(1, u * 0.025); ctx.beginPath(); ctx.moveTo(sx + sgn * 0.14 * u, bottom - legH * 0.92); ctx.lineTo(lx, bottom - legH * 0.62); ctx.stroke();
    }
    // ?????? ? ?????????? ? ??????
    let tg = ctx.createLinearGradient(sx - bodyW * 0.5, cy - bodyH * 0.5, sx + bodyW * 0.5, cy + bodyH * 0.5);
    tg.addColorStop(0, '#7186a4'); tg.addColorStop(0.45, '#3d4d67'); tg.addColorStop(1, '#1e2a3e');
    ctx.fillStyle = tg; roundRect(ctx, sx - bodyW * 0.5, cy - bodyH * 0.5, bodyW, bodyH, 0.14 * u); ctx.fill();
    ctx.strokeStyle = 'rgba(148,197,255,.45)'; ctx.lineWidth = Math.max(1, u * 0.018); ctx.stroke();
    // ??????? ?????????? ? ?????? ?????/???????
    ctx.fillStyle = '#b91c1c'; roundRect(ctx, sx - bodyW * 0.32, cy - bodyH * 0.3, bodyW * 0.64, bodyH * 0.26, 0.06 * u); ctx.fill();
    ctx.fillStyle = 'rgba(255,255,255,.18)'; roundRect(ctx, sx - bodyW * 0.28, cy - bodyH * 0.28, bodyW * 0.6, bodyH * 0.07, 0.03 * u); ctx.fill();
    ctx.fillStyle = '#0b1220'; roundRect(ctx, sx - bodyW * 0.24, cy - bodyH * 0.02, bodyW * 0.48, bodyH * 0.3, 0.05 * u); ctx.fill();
    for (let k = 0; k < 4; k++) { ctx.fillStyle = k % 2 ? '#38bdf8' : '#f59e0b'; ctx.fillRect(sx - bodyW * 0.18 + k * bodyW * 0.11, cy + bodyH * 0.08, bodyW * 0.055, bodyH * 0.09); }
    // ????????? ??????
    for (const sgn of [-1, 1]) {
      const px = sx + sgn * (bodyW * 0.5 + 0.08 * u);
      let pg = ctx.createLinearGradient(0, cy - bodyH * 0.3, 0, cy + bodyH * 0.35);
      pg.addColorStop(0, '#52627d'); pg.addColorStop(1, '#1b2638');
      ctx.fillStyle = pg; roundRect(ctx, px - 0.1 * u, cy - bodyH * 0.26, 0.2 * u, bodyH * 0.58, 0.05 * u); ctx.fill();
      ctx.fillStyle = '#0b1220'; ctx.fillRect(px - 0.045 * u, cy - bodyH * 0.26, 0.09 * u, bodyH * 0.78);
      ctx.fillStyle = '#f59e0b'; ctx.beginPath(); ctx.arc(px, cy + bodyH * 0.52, 0.045 * u, 0, Math.PI * 2); ctx.fill();
    }
    // ??????/?????? ? ??????? ???????
    let hg = ctx.createLinearGradient(0, topY, 0, topY + 0.34 * u);
    hg.addColorStop(0, '#8aa2c4'); hg.addColorStop(1, '#33455f');
    ctx.fillStyle = hg; roundRect(ctx, sx - 0.25 * u, topY, 0.5 * u, 0.34 * u, 0.1 * u); ctx.fill();
    ctx.fillStyle = 'rgba(56,189,248,.92)'; roundRect(ctx, sx - 0.17 * u, topY + 0.085 * u, 0.34 * u, 0.115 * u, 0.045 * u); ctx.fill();
    ctx.fillStyle = 'rgba(255,255,255,.55)'; roundRect(ctx, sx - 0.13 * u, topY + 0.105 * u, 0.14 * u, 0.03 * u, 0.015 * u); ctx.fill();
    // ??????? ? ??????
    ctx.strokeStyle = '#94a3b8'; ctx.lineWidth = Math.max(1, u * 0.02); ctx.beginPath(); ctx.moveTo(sx + 0.18 * u, topY + 0.02 * u); ctx.lineTo(sx + 0.24 * u, topY - 0.16 * u); ctx.stroke();
    const blink = 0.55 + 0.45 * Math.sin((typeof performance !== 'undefined' ? performance.now() : Date.now()) / 180);
    ctx.fillStyle = `rgba(248,113,113,${blink.toFixed(2)})`; ctx.beginPath(); ctx.arc(sx + 0.24 * u, topY - 0.17 * u, Math.max(1.5, 0.035 * u), 0, Math.PI * 2); ctx.fill();
    // ????????? ????????
    if (m.moving) {
      ctx.fillStyle = 'rgba(56,189,248,.9)'; roundRect(ctx, sx - bodyW * 0.36, cy + bodyH * 0.4, bodyW * 0.72 * 0.55, Math.max(2, 0.045 * u), 0.02 * u); ctx.fill();
      ctx.fillStyle = 'rgba(255,255,255,.55)'; for (let k = 0; k < 3; k++) { ctx.beginPath(); ctx.arc(sx - 0.34 * u - k * 0.09 * u, bottom - legH * 0.15, Math.max(1, 0.025 * u * (3 - k) / 3), 0, Math.PI * 2); ctx.fill(); }
    }
    ctx.restore();
  }
  function drawHunterSprite(ctx, sx, bottom, scale, h, meta, ts) {
    // ???????-??????? ? ?????????? ???????????????? ?????? ? ????? ????? (?? ???).
    const u = scale;
    const hero = (meta.heroes || []).find(x => x.id === h.hero) || { color: '#ff8a3d', id: 'iskra' };
    const hc = hero.color || '#ff8a3d';
    const bulky = hero.id === 'grom' ? 1.18 : (hero.id === 'veter' ? 0.9 : 1.0);
    const bw = 0.5 * u * bulky, legH = 0.62 * u, torsoH = 0.58 * u, headR = 0.16 * u;
    const torsoBottom = bottom - legH, torsoTop = torsoBottom - torsoH;
    const headY = torsoTop - headR * 0.75;
    const stride = h.moving ? Math.sin((ts || 0) / 70 + (h.num || 0)) : 0;
    const bob = h.moving ? Math.abs(stride) * 0.02 * u : 0;
    ctx.save();
    // тень на снегу — персонаж стоит на полу, а не парит
    const sg = ctx.createRadialGradient(sx, bottom, 1, sx, bottom, 0.42 * u);
    sg.addColorStop(0, 'rgba(0,0,0,.5)'); sg.addColorStop(1, 'rgba(0,0,0,0)');
    ctx.fillStyle = sg; ctx.beginPath(); ctx.ellipse(sx, bottom, 0.42 * u, 0.1 * u, 0, 0, Math.PI * 2); ctx.fill();
    // снежная пыль из-под ботинок при ходьбе
    if (h.moving) {
      ctx.fillStyle = 'rgba(226,242,255,.6)';
      for (let k = 0; k < 4; k++) {
        const ph = (((ts || 0) / 150) + k / 4 + (h.num || 0) * 0.17) % 1;
        ctx.globalAlpha = (1 - ph) * 0.55;
        ctx.beginPath(); ctx.arc(sx + (k - 1.5) * 0.16 * u, bottom - ph * 0.12 * u, Math.max(1, u * 0.05 * (1 + ph)), 0, Math.PI * 2); ctx.fill();
      }
      ctx.globalAlpha = 1;
    }
    ctx.translate(0, -bob);
    // ноги: шагают при движении (ботинок поднимается по очереди)
    for (const sgn of [-1, 1]) {
      const lx = sx + sgn * 0.12 * u * bulky;
      const lift = Math.max(0, sgn * stride) * 0.05 * u;
      let lg = ctx.createLinearGradient(lx - 0.08 * u, 0, lx + 0.08 * u, 0);
      lg.addColorStop(0, '#131c2c'); lg.addColorStop(0.5, '#334155'); lg.addColorStop(1, '#0f172a');
      ctx.fillStyle = lg; roundRect(ctx, lx - 0.085 * u, torsoBottom, 0.17 * u, Math.max(0.2 * u, legH - 0.04 * u - lift), 0.05 * u); ctx.fill();
      ctx.fillStyle = hc; roundRect(ctx, lx - 0.075 * u, bottom - lift - legH * 0.52, 0.15 * u, 0.11 * u, 0.035 * u); ctx.fill();
      ctx.fillStyle = '#0b1220'; roundRect(ctx, lx - 0.105 * u + sgn * 0.015 * u, bottom - lift - 0.1 * u, 0.21 * u, 0.1 * u, 0.04 * u); ctx.fill();
      ctx.fillStyle = 'rgba(255,255,255,.2)'; ctx.fillRect(lx - 0.08 * u, bottom - lift - 0.085 * u, 0.16 * u, 0.02 * u);
    }
    // ???? ? ??????????
    ctx.fillStyle = '#111827'; roundRect(ctx, sx - bw * 0.55, torsoBottom - 0.1 * u, bw * 1.1, 0.12 * u, 0.03 * u); ctx.fill();
    ctx.fillStyle = hc; ctx.fillRect(sx - 0.045 * u, torsoBottom - 0.095 * u, 0.09 * u, 0.09 * u);
    // ??????-????? ? ??????????
    let tg = ctx.createLinearGradient(sx - bw * 0.55, torsoTop, sx + bw * 0.55, torsoBottom);
    tg.addColorStop(0, hc); tg.addColorStop(0.55, '#334155'); tg.addColorStop(1, '#131c2c');
    ctx.fillStyle = tg; roundRect(ctx, sx - bw * 0.52, torsoTop, bw * 1.04, torsoH, 0.09 * u); ctx.fill();
    ctx.strokeStyle = 'rgba(255,255,255,.35)'; ctx.lineWidth = Math.max(1, u * 0.022); ctx.stroke();
    // ????????? ???????? ? ???????
    ctx.fillStyle = 'rgba(8,14,26,.55)'; roundRect(ctx, sx - bw * 0.34, torsoTop + 0.1 * u, bw * 0.68, 0.2 * u, 0.05 * u); ctx.fill();
    ctx.fillStyle = hc; ctx.beginPath(); ctx.arc(sx, torsoTop + 0.2 * u, Math.max(2, u * 0.05), 0, Math.PI * 2); ctx.fill();
    // ?????????/?????? ?? ??????
    ctx.fillStyle = '#1e293b'; roundRect(ctx, sx + bw * 0.32, torsoTop + 0.06 * u, bw * 0.3, torsoH * 0.8, 0.05 * u); ctx.fill();
    ctx.fillStyle = '#64748b'; ctx.fillRect(sx + bw * 0.36, torsoTop + 0.1 * u, bw * 0.08, torsoH * 0.64);
    // ??????????
    for (const sgn of [-1, 1]) {
      ctx.fillStyle = hc; ctx.beginPath(); ctx.arc(sx + sgn * bw * 0.55, torsoTop + 0.12 * u, 0.13 * u * bulky, 0, Math.PI * 2); ctx.fill();
      ctx.strokeStyle = 'rgba(8,14,26,.55)'; ctx.lineWidth = Math.max(1, u * 0.025); ctx.stroke();
    }
    // ???? ? ???????? (?????????? ??????-??????)
    ctx.fillStyle = '#1e293b';
    roundRect(ctx, sx - bw * 0.62, torsoTop + 0.2 * u, 0.13 * u, 0.38 * u, 0.05 * u); ctx.fill(); // ????? ????
    roundRect(ctx, sx + bw * 0.45, torsoTop + 0.16 * u, 0.13 * u, 0.3 * u, 0.05 * u); ctx.fill(); // ?????? ????
    ctx.save(); ctx.translate(sx + bw * 0.25, torsoTop + 0.38 * u); ctx.rotate(-0.18);
    ctx.fillStyle = '#0b1220'; roundRect(ctx, -0.22 * u, -0.07 * u, 0.82 * u, 0.15 * u, 0.035 * u); ctx.fill(); // ?????? ????????
    ctx.fillStyle = '#475569'; roundRect(ctx, 0.38 * u, -0.035 * u, 0.42 * u, 0.07 * u, 0.025 * u); ctx.fill(); // ?????
    ctx.fillStyle = hc; roundRect(ctx, 0.02 * u, -0.1 * u, 0.2 * u, 0.06 * u, 0.02 * u); ctx.fill(); // ??????
    ctx.fillStyle = '#1e293b'; roundRect(ctx, 0.02 * u, 0.06 * u, 0.11 * u, 0.2 * u, 0.025 * u); ctx.fill(); // ???????
    ctx.fillStyle = '#64748b'; roundRect(ctx, -0.3 * u, -0.05 * u, 0.12 * u, 0.12 * u, 0.03 * u); ctx.fill(); // ???????
    ctx.fillStyle = '#f59e0b'; ctx.beginPath(); ctx.arc(0.79 * u, 0.0, Math.max(1.2, u * 0.025), 0, Math.PI * 2); ctx.fill();
    ctx.restore();
    // ??????: ???, ????, ?????, ?????????
    ctx.fillStyle = '#0f172a'; ctx.fillRect(sx - 0.055 * u, torsoTop - 0.08 * u, 0.11 * u, 0.1 * u);
    let hg = ctx.createLinearGradient(sx - headR, headY - headR, sx + headR, headY + headR);
    hg.addColorStop(0, '#f1f5f9'); hg.addColorStop(0.55, '#94a3b8'); hg.addColorStop(1, '#334155');
    ctx.fillStyle = hg; ctx.beginPath(); ctx.arc(sx, headY, headR, 0, Math.PI * 2); ctx.fill();
    ctx.fillStyle = hc; roundRect(ctx, sx - headR * 1.02, headY - headR * 0.86, headR * 2.04, headR * 0.62, headR * 0.3); ctx.fill();
    ctx.fillStyle = '#0b1220'; roundRect(ctx, sx - headR * 0.78, headY - headR * 0.28, headR * 1.56, headR * 0.44, headR * 0.16); ctx.fill();
    ctx.fillStyle = 'rgba(125,211,252,.92)'; roundRect(ctx, sx - headR * 0.65, headY - headR * 0.2, headR * 1.3, headR * 0.16, headR * 0.06); ctx.fill();
    ctx.strokeStyle = '#94a3b8'; ctx.lineWidth = Math.max(1, u * 0.022); ctx.beginPath(); ctx.moveTo(sx + headR * 0.75, headY - headR * 0.2); ctx.lineTo(sx + headR * 1.1, headY + headR * 0.25); ctx.stroke();
    ctx.fillStyle = '#f87171'; ctx.beginPath(); ctx.arc(sx + headR * 1.1, headY + headR * 0.25, Math.max(1, u * 0.025), 0, Math.PI * 2); ctx.fill();
    // ?????? ????? ??????????? ? ?????????????? ???
    if (h.protect_in > 0) {
      const pr = 0.64 * u, ph = 1.05 * u, py = bottom - 0.85 * u;
      let sg2 = ctx.createRadialGradient(sx, py, pr * 0.3, sx, py, ph);
      sg2.addColorStop(0, 'rgba(125,211,252,.04)'); sg2.addColorStop(0.8, 'rgba(125,211,252,.16)'); sg2.addColorStop(1, 'rgba(125,211,252,.4)');
      ctx.fillStyle = sg2; ctx.beginPath(); ctx.ellipse(sx, py, pr, ph, 0, 0, Math.PI * 2); ctx.fill();
      ctx.strokeStyle = 'rgba(125,211,252,.9)'; ctx.lineWidth = Math.max(1.5, u * 0.05); ctx.beginPath(); ctx.ellipse(sx, py, pr, ph, 0, 0, Math.PI * 2); ctx.stroke();
    }
    ctx.restore();
  }
  function drawBoxSprite(ctx, sx, bottom, scale, box, ts, state) {
    const u = scale * 0.92;
    const s = Math.max(8, u * 0.5);
    const meState = state && state.me;
    let ready = true, cd = 0;
    if (meState && meState.boxes) {
      const b = meState.boxes.find(x => x.idx === state.map.boxes.indexOf(box));
      if (b) { ready = !!b.ready; cd = Number(b.cd) || 0; }
    }
    ctx.save();
    ctx.fillStyle = 'rgba(0,0,0,.42)'; ctx.beginPath(); ctx.ellipse(sx, bottom, s * 0.62, s * 0.13, 0, 0, Math.PI * 2); ctx.fill();
    ctx.globalAlpha = ready ? 1 : 0.55;
    // ????????
    let gl = ctx.createRadialGradient(sx, bottom - s * 0.5, s * 0.1, sx, bottom - s * 0.5, s * 1.15);
    gl.addColorStop(0, 'rgba(250,204,21,.35)'); gl.addColorStop(1, 'rgba(250,204,21,0)');
    ctx.fillStyle = gl; ctx.beginPath(); ctx.arc(sx, bottom - s * 0.48, s * 1.15, 0, Math.PI * 2); ctx.fill();
    // ???? ? ?????????: ?????, ?????, ?????
    let bg = ctx.createLinearGradient(sx - s * 0.42, bottom - s * 0.92, sx + s * 0.42, bottom);
    bg.addColorStop(0, '#fde047'); bg.addColorStop(0.55, '#f59e0b'); bg.addColorStop(1, '#b45309');
    ctx.fillStyle = bg; roundRect(ctx, sx - s * 0.42, bottom - s * 0.88, s * 0.84, s * 0.84, s * 0.08); ctx.fill();
    ctx.strokeStyle = '#7c2d12'; ctx.lineWidth = Math.max(1.2, s * 0.055); ctx.stroke();
    ctx.fillStyle = 'rgba(120,53,15,.82)'; ctx.fillRect(sx - s * 0.42, bottom - s * 0.5, s * 0.84, s * 0.085);
    ctx.fillRect(sx - s * 0.055, bottom - s * 0.88, s * 0.11, s * 0.84);
    ctx.fillStyle = '#fef3c7'; ctx.fillRect(sx - s * 0.16, bottom - s * 0.56, s * 0.32, s * 0.16);
    ctx.fillStyle = '#78350f'; ctx.font = `900 ${Math.max(5, Math.round(s * 0.13))}px system-ui,sans-serif`; ctx.textAlign = 'center'; ctx.textBaseline = 'middle'; ctx.fillText('AMMO', sx, bottom - s * 0.48);
    // ??????? ??????
    for (let k = -1; k <= 1; k++) {
      const bx = sx + k * s * 0.19, by = bottom - s * 0.93;
      ctx.fillStyle = '#fbbf24'; roundRect(ctx, bx - s * 0.055, by - s * 0.14, s * 0.11, s * 0.22, s * 0.03); ctx.fill();
      ctx.fillStyle = '#f97316'; roundRect(ctx, bx - s * 0.055, by - s * 0.2, s * 0.11, s * 0.09, s * 0.035); ctx.fill();
    }
    ctx.globalAlpha = 1;
    let label = ready ? 'ПАТРОНЫ +3' : ('⏳ ' + cd.toFixed(1) + ' с');
    const fs = Math.max(7, Math.min(11, Math.round(s * 0.16)));
    ctx.font = `800 ${fs}px system-ui,sans-serif`; ctx.textAlign = 'center'; ctx.textBaseline = 'bottom';
    const tw = ctx.measureText(label).width + 8;
    const ph = fs + 5;
    ctx.fillStyle = 'rgba(6,11,22,.78)'; roundRect(ctx, sx - tw / 2, bottom + 2, tw, ph, 4); ctx.fill();
    ctx.fillStyle = ready ? '#fde68a' : '#fca5a5'; ctx.fillText(label, sx, bottom + 2 + ph - 2);
    ctx.restore();
  }
  function drawPickupSprite(ctx, sx, bottom, scale, pk, ts, state, localMe) {
    const u = scale * 0.9;
    const col = pk.type === 'open' ? '#22d3ee' : '#22c55e';
    const col2 = pk.type === 'open' ? '#a5f3fc' : '#bbf7d0';
    const pulse = 0.86 + 0.14 * Math.sin((ts || 0) / 260);
    ctx.save();
    // ??? ? ????
    let au = ctx.createRadialGradient(sx, bottom - u * 0.35, u * 0.05, sx, bottom - u * 0.35, u * 0.9 * pulse);
    au.addColorStop(0, pk.type === 'open' ? 'rgba(34,211,238,.5)' : 'rgba(34,197,94,.45)'); au.addColorStop(1, 'rgba(0,0,0,0)');
    ctx.fillStyle = au; ctx.beginPath(); ctx.arc(sx, bottom - u * 0.35, u * 0.9 * pulse, 0, Math.PI * 2); ctx.fill();
    ctx.fillStyle = 'rgba(0,0,0,.35)'; ctx.beginPath(); ctx.ellipse(sx, bottom, u * 0.44, u * 0.13, 0, 0, Math.PI * 2); ctx.fill();
    // ?????? ?? ?????
    ctx.strokeStyle = col; ctx.lineWidth = Math.max(2, u * 0.065); ctx.globalAlpha = 0.95;
    ctx.beginPath(); ctx.ellipse(sx, bottom - u * 0.03, u * 0.4 * pulse, u * 0.13 * pulse, 0, 0, Math.PI * 2); ctx.stroke();
    ctx.globalAlpha = 0.4; ctx.beginPath(); ctx.ellipse(sx, bottom - u * 0.03, u * 0.55 * pulse, u * 0.18 * pulse, 0, 0, Math.PI * 2); ctx.stroke();
    ctx.globalAlpha = 1;
    // ??????? ????????? ? ?????????
    const fy = Math.sin((ts || 0) / 320 + sx * 0.01) * u * 0.035;
    const cy = bottom - u * 0.5 + fy;
    let bg = ctx.createLinearGradient(sx - u * 0.22, cy - u * 0.22, sx + u * 0.22, cy + u * 0.22);
    bg.addColorStop(0, col2); bg.addColorStop(0.5, col); bg.addColorStop(1, '#083344');
    ctx.fillStyle = bg; roundRect(ctx, sx - u * 0.22, cy - u * 0.22, u * 0.44, u * 0.44, u * 0.1); ctx.fill();
    ctx.strokeStyle = 'rgba(6,26,32,.8)'; ctx.lineWidth = Math.max(1.2, u * 0.045); ctx.stroke();
    ctx.fillStyle = '#052e2b'; ctx.font = `900 ${Math.max(10, Math.round(u * 0.24))}px system-ui,sans-serif`; ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
    ctx.fillText(pk.label, sx, cy + 0.5);
    ctx.fillStyle = 'rgba(255,255,255,.45)'; roundRect(ctx, sx - u * 0.16, cy - u * 0.17, u * 0.2, u * 0.05, u * 0.025); ctx.fill();
    // ????????? ??? ????? ???????? (?????? ???????? ? ???? ? ? state.me)
    const h = localMe && localMe.hunter;
    const ms = state && state.me;
    if (h && h.pid === pid && ms) {
      let extra = '';
      const cooling = ms.pickups_cooling || [];
      const idx = state.map.pickups.indexOf(pk);
      const c = cooling.find(x => x.idx === idx);
      if (c) extra = '⏳ ' + Number(c.in).toFixed(1); else if ((ms.in_zone || []).includes(idx)) extra = 'вы здесь'; else if ((ms.pickups_ready || []).includes(idx) && h.ammo >= h.max_ammo) extra = 'полный магазин';
      if (extra) {
        ctx.font = 'bold 10px system-ui,sans-serif'; ctx.textBaseline = 'bottom';
        const tw = ctx.measureText(extra).width + 8;
        ctx.fillStyle = 'rgba(6,11,22,.78)'; roundRect(ctx, sx - tw / 2, bottom - u * 0.98, tw, 14, 5); ctx.fill();
        ctx.fillStyle = '#e2e8f0'; ctx.fillText(extra, sx, bottom - u * 0.98 + 11);
      }
    }
    ctx.restore();
  }
  function drawViewModel(ctx, W, H, role, meta, state, localMe, ts) {
    const p = localMe.p, hero = heroInfo(p.hero);
    ctx.save();
    const active = input.fire || turret.fire || (state.me && state.me.fire);
    const u = H * 0.42;
    if (role.type === 'hunter') {
      // оружие героя от первого лица
      ctx.fillStyle = '#cbd5e1';
      ctx.beginPath(); ctx.moveTo(W * 0.62, H + 4); ctx.lineTo(W * 0.60, H - u * 0.28); ctx.lineTo(W * 0.69, H - u * 0.34); ctx.lineTo(W * 0.82, H + 4); ctx.closePath(); ctx.fill();
      ctx.fillStyle = hero.color; ctx.beginPath(); ctx.moveTo(W * 0.64, H + 4); ctx.lineTo(W * 0.63, H - u * 0.2); ctx.lineTo(W * 0.68, H - u * 0.22); ctx.lineTo(W * 0.74, H + 4); ctx.closePath(); ctx.fill();
      ctx.fillStyle = '#0f172a'; ctx.fillRect(W * 0.64, H - u * 0.42, W * 0.035, u * 0.12);
      if (active) {
        ctx.fillStyle = 'rgba(255,220,120,.9)';
        ctx.beginPath(); ctx.moveTo(W * 0.627, H - u * 0.42); ctx.lineTo(W * 0.68, H - u * 0.42); ctx.lineTo(W * 0.66, H - u * 0.62); ctx.lineTo(W * 0.635, H - u * 0.58); ctx.closePath(); ctx.fill();
      }
    } else if (role.type === 'turret') {
      // турель: два ствола по краям, цвет героя в оформлении прицела
      ctx.fillStyle = '#94a3b8';
      ctx.fillRect(W * 0.08, H - u * 0.24, W * 0.04, H * 0.3);
      ctx.fillRect(W * 0.88, H - u * 0.24, W * 0.04, H * 0.3);
      ctx.fillStyle = hero.color || '#38bdf8'; ctx.fillRect(W * 0.075, H - u * 0.27, W * 0.05, u * 0.06); ctx.fillRect(W * 0.875, H - u * 0.27, W * 0.05, u * 0.06);
      ctx.globalAlpha = 0.35; ctx.fillStyle = hero.color || '#38bdf8'; ctx.fillRect(0, H - u * 0.06, W, u * 0.06); ctx.globalAlpha = 1;
      if (active) {
        ctx.fillStyle = 'rgba(125,211,252,.9)';
        ctx.beginPath(); ctx.arc(W * 0.10, H - u * 0.28, u * 0.05, 0, Math.PI * 2); ctx.fill();
        ctx.beginPath(); ctx.arc(W * 0.90, H - u * 0.28, u * 0.05, 0, Math.PI * 2); ctx.fill();
      }
    } else if (role.type === 'pilot') {
      ctx.fillStyle = 'rgba(125,211,252,.25)'; ctx.fillRect(0, H - u * 0.16, W, u * 0.16);
      ctx.fillStyle = hero.color || '#38bdf8'; ctx.globalAlpha = 0.55; ctx.fillRect(0, H - u * 0.18, W, u * 0.025); ctx.globalAlpha = 1;
    }
    ctx.restore();
  }

  // ---------------------------------------------------------------- start
  window.addEventListener('DOMContentLoaded', boot);
})();
