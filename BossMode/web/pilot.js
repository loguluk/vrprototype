(function () {
  'use strict';
  const B = window.Boss, $ = id => document.getElementById(id);
  // Шаг поворота уменьшен в 3 раза (было 1.0): при коротком нажатии мехбот больше не «перепрыгивает»
  // через цель, а плавно доводит прицел (макс. скорость ~30°/с вместо 90°/с).
  const TURN_STEP = 1 / 3;
  let state = null, keys = { fwd: 0, turn: 0, fire: false };
  let canvas, ctx;
  function keyDown(ev) {
    const k = ev.code || ev.key;
    if (['KeyW', 'ArrowUp', 'w', 'ц', 'W'].includes(k) || ev.key === 'w' || ev.key === 'W' || ev.key === 'ц' || ev.key === 'Ц') keys.fwd = 1;
    if (['KeyS', 'ArrowDown', 's', 'ы', 'S'].includes(k) || ev.key === 's' || ev.key === 'S' || ev.key === 'ы' || ev.key === 'Ы') keys.fwd = -1;
    if (['KeyA', 'ArrowLeft', 'a', 'ф', 'A'].includes(k) || ev.key === 'a' || ev.key === 'A' || ev.key === 'ф' || ev.key === 'Ф') keys.turn = -TURN_STEP;
    if (['KeyD', 'ArrowRight', 'd', 'в', 'D'].includes(k) || ev.key === 'd' || ev.key === 'D' || ev.key === 'в' || ev.key === 'В') keys.turn = TURN_STEP;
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
    // Круглая арена старой VR-карты: центр (cx,cy), радиус 10 м, медальон 1.15 м, ёлки (cx, cy±15.5)
    const cx = map.cx != null ? map.cx : 16, cy = map.cy != null ? map.cy : 12, R = map.radius || 10;
    const pad = 24; const sc = Math.min((W - pad * 2) / (2 * 16.6), (H - pad * 2) / (2 * 16.6));
    const X = x => W / 2 + (x - cx) * sc, Y = y => H / 2 + (y - cy) * sc;
    // снежное поле и кольца арены
    let bg = ctx.createRadialGradient(X(cx), Y(cy), 10, X(cx), Y(cy), Math.max(W, H) * 0.65);
    bg.addColorStop(0, '#10233d'); bg.addColorStop(1, '#060c17'); ctx.fillStyle = bg; ctx.fillRect(0, 0, W, H);
    ctx.strokeStyle = 'rgba(250,204,21,.22)'; ctx.lineWidth = 1.2; ctx.beginPath(); ctx.arc(X(cx), Y(cy), (R + 1) * sc, 0, Math.PI * 2); ctx.stroke();
    ctx.fillStyle = '#12355c'; ctx.beginPath(); ctx.arc(X(cx), Y(cy), R * sc, 0, Math.PI * 2); ctx.fill();
    ctx.save(); ctx.shadowColor = 'rgba(250,204,21,.7)'; ctx.shadowBlur = 10; ctx.strokeStyle = '#facc15'; ctx.lineWidth = 3.5;
    ctx.beginPath(); ctx.arc(X(cx), Y(cy), R * sc, 0, Math.PI * 2); ctx.stroke(); ctx.restore();
    ctx.strokeStyle = '#facc15'; ctx.lineWidth = 1.6; ctx.beginPath(); ctx.arc(X(cx), Y(cy), (map.center_radius || 1.15) * sc, 0, Math.PI * 2); ctx.stroke();
    for (const tr of (map.trees || [])) {
      const tx = Array.isArray(tr) ? tr[0] : tr.x, ty = Array.isArray(tr) ? tr[1] : tr.y;
      const th = 34, by = Math.max(th * 0.5, Math.min(H - 6, Y(ty) + th * 0.25));
      ctx.fillStyle = '#6b4226'; ctx.fillRect(X(tx) - 2, by - 5, 4, 8);
      ctx.fillStyle = '#15803d';
      for (let k = 0; k < 3; k++) { const w = 16 - k * 4; ctx.beginPath(); ctx.moveTo(X(tx), by - 12 - k * 9 - 10); ctx.lineTo(X(tx) - w, by - 6 - k * 9); ctx.lineTo(X(tx) + w, by - 6 - k * 9); ctx.closePath(); ctx.fill(); }
      ctx.fillStyle = '#facc15'; ctx.beginPath(); ctx.arc(X(tx), by - th, 2.5, 0, Math.PI * 2); ctx.fill();
    }
    // припасы, автоматически размещённые сервером
    (map.boxes || []).forEach((b, bi) => {
      if (b.ready === false) return;
      ctx.fillStyle = '#facc15'; ctx.fillRect(X(b.x) - sc * 0.3, Y(b.y) - sc * 0.3, sc * 0.6, sc * 0.6);
      ctx.fillStyle = '#111827'; ctx.font = `bold ${Math.max(8, Math.round(sc * 0.34))}px sans-serif`; ctx.textAlign = 'center'; ctx.textBaseline = 'middle'; ctx.fillText(String.fromCharCode(65 + bi), X(b.x), Y(b.y));
    });
    for (const p of (map.pickups || [])) {
      if (p.ready === false) continue;
      ctx.fillStyle = p.type === 'open' ? '#22d3ee' : '#22c55e'; ctx.beginPath(); ctx.arc(X(p.x), Y(p.y), sc * 0.3, 0, Math.PI * 2); ctx.fill();
      ctx.fillStyle = '#062016'; ctx.font = `bold ${Math.max(8, Math.round(sc * 0.28))}px sans-serif`; ctx.textAlign = 'center'; ctx.textBaseline = 'middle'; ctx.fillText(p.label, X(p.x), Y(p.y));
    }
    const c = state.combat;
    if (c) {
      const m = c.machine;
      for (const other of (c.machines || []).filter(x => x.id !== m.id)) {
        ctx.fillStyle = other.hull > 0 ? '#38bdf8' : '#64748b';
        ctx.beginPath(); ctx.arc(X(other.x), Y(other.y), Math.max(8, sc * 0.62), 0, Math.PI * 2); ctx.fill();
        ctx.font = 'bold 12px system-ui,sans-serif'; ctx.textAlign = 'center';
        ctx.fillText(other.name, X(other.x), Y(other.y) - sc);
      }
      // охотники (человечки сверху: голова, корпус, ноги; без «парящих» кружков)
      const meta = state.meta || { avatars: [], heroes: [] };
      const hSz = Math.max(8, sc * 0.62);
      for (const h of (c.hunters || [])) {
        const hx = X(h.x), hy = Y(h.y);
        const alive = h.alive && !h.inactive && h.online;
        const hero = (meta.heroes || []).find(x => x.id === h.hero) || { color: '#fb923c' };
        ctx.fillStyle = 'rgba(0,0,0,.4)'; ctx.beginPath(); ctx.ellipse(hx, hy + hSz * 0.52, hSz * 0.48, hSz * 0.16, 0, 0, Math.PI * 2); ctx.fill();
        ctx.fillStyle = '#1e293b'; ctx.fillRect(hx - hSz * 0.26, hy + hSz * 0.05, hSz * 0.2, hSz * 0.42); ctx.fillRect(hx + hSz * 0.06, hy + hSz * 0.05, hSz * 0.2, hSz * 0.42);
        ctx.fillStyle = alive ? hero.color : '#64748b'; ctx.fillRect(hx - hSz * 0.34, hy - hSz * 0.4, hSz * 0.68, hSz * 0.56);
        ctx.fillStyle = '#e2e8f0'; ctx.beginPath(); ctx.arc(hx, hy - hSz * 0.62, hSz * 0.24, 0, Math.PI * 2); ctx.fill();
        const a = (h.yaw || 0) * Math.PI / 180;
        ctx.strokeStyle = alive ? '#f8fafc' : '#94a3b8'; ctx.lineWidth = Math.max(1.5, hSz * 0.13); ctx.lineCap = 'round';
        ctx.beginPath(); ctx.moveTo(hx, hy - hSz * 0.1); ctx.lineTo(hx + Math.cos(a) * hSz * 1.05, hy + Math.sin(a) * hSz * 1.05); ctx.stroke();
      }
      // босс (уменьшенный значок-мех)
      const bossR = Math.max(8, sc * 0.62);
      ctx.fillStyle = m.moving ? '#38bdf8' : '#64748b';
      ctx.beginPath(); ctx.arc(X(m.x), Y(m.y), bossR, 0, Math.PI * 2); ctx.fill();
      ctx.strokeStyle = '#f8fafc'; ctx.lineWidth = 2; ctx.beginPath(); ctx.arc(X(m.x), Y(m.y), bossR, 0, Math.PI * 2); ctx.stroke();
      // направление
      const ang = m.yaw * Math.PI / 180;
      ctx.strokeStyle = '#facc15'; ctx.lineWidth = 4; ctx.beginPath(); ctx.moveTo(X(m.x), Y(m.y)); ctx.lineTo(X(m.x) + Math.cos(ang) * sc * 2.0, Y(m.y) + Math.sin(ang) * sc * 2.0); ctx.stroke();
      ctx.fillStyle = '#facc15'; ctx.beginPath(); ctx.arc(X(m.x) + Math.cos(ang) * sc * 2.0, Y(m.y) + Math.sin(ang) * sc * 2.0, 4, 0, Math.PI * 2); ctx.fill();
      // подписи и аватары участников: аватар сидит прямо над головой/шлемом, имя — над аватаром
      const sc2 = sc;
      for (const h of (c.hunters || [])) {
        if (!h.online) continue;
        const hx = X(h.x), hy = Y(h.y);
        const r = Math.max(8, Math.min(14, sc2 * 0.34));
        const ay = hy - hSz * 0.86 - r - 1;
        ctx.save(); ctx.font = 'bold 10px system-ui,sans-serif'; ctx.textAlign = 'center'; ctx.textBaseline = 'bottom';
        const lbl = `${h.name} #${h.num}`;
        const tw = ctx.measureText(lbl).width + 8;
        B.drawAvatar(ctx, h, hx, ay, r, 'hunters', meta);
        ctx.fillStyle = 'rgba(6,11,22,.78)'; ctx.fillRect(hx - tw / 2, ay - r - 14, tw, 12);
        ctx.fillStyle = h.alive && !h.inactive ? '#fff' : '#94a3b8'; ctx.fillText(lbl, hx, ay - r - 3);
        ctx.restore();
      }
      const crew = [];
      if (m.pilot) crew.push({ p: m.pilot, text: 'Пилот' });
      for (const t of (m.turrets || [])) if (t.active !== false && t.profile) crew.push({ p: t.profile, text: 'Турель ' + (t.seat + 1) });
      const cr = Math.max(8, Math.min(13, sc2 * 0.3));
      const rowY = Math.max(cr + 26, Y(m.y) - bossR - cr - 4);
      crew.forEach((it, i) => {
        const lx = X(m.x) + (i - (crew.length - 1) / 2) * (cr * 2 + 24);
        ctx.strokeStyle = 'rgba(125,211,252,.45)'; ctx.lineWidth = 1.5;
        ctx.beginPath(); ctx.moveTo(X(m.x), Y(m.y)); ctx.lineTo(lx, rowY + cr * 0.6); ctx.stroke();
        B.drawAvatar(ctx, it.p, lx, rowY, cr, 'crew', meta);
        ctx.save(); ctx.font = 'bold 10px system-ui,sans-serif'; ctx.textAlign = 'center'; ctx.textBaseline = 'bottom';
        const tw = ctx.measureText(it.text).width + 8;
        ctx.fillStyle = 'rgba(6,11,22,.78)'; ctx.fillRect(lx - tw / 2, rowY - cr - 14, tw, 12);
        ctx.fillStyle = '#7dd3fc'; ctx.fillText(it.text, lx, rowY - cr - 3);
        ctx.restore();
      });
    }
    // трассировки выстрелов (трассы живут 0.28 с, координаты в метрах сетки)
    for (const sh of (state.shots || [])) {
      if (sh.age > 0.28) continue;
      const fade = Math.max(0.05, 1 - sh.age / 0.28);
      ctx.save();
      ctx.globalAlpha = fade;
      ctx.strokeStyle = sh.color || '#38bdf8';
      ctx.lineWidth = Math.max(2, sc * 0.11);
      ctx.lineCap = 'round';
      ctx.beginPath(); ctx.moveTo(X(sh.x1), Y(sh.y1)); ctx.lineTo(X(sh.x2), Y(sh.y2)); ctx.stroke();
      ctx.strokeStyle = 'rgba(255,255,255,.75)'; ctx.lineWidth = Math.max(1, sc * 0.035);
      ctx.beginPath(); ctx.moveTo(X(sh.x1), Y(sh.y1)); ctx.lineTo(X(sh.x2), Y(sh.y2)); ctx.stroke();
      if (sh.hit) {
        ctx.fillStyle = '#fff7d6';
        ctx.beginPath(); ctx.arc(X(sh.x2), Y(sh.y2), Math.max(3, sc * 0.2) * (0.6 + fade * 0.6), 0, Math.PI * 2); ctx.fill();
      }
      ctx.restore();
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
