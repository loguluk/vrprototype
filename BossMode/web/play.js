(function () {
  'use strict';
  const B = window.Boss;
  const $ = id => document.getElementById(id);
  // ?slot=N — необязательный слот для нескольких тестовых вкладок на одном браузере (телефону не нужен)
  const SLOT = (new URLSearchParams(location.search).get('slot') || '').replace(/[^a-zA-Z0-9_-]/g, '').slice(0, 16);
  const PID_KEY = 'ellic_boss_pid' + (SLOT ? '_' + SLOT : '');
  let pid = localStorage.getItem(PID_KEY) || null;
  let state = null, meta = { avatars: [], heroes: [] }, joined = false;
  let pollTimer = null, pollBusy = false, lastEventId = 0;
  let noticeMsg = '', noticeOk = false, noticeUntil = 0;
  let input = { up: false, down: false, left: false, right: false, fire: false };
  let btnPtrs = { up: new Set(), down: new Set(), left: new Set(), right: new Set(), fire: new Set() };
  let turret = { yaw: 0, fire: false, init: false, dragId: null, lastX: 0, turning: 0 };
  let crop = { img: null, zoom: 1, x: 0, y: 0 };
  let lastPhase = '', lastRound = 0;
  let alertUntil = 0, lastHp = null, lastHull = null, lastArmor = null, lastAmmo = null;
  let canvas = null, ctx = null, viewW = 0, viewH = 0, rafRun = false, lastRaf = 0;
  let localMe = null;
  let lastInputSent = 0, lastTurretSent = 0;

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
  function heroInfo(id) { return (meta.heroes || []).find(h => h.id === id) || { id: 'iskra', name: 'Искра', color: '#ff8a3d', weapon: 'Плазма-карабин' }; }
  function publicMode() { return state ? (state.game_mode || (state.combat && state.combat.mode) || 'timed') : 'timed'; }
  function publicGoal() { return state ? (state.game_goal != null ? state.game_goal : (state.combat && state.combat.goal) || 0) : 0; }

  function goalText(role, mode, goal) {
    const isHunter = role && role.type === 'hunter';
    if (mode === 'to_win') {
      return isHunter ? `Цель охотников: разрушить корпус ELLIC раньше, чем экипаж нанесёт ${goal} урона.`
                      : `Цель экипажа: нанести охотникам ${goal} урона и сохранить корпус ELLIC.`;
    }
    return isHunter ? 'Бой на время: разрушьте корпус ELLIC или нанесите больше урона к концу раунда.'
                     : 'Бой на время: сохраните корпус ELLIC и нанесите больше урона, чем охотники, к концу раунда.';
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
    // heroes
    $('heroGrid').innerHTML = (meta.heroes || []).map(h =>
      `<div class="hero-opt" data-hero="${h.id}"><div class="hero-icon" style="background:${h.color}">${B.esc(h.name[0])}</div><div><div style="font-weight:800">${B.esc(h.name)}</div><div class="small muted">${B.esc(h.role)} · ${B.esc(h.weapon)}</div></div></div>`).join('');
    $('heroGrid').addEventListener('click', ev => {
      const el = ev.target.closest('[data-hero]'); if (!el) return;
      action({ type: 'set_profile', hero: el.getAttribute('data-hero') });
    });
    $('nameInput').addEventListener('change', () => action({ type: 'set_profile', name: $('nameInput').value.trim() }));
    $('btnStd').addEventListener('click', () => { const p = myProfile(); if (p) action({ type: 'use_std_avatar', std_avatar: p.std_avatar || 's1' }); });
    $('btnUpload').addEventListener('click', () => $('avatarFile').click());
    $('avatarFile').addEventListener('change', ev => {
      const f = ev.target.files && ev.target.files[0]; ev.target.value = '';
      if (!f) return;
      if (!/^image\//.test(f.type)) { $('avatarMsg').textContent = 'Это не изображение'; return; }
      const img = new Image();
      const url = URL.createObjectURL(f);
      img.onload = () => { crop.img = img; crop.zoom = 1; crop.x = 0; crop.y = 0; $('cropZoom').value = '1'; $('cropX').value = '0'; $('cropY').value = '0'; $('cropBox').classList.remove('hidden'); drawCrop(); };
      img.onerror = () => { $('avatarMsg').textContent = 'Не удалось открыть файл'; };
      img.src = url;
    });
    ['cropZoom', 'cropX', 'cropY'].forEach(id => $(id).addEventListener('input', () => {
      crop.zoom = parseFloat($('cropZoom').value) || 1; crop.x = parseFloat($('cropX').value) || 0; crop.y = parseFloat($('cropY').value) || 0; drawCrop();
    }));
    $('cropCancel').addEventListener('click', () => { $('cropBox').classList.add('hidden'); crop.img = null; });
    $('cropConfirm').addEventListener('click', async () => {
      const dataUrl = cropCanvasData();
      $('cropBox').classList.add('hidden');
      $('avatarMsg').textContent = 'Отправка…';
      const r = await action({ type: 'upload_avatar', data: dataUrl });
      $('avatarMsg').textContent = r.ok ? 'Аватар сохранён' : ('Ошибка: ' + (r.error || 'не удалось'));
      if (!r.ok) { /* прежний аватар сохранён */ }
    });
    $('roleList').addEventListener('click', ev => {
      const el = ev.target.closest('[data-role]'); if (!el) return;
      const role = el.getAttribute('data-role');
      if (role === 'hunter') action({ type: 'set_role', role: 'hunter' });
      else if (role === 'turret') action({ type: 'set_role', role: 'turret', machine_id: el.getAttribute('data-mid'), seat: parseInt(el.getAttribute('data-seat'), 10) });
    });
    $('btnLeaveRole').addEventListener('click', () => action({ type: 'set_role', role: 'none' }));
    $('avatarFile').addEventListener('cancel', () => { $('cropBox').classList.add('hidden'); crop.img = null; });
    $('lobbyPhaseText').textContent = 'Готово';
    setupTouch();
  }
  function drawCrop() {
    const c = $('cropCanvas'); if (!c || !crop.img) return;
    const g = c.getContext('2d'); const S = c.width;
    g.clearRect(0, 0, S, S); g.fillStyle = '#0c1526'; g.fillRect(0, 0, S, S);
    const im = crop.img; const iw = im.naturalWidth || im.width, ih = im.naturalHeight || im.height;
    const base = Math.max(S / iw, S / ih) * crop.zoom;
    const w = iw * base, h = ih * base;
    const x = (S - w) / 2 + (crop.x / 100) * S; const y = (S - h) / 2 + (crop.y / 8) * S * 0.25;
    g.drawImage(im, x, y, w, h);
  }
  function cropCanvasData() {
    const c = document.createElement('canvas'); c.width = 256; c.height = 256;
    const g = c.getContext('2d'); const im = crop.img; const S = 256;
    const iw = im.naturalWidth || im.width, ih = im.naturalHeight || im.height;
    const base = Math.max(S / iw, S / ih) * crop.zoom;
    const w = iw * base, h = ih * base;
    const x = (S - w) / 2 + (crop.x / 100) * S; const y = (S - h) / 2 + (crop.y / 8) * S * 0.25;
    g.drawImage(im, x, y, w, h);
    return c.toDataURL('image/png');
  }

  // ---------------------------------------------------------------- state apply
  function applyState() {
    if (!state) return;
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
        clearInputs(false); turret.fire = false; turret.init = false; lastHp = lastHull = lastArmor = lastAmmo = null;
        B.playBeep(880, 0.08); setTimeout(() => B.playBeep(1100, 0.1), 110);
        if (!rafRun) { rafRun = true; requestAnimationFrame(frame); }
      } else {
        clearInputs(true);
      }
      lastPhase = ph;
    }
    if (ph === 'playing' && state.round !== lastRound) { lastRound = state.round; lastHp = lastHull = lastArmor = lastAmmo = null; }

    const lobby = $('lobbyScreen'), game = $('gameView'), res = $('resultsScreen'), cd = $('countdownOverlay');
    lobby.classList.remove('active'); game.classList.remove('active'); res.classList.remove('active');
    cd.style.display = 'none';
    if (ph === 'lobby' || ph === 'countdown') {
      lobby.classList.add('active');
      renderLobby();
      if (ph === 'countdown') {
        cd.style.display = 'flex';
        const role = myRole();
        const c = state.combat || {};
        $('cdNum').textContent = String(Math.max(1, Math.ceil(state.countdown || 1)));
        $('cdRound').textContent = `Раунд ${state.round + 1} · ${B.modeLabel(publicMode())}`;
        $('cdRole').textContent = role ? B.roleLabel(role) : 'Роль не выбрана';
        $('cdGoal').textContent = role ? goalText(role, publicMode(), publicGoal()) : 'Выберите роль до старта следующего раунда';
      }
    } else if (ph === 'playing' || ph === 'paused') {
      game.classList.add('active');
      if (!rafRun) { rafRun = true; requestAnimationFrame(frame); }
      renderGameHUD();
      if (canvas && (canvas.width === 300 || canvas.width === 0)) resizeCanvas();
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
    document.querySelectorAll('#heroGrid .hero-opt').forEach(el => el.classList.toggle('sel', el.getAttribute('data-hero') === p.hero));
    const role = p.role || null;
    const isPilot = role && role.type === 'pilot';
    const open = state.roles_open && state.phase === 'lobby' && !isPilot;
    const rs = $('roleStatus');
    if (isPilot) rs.innerHTML = '<span style="color:#fde68a">Вы пилот. Управление на телефоне отключено — играйте в штатном клиенте (для теста — симулятор пилота на ПК).</span>';
    else if (!state.roles_open) rs.innerHTML = '<span style="color:#fda4af">Набор ролей закрыт оператором.</span>';
    else if (state.phase === 'countdown') rs.textContent = 'Состав зафиксирован на раунд.';
    else rs.innerHTML = '<span class="muted">Выберите роль. Место закрепляется за первым подтвердившим сервером.</span>';
    let html = '';
    html += `<button class="role-btn ${role && role.type === 'hunter' ? 'sel' : ''}" data-role="hunter" ${open ? '' : 'disabled'}><span class="em">🏃</span><span><div>Пеший стрелок</div><div class="small muted">Охотники · вид от первого лица</div></span></button>`;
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
      upBtn.disabled = !allowed;
      upBtn.title = allowed ? '' : 'Загрузка своих аватаров отключена оператором';
      if (!allowed && $('avatarMsg').textContent === '') $('avatarMsg').textContent = 'Загрузка своих аватаров отключена оператором';
    }
    // wait card
    $('waitAvatar').innerHTML = B.avatarHTML(p, B.teamOfRole(role), 'lg', meta);
    $('waitName').textContent = B.displayName(p);
    const h = heroInfo(p.hero);
    $('waitHero').textContent = `Персонаж: ${h.name} (${h.role}) · ${h.weapon}`;
    const wr = $('waitRole');
    wr.textContent = B.roleLabel(role); wr.className = 'chip ' + (B.teamOfRole(role) || '');
    $('waitGoal').textContent = goalText(role, publicMode(), publicGoal());
    $('waitJoin').textContent = role ? 'Ты в игре. Ждём старта — оператор запустит отсчёт.' : 'Выберите роль, чтобы попасть в раунд.';
    // crop avatar message
    if ($('avatarMsg').textContent === 'Отправка…') { /* ждём ответ */ }
  }

  // ---------------------------------------------------------------- results render
  function renderResults() {
    const r = state.results; if (!r) return;
    $('resTitle').textContent = B.winnerLabel(r.winner);
    $('resReason').textContent = `Раунд ${r.round} · ${r.reason}`;
    $('resScore').innerHTML = `<span class="team-crew">Экипаж ELLIC: ${r.crew_score}</span> &nbsp;—&nbsp; <span class="team-hunters">Охотники: ${r.hunters_score}</span>`;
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
  function findHunterState(role) {
    if (!state || !state.combat || !state.combat.hunters) return null;
    if (!role || role.type !== 'hunter') return null;
    return state.combat.hunters.find(h => h.pid === pid) || null;
  }
  function findTurretState(role) {
    if (!state || !state.combat || !state.combat.machine) return null;
    if (!role || role.type !== 'turret') return null;
    return (state.combat.machine.turrets || []).find(t => t.pid === pid) || null;
  }
  function renderGameHUD() {
    if (!state || !state.combat) return;
    const c = state.combat, meP = myProfile(), p = meP, role = p ? p.role : null;
    const comp = { paused: state.phase === 'paused', playing: state.phase === 'playing' };
    if (!role) { showWaitOverlay('Бой идёт', 'Вы ждёте следующего раунда. Профиль и роль сохранятся.'); hideControls(); return; }
    const isHunter = role.type === 'hunter', isTurret = role.type === 'turret', isPilot = role.type === 'pilot';
    let view = null;
    if (isHunter) {
      const h = findHunterState(role);
      if (!h || h.inactive) { showWaitOverlay('Бой идёт', h ? 'Нет связи с вашим персонажем. Переподключение…' : 'Вы ждёте следующего раунда.'); hideControls(); return; }
      view = { x: h.x, y: h.y, yaw: h.yaw, side: 'hunters', h: h };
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
    $('hudSelf').innerHTML = `${B.avatarHTML(p, team, 'sm', meta)}<div><div class="who">${B.esc(p.name)} <span class="badge">ВЫ</span></div><div class="lbl">${B.roleLabel(role)} · ${B.esc(heroInfo(p.hero).name)}</div></div>`;
    // mid
    const mode = c.mode || 'timed', goal = c.goal || 0;
    let mid = `<div>Раунд ${c.round}</div>`;
    if (mode === 'timed') mid += `<div style="font-size:18px;font-weight:900">⏱ ${B.fmtTime(c.time_left)}</div>`;
    else mid += `<div style="font-weight:800">Цель экипажа: ${c.crew_score} / ${goal}</div>`;
    mid += `<div class="small"><span class="team-crew">Экипаж ${c.crew_score}</span> · <span class="team-hunters">Охотники ${c.hunter_score}</span></div>`;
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
      const st = m.moving ? '🚀 ELLIC движется' : '⛔ ELLIC стоит';
      right += `<div class="hudCard ${m.moving ? '' : 'team-hunters'}" style="font-weight:800">${st}</div>`;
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
      const m = c.machine;
      if (!m.moving) hint = 'Орудия на паузе. ELLIC стоит';
      else if (isPilot) hint = '';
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
    Object.keys(map).forEach(act => {
      const el = $(map[act]); if (!el) return;
      const down = ev => {
        ev.preventDefault();
        try { el.setPointerCapture(ev.pointerId); } catch (e) {}
        btnPtrs[act].add(ev.pointerId); el.classList.add('on');
        if (act === 'fire') {
          const r = currentRole();
          if (r && r.type === 'turret') turret.fire = true; else input.fire = true;
        } else input[act] = true;
        onInputChanged();
      };
      const up = ev => {
        btnPtrs[act].delete(ev.pointerId);
        if (btnPtrs[act].size === 0) {
          el.classList.remove('on');
          if (act === 'fire') { input.fire = false; turret.fire = false; } else input[act] = false;
        }
        onInputChanged();
      };
      el.addEventListener('pointerdown', down);
      el.addEventListener('pointerup', up);
      el.addEventListener('pointercancel', up);
      el.addEventListener('lostpointercapture', up);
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
    updateOrientation();
    document.body.addEventListener('touchstart', () => {}, { passive: true });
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
    const fwd = (input.up ? 1 : 0) - (input.down ? 1 : 0);
    const turn = (input.right ? 1 : 0) - (input.left ? 1 : 0);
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
    const cw = canvas.clientWidth || window.innerWidth, ch = canvas.clientHeight || window.innerHeight;
    if (cw <= 0 || ch <= 0) return;
    viewW = cw; viewH = ch;
    const iw = Math.max(280, Math.min(430, Math.round(cw * 0.55)));
    const ih = Math.max(160, Math.round(iw * ch / cw));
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
  function frame(ts) {
    if (!rafRun) return;
    const dt = Math.min(0.1, (ts - lastRaf) / 1000 || 0);
    lastRaf = ts;
    if (state && (state.phase === 'playing' || state.phase === 'paused')) {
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
    const horizon = H * 0.5, floorK = H * 0.45;
    const focal = (W * 0.5) / tanHalf;
    // ??????? ????? ?????? VR-????? vrPrototype: ????? (cx,cy), ?????? 10 ?, ???????? 1.15 ?, ???? (cx, cy?15.5)
    const cx = map.cx != null ? map.cx : 16, cy = map.cy != null ? map.cy : 12;
    const R = map.radius || 10.0, RC = map.center_radius || 1.15;
    const role = localMe.role;
    const isHunterView = role && role.type === 'hunter';
    const eye = isHunterView ? 1.6 : 1.72;
    const cosY = Math.cos(yaw), sinY = Math.sin(yaw);
    // ???? ? ??????? ???
    let g = ctx.createLinearGradient(0, 0, 0, horizon);
    g.addColorStop(0, '#060d1c'); g.addColorStop(0.72, '#12294d'); g.addColorStop(1, '#274c80');
    ctx.fillStyle = g; ctx.fillRect(0, 0, W, horizon);
    g = ctx.createLinearGradient(0, horizon, 0, H);
    g.addColorStop(0, '#2a4e7c'); g.addColorStop(0.25, '#193454'); g.addColorStop(1, '#070f1d');
    ctx.fillStyle = g; ctx.fillRect(0, horizon, W, H - horizon);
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
    for (const b of (map.boxes || [])) add(b.x, b.y, Math.hypot(b.x - px, b.y - py), 'box', b, 0.62);
    for (const pk of (map.pickups || [])) add(pk.x, pk.y, Math.hypot(pk.x - px, pk.y - py), 'pickup', pk, 0.55);
    if (isHunterView) {
      add(m.x, m.y, Math.hypot(m.x - px, m.y - py), 'machine', m, 1.5);
      for (const h of (c.hunters || [])) {
        if (h.pid === pid || !h.alive || h.inactive) continue;
        add(h.x, h.y, Math.hypot(h.x - px, h.y - py), 'hunter', h, 0.55);
      }
    } else if (role.type === 'turret' || role.type === 'pilot') {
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
      const scale = floorK / Math.max(0.3, sp.dist);
      const bottom = horizon + floorK / Math.max(0.3, sp.dist);
      if (sp.kind === 'tree') { drawTreeSprite(ctx, sx, bottom, scale); continue; }
      if (sp.kind === 'machine') drawMachine(ctx, sx, bottom, scale, sp.data, meta, (role.type === 'hunter'));
      else if (sp.kind === 'hunter') drawHunterSprite(ctx, sx, bottom, scale, sp.data, meta);
      else if (sp.kind === 'box') drawBoxSprite(ctx, sx, bottom, scale, sp.data, ts, state);
      else if (sp.kind === 'pickup') drawPickupSprite(ctx, sx, bottom, scale, sp.data, ts, state, localMe);
      drawLabelsForSprite(ctx, sp, sx, bottom, scale, W, H, meta, role, state, ts);
    }
    // ??? ?????? ?? ??????? ????
    drawViewModel(ctx, W, H, role, meta, state, localMe, ts);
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
      const r = Math.max(9, Math.min(20, scale * 0.34));
      const ly = Math.max(r + 4, bottom - 1.78 * scale - r - 8);
      if (ly > H * 0.75) return;
      const fullName = `${h.name} #${h.num}`;
      const lbl = fullName.length > 15 ? fullName.slice(0, 14) + '…' : fullName;
      ctx.save();
      ctx.font = 'bold 11px system-ui,sans-serif'; ctx.textAlign = 'center';
      const tw = Math.max(ctx.measureText(lbl).width + 10, r * 2 + 6);
      ctx.fillStyle = 'rgba(6,11,22,.72)';
      roundRect(ctx, sx - tw / 2, ly - r - 4, tw, r * 2 + 20, 8); ctx.fill();
      B.drawAvatar(ctx, { avatar: h.avatar, avatar_url: h.avatar_url, std_avatar: h.std_avatar, std_info: B.avatarInfo(h, meta), name: h.name }, sx, ly + r * 0.2, r, 'hunters', meta);
      ctx.fillStyle = '#fff'; ctx.font = 'bold 10px system-ui,sans-serif'; ctx.textBaseline = 'top';
      ctx.fillText(lbl, sx, ly + r + 2);
      ctx.restore();
    } else if (sp.kind === 'machine' && role.type === 'hunter') {
      const m = sp.data;
      const r = Math.max(10, Math.min(19, scale * 0.2));
      const baseY = Math.max(r + 4, bottom - 2.55 * scale - r - 8);
      const items = [];
      if (m.pilot) items.push({ p: m.pilot, team: 'crew', text: 'Пилот' });
      for (const t of (m.turrets || [])) { if (t.active !== false && t.profile) items.push({ p: t.profile, team: 'crew', text: 'Турель ' + (t.seat + 1) }); }
      const gap = r * 2 + 28;
      ctx.save(); ctx.textAlign = 'center';
      items.forEach((it, i) => {
        const x = sx + (i - (items.length - 1) / 2) * gap;
        if (x < -20 || x > W + 20) return;
        ctx.font = 'bold 10px system-ui,sans-serif';
        const lbl = it.text;
        ctx.fillStyle = 'rgba(6,11,22,.72)';
        const tw = Math.max(ctx.measureText(lbl).width + 10, r * 2 + 6);
        roundRect(ctx, x - tw / 2, baseY - r - 4, tw, r * 2 + 19, 8); ctx.fill();
        B.drawAvatar(ctx, it.p, x, baseY + r * 0.15, r, it.team, meta);
        ctx.fillStyle = '#fff'; ctx.textBaseline = 'top'; ctx.fillText(lbl, x, baseY + r + 1);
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
    const u = scale;
    const bodyW = 1.5 * u, bodyH = 1.5 * u, cy = bottom - bodyH * 0.5 - 0.35 * u;
    ctx.save();
    // тень
    ctx.fillStyle = 'rgba(0,0,0,.45)'; ctx.beginPath(); ctx.ellipse(sx, bottom, 1.15 * u, 0.22 * u, 0, 0, Math.PI * 2); ctx.fill();
    // ноги
    ctx.fillStyle = '#2b3447';
    ctx.fillRect(sx - 0.55 * u, bottom - 0.78 * u, 0.38 * u, 0.78 * u);
    ctx.fillRect(sx + 0.17 * u, bottom - 0.78 * u, 0.38 * u, 0.78 * u);
    ctx.fillStyle = '#111827';
    ctx.fillRect(sx - 0.62 * u, bottom - 0.12 * u, 0.52 * u, 0.14 * u);
    ctx.fillRect(sx + 0.10 * u, bottom - 0.12 * u, 0.52 * u, 0.14 * u);
    // корпус
    ctx.fillStyle = '#3a465c'; roundRect(ctx, sx - bodyW / 2, cy - bodyH / 2, bodyW, bodyH, 0.22 * u); ctx.fill();
    ctx.fillStyle = '#b91c1c'; roundRect(ctx, sx - bodyW * 0.34, cy - bodyH * 0.26, bodyW * 0.68, bodyH * 0.36, 0.12 * u); ctx.fill();
    ctx.fillStyle = '#111827'; roundRect(ctx, sx - bodyW * 0.28, cy - bodyH * 0.06, bodyW * 0.56, bodyH * 0.26, 0.08 * u); ctx.fill();
    // плечи/оружие
    ctx.fillStyle = '#2b3447';
    ctx.fillRect(sx - bodyW / 2 - 0.32 * u, cy - bodyH * 0.22, 0.34 * u, 0.38 * u);
    ctx.fillRect(sx + bodyW / 2 - 0.02 * u, cy - bodyH * 0.22, 0.34 * u, 0.38 * u);
    ctx.fillStyle = '#f59e0b';
    ctx.fillRect(sx - bodyW / 2 - 0.30 * u, cy + 0.10 * u, 0.16 * u, 0.46 * u);
    ctx.fillRect(sx + bodyW / 2 + 0.14 * u, cy + 0.10 * u, 0.16 * u, 0.46 * u);
    // голова/кабина
    ctx.fillStyle = '#4b5b76'; roundRect(ctx, sx - 0.42 * u, cy - bodyH / 2 - 0.5 * u, 0.84 * u, 0.54 * u, 0.12 * u); ctx.fill();
    ctx.fillStyle = '#38bdf8'; ctx.fillRect(sx - 0.28 * u, cy - bodyH / 2 - 0.36 * u, 0.56 * u, 0.16 * u);
    // индикатор движения
    if (m.moving) { ctx.fillStyle = 'rgba(56,189,248,.8)'; ctx.fillRect(sx - bodyW * 0.4, cy + bodyH * 0.42, bodyW * 0.8 * 0.5, 0.08 * u); }
    ctx.restore();
  }
  function drawHunterSprite(ctx, sx, bottom, scale, h, meta) {
    const u = scale;
    const hero = (meta.heroes || []).find(x => x.id === h.hero) || { color: '#ff8a3d', id: 'iskra' };
    const bulky = hero.id === 'grom' ? 1.25 : (hero.id === 'veter' ? 0.88 : 1.0);
    const bw = 0.62 * u * bulky, bh = 1.15 * u, top = bottom - 1.7 * u;
    ctx.save();
    ctx.fillStyle = 'rgba(0,0,0,.4)'; ctx.beginPath(); ctx.ellipse(sx, bottom, 0.42 * u, 0.12 * u, 0, 0, Math.PI * 2); ctx.fill();
    // ноги
    ctx.fillStyle = '#1f2937';
    ctx.fillRect(sx - 0.24 * u * bulky, bottom - 0.62 * u, 0.20 * u * bulky, 0.62 * u);
    ctx.fillRect(sx + 0.04 * u * bulky, bottom - 0.62 * u, 0.20 * u * bulky, 0.62 * u);
    // тело (цвет героя)
    ctx.fillStyle = hero.color; roundRect(ctx, sx - bw / 2, bottom - 1.32 * u, bw, 0.78 * u, 0.14 * u); ctx.fill();
    ctx.fillStyle = 'rgba(0,0,0,.25)'; ctx.fillRect(sx - bw / 2, bottom - 0.9 * u, bw, 0.14 * u);
    // руки + оружие
    ctx.fillStyle = hero.color; ctx.fillRect(sx - bw / 2 - 0.16 * u, bottom - 1.24 * u, 0.18 * u, 0.5 * u); ctx.fillRect(sx + bw / 2 - 0.02 * u, bottom - 1.24 * u, 0.18 * u, 0.5 * u);
    ctx.fillStyle = '#0f172a'; ctx.fillRect(sx + bw / 2 + 0.02 * u, bottom - 1.06 * u, 0.5 * u, 0.12 * u);
    // голова/шлем
    ctx.fillStyle = '#e2e8f0'; ctx.beginPath(); ctx.arc(sx, top + 0.28 * u, 0.26 * u, 0, Math.PI * 2); ctx.fill();
    ctx.fillStyle = hero.color; roundRect(ctx, sx - 0.28 * u, top + 0.05 * u, 0.56 * u, 0.2 * u, 0.08 * u); ctx.fill();
    ctx.fillStyle = '#0f172a'; ctx.fillRect(sx - 0.18 * u, top + 0.18 * u, 0.36 * u, 0.1 * u);
    // защита после возрождения
    if (h.protect_in > 0) { ctx.strokeStyle = 'rgba(125,211,252,.85)'; ctx.lineWidth = Math.max(2, u * 0.06); ctx.beginPath(); ctx.ellipse(sx, bottom - 0.85 * u, 0.62 * u, 1.0 * u, 0, 0, Math.PI * 2); ctx.stroke(); }
    ctx.restore();
  }
  function drawBoxSprite(ctx, sx, bottom, scale, box, ts, state) {
    const u = scale * 0.92;
    ctx.save();
    ctx.fillStyle = 'rgba(0,0,0,.4)'; ctx.beginPath(); ctx.ellipse(sx, bottom, u * 0.45, u * 0.1, 0, 0, Math.PI * 2); ctx.fill();
    ctx.fillStyle = '#facc15'; roundRect(ctx, sx - u * 0.36, bottom - u * 0.72, u * 0.72, u * 0.72, u * 0.06); ctx.fill();
    ctx.fillStyle = '#b45309'; ctx.fillRect(sx - u * 0.36, bottom - u * 0.38, u * 0.72, u * 0.07); ctx.fillRect(sx - u * 0.05, bottom - u * 0.72, u * 0.1, u * 0.72);
    // доступность для моего орудия / подсказка
    const meState = state && state.me;
    let label = 'ПАТРОНЫ';
    if (meState && meState.boxes) {
      const b = meState.boxes.find(x => x.idx === (box.idx != null ? box.idx : state.map.boxes.indexOf(box)));
      if (b && !b.ready && b.cd > 0) label = '⏳ ' + b.cd.toFixed(1);
    }
    ctx.font = `bold ${Math.max(8, Math.round(u * 0.11))}px system-ui,sans-serif`; ctx.textAlign = 'center'; ctx.fillStyle = '#111827'; ctx.textBaseline = 'middle';
    ctx.fillText(label, sx, bottom - u * 0.33);
    ctx.restore();
  }
  function drawPickupSprite(ctx, sx, bottom, scale, pk, ts, state, localMe) {
    const u = scale * 0.85;
    const col = pk.type === 'open' ? '#22d3ee' : '#22c55e';
    ctx.save();
    const pulse = 0.85 + 0.15 * Math.sin((ts || 0) / 260);
    ctx.fillStyle = 'rgba(0,0,0,.35)'; ctx.beginPath(); ctx.ellipse(sx, bottom, u * 0.42, u * 0.13, 0, 0, Math.PI * 2); ctx.fill();
    ctx.strokeStyle = col; ctx.lineWidth = Math.max(2, u * 0.06); ctx.globalAlpha = 0.9;
    ctx.beginPath(); ctx.ellipse(sx, bottom - u * 0.03, u * 0.36 * pulse, u * 0.12 * pulse, 0, 0, Math.PI * 2); ctx.stroke();
    ctx.globalAlpha = 1;
    ctx.fillStyle = col; roundRect(ctx, sx - u * 0.17, bottom - u * 0.55, u * 0.34, u * 0.34, u * 0.06); ctx.fill();
    ctx.fillStyle = '#062016'; ctx.font = `bold ${Math.max(9, Math.round(u * 0.2))}px system-ui,sans-serif`; ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
    ctx.fillText(pk.label, sx, bottom - u * 0.38);
    // состояние для моего охотника (личные кулдауны и зона — в state.me)
    const h = localMe && localMe.hunter;
    const ms = state && state.me;
    if (h && h.pid === pid && ms) {
      let extra = '';
      const cooling = ms.pickups_cooling || [];
      const idx = state.map.pickups.indexOf(pk);
      const c = cooling.find(x => x.idx === idx);
      if (c) extra = '⏳ ' + Number(c.in).toFixed(1);
      else if ((ms.in_zone || []).includes(idx)) extra = 'вы здесь';
      else if ((ms.pickups_ready || []).includes(idx) && h.ammo >= h.max_ammo) extra = 'полный магазин';
      if (extra) { ctx.fillStyle = '#e2e8f0'; ctx.font = 'bold 10px system-ui,sans-serif'; ctx.fillText(extra, sx, bottom - u * 0.72); }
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
