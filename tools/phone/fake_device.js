// A pretend ComputerHog for testing the page without hardware: open the page with ?fake=1.
// It answers like the device (core/transfer/transfer_service.cpp) and records every frame it is
// sent in window.__fakeFrames. ?fail=N makes it answer the END with error N, ?faildata=N the
// third data frame (with ?faildataon=K, only in the K-th transfer). ?throwend=1 makes the first END
// write itself fail (the radio dropped it). window.__fakeListeners() and window.__fakeDisconnects
// count notification listeners and disconnects, for the reconnect test. Like Chrome, reconnecting
// gives back the same characteristics, old listeners included.
// It holds two rides (window.__fakeRides); ?rides=N holds N instead, ?synced=1 marks the oldest one synced already, ?failget=N answers GET with error N, ?dropget=1
// drops the connection part way through the first GET, ?failmark=N answers the first N MARK_SYNCED
// with error 6, ?pending=N lists the N oldest rides only one LIST at a time (as a device still
// reading them would; with ?stuck=1 it never gets to them), ?failmsg=text is the message sent with ?fail. ?devsettings=1 starts with a settings.json
// (otherwise there is none and READ_SETTINGS answers {}); a settings.json sent to it replaces it.
(function () {
  'use strict';
  const params = new URLSearchParams(location.search);
  if (!params.has('fake')) return;
  const P = window.HogProtocol;
  const failCode = +params.get('fail') || 0;
  const failDataCode = +params.get('faildata') || 0;  // answer the third data frame with this error
  const failDataOn = +params.get('faildataon') || 0;  // only on this transfer (1 = the first); 0: all
  let throwEnd = params.has('throwend');
  let transfers = 0;
  const MAX_PAYLOAD = 180;
  const saved = new Set();
  const failGet = +params.get('failget') || 0;
  let dropGet = params.has('dropget');
  // ?devsettings=bad: values the device itself ignores (zones not rising, an unknown unit).
  let settingsText = params.get('devsettings') === 'bad'
    ? JSON.stringify({ version: 1, units: 'furlongs', ftp_w: 300, hr_zones_pct: [90, 80, 70, 60], power_zones_pct: [55, 75, 90, 105, 120, 150] })
    : params.has('devsettings')
      ? JSON.stringify({ version: 1, units: 'imperial', theme: 'dark', utc_offset_min: -300, ftp_w: 300, max_hr: 181,
        hr_zones_pct: [50, 65, 80, 92], wheel_mm: 2110, auto_pause: false, auto_pause_kmh: 5, future_key: 'kept' })
      : null;
  const disconnectListeners = new Set();
  window.__fakeFrames = [];

  // Rides: made-up bytes of a few kilobytes each, newest first, like rides/index.json.
  const rideCount = params.has('rides') ? +params.get('rides') : 2;
  const rides = [];
  window.__fakeRides = {};
  for (let i = 0; i < rideCount; i++) {
    const when = Date.UTC(2026, 11, 11 - i, 7, 30);
    const name = new Date(when).toISOString().slice(0, 10) + '-073000.fit';
    const bytes = new Uint8Array(9000 + 1500 * (i % 8));
    for (let k = 0; k < bytes.length; k++) bytes[k] = (k * 31 + i * 7) & 0xff;
    window.__fakeRides[name] = bytes;
    rides.push({
      name, size: bytes.length, crc: P.crc32(bytes), start: when / 1000,
      distance_m: 42195.5 - 10000 * i, moving_s: 5400 - 900 * i,
      synced: params.has('synced') && i === rideCount - 1,
    });
  }
  window.__fakeIndex = rides;
  let notRead = +params.get('pending') || 0;
  const listMax = +params.get('listmax') || 100;
  let failMark = +params.get('failmark') || 0;  // answer the first N MARK_SYNCED with error 6
  window.__fakeLists = 0;
  let out = null;  // { bytes, sent, acked, seq }

  let listeners = [];
  let outListeners = [];
  window.__fakeListeners = () => listeners.length;
  window.__fakeDisconnects = 0;
  const notifyOut = (bytes) => setTimeout(() => {
    const value = new DataView(Uint8Array.from(bytes).buffer);
    for (const fn of outListeners) fn({ target: { value } });
  }, 0);
  let t = null;
  const notify = (bytes) => setTimeout(() => {
    const value = new DataView(Uint8Array.from(bytes).buffer);
    for (const fn of listeners) fn({ target: { value } });
  }, 0);
  const u32 = (x) => [x & 0xff, (x >> 8) & 0xff, (x >> 16) & 0xff, (x >>> 24) & 0xff];
  const enc = (s) => Array.from(new TextEncoder().encode(s));

  function fileName(name, format) {
    let base = Array.from(name).map((c) => (/[A-Za-z0-9_-]/.test(c) ? c : c === ' ' ? '_' : '')).join('');
    base = base.replace(/^_+|_+$/g, '').slice(0, 40) || 'route';
    if (format === 3) return 'settings.json';
    if (format === 4) return 'pages.json';
    if (format === 5) return 'rwgps.json';
    const ext = '.' + ['gpx', 'tcx', 'fit'][format];
    let f = base + ext;
    for (let n = 2; saved.has(f); n++) f = base + '-' + n + ext;
    saved.add(f);
    return f;
  }

  // Sends Out frames up to 4096 bytes past the last ACK_IN, then OUT_END.
  function pump() {
    if (!out) return;
    while (out.sent < out.bytes.length && out.sent - out.acked < 4096) {
      const n = Math.min(MAX_PAYLOAD, out.bytes.length - out.sent, 4096 - (out.sent - out.acked));
      notifyOut([out.seq & 0xff, (out.seq >> 8) & 0xff, ...out.bytes.subarray(out.sent, out.sent + n)]);
      out.sent += n;
      out.seq++;
    }
    if (out.sent === out.bytes.length) {
      notify([0x15]);
      out = null;
    }
  }

  function startOut(bytes, kind) {
    out = { bytes, sent: 0, acked: 0, seq: 0 };
    notify([0x14, ...u32(bytes.length), ...u32(P.crc32(bytes)), kind]);
    pump();
  }

  const nameOf = (b) => new TextDecoder().decode(b.subarray(2, 2 + b[1]));
  const errorNote = (code, text) => { const m = enc(text); notify([0x13, code, m.length, ...m]); };

  // ?unpaired=1: the fake does not know this phone. HELLO is answered "not paired" and PAIR
  // wants the code 482913 (?paircode=N), 3 tries, then a new code (123123); after 3 codes pairing closes.
  let paired = !params.has('unpaired');
  let code = Number(params.get('paircode') || 482913);
  let tries = 3;
  let codes = 0;
  window.__fakePaired = () => paired;
  let welcomed = false;
  const welcome = () => { welcomed = true; const n = enc('iPhone'); notify([0x16, n.length, ...n]); };

  function onControl(b) {
    if (b[0] === 0x09) {
      welcomed = false;
      if (paired) welcome(); else errorNote(11, 'not paired');
      return;
    }
    if (b[0] === 0x0a) {
      if (code < 0) { errorNote(11, 'pairing is not open on the unit'); return; }
      const got = new DataView(b.buffer, b.byteOffset, b.byteLength).getUint32(1, true);
      if (got === code) {
        paired = true;
        welcome();
      } else if (--tries > 0) {
        errorNote(12, 'wrong code, ' + tries + (tries === 1 ? ' try left' : ' tries left'));
      } else if (++codes >= 3) {
        code = -1;  // pairing closed
        errorNote(12, 'too many wrong codes, pairing closed');
      } else {
        code = 123123;
        tries = 3;
        errorNote(12, 'wrong code, the unit shows a new one');
      }
      return;
    }
    if (!welcomed) { errorNote(11, 'not paired'); return; }
    if (b[0] === 0x04 || b[0] === 0x05 || b[0] === 0x06 || b[0] === 0x08) {
      if (out || t) { errorNote(7, 'busy'); return; }
      if (b[0] === 0x08) {
        startOut(new TextEncoder().encode(settingsText || '{}'), 2);
        return;
      }
      if (b[0] === 0x04) {
        // ?pending=N: the device has not read its N oldest rides yet; each LIST reads one more
        // (with ?stuck=1, none: as a device that cannot get past a bad ride would).
        // Like the device, at most 100 rides (?listmax=N: N), every one not synced first.
        const known = rides.slice(0, rides.length - notRead);
        const waiting = known.filter((r) => !r.synced);
        const done = known.filter((r) => r.synced);
        const pick = new Set(waiting.slice(0, listMax).concat(done.slice(0, Math.max(0, listMax - waiting.length))));
        const shown = known.filter((r) => pick.has(r));
        const unlisted = Math.max(0, waiting.length - listMax);
        const more = known.length - shown.length - unlisted;
        startOut(new TextEncoder().encode(JSON.stringify({ version: 1, more, unlisted, pending: notRead, rides: shown })), 0);
        window.__fakeLists++;
        if (notRead && !params.has('stuck')) notRead--;
        return;
      }
      const ride = rides.find((r) => r.name === nameOf(b));
      if (!ride) { errorNote(10, 'no such ride'); return; }
      if (b[0] === 0x05) {
        if (failGet) { errorNote(failGet, 'error'); return; }
        startOut(window.__fakeRides[ride.name], 1);
        if (dropGet) {
          dropGet = false;
          setTimeout(() => {
            out = null;
            device.gatt.disconnect();
          }, 5);
        }
      } else if (failMark) {
        failMark--;
        errorNote(6, 'storage full or write failed');
      } else {
        ride.synced = true;
        const n = enc(ride.name);
        notify([0x12, n.length, ...n]);
      }
      return;
    }
    if (b[0] === 0x07) {
      if (out) {
        out.acked = new DataView(b.buffer, b.byteOffset, b.byteLength).getUint32(1, true);
        pump();
      }
      return;
    }
    if (b[0] === 0x01) {
      const v = new DataView(b.buffer, b.byteOffset, b.byteLength);
      t = { size: v.getUint32(1, true), format: b[9], name: new TextDecoder().decode(b.subarray(11, 11 + b[10])), received: 0, frames: 0, bytes: [] };
      ++transfers;
      notify([0x10, MAX_PAYLOAD & 0xff, MAX_PAYLOAD >> 8]);
    } else if (b[0] === 0x02 && t) {
      if (failCode) {
        const msg = enc(params.get('failmsg') || (failCode === 9 ? 'file has errors' : 'error'));
        notify([0x13, failCode, msg.length, ...msg]);
      } else {
        if (t.format === 3) settingsText = new TextDecoder().decode(Uint8Array.from(t.bytes));
        if (t.format === 5) window.__fakeRwgpsJson = new TextDecoder().decode(Uint8Array.from(t.bytes));
        const f = enc(fileName(t.name, t.format));
        notify([0x11, ...u32(t.received)]);
        notify([0x12, f.length, ...f]);
      }
      t = null;
    } else if (b[0] === 0x03) {
      t = null;
      out = null;
    }
  }

  function onData(b) {
    if (!t) return;
    if (failDataCode && ++t.frames === 3 && (!failDataOn || failDataOn === transfers)) {
      const msg = enc('error');
      notify([0x13, failDataCode, msg.length, ...msg]);
      t = null;
      return;
    }
    const before = t.received;
    t.received += b.length - 2;
    if (t.format === 3 || t.format === 5) t.bytes.push(...b.subarray(2));
    if (Math.floor(t.received / 4096) !== Math.floor(before / 4096)) notify([0x11, ...u32(t.received)]);
  }

  function characteristic(uuid) {
    const record = (ch) => (value) => {
      const b = new Uint8Array(value.buffer ? value.buffer.slice(value.byteOffset, value.byteOffset + value.byteLength) : value);
      if (ch === 0 && b[0] === 0x02 && throwEnd) {
        throwEnd = false;
        return Promise.reject(new Error('GATT operation failed'));
      }
      window.__fakeFrames.push({ ch, bytes: b });
      (ch === 0 ? onControl : onData)(b);
      return new Promise((resolve) => setTimeout(resolve, 0));  // a radio write takes time
    };
    if (uuid === P.OUT) {
      return {
        startNotifications: () => Promise.resolve(),
        addEventListener: (type, fn) => { if (type === 'characteristicvaluechanged') outListeners.push(fn); },
        removeEventListener: (type, fn) => { if (type === 'characteristicvaluechanged') outListeners = outListeners.filter((l) => l !== fn); },
      };
    }
    if (uuid === P.CONTROL) {
      return {
        startNotifications: () => Promise.resolve(),
        addEventListener: (type, fn) => { if (type === 'characteristicvaluechanged') listeners.push(fn); },
        removeEventListener: (type, fn) => { if (type === 'characteristicvaluechanged') listeners = listeners.filter((l) => l !== fn); },
        writeValueWithResponse: record(0),
      };
    }
    return { writeValueWithoutResponse: record(1) };
  }

  const device = {
    id: 'fake-computerhog',
    name: 'ComputerHog',
    addEventListener: (type, fn) => { if (type === 'gattserverdisconnected') disconnectListeners.add(fn); },
    gatt: {
      connected: false,
      disconnect() {
        if (!this.connected) return;
        this.connected = false;
        window.__fakeDisconnects++;
        setTimeout(() => { for (const fn of disconnectListeners) fn({ target: device }); }, 0);
      },
      connect() {
        this.connected = true;
        return Promise.resolve({
          getPrimaryService: () => Promise.resolve({ getCharacteristic: (u) => Promise.resolve(characteristic(u)) }),
        });
      },
    },
  };
  Object.defineProperty(navigator, 'bluetooth', {
    configurable: true,
    value: {
      requestDevice: () => { window.__fakeRequests = (window.__fakeRequests || 0) + 1; return Promise.resolve(device); },
      getDevices: () => Promise.resolve(params.has('nogetdevices') ? [] : [device]),
    },
  });
})();
