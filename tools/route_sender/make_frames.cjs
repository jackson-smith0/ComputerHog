// Writes the frames the route sender would send for a file, for the C++ receiver tests.
// Output: per frame u8 channel (0 control, 1 data), u16 length (little-endian), the frame.
// Usage: node make_frames.cjs <route file> <gpx|tcx|fit> <name> <max payload> <out file>
const fs = require('fs');
const path = require('path');
const P = require(path.join(__dirname, 'protocol.js'));

const [file, format, name, maxPayload, out] = process.argv.slice(2);
if (!out) {
  console.error('usage: node make_frames.cjs <route file> <gpx|tcx|fit> <name> <max payload> <out file>');
  process.exit(2);
}
const bytes = new Uint8Array(fs.readFileSync(file));
const frames = [[0, P.startFrame({ size: bytes.length, crc: P.crc32(bytes), format, name })]];
for (const f of P.dataFrames(bytes, Number(maxPayload))) frames.push([1, f]);
frames.push([0, P.endFrame()]);

const parts = [];
for (const [ch, f] of frames) {
  const head = Buffer.alloc(3);
  head[0] = ch;
  head.writeUInt16LE(f.length, 1);
  parts.push(head, Buffer.from(f));
}
fs.writeFileSync(out, Buffer.concat(parts));
