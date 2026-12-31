(() => {
  const el = (id) => document.getElementById(id);
  const tela = el('tela'), linhas = el('linhas'), passos = el('passos'), palco = el('palco');
  let aberta = false, atual = null, audio = null;

  // A capa: a pagina nasce coberta, e o script do jogo diz a cada segundo que ela fica. Se ele calar, a pagina se descobre sozinha.
  const capa = el('capa');
  let ouviu = Date.now() + 15000;
  const cobre = (sim, texto) => {
    capa.classList.toggle('sai', !sim);
    if (texto) el('capa-texto').textContent = texto;
    ouviu = Date.now();
  };
  setInterval(() => { if (!capa.classList.contains('sai') && Date.now() - ouviu > 10000) cobre(false); }, 1000);

  const manda = (op, a) => fetch('https://vimp-criador/acao', {
    method: 'POST', headers: { 'Content-Type': 'application/json; charset=UTF-8' }, body: JSON.stringify({ op, a }),
  }).catch(() => {});

  function som(nome) {
    const hz = { nav: 520, ok: 760, volta: 360 }[nome];
    if (!hz) return;
    try {
      audio = audio || new AudioContext();
      const o = audio.createOscillator(), g = audio.createGain(), t = audio.currentTime;
      o.frequency.value = hz; g.gain.value = 0.035;
      o.connect(g); g.connect(audio.destination);
      o.start(t); g.gain.exponentialRampToValueAtTime(0.001, t + 0.07); o.stop(t + 0.08);
    } catch (_) {}
  }

  const no = (tag, classe, texto) => {
    const n = document.createElement(tag);
    if (classe) n.className = classe;
    if (texto !== undefined) n.textContent = texto;
    return n;
  };

  function seta(texto, i, op, nome) {
    const b = no('button', '', texto);
    b.type = 'button';
    b.setAttribute('aria-label', nome);
    b.onclick = async (ev) => { ev.stopPropagation(); await manda('linha', i); manda(op); };
    return b;
  }

  function desenha(d) {
    atual = d;
    passos.replaceChildren(...d.passos.map((nome, i) => {
      const b = no('button', i + 1 === d.passo ? 'aqui' : i + 1 < d.passo ? 'feito' : '', nome);
      b.type = 'button';
      b.onclick = () => manda('passo', i + 1);
      return b;
    }));
    linhas.replaceChildren(...d.linhas.map((l, k) => {
      const i = k + 1, n = no('div', `linha${l.tipo === 'acao' ? ' acao' : ''}${i === d.sel ? ' aqui' : ''}${l.forte ? ' forte' : ''}`);
      n.append(no('span', '', l.nome));
      if (l.tipo === 'acao') {
        n.onclick = async () => { await manda('linha', i); manda('ok'); };
        return n;
      }
      const e = no('div', 'escolha'), v = no('div', 'valor', l.valor);
      if (l.tipo === 'barra') {
        const b = no('div', 'barra'), p = no('i');
        p.style.left = `${((l.v - l.min) / (l.max - l.min)) * 100}%`;
        b.append(p); v.append(b);
      } else if (l.conta) v.append(no('small', '', l.conta));
      e.append(seta('◀', i, 'esq', `${l.nome}: anterior`), v, seta('▶', i, 'dir', `${l.nome}: próximo`));
      n.append(e);
      n.onclick = () => manda('linha', i);
      return n;
    }));
    if (d.titulo) el('titulo').textContent = d.titulo;
    tela.classList.toggle('pad', !!d.pad);
    el('ajuda').textContent = d.ajuda;
    el('ajuda').classList.toggle('alerta', !!d.alerta);
    el('espera').classList.toggle('some', !d.ocupado);
    el('volta').disabled = d.passo === 1;
    el('segue').disabled = d.passo === d.passos.length;
    tela.classList.remove('some');
    aberta = true;
    som(d.som);
  }

  window.addEventListener('message', (ev) => {
    const d = ev.data || {};
    if (d.type === 'tela') desenha(d);
    else if (d.type === 'capa') cobre(!!d.on, d.texto);
    else if (d.type === 'ponto') el('ponto').classList.toggle('some', !d.on);
    else if (d.type === 'fecha') { aberta = false; tela.classList.add('some'); }
  });

  el('volta').onclick = () => manda('volta');
  el('segue').onclick = () => atual && manda('passo', atual.passo + 1);

  const TECLAS = { ArrowUp: 'cima', ArrowDown: 'baixo', ArrowLeft: 'esq', ArrowRight: 'dir', Enter: 'ok', Backspace: 'volta', Escape: 'volta',
    w: 'cima', s: 'baixo', a: 'esq', d: 'dir' };
  window.addEventListener('keydown', (ev) => {
    if (!aberta) return;
    const t = ev.key.length === 1 ? ev.key.toLowerCase() : ev.key;
    if (t === 'q' || t === 'e') manda('gira', t === 'q' ? -8 : 8);
    else if (TECLAS[t]) { if (!ev.repeat || /esq|dir|cima|baixo/.test(TECLAS[t])) manda(TECLAS[t]); } else return;
    ev.preventDefault();
  });

  let x = null, soma = 0, marcado = false;
  palco.addEventListener('pointerdown', (ev) => { x = ev.clientX; palco.classList.add('pega'); palco.setPointerCapture(ev.pointerId); });
  palco.addEventListener('pointermove', (ev) => {
    if (x === null) return;
    soma += (ev.clientX - x) * 0.35; x = ev.clientX;
    if (marcado) return;
    marcado = true;
    setTimeout(() => { manda('gira', -soma); soma = 0; marcado = false; }, 33);
  });
  const solta = () => { x = null; palco.classList.remove('pega'); };
  palco.addEventListener('pointerup', solta);
  palco.addEventListener('pointercancel', solta);
  window.addEventListener('wheel', (ev) => { if (aberta) manda('zoom', ev.deltaY < 0 ? 0.15 : -0.15); }, { passive: true });
})();
