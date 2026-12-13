// The Rides tab: as soon as the bike computer connects, list its rides, pull each new one and
// upload it to Strava, then tell the device it is synced. Nothing is marked synced until Strava
// has the ride (or says it already had it).
(function () {
  'use strict';
  const { device, $ } = window.hog;
  const strava = window.HogStrava;
  // Ride name -> Strava activity id, for each Strava account: a ride uploaded to one account is
  // not on another.
  const uploadedKey = () => 'hog.uploaded.' + (strava.settings().athlete_id || 'unknown');

  let rides = [];
  let more = 0;      // synced rides the device left out of its list
  let unlisted = 0;  // rides not on Strava yet that the device left out of its list
  let pending = 0;   // rides the device has not finished reading yet
  let stuck = '';    // why listing stopped with rides still left out
  const rows = {};  // name -> { text, cls, progress, activityId, retry, bytes }
  const syncing = new Set();  // names of the rides being synced now (by run or by Retry)
  let running = false;
  let again = false;

  // Rides Strava has, with their activity ids (null for a duplicate Strava gave no id for).
  // Saved as soon as Strava answers, before the device is told, so a ride whose mark failed is
  // only marked on the next try, not uploaded again.
  const uploaded = () => { try { return JSON.parse(localStorage.getItem(uploadedKey())) || {}; } catch (e) { return {}; } };
  const onStrava = (name) => Object.prototype.hasOwnProperty.call(uploaded(), name);
  function remember(name, id) {
    const u = uploaded();
    u[name] = id;
    try { localStorage.setItem(uploadedKey(), JSON.stringify(u)); } catch (e) { /* private mode */ }
  }

  const miles = () => { try { return localStorage.getItem('hog-units') === 'mi'; } catch (e) { return false; } };
  function distance(m) { return miles() ? (m / 1609.344).toFixed(1) + ' mi' : (m / 1000).toFixed(1) + ' km'; }
  function duration(s) {
    const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, sec = s % 60;
    return (h ? h + ':' + String(m).padStart(2, '0') : String(m)) + ':' + String(sec).padStart(2, '0');
  }
  function when(unix) {
    if (!unix) return 'Ride';
    return new Date(unix * 1000).toLocaleString('en-GB', { weekday: 'short', day: 'numeric', month: 'short', hour: '2-digit', minute: '2-digit' });
  }

  function baseRow(r) {
    if (r.synced) {
      const id = uploaded()[r.name];
      return { text: 'On Strava', cls: 'ok', activityId: id || null };
    }
    if (!strava.connected()) return { text: 'Not uploaded', cls: '' };
    return { text: 'Waiting to upload', cls: '' };
  }

  function setRow(name, patch) {
    rows[name] = Object.assign(rows[name] || {}, patch);
    render();
  }

  function render() {
    const list = $('rides-list');
    list.textContent = '';
    for (const r of rides) {
      const row = rows[r.name] || baseRow(r);
      const li = document.createElement('li');
      li.dataset.name = r.name;
      const top = document.createElement('div');
      top.className = 'ride-top';
      const date = document.createElement('span');
      date.className = 'ride-date';
      date.textContent = when(r.start);
      const stats = document.createElement('span');
      stats.className = 'ride-stats';
      stats.textContent = distance(r.distance_m) + ' · ' + duration(r.moving_s);
      top.append(date, stats);
      const bottom = document.createElement('div');
      bottom.className = 'ride-bottom';
      const status = document.createElement('p');
      status.className = 'ride-status' + (row.cls ? ' ' + row.cls : '');
      status.textContent = row.text;
      const actions = document.createElement('div');
      actions.className = 'ride-actions';
      if (row.activityId) {
        const a = document.createElement('a');
        a.className = 'view';
        a.href = 'https://www.strava.com/activities/' + row.activityId;
        a.target = '_blank';
        a.rel = 'noopener';
        a.textContent = 'View on Strava';
        actions.append(a);
      }
      if (row.retry) {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'link retry';
        b.textContent = 'Retry';
        b.addEventListener('click', () => retry(r));
        actions.append(b);
      }
      const dl = document.createElement('button');
      dl.type = 'button';
      dl.className = 'link download';
      dl.textContent = 'FIT';
      dl.title = 'Download the FIT file';
      dl.addEventListener('click', () => download(r));
      actions.append(dl);
      bottom.append(status, actions);
      li.append(top, bottom);
      if (row.progress != null) {
        const bar = document.createElement('div');
        bar.className = 'mini';
        const fill = document.createElement('div');
        fill.style.width = Math.round(row.progress * 100) + '%';
        bar.append(fill);
        li.append(bar);
      }
      list.append(li);
    }
    summary();
  }

  function summary(text) {
    if (text) { $('rides-summary').textContent = text; return; }
    if (!device.connected && !rides.length) { $('rides-summary').textContent = 'Connect the bike computer to see its rides.'; return; }
    if (!rides.length) { $('rides-summary').textContent = 'No rides on the device yet.'; return; }
    const waiting = rides.filter((r) => !r.synced).length + unlisted;
    const rideCount = (n) => n + (n === 1 ? ' ride' : ' rides');
    $('rides-summary').textContent = (waiting === 0 ? 'Every ride is on Strava.'
      : strava.connected() ? rideCount(waiting) + ' to upload.'
      : rideCount(waiting) + ' not on Strava yet. Set up Strava below to upload them.')
      + (unlisted ? ' ' + unlisted + (unlisted === 1 ? ' of them is' : ' of them are') + ' not shown yet.' : '')
      + (more ? ' ' + more + (more === 1 ? ' older ride is' : ' older rides are') + ' on Strava and not shown.' : '')
      + (stuck ? ' ' + stuck : '');
  }

  async function pull(r) {
    if (rows[r.name] && rows[r.name].bytes) return rows[r.name].bytes;
    setRow(r.name, { text: 'Copying from the device', cls: '', progress: 0, retry: false });
    const bytes = await device.get(r.name, (p) => setRow(r.name, { progress: p }));
    setRow(r.name, { bytes, progress: null });
    return bytes;
  }

  // Pulls, uploads and marks one ride. Throws only when Strava needs connecting again or the device
  // went away (e.offline); either way the rest of the rides wait. A ride that failed because the
  // device went away gets no Retry button: it is tried again as soon as the device reconnects.
  // A ride already being synced (Retry tapped during a sync) is left to that sync.
  async function syncOne(r) {
    if (syncing.has(r.name)) return;
    syncing.add(r.name);
    try {
      let result;
      if (onStrava(r.name)) {
        // Uploaded before, but the device was not told: only tell it.
        result = { activityId: uploaded()[r.name] };
        setRow(r.name, { text: 'Marking as uploaded', cls: '', retry: false });
      } else {
        const bytes = await pull(r);
        setRow(r.name, { text: 'Uploading to Strava', cls: '', retry: false });
        result = await strava.upload(r.name, bytes, (stage) => {
          if (stage === 'processing') setRow(r.name, { text: 'Strava is processing the ride' });
        });
        remember(r.name, result.activityId || null);
      }
      await device.mark(r.name);
      r.synced = true;
      setRow(r.name, { text: 'On Strava', cls: 'ok', activityId: result.activityId, retry: false, progress: null, bytes: null });
    } catch (e) {
      if (!device.connected) {
        setRow(r.name, { text: 'Not uploaded', cls: '', retry: false, progress: null });
        throw Object.assign(new Error('offline'), { offline: true });
      }
      setRow(r.name, { text: (e && e.explain) || 'Upload failed.', cls: 'bad', retry: !(e && e.reconnect), progress: null });
      if (e && e.reconnect) {
        setRow(r.name, { text: 'Not uploaded', cls: '' });
        renderStrava(e.explain);
        throw e;
      }
    } finally {
      syncing.delete(r.name);
    }
  }

  // Lists the rides and syncs each new one. The device lists at most 100 rides and reads a
  // few new ones per list, so it lists again while that gets further: rides it had not read
  // yet, or rides it left out that fit now the listed ones are synced. A pass that gets no
  // further stops, so a ride that keeps failing cannot make the page list for ever.
  async function run() {
    if (running) { again = true; return; }
    running = true;
    let lastPending = Infinity;
    try {
      do {
        again = false;
        stuck = '';
        summary('Checking the device...');
        ({ rides, more, unlisted, pending } = await device.list());
        for (const r of rides) if (!syncing.has(r.name) && (!rows[r.name] || !rows[r.name].retry)) delete rows[r.name];
        render();
        if (pending) summary('Reading ' + pending + (pending === 1 ? ' more ride' : ' more rides') + ' on the device...');
        let synced = 0;
        if (strava.connected()) {
          for (const r of rides) {
            if (r.synced || (rows[r.name] && rows[r.name].retry)) continue;
            await syncOne(r);
            if (r.synced) synced++;
          }
        }
        if (pending && pending < lastPending) again = true;
        else if (pending) stuck = 'The device could not read ' + pending + (pending === 1 ? ' ride' : ' rides') + ' yet. Tap Refresh to try again.';
        if (unlisted && synced && strava.connected()) again = true;
        lastPending = pending;
        if (!again) summary();
      } while (again);
    } catch (e) {
      if (e && e.offline) {
        summary('The device disconnected. Connect again to finish uploading.');
      } else if (!(e && e.reconnect)) {
        summary((e && e.explain) || 'Could not read the rides. Reconnect and try again.');
      }
    }
    running = false;
    $('rides-refresh').hidden = !device.connected;
  }

  async function retry(r) {
    setRow(r.name, { retry: false });
    try { await syncOne(r); } catch (e) { /* shown on the Strava card or the summary */ }
    summary();
  }

  async function download(r) {
    try {
      const bytes = await pull(r);
      if (!rows[r.name].text || rows[r.name].text === 'Copying from the device') setRow(r.name, baseRow(r));
      const url = URL.createObjectURL(new Blob([bytes], { type: 'application/octet-stream' }));
      const a = document.createElement('a');
      a.href = url;
      a.download = r.name;
      document.body.append(a);
      a.click();
      a.remove();
      setTimeout(() => URL.revokeObjectURL(url), 10000);
    } catch (e) {
      setRow(r.name, { text: (e && e.explain) || 'Could not copy the ride.', cls: 'bad', progress: null });
    }
  }

  // ---- Strava card ----

  function renderStrava(message) {
    const s = strava.settings();
    const connected = strava.connected();
    $('strava-setup-form').hidden = strava.configured();
    $('strava-connect').hidden = !strava.configured() || connected;
    $('strava-forget').hidden = !strava.configured() || connected;
    $('strava-disconnect').hidden = !connected;
    $('strava-status').textContent = message
      || (connected ? 'Connected to Strava. New rides upload as soon as they reach this phone.'
        : strava.configured() ? 'Relay ready. Connect your Strava account to upload rides.'
          : 'Rides upload to Strava as soon as they reach this phone. Set up once:');
    $('strava-status').className = 'hint' + (message ? ' bad-text' : '');
    if (s.relay && !$('relay-url').value) $('relay-url').value = s.relay;
  }

  $('strava-setup-form').addEventListener('submit', async (e) => {
    e.preventDefault();
    $('strava-save').disabled = true;
    try {
      await strava.setRelay($('relay-url').value);
      renderStrava();
    } catch (err) {
      renderStrava(err.explain);
    }
    $('strava-save').disabled = false;
  });
  $('strava-connect').addEventListener('click', () => { location.href = strava.connectUrl(); });
  $('strava-disconnect').addEventListener('click', () => { strava.disconnect(); renderStrava(); render(); });
  $('strava-forget').addEventListener('click', () => { strava.forget(); $('relay-url').value = ''; renderStrava(); });
  $('rides-refresh').addEventListener('click', run);

  device.addEventListener('status', (e) => {
    if (e.detail.state === 'connected') run();
    if (e.detail.state === 'disconnected') { $('rides-refresh').hidden = true; summary(); }
  });

  // ---- Start: finish a Strava sign-in if we just came back, then reconnect the device ----

  (async () => {
    renderStrava();
    try {
      if (await strava.finishConnect()) renderStrava();
    } catch (e) {
      renderStrava(e.explain);
    }
    if (!device.connected) await device.reconnect();
    else run();
  })();
})();
