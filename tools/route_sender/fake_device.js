// A pretend ComputerHog for testing the page without hardware: open the page with ?fake=1.
// It answers like the device's route receiver (core/transfer/route_receiver.cpp) and records
// every frame it is sent in window.__fakeFrames. ?fail=N makes it answer the END with error N,
// ?faildata=N the third data frame (with ?faildataon=K, only in the K-th transfer). ?throwend=1 makes the first END write itself fail (the
// radio dropped it). window.__fakeListeners() and window.__fakeDisconnects count notification
// listeners and disconnects, for the reconnect test.
(function () {
  'use strict';
  const params = new URLSearchParams(location.search);
  if (!params.has('fake')) return;
  const P = window.HogProtocol;
  const failCode = +params.get('fail') || 0;
  const failDataCode = +params.get('faildata') || 0;  // answer the third data frame with this error
  let throwEnd = params.has('throwend');
  const failDataOn = +params.get('faildataon') || 0;  // only on this transfer (1 = the first); 0: all
  let transfers = 0;
  const MAX_PAYLOAD = 180;
  const saved = new Set();
  window.__fakeFrames = [];

  let listeners = [];
  window.__fakeListeners = () => listeners.length;
  window.__fakeDisconnects = 0;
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
    const ext = '.' + ['gpx', 'tcx', 'fit'][format];
    let f = base + ext;
    for (let n = 2; saved.has(f); n++) f = base + '-' + n + ext;
    saved.add(f);
    return f;
  }

  function onControl(b) {
    if (b[0] === 0x01) {
      const v = new DataView(b.buffer, b.byteOffset, b.byteLength);
      t = { size: v.getUint32(1, true), format: b[9], name: new TextDecoder().decode(b.subarray(11, 11 + b[10])), received: 0, frames: 0 };
      ++transfers;
      notify([0x10, MAX_PAYLOAD & 0xff, MAX_PAYLOAD >> 8]);
    } else if (b[0] === 0x02 && t) {
      if (failCode) {
        const msg = enc('error');
        notify([0x13, failCode, msg.length, ...msg]);
      } else {
        const f = enc(fileName(t.name, t.format));
        notify([0x11, ...u32(t.received)]);
        notify([0x12, f.length, ...f]);
      }
      t = null;
    } else if (b[0] === 0x03) {
      t = null;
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

  const onDisconnect = new Set();
  const device = {
    name: 'ComputerHog',
    addEventListener: (type, fn) => { if (type === 'gattserverdisconnected') onDisconnect.add(fn); },
    gatt: {
      connected: false,
      disconnect() {
        if (!this.connected) return;
        this.connected = false;
        window.__fakeDisconnects++;
        setTimeout(() => { for (const fn of onDisconnect) fn({ target: device }); }, 0);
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
    value: { requestDevice: () => Promise.resolve(device) },
  });
})();
