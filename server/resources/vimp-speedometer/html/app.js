// vimp-speedometer's page: the game sends the speed (m/s), which way the car goes, its top speed and its health
// every ~60 ms; this glides between them every frame and works out the revs and the gear like a six-speed
// automatic (GTA VI has no natives for either).
(() => {
  const $ = (id) => document.getElementById(id);
  const dash = $('dash'), speedEl = $('speed'), gearEl = $('gear'), unitsEl = $('units');
  const needle = $('needle'), fill = $('fill'), leds = $('leds'), ledEls = [...leds.children];
  const C = 150, R = 118, START = 135, SWEEP = 270, MAX_K = 8, RED_K = 6.5;
  let units = 'kmh';

  // ---- the dial ----
  const polar = (deg, r) => [C + r * Math.cos(deg * Math.PI / 180), C + r * Math.sin(deg * Math.PI / 180)];
  const arc = (from, to, r) => {
    const [x1, y1] = polar(from, r), [x2, y2] = polar(to, r);
    return `M ${x1.toFixed(2)} ${y1.toFixed(2)} A ${r} ${r} 0 ${to - from > 180 ? 1 : 0} 1 ${x2.toFixed(2)} ${y2.toFixed(2)}`;
  };
  const at = (k) => START + SWEEP * (k / MAX_K);
  $('track').setAttribute('d', arc(START, START + SWEEP, R));
  $('red').setAttribute('d', arc(at(RED_K), START + SWEEP, R));
  fill.setAttribute('d', arc(START, START + SWEEP, R));
  const fullLen = fill.getTotalLength();
  fill.style.strokeDasharray = `${fullLen} ${fullLen}`;
  const ticks = $('ticks'), NS = 'http://www.w3.org/2000/svg';
  for (let k = 0; k <= MAX_K * 2; k++) {
    const v = k / 2, major = k % 2 === 0, d = at(v);
    const [x1, y1] = polar(d, R - 12), [x2, y2] = polar(d, R - (major ? 24 : 18));
    const l = document.createElementNS(NS, 'line');
    Object.entries({ x1, y1, x2, y2 }).forEach(([a, b]) => l.setAttribute(a, b.toFixed(2)));
    l.setAttribute('class', `tick${major ? ' major' : ''}${v >= RED_K ? ' hot' : ''}`);
    ticks.appendChild(l);
    if (major) {
      const [tx, ty] = polar(d, R - 36);
      const t = document.createElementNS(NS, 'text');
      t.setAttribute('x', tx.toFixed(2));
      t.setAttribute('y', ty.toFixed(2));
      t.setAttribute('class', `num${v >= RED_K ? ' hot' : ''}`);
      t.textContent = v;
      ticks.appendChild(t);
    }
  }

  // ---- the gearbox ----
  // Each gear's share of the car's top speed; after an upshift the revs fall back to ~45 %.
  const EDGES = [0, 0.16, 0.31, 0.46, 0.62, 0.79, 1.0];
  const IDLE = 0.11, SHIFT_AT = 0.92;
  let gear = 1;
  function box(v, forward, top) {
    top = top > 5 ? top : 55;
    if (forward < -0.6) return { gear: 'R', rpm: Math.min(IDLE + (v / (top * 0.18)) * 0.6, 0.75) };
    if (v < 0.6) { gear = 1; return { gear: 'N', rpm: IDLE }; }
    const f = Math.min(v / top, 1.05);
    // A little hysteresis, so a car held at a gear's edge does not shift back and forth.
    while (gear < 6 && f > EDGES[gear] + 0.005) gear++;
    while (gear > 1 && f < EDGES[gear - 1] - 0.03) gear--;
    const lo = EDGES[gear - 1], hi = EDGES[gear];
    const t = Math.max(0, Math.min((f - lo) / (hi - lo), 1.06));
    const from = gear === 1 ? IDLE + 0.05 : 0.45;
    return { gear: String(gear), rpm: Math.min(from + (0.95 - from) * t, 1) };
  }

  // ---- state ----
  const want = { speed: 0, forward: 0, top: 55, engine: 1000, body: 1000 };
  let shownSpeed = 0, shownRpm = IDLE, last = performance.now(), lastWant = 0, prevSpeed = 0, accel = 0;

  function frame(now) {
    const dt = Math.min((now - last) / 1000, 0.1);
    last = now;
    const k = 1 - Math.exp(-dt * 10);
    shownSpeed += (want.speed - shownSpeed) * k;
    const g = box(shownSpeed, want.forward, want.top);
    // On the throttle the needle sits a little higher, off it a little lower.
    const goal = Math.max(IDLE, Math.min(1, g.rpm + Math.max(-0.05, Math.min(0.06, accel * 0.012))));
    shownRpm += (goal - shownRpm) * (1 - Math.exp(-dt * (goal < shownRpm ? 9 : 14)));
    if (g.gear === 'N') shownRpm += Math.sin(now / 90) * 0.002;  // idle wobble

    const shown = units === 'mph' ? shownSpeed * 2.23694 : shownSpeed * 3.6;
    speedEl.textContent = Math.round(shown);
    gearEl.textContent = g.gear;
    gearEl.classList.toggle('shift', shownRpm >= SHIFT_AT && g.gear !== 'R');
    gearEl.classList.toggle('rev', g.gear === 'R');
    const r = Math.max(0, Math.min(shownRpm, 1));
    fill.style.strokeDashoffset = (fullLen * (1 - r)).toFixed(1);
    needle.style.transform = `rotate(${(START + SWEEP * r + 90).toFixed(2)}deg)`;
    // Seven lights from 60 % of the revs: green, yellow, red; all flash at the shift point.
    const lit = Math.max(0, Math.min(7, Math.floor((r - 0.6) / (SHIFT_AT - 0.6) * 7)));
    ledEls.forEach((el, i) => { el.className = i < lit ? (i < 3 ? 'g' : i < 5 ? 'y' : 'r') : ''; });
    leds.classList.toggle('flash', r >= SHIFT_AT);
    requestAnimationFrame(frame);
  }
  requestAnimationFrame(frame);

  // GTA V gives a vehicle's health as 0..1000; GTA VI may not (in the first test both bars stayed empty): the
  // scale is taken from the largest value seen in this car, 1, 100 or 1000. A missing value hides the bars.
  const scale = { eng: 0, body: 0 };
  const guess = (hp) => (hp > 100 ? 1000 : hp > 1.5 ? 100 : 1);
  const bar = (el, hp, key) => {
    if (typeof hp !== 'number' || !isFinite(hp)) { el.parentElement.style.visibility = 'hidden'; return; }
    el.parentElement.style.visibility = '';
    scale[key] = Math.max(scale[key], guess(hp));
    const f = Math.max(0, Math.min(hp / scale[key], 1));
    el.style.width = `${(f * 100).toFixed(0)}%`;
    el.style.background = f > 0.6 ? '#3ee0a1' : f > 0.3 ? '#ffc247' : '#ff5a3c';
  };

  window.addEventListener('message', (e) => {
    const m = e.data || {};
    if (m.type === 'setup') {
      units = m.units === 'mph' ? 'mph' : 'kmh';
      unitsEl.textContent = units === 'mph' ? 'MPH' : 'KM/H';
      dash.className = `dash ${['bottom-left', 'bottom-center'].includes(m.position) ? m.position : 'bottom-right'}`;
      const s = document.documentElement.style;
      // The page is as large as the game's window: offsets and size follow its height, as on a 1080p screen.
      const u = window.innerHeight / 1080;
      s.setProperty('--ox', `${(m.offsetX ?? 40) * u}px`);
      s.setProperty('--oy', `${(m.offsetY ?? 40) * u}px`);
      s.setProperty('--scale', String((m.scale || 1) * u));
      if (m.accent) s.setProperty('--accent', m.accent);
    } else if (m.type === 'car') {
      const now = performance.now();
      const dt = lastWant ? Math.max((now - lastWant) / 1000, 0.016) : 0.06;
      accel = accel * 0.6 + ((m.speed - prevSpeed) / dt) * 0.4;
      prevSpeed = m.speed;
      lastWant = now;
      Object.assign(want, m);
      bar($('eng'), m.engine, 'eng');
      bar($('body'), m.body, 'body');
      dash.hidden = false;
    } else if (m.type === 'hide') {
      dash.hidden = true;
      scale.eng = scale.body = 0;  // the next car may differ
    }
  });

  // The game may have sent its setup before this page loaded.
  fetch(`https://${typeof GetParentResourceName === 'function' ? GetParentResourceName() : 'vimp-speedometer'}/ready`, {
    method: 'POST', body: '{}',
  }).catch(() => {});
})();
