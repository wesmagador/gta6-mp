(() => {
  const el = (id) => document.getElementById(id);
  const backdropEl = el('backdrop');
  const menuEl = el('menu');
  const hintsEl = el('hints');
  const rowsEl = el('rows');
  const MAX_ROWS = 9;
  let audioCtx = null;
  let isMenuOpen = false;
  let openedAt = 0;

  function post(name, data) {
    return fetch('https://vimp-menu/' + name, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json; charset=UTF-8' },
      body: JSON.stringify(data || {}),
    }).catch(() => {});
  }

  function playSound(name) {
    if (!name) return;
    try {
      audioCtx = audioCtx || new (window.AudioContext || window.webkitAudioContext)();
      const o = audioCtx.createOscillator();
      const g = audioCtx.createGain();
      o.type = 'sine';
      if (name === 'nav') { o.frequency.value = 520; g.gain.value = 0.03; }
      else if (name === 'select') { o.frequency.value = 760; g.gain.value = 0.045; }
      else if (name === 'back') { o.frequency.value = 360; g.gain.value = 0.04; }
      else return;
      o.connect(g);
      g.connect(audioCtx.destination);
      const t = audioCtx.currentTime;
      o.start(t);
      g.gain.exponentialRampToValueAtTime(0.001, t + 0.07);
      o.stop(t + 0.075);
    } catch (_) {}
  }

  function esc(s) {
    return String(s ?? '').replace(/[&<>"']/g, (c) => ({
      '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'
    }[c]));
  }

  backdropEl.addEventListener('click', () => {
    if (isMenuOpen) post('action', { op: 'close' });
  });
  el('closeBtn').addEventListener('click', (e) => {
    e.stopPropagation();
    if (isMenuOpen) post('action', { op: 'close' });
  });
  el('hintBack').addEventListener('click', (e) => {
    e.stopPropagation();
    if (isMenuOpen) post('action', { op: 'back' });
  });
  el('hintClose').addEventListener('click', (e) => {
    e.stopPropagation();
    if (isMenuOpen) post('action', { op: 'close' });
  });

  rowsEl.addEventListener('click', (e) => {
    if (!isMenuOpen) return;
    const optBtn = e.target.closest('.opt-btn');
    if (optBtn) {
      e.stopPropagation();
      const row = optBtn.closest('.row');
      if (!row) return;
      post('action', {
        op: 'opt',
        idx: Number(row.dataset.idx),
        dir: Number(optBtn.dataset.opt),
      });
      return;
    }
    const row = e.target.closest('.row');
    if (row) {
      post('action', { op: 'click', idx: Number(row.dataset.idx) });
    }
  });

  window.addEventListener('keydown', (e) => {
    if (!isMenuOpen) return;
    if (e.code === 'KeyB' && (Date.now() - openedAt) < 220) {
      e.preventDefault();
      return;
    }
    if (e.code === 'ArrowUp' || e.code === 'KeyW') {
      e.preventDefault();
      post('action', { op: 'nav', dir: -1 });
    } else if (e.code === 'ArrowDown' || e.code === 'KeyS') {
      e.preventDefault();
      post('action', { op: 'nav', dir: 1 });
    } else if (e.code === 'ArrowLeft' || e.code === 'KeyA') {
      e.preventDefault();
      post('action', { op: 'opt', dir: -1 });
    } else if (e.code === 'ArrowRight' || e.code === 'KeyD') {
      e.preventDefault();
      post('action', { op: 'opt', dir: 1 });
    } else if (e.code === 'Enter' || e.code === 'Space') {
      e.preventDefault();
      post('action', { op: 'activate' });
    } else if (e.code === 'Backspace') {
      e.preventDefault();
      post('action', { op: 'back' });
    } else if (e.code === 'Escape' || e.code === 'KeyB') {
      e.preventDefault();
      post('action', { op: 'close' });
    }
  });

  window.addEventListener('message', (ev) => {
    const d = ev.data;
    if (!d || !d.type) return;

    if (d.type === 'sound') {
      playSound(d.name);
      return;
    }

    if (d.type === 'close') {
      isMenuOpen = false;
      backdropEl.classList.add('hidden');
      menuEl.classList.add('hidden');
      hintsEl.classList.add('hidden');
      playSound(d.sound);
      return;
    }

    if (d.type === 'render') {
      const wasOpen = isMenuOpen;
      const items = Array.isArray(d.items) ? d.items : [];
      const total = items.length;
      const idx = Math.max(1, Math.min(total || 1, Number(d.index) || 1));

      el('menuTitle').textContent = String(d.title || 'MENU DE INTERACAO');
      el('menuCounter').textContent = `${idx} / ${total}`;
      const pc = Number(d.players) || 1;
      el('onlineCount').textContent = pc === 1 ? '1 jogador online' : `${pc} jogadores online`;

      let start = 0;
      if (total > MAX_ROWS) {
        start = Math.max(0, Math.min(idx - Math.ceil(MAX_ROWS / 2), total - MAX_ROWS));
      }
      const slice = items.slice(start, start + MAX_ROWS);
      rowsEl.innerHTML = slice.map((item, k) => {
        const realIdx = start + k + 1;
        const active = realIdx === idx;
        let rightHtml = '';
        if (item.hasOptions) {
          rightHtml = `<span class="row-right opt-wrap">
            <button type="button" class="opt-btn" data-opt="-1" title="Anterior">&lt;</button>
            <span class="opt-label">${esc(item.optLabel || '')}</span>
            <button type="button" class="opt-btn" data-opt="1" title="Proximo">&gt;</button>
          </span>`;
        } else if (item.right) {
          rightHtml = `<span class="row-right">${esc(item.right)}</span>`;
        }
        return `<div class="row ${active ? 'active' : ''}" data-idx="${realIdx}">
          <span class="row-label">${esc(item.label)}</span>
          ${rightHtml}
        </div>`;
      }).join('');

      el('scrollInd').style.visibility = total > MAX_ROWS ? 'visible' : 'hidden';
      const cur = items[idx - 1];
      el('descBox').textContent = (cur && cur.desc) ? cur.desc : '';

      isMenuOpen = true;
      backdropEl.classList.remove('hidden');
      menuEl.classList.remove('hidden');
      hintsEl.classList.remove('hidden');
      if (!wasOpen) {
        openedAt = Date.now();
        try { window.focus(); } catch (_) {}
      }
      playSound(d.sound);
    }
  });
})();
