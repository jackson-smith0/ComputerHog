// The Device tab: settings.json read from the device into a form and sent back, and pages.json
// from the page editor. The form is filled from the device each time it connects, and a send
// changes only what the form shows: zones and keys this page doesn't know are kept.
(function () {
  'use strict';
  const { device, $ } = window.hog;
  const DEFAULTS = {
    version: 1, units: 'metric', theme: 'light', utc_offset_min: -new Date().getTimezoneOffset(),
    ftp_w: 250, max_hr: 190, hr_zones_pct: [60, 70, 80, 90], power_zones_pct: [55, 75, 90, 105, 120, 150],
    wheel_mm: 2105, auto_pause: true, auto_pause_kmh: 3.6,
  };
  // Same limits as core/settings/settings_file.cpp.
  const RANGES = {
    ftp_w: ['FTP', 50, 600, 'W'], max_hr: ['Max heart rate', 100, 230, 'bpm'],
    wheel_mm: ['Wheel circumference', 1000, 2500, 'mm'], auto_pause_kmh: ['Auto-pause speed', 1, 15, 'km/h'],
  };

  let onDevice = null;  // the device's settings.json as last read, or null until read

  // Zones are not on the form and are sent back as read. The device ignores zones it cannot use
  // (and refuses a file sent with them), so those are left out: it goes on using its defaults.
  const ZONES = { hr_zones_pct: [4, 30, 100], power_zones_pct: [6, 30, 250] };
  function zonesOk(v, [count, lo, hi]) {
    return Array.isArray(v) && v.length === count &&
      v.every((x, i) => Number.isInteger(x) && x >= lo && x <= hi && (i === 0 || x > v[i - 1]));
  }

  function current() { return Object.assign({}, DEFAULTS, onDevice || {}); }

  async function load() {
    onDevice = null;
    refresh();
    $('settings-source').textContent = 'Reading the settings on the device...';
    try {
      onDevice = await device.readSettings();
      show(current());
      $('settings-source').textContent = 'These are the settings on the device. Change what you need and send.';
    } catch (e) {
      $('settings-source').textContent = (e && e.explain) || 'Could not read the settings. Reconnect and try again.';
    }
    refresh();
  }

  function offsetLabel(min) {
    const sign = min < 0 ? '-' : '+';
    const a = Math.abs(min);
    return 'UTC' + sign + String(Math.floor(a / 60)).padStart(2, '0') + ':' + String(a % 60).padStart(2, '0');
  }

  function fillTimeZones(selected) {
    const sel = $('set-utc');
    const phone = -new Date().getTimezoneOffset();
    sel.textContent = '';
    for (let m = -720; m <= 840; m += 15) {
      const o = document.createElement('option');
      o.value = String(m);
      o.textContent = offsetLabel(m) + (m === phone ? ' (this phone now)' : '');
      sel.append(o);
    }
    sel.value = String(selected);
  }

  // Sets a list to `value`, or to the default when the device holds something not in the list.
  function choose(id, value, fallback) {
    const sel = $(id);
    sel.value = String(value);
    if (sel.value === '' || sel.selectedIndex < 0) sel.value = String(fallback);
  }

  function show(s) {
    choose('set-units', s.units, DEFAULTS.units);
    choose('set-theme', s.theme, DEFAULTS.theme);
    fillTimeZones(s.utc_offset_min);
    if ($('set-utc').selectedIndex < 0) $('set-utc').value = String(DEFAULTS.utc_offset_min);
    $('set-ftp').value = s.ftp_w;
    $('set-maxhr').value = s.max_hr;
    $('set-wheel').value = s.wheel_mm;
    $('set-autopause').checked = s.auto_pause;
    $('set-autopause-kmh').value = s.auto_pause_kmh;
    $('set-autopause-kmh').disabled = !s.auto_pause;
  }

  function result(id, text, isError) {
    const el = $(id);
    el.textContent = text;
    el.classList.toggle('error', !!isError);
    el.hidden = false;
  }

  // The form as a settings.json object, or a message about the first bad value.
  function read() {
    const s = current();
    s.units = $('set-units').value;
    s.theme = $('set-theme').value;
    s.utc_offset_min = Number($('set-utc').value);
    s.ftp_w = Number($('set-ftp').value);
    s.max_hr = Number($('set-maxhr').value);
    s.wheel_mm = Number($('set-wheel').value);
    s.auto_pause = $('set-autopause').checked;
    s.auto_pause_kmh = Number($('set-autopause-kmh').value);
    for (const [key, [label, lo, hi, unit]] of Object.entries(RANGES)) {
      const v = s[key];
      if ($(key === 'auto_pause_kmh' ? 'set-autopause-kmh' : { ftp_w: 'set-ftp', max_hr: 'set-maxhr', wheel_mm: 'set-wheel' }[key]).value === '' || !Number.isFinite(v) || v < lo || v > hi) {
        return { error: label + ' must be ' + lo + ' to ' + hi + ' ' + unit + '.' };
      }
    }
    s.version = 1;  // what this page writes
    for (const [key, rule] of Object.entries(ZONES)) {
      if (key in s && !zonesOk(s[key], rule)) delete s[key];
    }
    // The keys this page knows first, in its order, then anything else the device had.
    const ordered = {};
    for (const k of Object.keys(DEFAULTS)) if (k in s) ordered[k] = s[k];
    for (const k of Object.keys(s)) if (!(k in ordered)) ordered[k] = s[k];
    return { settings: ordered };
  }

  async function sendSettings(e) {
    e.preventDefault();
    const r = read();
    if (r.error) { result('settings-result', r.error, true); return; }
    if (!device.connected || !onDevice) { result('settings-result', 'Connect the bike computer first.', true); return; }
    $('settings-send').disabled = true;
    try {
      const bytes = new TextEncoder().encode(JSON.stringify(r.settings) + '\n');
      await device.sendFile(bytes, { format: 'settings', name: 'settings.json' });
      onDevice = r.settings;
      result('settings-result', 'Saved on the device. It uses them from its next start.', false);
    } catch (err) {
      result('settings-result', (err && err.explain) || 'Sending failed. Reconnect and try again.', true);
    }
    refresh();
  }

  let pagesBytes = null;
  async function onPagesFile() {
    const f = $('pages-file').files[0];
    $('pages-result').hidden = true;
    pagesBytes = null;
    if (!f) return;
    const bytes = new Uint8Array(await f.arrayBuffer());
    try {
      const data = JSON.parse(new TextDecoder().decode(bytes));
      if (!data || !Array.isArray(data.pages)) throw new Error('no pages');
      pagesBytes = bytes;
      $('pages-file-name').textContent = f.name + ' (' + data.pages.length + (data.pages.length === 1 ? ' page)' : ' pages)');
    } catch (err) {
      $('pages-file-name').textContent = 'Choose pages.json';
      result('pages-result', f.name + ' is not a pages.json from the page editor.', true);
    }
    refresh();
  }

  async function sendPages() {
    $('pages-send').disabled = true;
    try {
      await device.sendFile(pagesBytes, { format: 'pages', name: 'pages.json' });
      result('pages-result', 'Saved on the device. It shows the new pages from its next start.', false);
    } catch (err) {
      result('pages-result', (err && err.explain) || 'Sending failed. Reconnect and try again.', true);
    }
    refresh();
  }

  function refresh() {
    $('pages-send').disabled = !(device.connected && pagesBytes);
    $('settings-send').disabled = !(device.connected && onDevice);
  }

  // From a copy of the repository the editor is next door; on the website it is at editor/.
  if (/\/tools\/phone\/[^/]*$/.test(location.pathname)) $('editor-link').href = '../page_editor/index.html';
  show(current());
  $('set-autopause').addEventListener('change', () => { $('set-autopause-kmh').disabled = !$('set-autopause').checked; });
  $('settings-form').addEventListener('submit', sendSettings);
  $('pages-file').addEventListener('change', onPagesFile);
  $('pages-send').addEventListener('click', sendPages);
  device.addEventListener('status', (e) => {
    if (e.detail.state === 'connected') {
      load();
    } else if (!device.connected) {
      onDevice = null;
      $('settings-source').textContent = 'Connect the bike computer to read its settings.';
    }
    refresh();
  });
})();
