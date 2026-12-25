// Общие помощники для страниц режима «Босс против зала» (без внешних библиотек).
(function (global) {
  'use strict';
  const TEAM_COLOR = { crew: '#38bdf8', hunters: '#fb923c' };
  const TEAM_NAME = { crew: 'Экипаж ELLIC', hunters: 'Охотники', draw: 'Ничья' };
  const imgCache = {};

  async function postJSON(url, body) {
    const r = await fetch(url, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body || {}) });
    return r.json();
  }
  async function getJSON(url) {
    const r = await fetch(url, { cache: 'no-store' });
    return r.json();
  }
  function esc(s) {
    return String(s == null ? '' : s).replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
  }
  function avatarInfo(profile, meta) {
    // profile может быть из state (avatar, std_avatar, std_info, avatar_url) или 'sim'
    const avatars = (meta && meta.avatars) || (global.BOSS_META && global.BOSS_META.avatars) || [];
    const sid = profile.std_avatar || 's1';
    let info = profile.std_info || avatars.find(a => a.id === sid) || { emoji: '🙂', color: '#334155', name: 'Игрок' };
    if (!info.emoji && avatars.length) info = avatars.find(a => a.id === sid) || info;
    return info;
  }
  function avatarHTML(profile, team, size, meta) {
    if (!profile) return '';
    const info = avatarInfo(profile, meta);
    const cls = 'av ' + (size || '') + (team ? ' ' + team : '');
    if (profile.avatar === 'custom' && profile.avatar_url) {
      return `<span class="${cls}" style="background:${info.color}"><img src="${esc(profile.avatar_url)}" alt=""></span>`;
    }
    return `<span class="${cls}" style="background:${info.color}">${esc(info.emoji || '🙂')}</span>`;
  }
  function loadImg(url) {
    if (imgCache[url]) return imgCache[url];
    const im = new Image();
    im._ready = false;
    im.onload = () => { im._ready = true; };
    im.src = url;
    imgCache[url] = im;
    return im;
  }
  function drawAvatar(ctx, profile, x, y, r, team, meta) {
    if (!profile) return;
    const info = avatarInfo(profile, meta);
    ctx.save();
    ctx.beginPath(); ctx.arc(x, y, r, 0, Math.PI * 2); ctx.closePath();
    ctx.fillStyle = info.color || '#334155'; ctx.fill();
    const custom = profile.avatar === 'custom' && profile.avatar_url;
    if (custom) {
      const im = loadImg(profile.avatar_url);
      if (im._ready) {
        ctx.save(); ctx.clip(); ctx.drawImage(im, x - r, y - r, r * 2, r * 2); ctx.restore();
      } else {
        ctx.fillStyle = '#fff'; ctx.font = `bold ${Math.round(r)}px sans-serif`; ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
        ctx.fillText((profile.name || '?').slice(0, 1).toUpperCase(), x, y + 1);
      }
    } else {
      ctx.font = `${Math.round(r * 1.25)}px "Segoe UI Emoji","Apple Color Emoji","Noto Color Emoji",sans-serif`;
      ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
      ctx.fillText(info.emoji || '🙂', x, y + 1);
    }
    ctx.lineWidth = Math.max(2, r * 0.12);
    ctx.strokeStyle = team ? (TEAM_COLOR[team] || '#fff') : '#ffffff';
    ctx.beginPath(); ctx.arc(x, y, r - ctx.lineWidth / 2, 0, Math.PI * 2); ctx.stroke();
    ctx.restore();
  }
  function displayName(p) {
    if (!p) return '—';
    return p.num ? `${p.name} #${p.num}` : p.name;
  }
  function roleLabel(role) {
    if (!role) return 'Без роли';
    if (role.type === 'pilot') return 'Пилот';
    if (role.type === 'turret') return 'Турель ' + ((role.seat || 0) + 1);
    if (role.type === 'hunter') return 'Пеший стрелок';
    return 'Без роли';
  }
  function teamOfRole(role) {
    if (!role) return null;
    return role.type === 'hunter' ? 'hunters' : 'crew';
  }
  function modeLabel(mode) { return mode === 'to_win' ? 'До победы' : 'На время'; }
  function fmtTime(sec) {
    sec = Math.max(0, Math.ceil(sec || 0));
    return `${Math.floor(sec / 60)}:${String(sec % 60).padStart(2, '0')}`;
  }
  function winnerLabel(w) { return w === 'crew' ? 'ПОБЕДА ЭКИПАЖА ELLIC' : (w === 'hunters' ? 'ПОБЕДА ОХОТНИКОВ' : 'НИЧЬЯ'); }
  function playBeep(freq, dur) {
    try {
      const AC = window.AudioContext || window.webkitAudioContext;
      if (!AC) return;
      if (!global._ac) global._ac = new AC();
      const ac = global._ac;
      if (ac.state === 'suspended') ac.resume();
      const o = ac.createOscillator(), g = ac.createGain();
      o.frequency.value = freq || 660; o.type = 'square';
      g.gain.value = 0.03;
      o.connect(g); g.connect(ac.destination);
      o.start(); o.stop(ac.currentTime + (dur || 0.05));
    } catch (e) {}
  }
  global.Boss = { TEAM_COLOR, TEAM_NAME, postJSON, getJSON, esc, avatarInfo, avatarHTML, drawAvatar, loadImg, displayName, roleLabel, teamOfRole, modeLabel, fmtTime, winnerLabel, playBeep };
})(window);
