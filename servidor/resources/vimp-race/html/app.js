(() => {
  const el = (id) => document.getElementById(id);
  const promptEl = el('prompt');
  const lobbyEl = el('lobby');
  const cdEl = el('countdown');
  const hudEl = el('hud');
  const finishEl = el('finish');

  let audioCtx = null;
  let cdTimer = null;
  let finishTimer = null;

  function beep(freq, dur, vol = 0.09, type = 'sine') {
    try {
      audioCtx = audioCtx || new (window.AudioContext || window.webkitAudioContext)();
      const osc = audioCtx.createOscillator();
      const gain = audioCtx.createGain();
      osc.type = type;
      osc.frequency.value = freq;
      gain.gain.value = vol;
      osc.connect(gain);
      gain.connect(audioCtx.destination);
      const t = audioCtx.currentTime;
      osc.start(t);
      gain.gain.exponentialRampToValueAtTime(0.001, t + dur);
      osc.stop(t + dur);
    } catch (_) {}
  }

  function fmtTime(ms) {
    ms = Math.max(0, Math.floor(Number(ms) || 0));
    const m = Math.floor(ms / 60000);
    const s = Math.floor((ms % 60000) / 1000);
    const d = Math.floor((ms % 1000) / 100);
    return `${String(m).padStart(2, '0')}:${String(s).padStart(2, '0')}.${d}`;
  }

  function fmtDist(d) {
    d = Math.max(0, Number(d) || 0);
    return d >= 1000 ? `${(d / 1000).toFixed(1)} km` : `${Math.round(d)} m`;
  }

  function esc(str) {
    return String(str ?? '').replace(/[&<>"']/g, (c) => ({
      '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'
    }[c]));
  }

  function setLights(val) {
    const l1 = el('l1'), l2 = el('l2'), l3 = el('l3'), num = el('cdNum');
    [l1, l2, l3].forEach((l) => { l.className = 'light'; });
    num.className = 'cd-num';
    if (val === 'PREP') {
      num.textContent = 'GRID';
      return;
    }
    if (val === '3') {
      l1.classList.add('red');
      num.textContent = '3';
      beep(440, 0.22, 0.11, 'triangle');
    } else if (val === '2') {
      l1.classList.add('red');
      l2.classList.add('red');
      num.textContent = '2';
      beep(440, 0.22, 0.11, 'triangle');
    } else if (val === '1') {
      l1.classList.add('red');
      l2.classList.add('red');
      l3.classList.add('red');
      num.textContent = '1';
      beep(440, 0.22, 0.11, 'triangle');
    } else if (val === 'GO') {
      [l1, l2, l3].forEach((l) => l.classList.add('green'));
      num.classList.add('go');
      num.textContent = 'VAI!';
      beep(880, 0.45, 0.14, 'triangle');
    }
  }

  window.addEventListener('message', (event) => {
    const d = event.data;
    if (!d || !d.type) return;

    if (d.type === 'prompt') {
      el('promptTitle').textContent = d.name || 'Corrida';
      const rec = d.recordText ? ` · Recorde: ${d.recordText}` : '';
      el('promptSub').textContent = `${d.checkpoints || 0} checkpoints · ${d.laps || 1} volta(s)${rec}`;
      promptEl.classList.remove('hidden');
      return;
    }

    if (d.type === 'hidePrompt') {
      promptEl.classList.add('hidden');
      return;
    }

    if (d.type === 'lobby') {
      promptEl.classList.add('hidden');
      hudEl.classList.add('hidden');
      el('lobbyTitle').textContent = d.name || 'Corrida';
      const npcTxt = d.plannedNpcs > 0 ? ` + ${d.plannedNpcs} NPC(s)` : '';
      el('lobbyStats').textContent = `${d.racers || 1} jogador(es)${npcTxt} · ${d.laps || 1} volta(s) · ${d.totalCp || 0} CP`;
      el('lobbyHint').textContent = d.isHost ? 'Digite /iniciar (ou aperte E no marcador) para largar' : 'Aguardando o host iniciar (/sair para sair)';
      lobbyEl.classList.remove('hidden');
      return;
    }

    if (d.type === 'countdown') {
      promptEl.classList.add('hidden');
      lobbyEl.classList.add('hidden');
      setLights(String(d.value));
      cdEl.classList.remove('hidden');
      clearTimeout(cdTimer);
      if (d.value === 'GO') {
        cdTimer = setTimeout(() => cdEl.classList.add('hidden'), 1100);
      }
      return;
    }

    if (d.type === 'checkpoint') {
      beep(660, 0.11, 0.08, 'sine');
      setTimeout(() => beep(990, 0.16, 0.07, 'sine'), 85);
      return;
    }

    if (d.type === 'hud') {
      promptEl.classList.add('hidden');
      lobbyEl.classList.add('hidden');
      el('hudPos').textContent = `${d.pos || 1}º`;
      el('hudTotal').textContent = `/ ${d.total || 1}`;
      el('hudTrack').textContent = d.name || 'Corrida';
      el('hudLap').textContent = `VOLTA ${d.lap || 1}/${d.laps || 1}`;
      el('hudCp').textContent = `CP ${d.cp || 1}/${d.totalCp || 1}`;
      el('hudTime').textContent = fmtTime(d.elapsedMs);
      el('hudDist').textContent = d.finished ? 'FIM' : fmtDist(d.dist);
      el('navArrow').style.transform = `rotate(${Math.round(d.arrowDeg || 0)}deg)`;

      const rows = Array.isArray(d.top) ? d.top.slice(0, 6) : [];
      el('hudBoard').innerHTML = rows.map((r) => `
        <div class="board-row ${r.pos === 1 ? 'first' : ''}">
          <span class="board-pos">${r.pos}º</span>
          <span class="board-name">${esc(r.name)}${r.isNpc ? '<span class="npc-tag">NPC</span>' : ''}</span>
          <span class="board-cp">${r.finished ? fmtTime(r.finishMs) : `CP ${r.cp}`}</span>
        </div>
      `).join('');
      hudEl.classList.remove('hidden');
      return;
    }

    if (d.type === 'finish') {
      hudEl.classList.add('hidden');
      lobbyEl.classList.add('hidden');
      cdEl.classList.add('hidden');
      el('finishTitle').textContent = d.title || 'FIM';
      el('finishSub').textContent = (d.subtitle || '') + (d.isRecord ? ' · NOVO RECORDE!' : '');
      el('finishTime').textContent = d.finishMs ? fmtTime(d.finishMs) : '';
      const sum = Array.isArray(d.summary) ? d.summary.slice(0, 6) : [];
      el('finishList').innerHTML = sum.map((r) => `
        <div class="finish-row">
          <span><strong>${r.pos}º</strong> ${esc(r.name)}${r.isNpc ? '<span class="npc-tag">NPC</span>' : ''}</span>
          <span>${r.timeText ? esc(r.timeText) : (r.finished ? fmtTime(r.finishMs) : 'Correndo...')}</span>
        </div>
      `).join('');
      finishEl.classList.remove('hidden');
      beep(523, 0.14, 0.10, 'triangle');
      setTimeout(() => beep(659, 0.14, 0.10, 'triangle'), 140);
      setTimeout(() => beep(784, 0.28, 0.11, 'triangle'), 280);
      clearTimeout(finishTimer);
      finishTimer = setTimeout(() => finishEl.classList.add('hidden'), 6500);
      return;
    }

    if (d.type === 'hide') {
      promptEl.classList.add('hidden');
      lobbyEl.classList.add('hidden');
      cdEl.classList.add('hidden');
      hudEl.classList.add('hidden');
      finishEl.classList.add('hidden');
    }
  });
})();
