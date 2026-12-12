// The Routes tab: preview a route file and send it to the bike computer.
(function () {
  'use strict';
  const P = window.HogProtocol;
  const { device, $ } = window.hog;

  const state = { file: null, route: null, sending: false, units: 'km' };

  try { state.units = localStorage.getItem('hog-units') === 'mi' ? 'mi' : 'km'; } catch (e) { /* private mode */ }

  function setStatus(id, text, cls) {
    const el = $(id);
    el.textContent = text;
    el.className = 'status' + (cls ? ' ' + cls : '');
  }

  function refreshButtons() {
    $('send').disabled = !(device.connected && state.route && !state.sending);
  }

  function showResult(text, isError) {
    const el = $('result');
    el.textContent = text;
    el.classList.toggle('error', !!isError);
    el.hidden = false;
  }

  function setProgress(fraction) {
    const pct = Math.round(Math.max(0, Math.min(1, fraction)) * 100);
    const bar = $('progress');
    bar.style.width = pct + '%';
    bar.setAttribute('aria-valuenow', String(pct));
  }

  async function send() {
    state.sending = true;
    refreshButtons();
    $('result').hidden = true;
    setProgress(0);
    try {
      const name = await device.sendFile(state.file.bytes, { format: state.route.format, name: state.route.name }, setProgress);
      setProgress(1);
      showResult('Saved as ' + name + '. The device asks whether to navigate it now.', false);
    } catch (e) {
      setProgress(0);
      showResult((e && e.explain) || 'Sending failed. Reconnect and try again.', true);
    }
    state.sending = false;
    refreshButtons();
  }

  // ---- Route file and preview ----

  function formatDistance(m) {
    return state.units === 'mi' ? (m / 1609.344).toFixed(1) + ' mi' : (m / 1000).toFixed(1) + ' km';
  }
  function formatClimb(m) {
    if (m == null) return '--';
    return state.units === 'mi' ? Math.round(m * 3.28084).toLocaleString('en-US') + ' ft' : Math.round(m).toLocaleString('en-US') + ' m';
  }

  function drawRoute(points) {
    const canvas = $('route-canvas');
    const dpr = window.devicePixelRatio || 1;
    const w = canvas.clientWidth, h = canvas.clientHeight;
    canvas.width = Math.round(w * dpr);
    canvas.height = Math.round(h * dpr);
    const ctx = canvas.getContext('2d');
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, h);
    const lat0 = points[0].lat * Math.PI / 180;
    const xy = points.map((p) => [p.lon * Math.cos(lat0), -p.lat]);
    let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity;
    for (const [x, y] of xy) {
      minX = Math.min(minX, x); maxX = Math.max(maxX, x);
      minY = Math.min(minY, y); maxY = Math.max(maxY, y);
    }
    const pad = 18;
    const scale = Math.min((w - 2 * pad) / (maxX - minX || 1e-9), (h - 2 * pad) / (maxY - minY || 1e-9));
    const ox = (w - (maxX - minX) * scale) / 2, oy = (h - (maxY - minY) * scale) / 2;
    const at = ([x, y]) => [ox + (x - minX) * scale, oy + (y - minY) * scale];
    const style = getComputedStyle(document.documentElement);
    ctx.lineJoin = ctx.lineCap = 'round';
    ctx.strokeStyle = style.getPropertyValue('--accent').trim();
    ctx.lineWidth = 4;
    ctx.beginPath();
    xy.forEach((p, i) => { const [x, y] = at(p); i ? ctx.lineTo(x, y) : ctx.moveTo(x, y); });
    ctx.stroke();
    const dot = (p, fill) => {
      const [x, y] = at(p);
      ctx.beginPath();
      ctx.arc(x, y, 6, 0, 2 * Math.PI);
      ctx.fillStyle = fill;
      ctx.fill();
      ctx.lineWidth = 2.5;
      ctx.strokeStyle = '#fff';
      ctx.stroke();
    };
    dot(xy[xy.length - 1], style.getPropertyValue('--ink').trim());
    dot(xy[0], style.getPropertyValue('--ok').trim());
  }

  function renderPreview() {
    const r = state.route;
    $('preview').hidden = !r;
    if (!r) return;
    $('route-name').textContent = r.name;
    $('stat-distance').textContent = formatDistance(r.distance_m);
    $('stat-climbing').textContent = formatClimb(r.climb_m);
    $('stat-turns').textContent = r.cuesFromFile ? String(r.cues) : 'Auto';
    $('stat-turns').title = r.cuesFromFile ? '' : 'This file has no turn list. The device finds the turns from the route shape.';
    $('units-km').setAttribute('aria-pressed', String(state.units === 'km'));
    $('units-mi').setAttribute('aria-pressed', String(state.units === 'mi'));
    drawRoute(r.points);
  }

  async function onFile() {
    const f = $('file').files[0];
    if (!f) return;
    $('result').hidden = true;
    setProgress(0);
    const bytes = new Uint8Array(await f.arrayBuffer());
    const route = window.HogRoute.read(bytes, f.name, P.sniffFormat);
    if (route.error) {
      state.file = state.route = null;
      setStatus('file-status', f.name + ': ' + route.error, 'bad');
    } else {
      state.file = { name: f.name, bytes };
      state.route = route;
      setStatus('file-status', f.name, 'muted');
    }
    renderPreview();
    refreshButtons();
  }

  function setUnits(u) {
    state.units = u;
    try { localStorage.setItem('hog-units', u); } catch (e) { /* private mode */ }
    renderPreview();
  }

  // ---- Start ----

  device.addEventListener('status', refreshButtons);
  window.addEventListener('hog-tab', (e) => { if (e.detail === 'routes' && state.route) drawRoute(state.route.points); });
  $('send').addEventListener('click', send);
  $('file').addEventListener('change', onFile);
  $('units-km').addEventListener('click', () => setUnits('km'));
  $('units-mi').addEventListener('click', () => setUnits('mi'));
  window.addEventListener('resize', () => state.route && drawRoute(state.route.points));
  refreshButtons();
})();
