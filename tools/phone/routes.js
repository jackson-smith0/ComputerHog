// The Routes tab: pick a route from Ride with GPS or a file, preview it and send it to the bike
// computer.
(function () {
  'use strict';
  const P = window.HogProtocol;
  const RW = window.HogRwgps;
  const { device, $ } = window.hog;

  // `file` and `route` are what Send sends: the chosen source's bytes and parsed route.
  const state = {
    source: 'rwgps', file: null, route: null, sending: false, units: 'km',
    picked: { file: null, rwgps: null },  // per source: { file, route, id }
    list: { kind: 'mine', page: 1, name: '', items: [], more: false, total: null, seq: 0 },
  };

  try { state.units = localStorage.getItem('hog-units') === 'mi' ? 'mi' : 'km'; } catch (e) { /* private mode */ }
  try { state.source = localStorage.getItem('hog-route-src') === 'file' ? 'file' : 'rwgps'; } catch (e) { /* private mode */ }

  function setStatus(id, text, cls) {
    const el = $(id);
    el.textContent = text;
    el.className = 'status' + (cls ? ' ' + cls : '');
  }

  function refreshButtons() {
    $('send').disabled = !(device.connected && state.route && !state.sending);
    $('rw-unit').disabled = !device.connected || state.sending;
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
      const picked = state.picked[state.source];
      if (picked && picked.id) RW.markSent(picked.id);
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

  function drawRoute(points) { drawLine($('route-canvas'), points, 4, 6, 18); }

  function drawLine(canvas, points, width, dotR, pad) {
    const dpr = window.devicePixelRatio || 1;
    const w = canvas.clientWidth, h = canvas.clientHeight;
    canvas.width = Math.round(w * dpr);
    canvas.height = Math.round(h * dpr);
    const ctx = canvas.getContext('2d');
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, h);
    if (points.length < 2) return;
    const lat0 = points[0].lat * Math.PI / 180;
    const xy = points.map((p) => [p.lon * Math.cos(lat0), -p.lat]);
    let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity;
    for (const [x, y] of xy) {
      minX = Math.min(minX, x); maxX = Math.max(maxX, x);
      minY = Math.min(minY, y); maxY = Math.max(maxY, y);
    }
    const scale = Math.min((w - 2 * pad) / (maxX - minX || 1e-9), (h - 2 * pad) / (maxY - minY || 1e-9));
    const ox = (w - (maxX - minX) * scale) / 2, oy = (h - (maxY - minY) * scale) / 2;
    const at = ([x, y]) => [ox + (x - minX) * scale, oy + (y - minY) * scale];
    const style = getComputedStyle(document.documentElement);
    ctx.lineJoin = ctx.lineCap = 'round';
    ctx.strokeStyle = style.getPropertyValue('--accent').trim();
    ctx.lineWidth = width;
    ctx.beginPath();
    xy.forEach((p, i) => { const [x, y] = at(p); i ? ctx.lineTo(x, y) : ctx.moveTo(x, y); });
    ctx.stroke();
    const dot = (p, fill) => {
      const [x, y] = at(p);
      ctx.beginPath();
      ctx.arc(x, y, dotR, 0, 2 * Math.PI);
      ctx.fillStyle = fill;
      ctx.fill();
      ctx.lineWidth = dotR / 2.4;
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
      state.picked.file = null;
      setStatus('file-status', f.name + ': ' + route.error, 'bad');
    } else {
      state.picked.file = { file: { name: f.name, bytes }, route };
      setStatus('file-status', f.name, 'muted');
    }
    showSource();
  }

  // ---- Source: Ride with GPS or a file ----

  function showSource() {
    const rw = state.source === 'rwgps';
    try { localStorage.setItem('hog-route-src', state.source); } catch (e) { /* private mode */ }
    $('src-rwgps').setAttribute('aria-pressed', String(rw));
    $('src-file').setAttribute('aria-pressed', String(!rw));
    $('rw-panel').hidden = !rw;
    $('file-card').hidden = rw;
    const picked = state.picked[state.source];
    state.file = picked ? picked.file : null;
    state.route = picked ? picked.route : null;
    $((rw ? 'rw' : 'file') + '-preview-slot').appendChild($('preview'));
    $('send-card').hidden = rw && !picked;
    $('result').hidden = true;
    setProgress(0);
    renderPreview();
    refreshButtons();
  }

  function setSource(src) {
    state.source = src;
    showSource();
    if (src === 'rwgps') renderRw();
  }

  // ---- Ride with GPS ----

  function shortDate(iso) {
    const d = iso ? new Date(iso) : null;
    return d && !isNaN(d) ? d.toLocaleDateString('en-US', { month: 'short', day: 'numeric' }) : '';
  }

  function renderRw(message) {
    const configured = RW.configured(), connected = RW.connected();
    const choosing = connected && !$('rw-route-card').hidden;
    $('rw-setup-card').hidden = connected;
    $('rw-setup-form').hidden = configured;
    $('rw-connect').hidden = !configured || connected;
    $('rw-forget').hidden = !configured || connected;
    $('rw-status').textContent = message || (configured
      ? 'Sign in once and pick any of your routes or pinned routes. They arrive with Ride with GPS\'s own turn cues.'
      : 'Set up your relay once, then sign in to pick any of your routes.');
    $('rw-status').classList.toggle('bad-text', !!message);
    $('rw-list-card').hidden = !connected || choosing;
    $('rw-link-card').hidden = !connected || choosing;
    if (!connected) {
      $('rw-route-card').hidden = true;
      state.picked.rwgps = null;
      $('send-card').hidden = true;
      return;
    }
    const who = RW.userName();
    const total = state.list.kind === 'mine' && state.list.total != null && !state.list.name
      ? state.list.total + (state.list.total === 1 ? ' route' : ' routes') : '';
    $('rw-who').textContent = [who ? 'Signed in as ' + who : 'Signed in', total].filter(Boolean).join(' · ');
    $('rw-mine').setAttribute('aria-pressed', String(state.list.kind === 'mine'));
    $('rw-pinned').setAttribute('aria-pressed', String(state.list.kind === 'pinned'));
    $('rw-search').hidden = state.list.kind !== 'mine';
  }

  function listStatus(text, bad) {
    const el = $('rw-list-status');
    el.hidden = !text;
    el.textContent = text || '';
    el.classList.toggle('bad-text', !!bad);
  }

  function onRwError(e) {
    if (e && e.reconnect) { renderRw(e.explain); return; }
    listStatus((e && e.explain) || 'Something went wrong. Try again.', true);
  }

  function markRow(button) {
    if (button.querySelector('.tag')) return;
    const tag = document.createElement('span');
    tag.className = 'tag';
    tag.textContent = 'Sent';
    button.append(tag);
  }

  function rowFor(r) {
    const li = document.createElement('li');
    const b = document.createElement('button');
    b.type = 'button';
    const c = document.createElement('canvas');
    const t = document.createElement('div');
    t.className = 't';
    const n = document.createElement('div');
    n.className = 'n';
    n.textContent = r.name;
    const st = document.createElement('div');
    st.className = 's';
    st.textContent = [formatDistance(r.distance_m), formatClimb(r.climb_m), shortDate(r.updated_at)].filter((x) => x && x !== '--').join(' · ');
    t.append(n, st);
    b.append(c, t);
    if (RW.wasSent(r.id)) markRow(b);
    b.addEventListener('click', () => pick(r.id, null));
    li.append(b);
    li._canvas = c;
    li._id = r.id;
    return li;
  }

  // Outlines come one at a time after the list shows, so a page of routes is one quick call.
  async function drawOutlines(items, seq) {
    for (const li of items) {
      if (seq !== state.list.seq) return;
      try {
        const pts = await RW.outline(li._id);
        if (seq === state.list.seq && pts.length > 1) drawLine(li._canvas, pts, 2, 3, 6);
      } catch (e) {
        if (e && e.reconnect) { renderRw(e.explain); return; }
      }
    }
  }

  async function loadList(more) {
    const L = state.list;
    const seq = ++L.seq;
    if (!more) { L.page = 1; L.items = []; $('rw-list').textContent = ''; }
    $('rw-more').hidden = true;
    listStatus('Loading routes...');
    try {
      const got = L.kind === 'pinned' ? await RW.pinned() : await RW.routes(L.page, L.name);
      if (seq !== L.seq) return;
      L.more = got.more;
      if (got.total != null && !L.name) L.total = got.total;
      const rows = got.routes.map(rowFor);
      rows.forEach((li) => $('rw-list').append(li));
      L.items = L.items.concat(got.routes);
      listStatus(L.items.length ? '' : L.kind === 'pinned' ? 'Nothing pinned yet. Pin routes on Ride with GPS to see them here.'
        : L.name ? 'No routes match "' + L.name + '".' : 'No routes yet. Plan one on ridewithgps.com.');
      $('rw-more').hidden = !L.more;
      renderRw();
      drawOutlines(rows, seq);
    } catch (e) {
      if (seq === L.seq) onRwError(e);
    }
  }

  async function pick(id, privacyCode) {
    $('rw-list-card').hidden = true;
    $('rw-link-card').hidden = true;
    $('rw-route-card').hidden = false;
    $('preview').hidden = true;
    $('send-card').hidden = true;
    $('rw-route-note').textContent = '';
    setStatus('rw-route-status', 'Loading route...', 'muted');
    $('rw-route-status').hidden = false;
    state.picked.rwgps = null;
    state.file = state.route = null;
    refreshButtons();
    const seq = ++state.pickSeq;
    try {
      const [info, bytes] = await Promise.all([RW.route(id, privacyCode), RW.tcx(id, privacyCode)]);
      if (seq !== state.pickSeq) return;
      const name = (info.name || 'route').replace(/[\\/:*?"<>|]+/g, ' ').trim() + '.tcx';
      const route = window.HogRoute.read(bytes, name, P.sniffFormat);
      if (route.error) { setStatus('rw-route-status', route.error, 'bad'); return; }
      if (!route.name) route.name = info.name;
      state.picked.rwgps = { file: { name, bytes }, route, id };
      $('rw-route-status').hidden = true;
      const updated = shortDate(info.updated_at);
      $('rw-route-note').textContent = (route.cuesFromFile ? 'Turn cues from Ride with GPS.' : 'No cue sheet on this route. The device finds the turns from its shape.') +
        (updated ? ' Updated ' + updated + '.' : '');
      showSource();
      $('send-card').hidden = false;
    } catch (e) {
      if (seq !== state.pickSeq) return;
      if (e && e.reconnect) { $('rw-route-card').hidden = true; renderRw(e.explain); return; }
      setStatus('rw-route-status', (e && e.explain) || 'Could not load the route. Try again.', 'bad');
    }
  }
  state.pickSeq = 0;

  function back() {
    ++state.pickSeq;
    state.picked.rwgps = null;
    $('rw-route-card').hidden = true;
    for (const li of $('rw-list').children) if (RW.wasSent(li._id)) markRow(li.firstChild);
    showSource();
    renderRw();
    if (!state.list.items.length) loadList(false);
  }

  function setUnits(u) {
    state.units = u;
    try { localStorage.setItem('hog-units', u); } catch (e) { /* private mode */ }
    renderPreview();
    if (RW.connected() && state.list.items.length) loadList(false);
  }

  // ---- Start ----

  device.addEventListener('status', refreshButtons);
  window.addEventListener('hog-tab', (e) => {
    if (e.detail !== 'routes') return;
    if (state.route) drawRoute(state.route.points);
    if (state.source === 'rwgps' && RW.connected() && !state.list.items.length && $('rw-route-card').hidden) loadList(false);
  });
  $('send').addEventListener('click', send);
  $('file').addEventListener('change', onFile);
  $('units-km').addEventListener('click', () => setUnits('km'));
  $('units-mi').addEventListener('click', () => setUnits('mi'));
  window.addEventListener('resize', () => state.route && drawRoute(state.route.points));
  $('src-rwgps').addEventListener('click', () => setSource('rwgps'));
  $('src-file').addEventListener('click', () => setSource('file'));

  $('rw-setup-form').addEventListener('submit', async (e) => {
    e.preventDefault();
    $('rw-save').disabled = true;
    try {
      await RW.setRelay($('rw-relay-url').value);
      renderRw();
    } catch (err) {
      renderRw(err.explain);
    }
    $('rw-save').disabled = false;
  });
  $('rw-connect').addEventListener('click', () => { location.href = RW.connectUrl(); });
  $('rw-forget').addEventListener('click', () => { RW.forget(); $('rw-relay-url').value = ''; renderRw(); });
  $('rw-signout').addEventListener('click', async () => {
    await RW.signOut();
    state.list.items = [];
    state.list.total = null;
    $('rw-list').textContent = '';
    renderRw();
  });
  // The bike computer syncs pinned routes itself with this sign-in. Signing out here revokes it
  // there too, since it is the same token.
  $('rw-unit').addEventListener('click', async () => {
    const el = $('rw-unit-status');
    state.sending = true;
    refreshButtons();
    try {
      await device.sendFile(new TextEncoder().encode(RW.unitSignIn()), { format: 'rwgps', name: 'rwgps.json' });
      el.textContent = 'Sent. On the bike computer, open Routes and choose Sync Ride with GPS. It syncs your pinned routes.';
      el.classList.remove('bad-text');
    } catch (e) {
      el.textContent = (e && e.explain) || 'Sending failed. Reconnect and try again.';
      el.classList.add('bad-text');
    }
    el.hidden = false;
    state.sending = false;
    refreshButtons();
  });
  $('rw-mine').addEventListener('click', () => { state.list.kind = 'mine'; loadList(false); });
  $('rw-pinned').addEventListener('click', () => { state.list.kind = 'pinned'; loadList(false); });
  $('rw-more').addEventListener('click', () => { state.list.page++; loadList(true); });
  let searchTimer = null;
  $('rw-search').addEventListener('input', () => {
    clearTimeout(searchTimer);
    searchTimer = setTimeout(() => { state.list.name = $('rw-search').value.trim(); loadList(false); }, 350);
  });
  $('rw-link-form').addEventListener('submit', (e) => {
    e.preventDefault();
    const link = RW.parseLink($('rw-link').value);
    $('rw-link-status').hidden = !!link;
    if (!link) { $('rw-link-status').textContent = 'Paste a link like ridewithgps.com/routes/123.'; return; }
    pick(link.id, link.privacy_code);
  });
  $('rw-back').addEventListener('click', back);

  // ---- Start: finish a Ride with GPS sign-in if we just came back ----

  showSource();
  renderRw();
  (async () => {
    try {
      if (await RW.finishConnect()) {
        state.source = 'rwgps';
        showSource();
        window.hog.showTab('routes');
        renderRw();
        loadList(false);
      }
    } catch (e) {
      state.source = 'rwgps';
      showSource();
      window.hog.showTab('routes');
      renderRw(e.explain);
    }
  })();
})();
