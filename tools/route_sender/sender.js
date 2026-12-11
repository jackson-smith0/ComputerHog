// The route sender page: connect to the bike computer, preview a route file, send it.
(function () {
  'use strict';
  const P = window.HogProtocol;
  const $ = (id) => document.getElementById(id);
  const ACK_EVERY = 4096;

  const state = { device: null, control: null, data: null, file: null, route: null, sending: false, units: 'km' };
  let waiters = [];
  let unclaimedError = null;  // a device error that arrived while nothing was waiting

  try { state.units = localStorage.getItem('hog-units') === 'mi' ? 'mi' : 'km'; } catch (e) { /* private mode */ }

  function setStatus(id, text, cls) {
    const el = $(id);
    el.textContent = text;
    el.className = 'status' + (cls ? ' ' + cls : '');
  }

  function refreshButtons() {
    $('send').disabled = !(state.control && state.route && !state.sending);
    $('connect').disabled = !navigator.bluetooth || state.sending;
    $('connect').textContent = state.control ? 'Reconnect' : 'Connect';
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

  // ---- Bluetooth ----

  function onNotification(event) {
    const msg = P.parseNotification(new Uint8Array(event.target.value.buffer, event.target.value.byteOffset, event.target.value.byteLength));
    const pending = waiters;
    waiters = [];
    let claimed = false;
    for (const w of pending) {
      if (w(msg)) claimed = true;
      else waiters.push(w);
    }
    if (msg.type === 'error' && !claimed) unclaimedError = msg;
  }

  // Throws the device error that arrived between waits, if any.
  function checkError() {
    if (unclaimedError) {
      const e = unclaimedError;
      unclaimedError = null;
      throw e;
    }
  }

  // Resolves with the first notification `match` accepts; rejects on a device error or timeout.
  function waitFor(match, ms) {
    return new Promise((resolve, reject) => {
      if (unclaimedError) {
        const e = unclaimedError;
        unclaimedError = null;
        reject(e);
        return;
      }
      const timer = setTimeout(() => {
        waiters = waiters.filter((w) => w !== check);
        reject({ explain: 'The device stopped answering. Move closer and try again.' });
      }, ms || 10000);
      function check(msg) {
        if (msg.type === 'error') { clearTimeout(timer); reject(msg); return true; }
        if (match(msg)) { clearTimeout(timer); resolve(msg); return true; }
        return false;
      }
      waiters.push(check);
    });
  }

  // One handler for every device, so picking the same device again does not add another.
  function onDisconnected(event) {
    // A late event from a device left behind by Reconnect, or one already connected again.
    if (event.target !== state.device || event.target.gatt.connected) return;
    state.control = state.data = null;
    setStatus('device-status', 'Disconnected', 'bad');
    refreshButtons();
  }

  // Reconnect: stop listening to the old connection and close it before making a new one, so
  // notifications are not handled twice.
  function dropConnection() {
    if (state.control) state.control.removeEventListener('characteristicvaluechanged', onNotification);
    const old = state.device;
    Object.assign(state, { device: null, control: null, data: null });
    waiters = [];
    unclaimedError = null;
    if (old && old.gatt.connected) old.gatt.disconnect();
  }

  async function connect() {
    setStatus('device-status', 'Looking for the device...', 'muted');
    try {
      const device = await navigator.bluetooth.requestDevice({ filters: [{ services: [P.SERVICE] }] });
      dropConnection();
      device.addEventListener('gattserverdisconnected', onDisconnected);
      const server = await device.gatt.connect();
      const service = await server.getPrimaryService(P.SERVICE);
      const control = await service.getCharacteristic(P.CONTROL);
      const data = await service.getCharacteristic(P.DATA);
      await control.startNotifications();
      control.addEventListener('characteristicvaluechanged', onNotification);
      Object.assign(state, { device, control, data });
      setStatus('device-status', 'Connected to ' + (device.name || 'ComputerHog'), 'ok');
    } catch (e) {
      const cancelled = e && e.name === 'NotFoundError';
      setStatus('device-status', cancelled ? 'Not connected' : 'Could not connect. Is the device on?', cancelled ? 'muted' : 'bad');
    }
    refreshButtons();
  }

  async function send() {
    const bytes = state.file.bytes;
    state.sending = true;
    refreshButtons();
    $('result').hidden = true;
    setProgress(0);
    // Waits left by an earlier send that failed part way must not take this send's answers.
    waiters = [];
    unclaimedError = null;
    try {
      if (bytes.length > P.MAX_FILE_BYTES) throw { explain: P.ERRORS[1] };
      const ready = waitFor((m) => m.type === 'ready');
      ready.catch(() => {});  // handled when awaited below; the start write may throw first
      await state.control.writeValueWithResponse(P.startFrame({
        size: bytes.length, crc: P.crc32(bytes), format: state.route.format, name: state.route.name,
      }));
      const { maxPayload } = await ready;
      let sent = 0, acked = 0;
      for (const frame of P.dataFrames(bytes, maxPayload)) {
        const target = sent + frame.length - 2;
        const crosses = Math.floor(target / ACK_EVERY) > Math.floor(sent / ACK_EVERY);
        checkError();
        const ack = crosses ? waitFor((m) => m.type === 'ack' && m.received >= target) : null;
        if (ack) ack.catch(() => {});  // handled when awaited below
        await state.data.writeValueWithoutResponse(frame);
        checkError();
        sent = target;
        if (ack) acked = (await ack).received;
        setProgress((crosses ? acked : sent) / bytes.length * 0.98);
      }
      const done = waitFor((m) => m.type === 'done', 20000);
      done.catch(() => {});  // likewise, if the end write throws
      await state.control.writeValueWithResponse(P.endFrame());
      const result = await done;
      setProgress(1);
      showResult('Saved as ' + result.name + '. The device asks whether to navigate it now.', false);
    } catch (e) {
      waiters = [];
      setProgress(0);
      showResult((e && e.explain) || 'Sending failed. Reconnect and try again.', true);
      if (state.control && !(e && e.type === 'error')) {
        state.control.writeValueWithResponse(P.abortFrame()).catch(() => {});
      }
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

  if (!navigator.bluetooth) {
    $('no-bluetooth').hidden = false;
    setStatus('device-status', 'Bluetooth not available', 'bad');
  }
  $('connect').addEventListener('click', connect);
  $('send').addEventListener('click', send);
  $('file').addEventListener('change', onFile);
  $('units-km').addEventListener('click', () => setUnits('km'));
  $('units-mi').addEventListener('click', () => setUnits('mi'));
  window.addEventListener('resize', () => state.route && drawRoute(state.route.points));
  refreshButtons();
})();
