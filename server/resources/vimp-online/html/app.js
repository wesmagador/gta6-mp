(() => {
  const el = (id) => document.getElementById(id);
  let audioCtx = null, toastT = null, lvlT = null;

  function cashFmt(n) {
    return 'GTA$ ' + Math.floor(Number(n) || 0).toString().replace(/\B(?=(\d{3})+(?!\d))/g, '.');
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
    if (d.type === 'profile') {
      el('lvl').textContent = String(d.level || 1);
      el('cash').textContent = cashFmt(d.cash);
      const pct = Math.min(100, Math.round(((d.rp || 0) / Math.max(1, d.nextRp || 800)) * 100));
      el('rpFill').style.width = pct + '%';
      const b = el('bonus');
      if (d.bonusBadge) { b.textContent = d.bonusBadge; b.classList.remove('hidden'); }
      else { b.classList.add('hidden'); }
      el('bar').classList.remove('hidden');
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
        el('lvlBig').textContent = `NIVEL ${d.level}`;
        el('lvlBanner').classList.remove('hidden');
        chime([523, 659, 784, 1046]);
        clearTimeout(lvlT);
        lvlT = setTimeout(() => el('lvlBanner').classList.add('hidden'), 4200);
      } else {
        chime([659, 880]);
      }
    } else if (d.type === 'hide') {
      el('bar').classList.add('hidden');
      el('toast').classList.add('hidden');
      el('lvlBanner').classList.add('hidden');
    }
  });
})();
