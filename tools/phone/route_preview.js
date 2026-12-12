// Reads a GPX, TCX or FIT route in the browser for the preview: name, points, elevation, cue count.
// The device does the real parse; this only has to show the rider what they are about to send.
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.HogRoute = factory();
})(typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  const R = 6371008.8;
  const rad = (d) => (d * Math.PI) / 180;
  function haversine(a, b) {
    const dlat = rad(b.lat - a.lat), dlon = rad(b.lon - a.lon);
    const h = Math.sin(dlat / 2) ** 2 + Math.cos(rad(a.lat)) * Math.cos(rad(b.lat)) * Math.sin(dlon / 2) ** 2;
    return 2 * R * Math.asin(Math.min(1, Math.sqrt(h)));
  }

  // Elements by local name, so prefixed tags (gpx:trkpt) work too.
  const byName = (node, name) => Array.from(node.getElementsByTagName('*')).filter((e) => e.localName === name);
  const childText = (node, name) => {
    for (const c of node.children) if (c.localName === name) return c.textContent.trim();
    return '';
  };

  function parseXml(bytes) {
    const doc = new DOMParser().parseFromString(new TextDecoder().decode(bytes), 'application/xml');
    if (doc.getElementsByTagName('parsererror').length) return null;
    return doc;
  }

  function parseGpx(bytes) {
    const doc = parseXml(bytes);
    if (!doc) return null;
    let pts = byName(doc, 'trkpt');
    if (!pts.length) pts = byName(doc, 'rtept');
    const points = pts.map((p) => {
      const e = childText(p, 'ele');
      return { lat: +p.getAttribute('lat'), lon: +p.getAttribute('lon'), ele: e === '' ? null : +e };
    });
    const trk = byName(doc, 'trk')[0] || byName(doc, 'rte')[0];
    const meta = byName(doc, 'metadata')[0];
    const name = (trk && childText(trk, 'name')) || (meta && childText(meta, 'name')) || '';
    return { name, points, cues: byName(doc, 'wpt').length, cuesFromFile: byName(doc, 'wpt').length > 0 };
  }

  function parseTcx(bytes) {
    const doc = parseXml(bytes);
    if (!doc) return null;
    const points = [];
    for (const tp of byName(doc, 'Trackpoint')) {
      const pos = byName(tp, 'Position')[0];
      if (!pos) continue;
      const alt = childText(tp, 'AltitudeMeters');
      points.push({ lat: +childText(pos, 'LatitudeDegrees'), lon: +childText(pos, 'LongitudeDegrees'), ele: alt === '' ? null : +alt });
    }
    const course = byName(doc, 'Course')[0];
    const cues = byName(doc, 'CoursePoint').length;
    return { name: course ? childText(course, 'Name') : '', points, cues, cuesFromFile: cues > 0 };
  }

  // Just enough FIT to read record (20), course (31) and course_point (32) messages.
  function parseFit(bytes) {
    const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    const headerSize = bytes[0];
    const end = Math.min(bytes.length, headerSize + v.getUint32(4, true));
    const defs = {};
    const points = [];
    let name = '', cues = 0, pos = headerSize;
    const semi = 180 / 2 ** 31;
    while (pos < end) {
      const h = bytes[pos++];
      let local;
      if (h & 0x80) local = (h >> 5) & 3;
      else if (h & 0x40) {
        const little = bytes[pos + 1] === 0;
        const global = little ? v.getUint16(pos + 2, true) : v.getUint16(pos + 2, false);
        const n = bytes[pos + 4];
        const fields = [];
        let size = 0;
        for (let i = 0; i < n; i++) {
          const f = { num: bytes[pos + 5 + i * 3], size: bytes[pos + 6 + i * 3], offset: size };
          size += f.size;
          fields.push(f);
        }
        pos += 5 + n * 3;
        if (h & 0x20) {
          const nd = bytes[pos++];
          for (let i = 0; i < nd; i++) size += bytes[pos + 1 + i * 3];
          pos += nd * 3;
        }
        defs[h & 0x0f] = { global, little, fields, size };
        continue;
      } else local = h & 0x0f;
      const d = defs[local];
      if (!d) return null;
      const field = (num, kind) => {
        const f = d.fields.find((x) => x.num === num);
        if (!f) return null;
        const o = pos + f.offset;
        if (kind === 's32' && f.size === 4) { const x = v.getInt32(o, d.little); return x === 0x7fffffff ? null : x; }
        if (kind === 'u32' && f.size === 4) { const x = v.getUint32(o, d.little); return x === 0xffffffff ? null : x; }
        if (kind === 'u16' && f.size === 2) { const x = v.getUint16(o, d.little); return x === 0xffff ? null : x; }
        if (kind === 'str') return new TextDecoder().decode(bytes.subarray(o, o + f.size)).replace(/\0.*$/s, '');
        return null;
      };
      if (d.global === 20) {
        const lat = field(0, 's32'), lon = field(1, 's32');
        const enh = field(78, 'u32'), alt = field(2, 'u16');
        const ele = enh != null ? enh / 5 - 500 : alt != null ? alt / 5 - 500 : null;
        if (lat != null && lon != null) points.push({ lat: lat * semi, lon: lon * semi, ele });
      } else if (d.global === 31) {
        name = field(5, 'str') || name;
      } else if (d.global === 32) {
        cues++;
      }
      pos += d.size;
    }
    return { name, points, cues, cuesFromFile: cues > 0 };
  }

  // Total distance and climbing, with the same 2 m hysteresis the device uses for ascent.
  function summarize(points) {
    let dist = 0, climb = 0, ref = null, hasEle = false;
    for (let i = 0; i < points.length; i++) {
      if (i) dist += haversine(points[i - 1], points[i]);
      const e = points[i].ele;
      if (e == null || !isFinite(e)) continue;
      hasEle = true;
      if (ref == null) ref = e;
      else if (e - ref >= 2) { climb += e - ref; ref = e; }
      else if (ref - e >= 2) ref = e;
    }
    return { distance_m: dist, climb_m: hasEle ? climb : null };
  }

  // Returns {format, name, points, cues, cuesFromFile, distance_m, climb_m} or {error}.
  function read(bytes, fileName, sniff) {
    const format = sniff(bytes);
    if (!format) return { error: 'This file is not a route (use a GPX, TCX or FIT file).' };
    let r = null;
    try {
      r = format === 'gpx' ? parseGpx(bytes) : format === 'tcx' ? parseTcx(bytes) : parseFit(bytes);
    } catch (e) {
      r = null;
    }
    if (!r) return { error: 'This file is damaged and could not be read.' };
    r.points = r.points.filter((p) => isFinite(p.lat) && isFinite(p.lon));
    if (r.points.length < 2) return { error: 'This file has no route line in it.' };
    if (!r.name) r.name = String(fileName || 'Route').replace(/\.[^.]+$/, '');
    return Object.assign({ format }, r, summarize(r.points));
  }

  return { read, haversine };
});
