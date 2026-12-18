// One Bluetooth connection to the bike computer, shared by every tab of the phone page.
// Runs one transfer at a time (docs/phone-transfer-protocol.md): send a file, list rides, get a
// ride, mark a ride synced. Fake mode (?fake=1) and the simulator bridge (?bridge=) replace
// navigator.bluetooth underneath, so this file is the same for all three.
(function () {
  'use strict';
  const P = window.HogProtocol;
  const STORE_KEY = 'hog.device';
  // This phone's pairing key (16 random bytes, hex), made once and sent in HELLO on every
  // connection. The bike computer remembers it when the rider pairs with the code it shows.
  const PAIR_KEY = 'hog.pairKey';

  function pairKey() {
    let hex = null;
    try { hex = localStorage.getItem(PAIR_KEY); } catch (e) { /* private mode */ }
    if (!hex || !/^[0-9a-f]{32}$/.test(hex)) {
      const k = new Uint8Array(16);
      crypto.getRandomValues(k);
      hex = Array.from(k, (b) => b.toString(16).padStart(2, '0')).join('');
      try { localStorage.setItem(PAIR_KEY, hex); } catch (e) { /* kept for this visit only */ }
    }
    return Uint8Array.from(hex.match(/../g), (h) => parseInt(h, 16));
  }

  // What the bike computer lists this phone as.
  function phoneName() {
    const ua = navigator.userAgent || '';
    if (/iPhone/.test(ua)) return 'iPhone';
    if (/iPad/.test(ua)) return 'iPad';
    if (/Android/.test(ua)) return 'Android phone';
    if (/Macintosh|Mac OS X/.test(ua)) return 'Mac';
    if (/Windows/.test(ua)) return 'Windows computer';
    return 'Computer';
  }
  // Keeps this phone's screen on while a transfer runs: when a phone locks, the browser stops
  // the page and the Bluetooth link drops with it. Browsers without the Screen Wake Lock API
  // (or that refuse it) just carry on.
  const keepAwake = {
    holds: 0,
    lock: null,
    async take() {
      if (this.holds === 0 || this.lock || !navigator.wakeLock || document.visibilityState !== 'visible') return;
      try {
        const lock = await navigator.wakeLock.request('screen');
        if (this.holds === 0) { lock.release().catch(() => {}); return; }
        this.lock = lock;
        lock.addEventListener('release', () => { if (this.lock === lock) this.lock = null; });
      } catch (e) { /* not allowed now: the transfer goes on without it */ }
    },
    begin() { this.holds += 1; this.take(); },
    end() {
      this.holds = Math.max(0, this.holds - 1);
      if (this.holds === 0 && this.lock) {
        const lock = this.lock;
        this.lock = null;
        lock.release().catch(() => {});
      }
    },
  };
  // The browser lets go of the lock when the page is hidden; take it again on coming back.
  document.addEventListener('visibilitychange', () => keepAwake.take());

  const ACK_EVERY = P.ACK_EVERY;

  const fail = (explain) => ({ explain });
  const GONE = 'The device disconnected. Connect again and retry.';
  const QUIET = 'The device stopped answering. Move closer and try again.';

  class HogDevice extends EventTarget {
    constructor() {
      super();
      this.device = null;
      this.control = this.data = this.out = null;
      this.name = '';
      this.welcomed = false;  // HELLO or PAIR went through on this connection
      this.queue = Promise.resolve();
      this.writes = Promise.resolve();
      this.waiters = [];
      this.unclaimedError = null;
      this.incoming = null;  // the Out transfer being received
      // One handler of each kind for every connection, so they can be removed again: Chrome gives
      // back the same characteristics on reconnecting, old listeners included.
      this.onControlEvent = (e) => this.onControl(e.target.value);
      this.onOutEvent = (e) => this.onOut(e.target.value);
      this.onDisconnected = (e) => {
        // A late event from a device left behind by Reconnect, or one already connected again.
        if (!e || e.target !== this.device || e.target.gatt.connected) return;
        this.detach();
      };
    }

    get available() { return !!navigator.bluetooth; }
    get connected() { return !!this.control && this.welcomed; }
    // Connected, but the bike computer does not know this phone yet: pair() with its code.
    get needsPairing() { return !!this.control && !this.welcomed; }

    emit(state, text) {
      this.dispatchEvent(new CustomEvent('status', { detail: { state, text } }));
    }

    // Asks the rider to pick the device (must follow a tap).
    async connect() {
      this.emit('busy', 'Looking for the device...');
      try {
        const device = await navigator.bluetooth.requestDevice({ filters: [{ services: [P.SERVICE] }] });
        await this.attach(device);
        return true;
      } catch (e) {
        const cancelled = e && e.name === 'NotFoundError';
        this.emit(cancelled ? 'idle' : 'error', cancelled ? 'Not connected' : 'Could not connect. Is the device on?');
        return false;
      }
    }

    // Connects to the device picked before, without asking, where the browser allows it.
    async reconnect() {
      if (!navigator.bluetooth || !navigator.bluetooth.getDevices) return false;
      let id = null;
      try { id = localStorage.getItem(STORE_KEY); } catch (e) { /* private mode */ }
      if (!id) return false;
      try {
        const known = await navigator.bluetooth.getDevices();
        const device = known.find((d) => d.id === id);
        if (!device) return false;
        this.emit('busy', 'Connecting...');
        await this.attach(device);
        return true;
      } catch (e) {
        this.emit('idle', 'Not connected');
        return false;
      }
    }

    // Reconnect: stop listening to the old connection and close it before making a new one, so
    // notifications are not handled twice.
    dropConnection() {
      if (this.control) this.control.removeEventListener('characteristicvaluechanged', this.onControlEvent);
      if (this.out) this.out.removeEventListener('characteristicvaluechanged', this.onOutEvent);
      const old = this.device;
      const pending = this.waiters;
      Object.assign(this, { device: null, control: null, data: null, out: null, waiters: [], unclaimedError: null, welcomed: false });
      for (const w of pending) w({ type: 'error', explain: GONE });
      if (this.incoming) this.incoming.fail(fail(GONE));
      if (old && old.gatt.connected) old.gatt.disconnect();
    }

    async attach(device) {
      this.dropConnection();
      device.addEventListener('gattserverdisconnected', this.onDisconnected);
      const server = await device.gatt.connect();
      const service = await server.getPrimaryService(P.SERVICE);
      const control = await service.getCharacteristic(P.CONTROL);
      const data = await service.getCharacteristic(P.DATA);
      const out = await service.getCharacteristic(P.OUT);
      await control.startNotifications();
      control.addEventListener('characteristicvaluechanged', this.onControlEvent);
      await out.startNotifications();
      out.addEventListener('characteristicvaluechanged', this.onOutEvent);
      Object.assign(this, { device, control, data, out, name: device.name || 'ComputerHog', welcomed: false });
      try { if (device.id) localStorage.setItem(STORE_KEY, device.id); } catch (e) { /* private mode */ }
      // Say who this is. A bike computer that does not know this phone answers "not paired".
      const answer = this.waitFor((m) => m.type === 'welcome');
      answer.catch(() => {});
      await this.write(P.helloFrame(pairKey()));
      try {
        await answer;
      } catch (e) {
        if (e && e.type === 'error' && e.code === 11) {
          this.emit('pair', 'Found ' + this.name);
          return;
        }
        throw e;
      }
      this.welcomed = true;
      this.emit('connected', 'Connected to ' + this.name);
    }

    // Leaves without pairing.
    cancelPairing() {
      this.dropConnection();  // its disconnect event is ignored: the device is no longer ours
      this.emit('idle', 'Not connected');
    }

    // Pairs with the 6 digit code the bike computer shows. Rejects with { explain } on a wrong
    // code (the connection stays, so the rider can try again).
    async pair(code) {
      if (!this.control) throw fail(GONE);
      this.waiters = [];
      this.unclaimedError = null;
      const answer = this.waitFor((m) => m.type === 'welcome');
      answer.catch(() => {});
      await this.write(P.pairFrame(code, pairKey(), phoneName()));
      try {
        await answer;
      } catch (e) {
        if (e && e.type === 'error' && e.code === 11) {
          throw fail('Pairing is not open on the bike computer. Open Settings, then Phone, then Pair a phone or computer.');
        }
        throw e;
      }
      this.welcomed = true;
      this.emit('connected', 'Connected to ' + this.name);
      return true;
    }

    detach() {
      if (this.control) this.control.removeEventListener('characteristicvaluechanged', this.onControlEvent);
      if (this.out) this.out.removeEventListener('characteristicvaluechanged', this.onOutEvent);
      this.control = this.data = this.out = null;
      this.welcomed = false;
      const pending = this.waiters;
      this.waiters = [];
      for (const w of pending) w({ type: 'error', explain: GONE });
      if (this.incoming) this.incoming.fail(fail(GONE));
      this.emit('disconnected', 'Disconnected');
    }

    // ---- notifications ----

    onControl(value) {
      const msg = P.parseNotification(new Uint8Array(value.buffer, value.byteOffset, value.byteLength));
      if (this.incoming && (msg.type === 'outStart' || msg.type === 'outEnd' || msg.type === 'error')) {
        this.incoming.control(msg);
        if (msg.type !== 'error') return;
      }
      const pending = this.waiters;
      this.waiters = [];
      let claimed = false;
      for (const w of pending) {
        if (w(msg)) claimed = true;
        else this.waiters.push(w);
      }
      if (msg.type === 'error' && !claimed && !this.incoming) this.unclaimedError = msg;
    }

    onOut(value) {
      if (this.incoming) this.incoming.frame(P.parseOutFrame(new Uint8Array(value.buffer, value.byteOffset, value.byteLength)));
    }

    checkError() {
      if (this.unclaimedError) {
        const e = this.unclaimedError;
        this.unclaimedError = null;
        throw e;
      }
    }

    waitFor(match, ms) {
      return new Promise((resolve, reject) => {
        if (this.unclaimedError) {
          const e = this.unclaimedError;
          this.unclaimedError = null;
          reject(e);
          return;
        }
        const timer = setTimeout(() => {
          this.waiters = this.waiters.filter((w) => w !== check);
          reject(fail(QUIET));
        }, ms || 10000);
        const check = (msg) => {
          if (msg.type === 'error') { clearTimeout(timer); reject(msg); return true; }
          if (match(msg)) { clearTimeout(timer); resolve(msg); return true; }
          return false;
        };
        this.waiters.push(check);
      });
    }

    // Control writes go one at a time (a browser allows one GATT operation at once).
    write(frame) {
      const run = this.writes.then(() => {
        if (!this.control) throw fail(GONE);
        return this.control.writeValueWithResponse(frame);
      });
      this.writes = run.catch(() => {});
      return run;
    }

    // One transfer at a time: each call waits for the one before it.
    exclusive(fn) {
      const run = this.queue.then(async () => {
        if (!this.connected) throw fail('Not connected to the device.');
        // Waits left by an earlier transfer that failed part way must not take this one's answers.
        this.waiters = [];
        this.unclaimedError = null;
        keepAwake.begin();
        try {
          return await fn();
        } finally {
          keepAwake.end();
        }
      });
      this.queue = run.catch(() => {});
      return run;
    }

    // ---- operations ----

    // Sends a route, settings.json or pages.json. Resolves with the name the device saved.
    sendFile(bytes, { format, name }, onProgress) {
      return this.exclusive(async () => {
        const progress = onProgress || (() => {});
        try {
          const limit = format === 'settings' || format === 'pages' || format === 'rwgps' ? P.MAX_CONFIG_BYTES : P.MAX_FILE_BYTES;
          if (bytes.length > limit) throw fail(P.ERRORS[1]);
          const ready = this.waitFor((m) => m.type === 'ready');
          ready.catch(() => {});  // handled when awaited below; the start write may throw first
          await this.write(P.startFrame({ size: bytes.length, crc: P.crc32(bytes), format, name }));
          const { maxPayload } = await ready;
          let sent = 0, acked = 0;
          for (const frame of P.dataFrames(bytes, maxPayload)) {
            const target = sent + frame.length - 2;
            const crosses = Math.floor(target / ACK_EVERY) > Math.floor(sent / ACK_EVERY);
            this.checkError();
            const ack = crosses ? this.waitFor((m) => m.type === 'ack' && m.received >= target) : null;
            if (ack) ack.catch(() => {});  // handled when awaited below
            if (!this.data) throw fail(GONE);
            await this.data.writeValueWithoutResponse(frame);
            this.checkError();
            sent = target;
            if (ack) acked = (await ack).received;
            progress((crosses ? acked : sent) / bytes.length * 0.98);
          }
          const done = this.waitFor((m) => m.type === 'done', 20000);
          done.catch(() => {});  // likewise, if the end write throws
          await this.write(P.endFrame());
          const result = await done;
          progress(1);
          return result.name;
        } catch (e) {
          this.waiters = [];
          if (this.control && !(e && e.type === 'error')) this.write(P.abortFrame()).catch(() => {});
          throw e;
        }
      });
    }

    // Receives one Out transfer started by `request`. Resolves with its bytes.
    receive(request, kind, onProgress) {
      return this.exclusive(() => new Promise((resolve, reject) => {
        const progress = onProgress || (() => {});
        let buf = null, size = 0, crc = 0, got = 0, acked = 0, seq = 0, ended = false, timer = null;
        const finish = (err, value) => {
          clearTimeout(timer);
          this.incoming = null;
          if (err) {
            if (this.control && !(err && err.type === 'error')) this.write(P.abortFrame()).catch(() => {});
            reject(err);
          } else {
            resolve(value);
          }
        };
        const arm = () => {
          clearTimeout(timer);
          timer = setTimeout(() => finish(fail(QUIET)), 10000);
        };
        const maybeDone = () => {
          if (!ended || buf === null || got < size) return;
          if (P.crc32(buf) !== crc) {
            finish(fail('The file was damaged on the way. Try again.'));
            return;
          }
          progress(1);
          finish(null, buf);
        };
        this.incoming = {
          fail: (e) => finish(e),
          control: (msg) => {
            arm();
            if (msg.type === 'error') finish(msg);
            else if (msg.type === 'outStart') {
              if (msg.kind !== kind) { finish(fail('The device sent something unexpected. Try again.')); return; }
              buf = new Uint8Array(msg.size);
              size = msg.size;
              crc = msg.crc;
              maybeDone();
            } else if (msg.type === 'outEnd') {
              ended = true;
              maybeDone();
            }
          },
          frame: ({ seq: s, payload }) => {
            arm();
            if (buf === null) return;
            if (s !== (seq & 0xffff) || got + payload.length > size) {
              finish(fail('Parts of the file arrived out of order. Try again.'));
              return;
            }
            seq++;
            buf.set(payload, got);
            got += payload.length;
            progress(size ? got / size * 0.98 : 0);
            if (got - acked >= ACK_EVERY || got === size) {
              acked = got;
              this.write(P.ackInFrame(got)).catch(() => {});
            }
            maybeDone();
          },
        };
        arm();
        this.write(request).catch((e) => finish(e && e.explain ? e : fail(GONE)));
      }));
    }

    // The rides on the device, newest first: { rides, more, unlisted, pending }. The device lists
    // at most 100 (every ride not synced first); `more` counts the synced ones left out,
    // `unlisted` the ones not synced left out, and `pending` the rides it has not finished
    // reading yet. A later list includes both once rides are synced or read.
    async list() {
      const bytes = await this.receive(P.listFrame(), 'index');
      const index = JSON.parse(new TextDecoder().decode(bytes));
      const count = (v) => (Number.isInteger(v) && v > 0 ? v : 0);
      return {
        rides: Array.isArray(index.rides) ? index.rides : [],
        more: count(index.more), unlisted: count(index.unlisted), pending: count(index.pending),
      };
    }

    // The device's settings.json as an object ({} when it has none).
    async readSettings() {
      const bytes = await this.receive(P.readSettingsFrame(), 'settings');
      const value = JSON.parse(new TextDecoder().decode(bytes));
      return value && typeof value === 'object' && !Array.isArray(value) ? value : {};
    }

    get(name, onProgress) {
      return this.receive(P.getFrame(name), 'fit', onProgress);
    }

    mark(name) {
      return this.exclusive(async () => {
        const done = this.waitFor((m) => m.type === 'done' && m.name === name);
        await this.write(P.markFrame(name));
        await done;
      });
    }
  }

  window.HogDevice = HogDevice;
})();
