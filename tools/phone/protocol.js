// ComputerHog phone transfer protocol: frames the phone writes and notifications it reads.
// See docs/phone-transfer-protocol.md. Works in the browser (window.HogProtocol) and in Node.
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.HogProtocol = factory();
})(typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  const SERVICE = '6b1e0001-7a3c-4c1e-9d2a-0c0ffee0a1b2';
  const CONTROL = '6b1e0002-7a3c-4c1e-9d2a-0c0ffee0a1b2';
  const DATA = '6b1e0003-7a3c-4c1e-9d2a-0c0ffee0a1b2';
  const OUT = '6b1e0004-7a3c-4c1e-9d2a-0c0ffee0a1b2';
  const ACK_EVERY = 4096;
  const MAX_CONFIG_BYTES = 64 * 1024;
  const MAX_FILE_BYTES = 4 * 1024 * 1024;
  const MAX_NAME_BYTES = 64;
  const FORMATS = { gpx: 0, tcx: 1, fit: 2, settings: 3, pages: 4, rwgps: 5 };
  const OUT_KINDS = { 0: 'index', 1: 'fit', 2: 'settings' };
  const ERRORS = {
    1: 'The route is too large (4 MB at most).',
    2: 'Parts of the route arrived out of order. Try again.',
    3: 'The route arrived incomplete. Try again.',
    4: 'The route was damaged on the way. Try again.',
    5: 'This file is not a route the device can read.',
    6: 'The device storage is full or could not be written.',
    7: 'The device is busy with another transfer. Try again in a moment.',
    8: 'Sending was cancelled.',
    9: 'The device found errors in that file and kept its current one.',
    10: 'That ride is no longer on the device.',
    11: 'This phone is not paired with the bike computer.',
    12: 'That code is not the one on the bike computer.',
  };

  let table = null;
  function crcTable() {
    if (table) return table;
    table = new Uint32Array(256);
    for (let i = 0; i < 256; i++) {
      let c = i;
      for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
      table[i] = c >>> 0;
    }
    return table;
  }

  function crc32(bytes) {
    const t = crcTable();
    let c = 0xffffffff;
    for (let i = 0; i < bytes.length; i++) c = t[(c ^ bytes[i]) & 0xff] ^ (c >>> 8);
    return (c ^ 0xffffffff) >>> 0;
  }

  // UTF-8 bytes of `name`, cut at a character boundary to at most 64 bytes.
  function nameBytes(name) {
    const enc = new TextEncoder();
    let out = enc.encode(String(name || ''));
    let s = String(name || '');
    while (out.length > MAX_NAME_BYTES) {
      s = Array.from(s).slice(0, -1).join('');
      out = enc.encode(s);
    }
    return out;
  }

  function startFrame({ size, crc, format, name }) {
    const n = nameBytes(name);
    const b = new Uint8Array(11 + n.length);
    const v = new DataView(b.buffer);
    b[0] = 0x01;
    v.setUint32(1, size, true);
    v.setUint32(5, crc >>> 0, true);
    b[9] = typeof format === 'number' ? format : FORMATS[format];
    b[10] = n.length;
    b.set(n, 11);
    return b;
  }

  // The file split into data frames: u16 sequence number, then up to maxPayload bytes.
  function dataFrames(bytes, maxPayload) {
    const frames = [];
    for (let off = 0, seq = 0; off < bytes.length; off += maxPayload, seq = (seq + 1) & 0xffff) {
      const chunk = bytes.subarray(off, Math.min(off + maxPayload, bytes.length));
      const f = new Uint8Array(2 + chunk.length);
      f[0] = seq & 0xff;
      f[1] = seq >> 8;
      f.set(chunk, 2);
      frames.push(f);
    }
    return frames;
  }

  const endFrame = () => Uint8Array.of(0x02);
  const abortFrame = () => Uint8Array.of(0x03);
  const listFrame = () => Uint8Array.of(0x04);
  const readSettingsFrame = () => Uint8Array.of(0x08);

  function namedFrame(op, name) {
    const n = new TextEncoder().encode(String(name));
    const b = new Uint8Array(2 + n.length);
    b[0] = op;
    b[1] = n.length;
    b.set(n, 2);
    return b;
  }
  const getFrame = (name) => namedFrame(0x05, name);
  const markFrame = (name) => namedFrame(0x06, name);

  function ackInFrame(received) {
    const b = new Uint8Array(5);
    b[0] = 0x07;
    new DataView(b.buffer).setUint32(1, received >>> 0, true);
    return b;
  }

  // HELLO: the key this phone paired with (16 bytes).
  function helloFrame(key) {
    const b = new Uint8Array(2 + key.length);
    b[0] = 0x09;
    b[1] = key.length;
    b.set(key, 2);
    return b;
  }

  // PAIR: the 6 digit code the unit shows, this phone's new key and what to call it (at most 24
  // bytes, cut at a character boundary).
  function pairFrame(code, key, name) {
    const enc = new TextEncoder();
    let s = String(name || 'Phone');
    let n = enc.encode(s);
    while (n.length > 24) {
      s = Array.from(s).slice(0, -1).join('');
      n = enc.encode(s);
    }
    const b = new Uint8Array(22 + n.length);
    b[0] = 0x0a;
    new DataView(b.buffer).setUint32(1, Number(code) >>> 0, true);
    b.set(key, 5);
    b[21] = n.length;
    b.set(n, 22);
    return b;
  }

  // A frame from the Out characteristic: u16 sequence number, then payload.
  function parseOutFrame(bytes) {
    const b = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes.buffer || bytes, bytes.byteOffset || 0, bytes.byteLength);
    return { seq: b[0] | (b[1] << 8), payload: b.subarray(2) };
  }

  function parseNotification(bytes) {
    const b = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes.buffer || bytes);
    const v = new DataView(b.buffer, b.byteOffset, b.byteLength);
    const text = (from, len) => new TextDecoder().decode(b.subarray(from, from + len));
    switch (b[0]) {
      case 0x10: return { type: 'ready', maxPayload: v.getUint16(1, true) };
      case 0x11: return { type: 'ack', received: v.getUint32(1, true) };
      case 0x12: return { type: 'done', name: text(2, b[1]) };
      case 0x13: {
        const message = text(3, b[2]);
        // For a refused settings or pages file the device says what is wrong with it.
        let explain = ERRORS[b[1]] || 'The device reported an error.';
        if (b[1] === 9 && message && message !== 'file has errors') explain = 'The device kept its current file. It found: ' + message;
        if (b[1] === 12) {
          const left = /(\d) tr(y|ies) left/.exec(message);
          explain = left ? 'Wrong code. ' + left[1] + (left[1] === '1' ? ' try' : ' tries') + ' left.'
            : /closed/.test(message) ? 'Too many wrong codes. Start pairing on the bike computer again.'
              : 'Wrong code. The bike computer now shows a new one.';
        }
        return { type: 'error', code: b[1], message, explain };
      }
      case 0x14: return { type: 'outStart', size: v.getUint32(1, true), crc: v.getUint32(5, true), kind: OUT_KINDS[b[9]] || 'unknown' };
      case 0x15: return { type: 'outEnd' };
      case 0x16: return { type: 'welcome', name: text(2, b[1]) };
      default: return { type: 'unknown' };
    }
  }

  // Format from the file contents, as the device sniffs it; null when unknown.
  function sniffFormat(bytes) {
    if (bytes.length >= 12 && bytes[8] === 0x2e && bytes[9] === 0x46 && bytes[10] === 0x49 && bytes[11] === 0x54) return 'fit';
    const head = new TextDecoder().decode(bytes.subarray(0, 2048));
    if (/<TrainingCenterDatabase/.test(head)) return 'tcx';
    if (/<gpx[\s>]/.test(head)) return 'gpx';
    return null;
  }

  return {
    SERVICE, CONTROL, DATA, OUT, ACK_EVERY, MAX_FILE_BYTES, MAX_CONFIG_BYTES, MAX_NAME_BYTES, FORMATS, ERRORS,
    crc32, nameBytes, startFrame, dataFrames, endFrame, abortFrame, listFrame, readSettingsFrame, getFrame, markFrame,
    ackInFrame, helloFrame, pairFrame, parseOutFrame, parseNotification, sniffFormat,
  };
});
