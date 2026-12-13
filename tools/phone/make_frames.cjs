// Writes the frames the phone page would send, for the C++ device tests.
// Output: per frame u8 channel (0 control, 1 data), u16 length (little-endian), the frame.
// Usage: node make_frames.cjs <file> <gpx|tcx|fit|settings|pages> <name> <max payload> <out file>
//        node make_frames.cjs --sync <ride name> <out file>   (LIST, GET, ACK_IN 4096, MARK_SYNCED)
const fs = require('fs');
const path = require('path');
const P = require(path.join(__dirname, 'protocol.js'));

const args = process.argv.slice(2);
let frames, out;
if (args[0] === '--sync') {
  const ride = args[1];
  out = args[2];
  frames = [[0, P.listFrame()], [0, P.getFrame(ride)], [0, P.ackInFrame(P.ACK_EVERY)], [0, P.markFrame(ride)]];
} else {
  const [file, format, name, maxPayload] = args;
  out = args[4];
  if (!out || !(format in P.FORMATS)) {
    console.error('usage: node make_frames.cjs <file> <gpx|tcx|fit|settings|pages> <name> <max payload> <out file>');
    process.exit(2);
  }
  const bytes = new Uint8Array(fs.readFileSync(file));
  frames = [[0, P.startFrame({ size: bytes.length, crc: P.crc32(bytes), format, name })]];
  for (const f of P.dataFrames(bytes, Number(maxPayload))) frames.push([1, f]);
  frames.push([0, P.endFrame()]);
}
if (!out) {
  console.error('usage: node make_frames.cjs --sync <ride name> <out file>');
  process.exit(2);
}

const parts = [];
for (const [ch, f] of frames) {
  const head = Buffer.alloc(3);
  head[0] = ch;
  head.writeUInt16LE(f.length, 1);
  parts.push(head, Buffer.from(f));
}
fs.writeFileSync(out, Buffer.concat(parts));
