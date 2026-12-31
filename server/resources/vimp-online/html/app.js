(() => {
  const el = (id) => document.getElementById(id);
  let audioCtx = null, toastT = null, lvlT = null, cash = 0;

  function cashFmt(n) {
    return 'US$ ' + num(n);
  }
  function num(n) {
    return Math.floor(Number(n) || 0).toString().replace(/\B(?=(\d{3})+(?!\d))/g, '.');
  }
  function showCash() {
    el('cash').textContent = (document.body.classList.contains('money') ? '$' : 'US$ ') + num(cash);
  }
  function fill(id, text) {
    el(id).textContent = text || '';
    el(id).classList.toggle('hidden', !text);
  }
  function chime(freqs) {
    try {
      audioCtx = audioCtx || new (window.AudioContext || window.webkitAudioContext)();
      freqs.forEach((f, i) => {
        const osc = audioCtx.createOscillator(), g = audioCtx.createGain();
        osc.type = 'triangle'; osc.frequency.value = f; g.gain.value = 0.07;
        osc.connect(g); g.connect(audioCtx.destination);
        const t = audioCtx.currentTime + i * 0.09;
        osc.start(t); g.gain.exponentialRampToValueAtTime(0.001, t + 0.18); osc.stop(t + 0.19);
      });
    } catch (_) {}
  }

  window.addEventListener('message', (ev) => {
    const d = ev.data;
    if (!d || !d.type) return;
    if (d.type === 'hud') {
      document.body.classList.toggle('show', !!d.show);
    } else if (d.type === 'profile') {
      const level = d.level || 1, rp = Math.floor(d.rp || 0), next = Math.max(1, d.nextRp || 800);
      el('lvl').textContent = `Nível ${level}`;
      cash = d.cash;
      showCash();
      el('rp').textContent = `${num(rp)} / ${num(next)} RP`;
      el('rpFill').style.width = Math.min(100, (rp / next) * 100) + '%';
      fill('bonus', d.bonusBadge);
    } else if (d.type === 'place') {
      // Com o cliente do Kaliw o alto a direita e so do dinheiro. Sem ele, o dinheiro vai abaixo do painel de FPS e da lista azul.
      const without = { tl: 0.105, tr: 0.065, bl: 0.06, br: 0.06 };
      const corner = d.corner in without ? d.corner : 'tl';
      const used = parseFloat(String(d.area || '').trim().split(/\s+/)[Object.keys(without).indexOf(corner)]);
      document.body.dataset.corner = corner;
      document.body.classList.toggle('client', !!d.client);
      document.body.classList.toggle('money', !!d.money);
      showCash();
      document.body.style.setProperty('--used', used >= 0 && used < 1 ? used : without[corner]);
    } else if (d.type === 'event') {
      const e = d.data;
      el('event').classList.toggle('hidden', !e);
      if (!e) return;
      const left = Math.max(0, Math.floor(e.remaining || 0));
      el('evTitle').textContent = e.title || 'Evento';
      el('evTime').textContent = `${Math.floor(left / 60)}:${String(left % 60).padStart(2, '0')}`;
      fill('evObj', e.objective);
      fill('evTop', (Array.isArray(e.top) ? e.top : []).map((r, i) => `${i + 1}º ${r.name} ${r.score} ${e.unit || ''}`.trim()).join('   '));
    } else if (d.type === 'season') {
      const t = d.data;
      el('season').classList.toggle('hidden', !t);
      if (!t) return;
      el('seName').textContent = t.name;
      el('seCount').textContent = `${t.item} ${t.done}/${t.total}`;
    } else if (d.type === 'reward') {
      el('tReason').textContent = d.reason || 'Recompensa';
      el('tVals').textContent = `+${cashFmt(d.cash)} · +${Math.floor(d.rp || 0)} RP`;
      const tg = el('tTag');
      if (d.tag) { tg.textContent = d.tag; tg.classList.remove('hidden'); }
      else { tg.classList.add('hidden'); }
      el('toast').classList.remove('hidden');
      clearTimeout(toastT);
      toastT = setTimeout(() => el('toast').classList.add('hidden'), 4200);
      if (d.levelUp) {
        el('lvlBig').textContent = `Nível ${d.level}`;
        el('lvlBanner').classList.remove('hidden');
        chime([523, 659, 784, 1046]);
        clearTimeout(lvlT);
        lvlT = setTimeout(() => el('lvlBanner').classList.add('hidden'), 4200);
      } else {
        chime([659, 880]);
      }
    } else if (d.type === 'hide') {
      document.body.classList.remove('show');
      el('toast').classList.add('hidden');
      el('lvlBanner').classList.add('hidden');
    }
  });
})();
