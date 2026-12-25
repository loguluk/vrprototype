(function () {
  'use strict';
  const B = window.Boss, $ = id => document.getElementById(id);
  let state = null, keys = { fwd: 0, turn: 0, fire: false };
  let canvas, ctx;
  function keyDown(ev) {
    const k = ev.code || ev.key;
    if (['KeyW', 'ArrowUp', 'w', 'ц', 'W'].includes(k) || ev.key === 'w' || ev.key === 'W' || ev.key === 'ц' || ev.key === 'Ц') keys.fwd = 1;
    if (['KeyS', 'ArrowDown', 's', 'ы', 'S'].includes(k) || ev.key === 's' || ev.key === 'S' || ev.key === 'ы' || ev.key === 'Ы') keys.fwd = -1;
    if (['KeyA', 'ArrowLeft', 'a', 'ф', 'A'].includes(k) || ev.key === 'a' || ev.key === 'A' || ev.key === 'ф' || ev.key === 'Ф') keys.turn = -1;
    if (['KeyD', 'ArrowRight', 'd', 'в', 'D'].includes(k) || ev.key === 'd' || ev.key === 'D' || ev.key === 'в' || ev.key === 'В') keys.turn = 1;
    if (k === 'Space' || ev.key === ' ') { keys.fire = true; ev.preventDefault(); }
    if (['ArrowUp', 'ArrowDown', 'ArrowLeft', 'ArrowRight'].includes(k)) ev.preventDefault();
  }
  function keyUp(ev) {
    const k = ev.code || ev.key;
    if (['KeyW', 'ArrowUp', 'w', 'W', 'ц', 'Ц'].includes(k) || ev.key === 'w' || ev.key === 'W' || ev.key === 'ц' || ev.key === 'Ц') keys.fwd = 0;
    if (['KeyS', 'ArrowDown', 's', 'S', 'ы', 'Ы'].includes(k) || ev.key === 's' || ev.key === 'S' || ev.key === 'ы' || ev.key === 'Ы') keys.fwd = 0;
    if (['KeyA', 'ArrowLeft', 'a', 'A', 'ф', 'Ф'].includes(k) || ev.key === 'a' || ev.key === 'A' || ev.key === 'ф' || ev.key === 'Ф') keys.turn = 0;
    if (['KeyD', 'ArrowRight', 'd', 'D', 'в', 'В'].includes(k) || ev.key === 'd' || ev.key === 'D' || ev.key === 'в' || ev.key === 'В') keys.turn = 0;
    if (k === 'Space' || ev.key === ' ') { keys.fire = false; ev.preventDefault(); }
  }
  async function op(type, extra) {
    try { return await B.postJSON('/api/op', Object.assign({ key: window.OP_KEY, type: type }, extra || {})); } catch (e) { return { ok: false }; }
  }
  function resize() {
    const c = canvas; if (!c) return;
    const cw = c.clientWidth, ch = c.clientHeight; if (cw < 10 || ch < 10) return;
    if (c.width !== cw || c.height !== ch) { c.width = cw; c.height = ch; }
  }
  function draw() {
    if (!canvas) return; resize(); if (!ctx || !state) return;
    const W = canvas.width, H = canvas.height, map = state.map;
    ctx.clearRect(0, 0, W, H); ctx.fillStyle = '#081120'; ctx.fillRect(0, 0, W, H);
    if (!map) return;
    const pad = 22; const sc = Math.min((W - pad * 2) / map.w, (H - pad * 2) / map.h);
    const ox = (W - map.w * sc) / 2, oy = (H - map.h * sc) / 2;
    const X = x => ox + x * sc, Y = y => oy + y * sc;
    // сетка/клетки
    for (let y = 0; y < map.h; y++) for (let x = 0; x < map.w; x++) {
      const c = map.walls[y][x];
      if (c === '.') { ctx.fillStyle = 'rgba(30,50,85,.35)'; ctx.fillRect(X(x), Y(y), sc + 1, sc + 1); }
      else if (c === 'C') { ctx.fillStyle = '#5f7698'; ctx.fillRect(X(x), Y(y), sc + 1, sc + 1); }
      else { ctx.fillStyle = '#16304f'; ctx.fillRect(X(x), Y(y), sc + 1, sc + 1); }
    }
    // коробки и подборы
    for (const b of (map.boxes || [])) { ctx.fillStyle = '#facc15'; ctx.fillRect(X(b.x) - sc * 0.28, Y(b.y) - sc * 0.28, sc * 0.56, sc * 0.56); }
    for (const p of (map.pickups || [])) {
      ctx.fillStyle = p.type === 'open' ? '#22d3ee' : '#22c55e'; ctx.beginPath(); ctx.arc(X(p.x), Y(p.y), sc * 0.24, 0, Math.PI * 2); ctx.fill();
      ctx.fillStyle = '#062016'; ctx.font = `bold ${Math.max(8, Math.round(sc * 0.24))}px sans-serif`; ctx.textAlign = 'center'; ctx.textBaseline = 'middle'; ctx.fillText(p.label, X(p.x), Y(p.y));
    }
    const c = state.combat;
    if (c) {
      const m = c.machine;
      // охотники
      for (const h of (c.hunters || [])) {
        ctx.fillStyle = h.alive ? '#fb923c' : '#6b7280';
        ctx.beginPath(); ctx.arc(X(h.x), Y(h.y), Math.max(4, sc * 0.28), 0, Math.PI * 2); ctx.fill();
        ctx.strokeStyle = '#fff'; ctx.lineWidth = 1.5; ctx.beginPath(); ctx.moveTo(X(h.x), Y(h.y)); ctx.lineTo(X(h.x) + Math.cos(h.yaw * Math.PI / 180) * sc * 0.6, Y(h.y) + Math.sin(h.yaw * Math.PI / 180) * sc * 0.6); ctx.stroke();
      }
      // босс
      ctx.fillStyle = m.moving ? '#38bdf8' : '#64748b';
      ctx.beginPath(); ctx.arc(X(m.x), Y(m.y), Math.max(8, sc * 1.05), 0, Math.PI * 2); ctx.fill();
      ctx.strokeStyle = '#f8fafc'; ctx.lineWidth = 2; ctx.beginPath(); ctx.arc(X(m.x), Y(m.y), Math.max(8, sc * 1.05), 0, Math.PI * 2); ctx.stroke();
      // направление
      const ang = m.yaw * Math.PI / 180;
      ctx.strokeStyle = '#facc15'; ctx.lineWidth = 4; ctx.beginPath(); ctx.moveTo(X(m.x), Y(m.y)); ctx.lineTo(X(m.x) + Math.cos(ang) * sc * 2.0, Y(m.y) + Math.sin(ang) * sc * 2.0); ctx.stroke();
      ctx.fillStyle = '#facc15'; ctx.beginPath(); ctx.arc(X(m.x) + Math.cos(ang) * sc * 2.0, Y(m.y) + Math.sin(ang) * sc * 2.0, 4, 0, Math.PI * 2); ctx.fill();
      // подписи и аватары участников (как на экране зала)
      const sc2 = sc, meta = state.meta || { avatars: [], heroes: [] };
      for (const h of (c.hunters || [])) {
        if (!h.online) continue;
        const r = Math.max(9, Math.min(16, sc2 * 0.42));
        ctx.save(); ctx.font = 'bold 10px system-ui,sans-serif'; ctx.textAlign = 'center'; ctx.textBaseline = 'bottom';
        const lbl = `${h.name} #${h.num}`;
        const tw = ctx.measureText(lbl).width + 8;
        const ay = Y(h.y) - sc2 * 1.15, nmY = ay + r + Math.max(11, sc2 * 0.36) + 1;
        ctx.fillStyle = 'rgba(6,11,22,.78)'; ctx.fillRect(X(h.x) - tw / 2, nmY - Math.max(11, sc2 * 0.36), tw, Math.max(11, sc2 * 0.36));
        B.drawAvatar(ctx, h, X(h.x), ay, r, 'hunters', meta);
        ctx.fillStyle = h.alive && !h.inactive ? '#fff' : '#94a3b8'; ctx.fillText(lbl, X(h.x), nmY);
        ctx.restore();
      }
      const crew = [];
      if (m.pilot) crew.push({ p: m.pilot, text: 'Пилот' });
      for (const t of (m.turrets || [])) if (t.active !== false && t.profile) crew.push({ p: t.profile, text: 'Турель ' + (t.seat + 1) });
      const cr = Math.max(9, Math.min(16, sc2 * 0.42));
      crew.forEach((it, i) => {
        const a2 = -Math.PI / 2 + (i - (crew.length - 1) / 2) * 0.62;
        const rr = Math.max(8, sc2 * 1.05) + cr * 1.8;
        const lx = X(m.x) + Math.cos(a2) * rr, ly = Y(m.y) + Math.sin(a2) * rr;
        B.drawAvatar(ctx, it.p, lx, ly, cr, 'crew', meta);
        ctx.save(); ctx.font = 'bold 10px system-ui,sans-serif'; ctx.textAlign = 'center'; ctx.textBaseline = 'top';
        const tw = ctx.measureText(it.text).width + 8;
        ctx.fillStyle = 'rgba(6,11,22,.78)'; ctx.fillRect(lx - tw / 2, ly + cr + 1, tw, 12);
        ctx.fillStyle = '#7dd3fc'; ctx.fillText(it.text, lx, ly + cr + 2);
        ctx.restore();
      });
    }
  }
  async function poll() {
    try {
      const r = await B.getJSON('/api/sim_state');
      if (r.ok) state = r.state;
    } catch (e) {}
    renderStatus(); requestAnimationFrame(() => { draw(); });
  }
  function renderStatus() {
    const el = $('pilotStatus'); if (!el || !state) return;
    const c = state.combat, ph = state.phase;
    const conn = state.sim_connected ? '<span class="chip crew">на связи</span>' : '<span class="chip hunters">нет связи</span>';
    let txt = `${conn} &nbsp; Фаза: <b>${ph}</b> · Раунд ${state.round || 0}`;
    if (c) {
      const m = c.machine;
      const pilot = m.pilot ? `${m.pilot.name}${m.pilot.is_sim ? ' (симулятор)' : ''}` : '—';
      txt += `<br>Пилот: <b>${B.esc(pilot)}</b> · Броня ${m.armor}/${m.max_armor} · Корпус ${m.hull}/${m.max_hull} · ${m.moving ? 'едет' : 'стоит'} · магазин ${m.pilot_mag}/${m.pilot_max_mag}`;
      if (state.phase === 'paused' && c.pause_reason) txt += `<br><span style="color:#fda4af">Пауза: ${B.esc(c.pause_reason)}</span>`;
    } else {
      txt += '<br>Матч ещё не запущен. Откройте экран зала (/hall), назначьте симулятор пилотом и нажмите «Старт».';
    }
    el.innerHTML = txt;
  }
  async function send() {
    await op('sim_cmd', { forward: keys.fwd, turn: keys.turn, fire: keys.fire });
  }
  function resetKeys() {
    keys.fwd = 0; keys.turn = 0; keys.fire = false;
    send();
  }
  // Поток присутствия: не даёт фоновой вкладке «потерять пилота» из-за троттлинга таймеров браузера.
  async function connectPresence() {
    try {
      const r = await fetch('/api/sim_stream', { cache: 'no-store' });
      if (r.ok && r.body && r.body.getReader) {
        const reader = r.body.getReader();
        while (true) { const chunk = await reader.read(); if (chunk.done) break; }
      }
    } catch (e) {}
    setTimeout(connectPresence, 1200);
  }
  window.addEventListener('DOMContentLoaded', () => {
    canvas = $('pilotCanvas'); ctx = canvas.getContext('2d');
    window.addEventListener('keydown', keyDown); window.addEventListener('keyup', keyUp);
    window.addEventListener('blur', resetKeys);
    document.addEventListener('visibilitychange', () => { if (document.hidden) resetKeys(); });
    setInterval(send, 80);
    setInterval(poll, 160);
    connectPresence(); send(); poll();
    (function loop() { draw(); requestAnimationFrame(loop); })();
  });
})();
