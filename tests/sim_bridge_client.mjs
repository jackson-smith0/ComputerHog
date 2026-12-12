// End-to-end check of the simulator's phone bridge (hog_sim --bridge).
// 1. The phone page, in Chromium, opens with ?bridge=: it connects by itself, pulls the ride
//    recorded by hog_sim --record, uploads it to the fake Strava and marks it synced.
//    (Skipped when Playwright is not installed.)
// 0. A WebSocket without the bridge's token, or from another website, is refused.
// 2. A plain WebSocket client lists the rides (now synced), pulls the ride byte for byte with
//    ACK_IN flow control and sends a settings.json, which the simulator saves.
// Usage: node sim_bridge_client.mjs <hog_sim> <data dir> <tools/phone dir> <settings.json>
import { spawn } from 'node:child_process';
import { createRequire } from 'node:module';
import fs from 'node:fs';
import path from 'node:path';

const require = createRequire(import.meta.url);
const [sim, dataDir, phoneDir, settingsFile] = process.argv.slice(2);
const P = require(path.resolve(phoneDir, 'protocol.js'));
const failures = [];
const check = (cond, msg) => { if (!cond) failures.push(msg); };

// Every hog_sim started, so an early failure does not leave one running.
const children = new Set();

function startBridge() {
  return new Promise((resolve, reject) => {
    const child = spawn(sim, ['--headless', '--bridge', '0', '--data-dir', dataDir], { stdio: ['ignore', 'pipe', 'inherit'] });
    children.add(child);
    child.on('exit', () => children.delete(child));
    let out = '';
    const exited = new Promise((r) => child.on('exit', (code) => r(code)));
    child.stdout.on('data', (d) => {
      out += d;
      const m = /bridge listening on (ws:\/\/\S+)/.exec(out);
      if (m) resolve({ url: m[1], exited, child });
    });
    child.on('error', reject);
    setTimeout(() => reject(new Error('the bridge did not start: ' + out)), 10000);
  });
}

// A page that does not have the bridge's token, or another website, is refused.
async function refusalPhase() {
  const bridge = await startBridge();
  const u = new URL(bridge.url);
  const attempts = [
    ['no token', u.origin + '/', {}],
    ['wrong token', u.origin + '/?t=' + '0'.repeat(32), {}],
    ['another website', bridge.url, { headers: { Origin: 'https://evil.example' } }],
  ];
  for (const [what, url, opts] of attempts) {
    const outcome = await new Promise((resolve) => {
      let ws;
      try { ws = new WebSocket(url, opts); } catch (e) { resolve('error'); return; }
      ws.onopen = () => { ws.close(); resolve('open'); };
      ws.onerror = () => resolve('error');
      setTimeout(() => resolve('timeout'), 5000);
    });
    check(outcome === 'error', what + ': ' + outcome);
  }
  bridge.child.kill();
  await bridge.exited;
}

const rides = () => fs.readdirSync(path.join(dataDir, 'rides')).filter((f) => f.endsWith('.fit'));

async function pagePhase() {
  let playwright;
  try { playwright = require('playwright'); } catch (e) { console.log('playwright not installed: page phase skipped'); return; }
  const bridge = await startBridge();
  const browser = await playwright.chromium.launch();
  const page = await browser.newPage();
  const errors = [];
  page.on('pageerror', (e) => errors.push(String(e)));
  await page.addInitScript(() => {
    localStorage.setItem('hog.device', 'computerhog-bridge');
    localStorage.setItem('hog.strava', JSON.stringify({ relay: 'https://relay.fake', client_id: '999', access_token: 'A1', refresh_token: 'R1', expires_at: 4102444800 }));
  });
  await page.goto('file://' + path.resolve(phoneDir, 'index.html') + '?fake_strava=1&bridge=' + encodeURIComponent(bridge.url));
  await page.waitForFunction(() => {
    const s = [...document.querySelectorAll('#rides-list .ride-status')].map((e) => e.textContent);
    return s.length === 1 && s[0] === 'On Strava';
  }, null, { timeout: 30000 });
  const uploaded = await page.evaluate(() => window.__fakeUploads);
  const file = fs.readFileSync(path.join(dataDir, 'rides', rides()[0]));
  check(uploaded.length === 1 && Buffer.compare(Buffer.from(uploaded[0].bytes), file) === 0, 'page uploaded the recorded ride byte for byte');
  const row = await page.$eval('#rides-list li', (li) => li.textContent);
  check(/13\.2 km/.test(row), 'ride row from the simulator index: ' + row);
  check(errors.length === 0, 'page errors: ' + errors.join(' | '));
  await browser.close();
  check(await bridge.exited === 0, 'hog_sim exits 0 after the page disconnects');
}

