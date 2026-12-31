(() => {
  const el = (id) => document.getElementById(id);
  let audioCtx = null;
  function chime() {
    try {
      audioCtx = audioCtx || new (window.AudioContext || window.webkitAudioContext)();
      const o = audioCtx.createOscillator(), g = audioCtx.createGain();
      o.type = 'sine'; o.frequency.value = 660; g.gain.value = 0.06;
      o.connect(g); g.connect(audioCtx.destination);
      const t = audioCtx.currentTime; o.start(t); g.gain.exponentialRampToValueAtTime(0.001, t + 0.22); o.stop(t + 0.23);
    } catch (_) {}
  }
  function fmtMs(ms) {
    ms = Math.max(0, Math.floor(Number(ms) || 0));
    return `${String(Math.floor(ms / 60000)).padStart(2, '0')}:${String(Math.floor((ms % 60000) / 1000)).padStart(2, '0')}.${Math.floor((ms % 1000) / 100)}`;
  }
  window.addEventListener('message', (e) => {
    const d = e.data;
    if (!d || !d.type) return;
    if (d.type === 'chime') return chime();
    if (d.type === 'tt') {
      el('ttTitle').textContent = d.name || 'Contra o Relogio';
      el('ttClock').textContent = fmtMs(d.elapsedMs);
      el('ttPar').textContent = 'ALVO ' + fmtMs(d.parMs);
      el('ttCp').textContent = `CP ${d.cp}/${d.total}`;
      el('tt').classList.remove('hidden');
    } else if (d.type === 'hideTT') {
      el('tt').classList.add('hidden');
    } else if (d.type === 'hideAll') {
      el('tt').classList.add('hidden');
    }
  });
})();
