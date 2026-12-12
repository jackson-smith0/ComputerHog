// The phone page shell: the shared device connection card and the Rides / Routes / Device tabs.
(function () {
  'use strict';
  const $ = (id) => document.getElementById(id);
  const TITLES = { rides: 'Your rides', routes: 'Send a route', device: 'Device settings' };
  const device = new window.HogDevice();
  window.hog = { device, $ };

  function setStatus(text, cls) {
    const el = $('device-status');
    el.textContent = text;
    el.className = 'status' + (cls ? ' ' + cls : '');
  }

  const CLASSES = { connected: 'ok', error: 'bad', disconnected: 'bad', busy: 'muted', idle: '' };
  device.addEventListener('status', (e) => {
    setStatus(e.detail.text, CLASSES[e.detail.state]);
    $('connect').textContent = device.connected ? 'Reconnect' : 'Connect';
  });

  function showTab(name) {
    for (const t of ['rides', 'routes', 'device']) {
      const on = t === name;
      $('tab-' + t).setAttribute('aria-selected', String(on));
      $('panel-' + t).hidden = !on;
    }
    $('title').textContent = TITLES[name];
    window.dispatchEvent(new CustomEvent('hog-tab', { detail: name }));
  }

  for (const t of ['rides', 'routes', 'device']) $('tab-' + t).addEventListener('click', () => showTab(t));
  $('connect').addEventListener('click', () => device.connect());

  if (!device.available) {
    $('no-bluetooth').hidden = false;
    setStatus('Bluetooth not available', 'bad');
    $('connect').disabled = true;
  }
  window.hog.showTab = showTab;
})();
