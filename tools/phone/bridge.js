// Talks to the desktop simulator instead of a real device: open the page with
// ?bridge=ws://127.0.0.1:PORT/?t=TOKEN, the address `hog_sim --bridge PORT` prints (the token
// is new at each start, and the simulator refuses a connection without it). It stands in for
// navigator.bluetooth, so device.js runs unchanged. Each WebSocket message starts with a channel
// byte: 0 = Control write, 1 = Data write (to the simulator), 0x10 = Control notification,
// 0x11 = Out notification (from it). See platform/sim/phone_bridge.hpp.
(function () {
  'use strict';
  const params = new URLSearchParams(location.search);
  let url = params.get('bridge');
  // Back from Strava's sign-in: the address was left out of what went to Strava (it holds the
  // token), so it comes back from what strava.js kept in this tab for this sign-in and goes back
  // into the address. Only for the sign-in Strava answered, and only once.
  if (!url && params.has('state')) {
    try {
      const kept = JSON.parse(sessionStorage.getItem('hog.bridge'));
      if (kept && kept.state === params.get('state')) url = kept.bridge;
      sessionStorage.removeItem('hog.bridge');
    } catch (e) { url = null; }
    if (url) {
      const u = new URL(location.href);
      u.searchParams.set('bridge', url);
      history.replaceState(null, '', u.toString());
    }
  }
  if (!url) return;
  const P = window.HogProtocol;

  const listeners = { control: [], out: [] };
  const disconnects = [];
  let ws = null;

  function open() {
    return new Promise((resolve, reject) => {
      const socket = new WebSocket(url);
      socket.binaryType = 'arraybuffer';
      socket.onopen = () => { ws = socket; resolve(); };
      socket.onerror = () => reject(new Error('The simulator is not running at ' + url));
      socket.onclose = () => {
        if (ws !== socket) return;
        ws = null;
        device.gatt.connected = false;
        disconnects.forEach((fn) => fn({ target: device }));
      };
      socket.onmessage = (e) => {
        const bytes = new Uint8Array(e.data);
        const target = bytes[0] === 0x10 ? listeners.control : bytes[0] === 0x11 ? listeners.out : null;
        if (!target) return;
        const value = new DataView(bytes.slice(1).buffer);
        target.forEach((fn) => fn({ target: { value } }));
      };
    });
  }

  const write = (channel) => (frame) => {
    if (!ws) return Promise.reject(new Error('GATT Server is disconnected.'));
    const body = frame instanceof Uint8Array ? frame : new Uint8Array(frame.buffer || frame);
    const msg = new Uint8Array(body.length + 1);
    msg[0] = channel;
    msg.set(body, 1);
    ws.send(msg);
    return Promise.resolve();
  };

  function characteristic(uuid) {
    const notifier = (list) => ({
      startNotifications: () => Promise.resolve(),
      addEventListener: (type, fn) => { if (type === 'characteristicvaluechanged') list.push(fn); },
    });
    if (uuid === P.CONTROL) return Object.assign(notifier(listeners.control), { writeValueWithResponse: write(0) });
    if (uuid === P.OUT) return notifier(listeners.out);
    return { writeValueWithoutResponse: write(1) };
  }

  const device = {
    id: 'computerhog-bridge',
    name: 'ComputerHog (simulator)',
    addEventListener: (type, fn) => { if (type === 'gattserverdisconnected') disconnects.push(fn); },
    gatt: {
      connected: false,
      async connect() {
        if (!ws) await open();
        listeners.control.length = 0;
        listeners.out.length = 0;
        this.connected = true;
        return {
          getPrimaryService: () => Promise.resolve({ getCharacteristic: (u) => Promise.resolve(characteristic(u)) }),
        };
      },
      disconnect() {
        const socket = ws;
        if (!socket) return;
        ws = null;  // a reconnect opens a new socket rather than reusing this closing one
        this.connected = false;
        socket.close();
        setTimeout(() => disconnects.forEach((fn) => fn({ target: device })), 0);
      },
    },
  };
  Object.defineProperty(navigator, 'bluetooth', {
    configurable: true,
    value: {
      requestDevice: () => Promise.resolve(device),
      getDevices: () => Promise.resolve([device]),
    },
  });
})();
