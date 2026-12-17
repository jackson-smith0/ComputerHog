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

  const CLASSES = { connected: 'ok', error: 'bad', disconnected: 'bad', busy: 'muted', idle: '', pair: '' };
  device.addEventListener('status', (e) => {
    setStatus(e.detail.text, CLASSES[e.detail.state]);
    $('connect').textContent = device.needsPairing ? 'Cancel' : device.connected ? 'Reconnect' : 'Connect';
    showPairing(e.detail.state === 'pair');
  });

  // ---- pairing: a bike computer that does not know this phone yet asks for its code ----
  const boxes = Array.from(document.querySelectorAll('#pair-form .code6 input'));
  const code = () => boxes.map((b) => b.value).join('');

  function showPairing(on) {
    $('pair-card').hidden = !on;
    document.querySelector('nav.tabs').hidden = on;
    for (const t of ['rides', 'routes', 'device']) {
      const panel = $('panel-' + t);
      if (on) panel.hidden = true;
      else panel.hidden = $('tab-' + t).getAttribute('aria-selected') !== 'true';
    }
    if (on) {
      for (const b of boxes) b.value = '';
      $('pair-hint').textContent = 'Only needed once for each phone or computer.';
      $('pair-hint').className = 'hint';
      $('pair-steps').hidden = false;
      $('pair').disabled = false;
    }
  }

  // Each box takes one digit and moves on; a pasted or autofilled code fills them all.
  boxes.forEach((box, i) => {
    box.addEventListener('input', () => {
      const digits = box.value.replace(/\D/g, '');
      if (digits.length > 1) {
        digits.slice(0, boxes.length - i).split('').forEach((d, k) => { boxes[i + k].value = d; });
        boxes[Math.min(boxes.length - 1, i + digits.length)].focus();
      } else {
        box.value = digits;
        if (digits && i + 1 < boxes.length) boxes[i + 1].focus();
      }
      if (code().length === boxes.length) $('pair-form').requestSubmit();
    });
    box.addEventListener('keydown', (e) => {
      if (e.key === 'Backspace' && !box.value && i > 0) boxes[i - 1].focus();
    });
  });

  $('pair-form').addEventListener('submit', async (e) => {
    e.preventDefault();
    if (!/^\d{6}$/.test(code())) {
      boxes.find((b) => !b.value).focus();
      return;
    }
    $('pair').disabled = true;
    try {
      await device.pair(code());
    } catch (err) {
      setStatus((err && err.explain) || 'Could not pair. Try again.', 'bad');
      const msg = (err && err.code === 12 && err.message) || '';
      $('pair-hint').textContent = /closed/.test(msg)
        ? 'On the bike computer open Settings, then Phone, then Pair a phone or computer, and type the new code.'
        : /new one/.test(msg) ? 'The bike computer now shows a new code. Type that one.'
          : 'Check the code on the bike computer and type it again. After 3 wrong tries it shows a new code.';
      $('pair-steps').hidden = true;
      for (const b of boxes) b.value = '';
      boxes[0].focus();
      $('pair').disabled = false;
    }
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
  $('connect').addEventListener('click', () => {
    if (device.needsPairing) device.cancelPairing();
    else device.connect();
  });

  if (!device.available) {
    $('no-bluetooth').hidden = false;
    setStatus('Bluetooth not available', 'bad');
    $('connect').disabled = true;
  }
  window.hog.showTab = showTab;
})();
