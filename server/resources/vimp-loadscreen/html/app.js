// vimp-loadscreen's page: the messages client.lua sends (setup, info, state, log, hide) and VI:MP's Vice City sunset
// behind them.
(() => {
  const $ = (id) => document.getElementById(id);
  const NS = 'http://www.w3.org/2000/svg';
  const LOG_LINES = 6;

  // 1rem is 16 px on a 1080p screen, in proportion on any other.
  const fit = () => { document.documentElement.style.fontSize = `${(16 * window.innerHeight) / 1080}px`; };
  fit();
  window.addEventListener('resize', fit);

  // ---- The scene: a sun in bands over the sea, the city and palms against it. Drawn once, from a fixed seed. ----
  let seed = 7;
  const rand = () => ((seed = (seed * 16807) % 2147483647) - 1) / 2147483646;
  const el = (name, attrs, parent) => {
    const e = document.createElementNS(NS, name);
    for (const k in attrs) e.setAttribute(k, attrs[k]);
    if (parent) parent.appendChild(e);
    return e;
  };

  function drawScene() {
    const svg = $('scene');
    const defs = el('defs', {}, svg);
    const sky = el('linearGradient', { id: 'sky', x1: 0, y1: 0, x2: 0, y2: 1 }, defs);
    [['0', '#0b0914'], ['0.45', '#1c1730'], ['0.72', '#3b1a4a'], ['0.8', '#6a2453']].forEach(([o, c]) => el('stop', { offset: o, 'stop-color': c }, sky));
    // The sun's bands: flat, as in the wordmark's "VI".
    const sun = el('linearGradient', { id: 'sun', x1: 0, y1: 0, x2: 0, y2: 1 }, defs);
    [['0', '#ffd166'], ['0.3', '#ffd166'], ['0.3', '#ff9a4d'], ['0.52', '#ff9a4d'], ['0.52', '#ff4f8b'], ['0.74', '#ff4f8b'], ['0.74', '#c2378f'], ['1', '#c2378f']]
      .forEach(([o, c]) => el('stop', { offset: o, 'stop-color': c }, sun));
    const glow = el('radialGradient', { id: 'glow', cx: 0.5, cy: 0.5, r: 0.5 }, defs);
    el('stop', { offset: '0', 'stop-color': '#ff4f8b', 'stop-opacity': 0.55 }, glow);
    el('stop', { offset: '1', 'stop-color': '#ff4f8b', 'stop-opacity': 0 }, glow);
    const sea = el('linearGradient', { id: 'sea', x1: 0, y1: 0, x2: 0, y2: 1 }, defs);
    el('stop', { offset: '0', 'stop-color': '#2a1438' }, sea);
    el('stop', { offset: '1', 'stop-color': '#0b0914' }, sea);
    // The sun's slits widen towards the horizon.
    const mask = el('mask', { id: 'slits' }, defs);
    el('rect', { x: 0, y: 0, width: 1920, height: 1080, fill: '#fff' }, mask);
    for (let i = 0, y = 640; i < 7; i++) {
      const h = 4 + i * 3.2;
      el('rect', { x: 0, y, width: 1920, height: h, fill: '#000' }, mask);
      y += h + 26 - i * 1.5;
    }

    const H = 800; // the horizon
    const SX = 1050; // the sun, between the server's name and the card
    el('rect', { x: 0, y: 0, width: 1920, height: H, fill: 'url(#sky)' }, svg);
    // Stars in the upper sky.
    const stars = el('g', {}, svg);
    for (let i = 0; i < 110; i++) {
      const s = el('circle', { cx: rand() * 1920, cy: rand() * 430, r: rand() < 0.15 ? 1.6 : 0.9, fill: '#fff3e4', opacity: 0.25 + rand() * 0.6 }, stars);
      if (rand() < 0.35) { s.setAttribute('class', 'twinkle'); s.style.animationDelay = `${(rand() * 3).toFixed(2)}s`; }
    }
    el('ellipse', { cx: SX, cy: H, rx: 820, ry: 320, fill: 'url(#glow)' }, svg);
    el('circle', { cx: SX, cy: 650, r: 235, fill: 'url(#sun)', mask: 'url(#slits)' }, svg);

    // The city: blocks along the horizon, taller towards the middle of the bay, with a few lit windows.
    const city = el('g', { fill: '#1a1230' }, svg);
    const lights = el('g', { fill: '#ffd166' }, svg);
    for (let x = -20; x < 1940;) {
      const w = 34 + rand() * 70;
      // Downtown on the left, low blocks under the sun, a second cluster on the right.
      const down = 1 - Math.min(1, Math.abs(x - 420) / 560), right = 1 - Math.min(1, Math.abs(x - 1640) / 380);
      const underSun = Math.abs(x + w / 2 - SX) < 260;
      const h = (underSun ? 24 + rand() * 60 : 40 + rand() * 90) + down * down * 300 * rand() + right * right * 170 * rand();
      el('rect', { x, y: H - h, width: w, height: h + 2 }, city);
      if (h > 120 && rand() < 0.3) el('rect', { x: x + w / 2 - 1.5, y: H - h - 40, width: 3, height: 40 }, city);
      for (let wy = H - h + 12; wy < H - 10; wy += 16)
        for (let wx = x + 6; wx < x + w - 8; wx += 12) if (rand() < 0.08) el('rect', { x: wx, y: wy, width: 4, height: 6, opacity: 0.35 + rand() * 0.5 }, lights);
      x += w + rand() * 6;
    }
    // The sea, the sun's reflection in it and a bright line on the horizon.
    el('rect', { x: 0, y: H, width: 1920, height: 1080 - H, fill: 'url(#sea)' }, svg);
    el('rect', { x: 0, y: H, width: 1920, height: 2, fill: '#ff4f8b', opacity: 0.7 }, svg);
    const refl = el('g', {}, svg);
    const bandColour = ['#ffd166', '#ff9a4d', '#ff4f8b', '#c2378f'];
    for (let i = 0; i < 16; i++) {
      const y = H + 10 + i * 15 + i * i * 0.6;
      const w = 520 - i * 24 + rand() * 60;
      const r = el('rect', { x: SX - w / 2 + (rand() - 0.5) * 40, y, width: w, height: 3 + i * 0.3, fill: bandColour[Math.min(3, Math.floor(i / 4))], class: 'shimmer' }, refl);
      r.style.animationDelay = `${(rand() * 4).toFixed(2)}s`;
    }

    // Palms in front: a curved trunk and fronds.
    const palms = el('g', { fill: '#08060f', stroke: '#08060f' }, svg);
    const palm = (x, base, height, lean, size) => {
      const topX = x + lean, topY = base - height;
      el('path', { d: `M${x - 9},${base} Q${x + lean * 0.2},${base - height * 0.55} ${topX - 4},${topY} L${topX + 4},${topY} Q${x + lean * 0.2 + 12},${base - height * 0.55} ${x + 9},${base} Z`, stroke: 'none' }, palms);
      for (let k = 0; k < 8; k++) {
        const a = (-170 + k * 24 + (rand() - 0.5) * 10) * (Math.PI / 180);
        const len = size * (0.75 + rand() * 0.35);
        const ex = topX + Math.cos(a) * len, ey = topY + Math.sin(a) * len * 0.55 + len * 0.35;
        const cx = topX + Math.cos(a) * len * 0.5, cy = topY + Math.sin(a) * len * 0.5 - size * 0.18;
        el('path', { d: `M${topX},${topY} Q${cx},${cy} ${ex},${ey}`, fill: 'none', 'stroke-width': 9, 'stroke-linecap': 'round' }, palms);
      }
    };
    palm(1720, 1090, 430, -60, 170);
    palm(1830, 1090, 330, 30, 140);
    palm(1580, 1090, 250, -25, 110);
    palm(120, 1090, 380, 55, 150);
  }

  // ---- State --------------------------------------------------------------------------------------------------
  const STEPS = ['connect', 'resources', 'world', 'ready'];
  const PHASES = {
    connect: { label: 'Connecting', title: 'Joining the server', bottom: 'Waiting for the server' },
    resources: { label: 'Resources', title: 'Starting resources', bottom: 'Starting the server\'s resources' },
    world: { label: 'World', title: 'Loading the world', bottom: 'Loading the world around you' },
    waiting: { label: 'Almost there', title: 'Getting you ready', bottom: 'The server is getting you ready' },
    ready: { label: 'Ready', title: 'Welcome in', bottom: 'Ready' },
  };
  let tips = [], tipAt = 0, tipTimer = 0;

  const esc = (s) => String(s ?? '');
  // FiveM-style colour codes (^1, ^*) are left out of names.
  const plain = (s) => esc(s).replace(/\^[0-9*_~=r]/g, '').trim();

  function setTitle(text) {
    const h = $('title');
    h.textContent = text;
    h.classList.toggle('long', text.length > 22 && text.length <= 34);
    h.classList.toggle('longer', text.length > 34);
  }

  function chip(label, value, pip) {
    const c = document.createElement('div');
    c.className = 'chip';
    if (pip) { const p = document.createElement('span'); p.className = 'pip'; c.appendChild(p); }
    const t = document.createElement('span');
    t.textContent = label;
    if (value != null) { const b = document.createElement('b'); b.textContent = ` ${value}`; t.appendChild(b); }
    c.appendChild(t);
    return c;
  }

  function addLog(line) {
    const log = $('log');
    const d = document.createElement('div');
    d.textContent = line;
    log.appendChild(d);
    while (log.children.length > LOG_LINES) log.firstChild.remove();
  }

  function showTip(i) {
    if (!tips.length) return;
    tipAt = (i + tips.length) % tips.length;
    const p = $('tip');
    p.classList.add('out');
    setTimeout(() => { p.textContent = tips[tipAt]; p.classList.remove('out'); }, 350);
    [...$('tipDots').children].forEach((d, k) => d.classList.toggle('on', k === tipAt));
  }

  const handlers = {
    setup(m) {
      if (m.accent) document.documentElement.style.setProperty('--accent', m.accent);
      if (m.background) {
        $('backdrop').classList.add('own');
        $('photo').style.backgroundImage = `url("${encodeURI(m.background)}")`;
      }
      if (m.logo) {
        const img = document.createElement('img');
        img.src = encodeURI(m.logo);
        img.alt = '';
        $('brand').replaceChildren(img);
      }
      if (m.title) setTitle(plain(m.title));
      if (m.tagline) $('tagline').textContent = m.tagline;
      $('welcome').textContent = m.player ? `Welcome, ${plain(m.player)}` : 'Welcome';
      if (m.address) $('address').textContent = m.address;
      tips = (Array.isArray(m.tips) ? m.tips : []).map(String).filter(Boolean);
      $('tips').hidden = !tips.length;
      $('tipDots').replaceChildren(...tips.map(() => document.createElement('i')));
      clearInterval(tipTimer);
      if (tips.length) {
        showTip(0);
        if (tips.length > 1) tipTimer = setInterval(() => showTip(tipAt + 1), Math.max(3, Number(m.tipSeconds) || 8) * 1000);
      }
      const links = (Array.isArray(m.links) ? m.links : []).filter((l) => l && (l.text || l.label));
      $('links').replaceChildren(...links.map((l) => {
        const d = document.createElement('div');
        const s = document.createElement('small'); s.className = 'caps'; s.textContent = esc(l.label);
        const t = document.createElement('span'); t.textContent = esc(l.text);
        d.append(s, t);
        return d;
      }));
      this.setupTitle = !!m.title;
      this.setupTagline = !!m.tagline;
    },
    // From VI:MP itself, before the resource's script runs: what the launcher was told of the server.
    vimpServer(m) {
      if (m.address) $('address').textContent = m.address;
      this.info({ hostname: m.hostname, desc: m.desc, tags: m.tags, players: m.players, max: m.max });
    },
    // The server's steps before it lets the player in (a whitelist, a queue).
    vimpConnecting(m) {
      if (m.message) addLog(String(m.message));
    },
    info(m) {
      if (!this.setupTitle && m.hostname) setTitle(plain(m.hostname));
      if (!this.setupTagline && m.desc) $('tagline').textContent = plain(m.desc);
      const chips = [];
      if (m.max > 0) chips.push(chip('Players', `${m.players ?? 0} / ${m.max}`, true));
      else if (m.players != null) chips.push(chip('Players', m.players, true));
      if (m.total) chips.push(chip('Resources', m.total));
      String(m.tags || '').split(',').map((t) => t.trim()).filter(Boolean).slice(0, 4).forEach((t) => chips.push(chip(t)));
      $('chips').replaceChildren(...chips);
    },
    state(m) {
      const pct = Math.round(Math.max(0, Math.min(1, Number(m.progress) || 0)) * 100);
      $('pct').textContent = pct;
      $('pctBottom').textContent = pct;
      $('bar').style.width = `${pct}%`;
      $('barBottom').style.width = `${pct}%`;
      $('count').textContent = m.total ? `${m.started} / ${m.total}` : String(m.started || 0);
      const p = PHASES[m.phase] || PHASES.resources;
      $('phaseLabel').textContent = p.label;
      $('phaseTitle').textContent = p.title;
      $('phaseBottom').textContent = p.bottom;
      $('phaseTop').textContent = m.phase === 'ready' ? 'Ready' : 'Joining';
      const at = m.phase === 'waiting' ? 3 : Math.max(0, STEPS.indexOf(m.phase));
      [...$('steps').children].forEach((li, k) => {
        li.classList.toggle('done', k < at || m.phase === 'ready');
        li.classList.toggle('now', k === at && m.phase !== 'ready');
      });
    },
    log(m) { if (m.line) addLog(String(m.line)); },
    hide() {
      $('screen').classList.add('gone');
      clearInterval(tipTimer);
    },
  };

  window.addEventListener('message', (e) => {
    const m = e.data;
    if (!m || typeof m !== 'object' || !handlers[m.type]) return;
    handlers[m.type].call(handlers, m);
  });

  drawScene();
  handlers.state({ phase: 'connect', started: 0, total: 0, progress: 0.04 });
  addLog('Connecting to the server');
})();