async function clientPhase() {
  const bridge = await startBridge();
  const ws = new WebSocket(bridge.url);
  ws.binaryType = 'arraybuffer';
  const queue = [];
  let wake = null;
  ws.onmessage = (e) => { queue.push(new Uint8Array(e.data)); if (wake) wake(); };
  await new Promise((r, j) => { ws.onopen = r; ws.onerror = () => j(new Error('could not connect')); });
  const send = (ch, bytes) => ws.send(Uint8Array.from([ch, ...bytes]));
  async function next() {
    const until = Date.now() + 10000;
    while (!queue.length) {
      if (Date.now() > until) throw new Error('no answer from the bridge');
      await new Promise((r) => { wake = r; setTimeout(r, 100); });
    }
    return queue.shift();
  }
  // Runs one Out transfer; returns its bytes.
  async function receive(request) {
    send(0, request);
    let buf = null, crc = 0, got = 0, acked = 0, ended = false;
    while (!ended || buf === null || got < buf.length) {
      const m = await next();
      if (m[0] === 0x10) {
        const n = P.parseNotification(m.subarray(1));
        if (n.type === 'error') throw new Error('device error ' + n.code + ' ' + n.message);
        if (n.type === 'outStart') { buf = new Uint8Array(n.size); crc = n.crc; }
        if (n.type === 'outEnd') ended = true;
      } else if (m[0] === 0x11) {
        const { payload } = P.parseOutFrame(m.subarray(1));
        buf.set(payload, got);
        got += payload.length;
        if (got - acked >= 4096 || got === buf.length) { acked = got; send(0, P.ackInFrame(got)); }
      }
    }
    check(P.crc32(buf) === crc, 'CRC matches');
    return buf;
  }

  const index = JSON.parse(new TextDecoder().decode(await receive(P.listFrame())));
  check(index.rides.length === 1, 'one ride listed: ' + index.rides.length);
  const ride = index.rides[0];
  const file = fs.readFileSync(path.join(dataDir, 'rides', ride.name));
  check(ride.size === file.length, 'listed size');
  // The replay covers 13.2 km; the recorder's total comes out within 1% (as in sim_record).
  check(Math.abs(ride.distance_m - 13200) <= 132, 'listed distance ' + ride.distance_m);
  const bytes = await receive(P.getFrame(ride.name));
  check(Buffer.compare(Buffer.from(bytes), file) === 0, 'GET gives the ride byte for byte');
  fs.writeFileSync(path.join(dataDir, 'pulled.fit'), bytes);

  // Settings: START, DATA, END.
  const settings = new Uint8Array(fs.readFileSync(settingsFile));
  send(0, P.startFrame({ size: settings.length, crc: P.crc32(settings), format: 'settings', name: 'settings.json' }));
  const ready = P.parseNotification((await next()).subarray(1));
  check(ready.type === 'ready', 'READY for settings');
  for (const f of P.dataFrames(settings, ready.maxPayload)) send(1, f);
  send(0, P.endFrame());
  let done = null;
  while (!done) {
    const n = P.parseNotification((await next()).subarray(1));
    if (n.type === 'error') throw new Error('settings refused: ' + n.message);
    if (n.type === 'done') done = n;
  }
  check(done.name === 'settings.json', 'settings saved as ' + done.name);
  ws.close();
  check(await bridge.exited === 0, 'hog_sim exits 0 after the client disconnects');
  check(fs.readFileSync(path.join(dataDir, 'settings.json')).equals(Buffer.from(settings)), 'settings.json written');
  return ride.name;
}

try {
  await refusalPhase();
  await pagePhase();
  const name = await clientPhase();
  const index = JSON.parse(fs.readFileSync(path.join(dataDir, 'rides', 'index.json'), 'utf8'));
  const entry = index.rides.find((r) => r.name === name);
  const pageRan = (() => { try { require.resolve('playwright'); return true; } catch (e) { return false; } })();
  if (pageRan) check(entry && entry.synced === true, 'ride marked synced by the page');
} catch (e) {
  failures.push(String(e && e.stack || e));
} finally {
  for (const child of children) child.kill();
}
if (failures.length) {
  console.error(failures.join('\n'));
  process.exit(1);
}
console.log('sim bridge ok');
