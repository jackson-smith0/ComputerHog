// Drives the ComputerHog phone page in Chromium against its fake device (?fake=1), the way a
// rider would: connect, switch tabs, pick a route file, check the preview, send, read the answer.
// Usage: node phone_test.cjs <tools/phone dir> <tests/fixtures dir>
// Exits 77 (skipped) when Playwright is not installed.
const fs = require('fs');
const path = require('path');

let playwright;
try {
  playwright = require('playwright');
} catch (e) {
  console.log('playwright not installed: skipping');
  process.exit(77);
}

const [senderDir, fixtures] = process.argv.slice(2);
const P = require(path.resolve(senderDir, 'protocol.js'));
const failures = [];
function check(cond, msg) {
  if (!cond) failures.push(msg);
}
const url = (query) => 'file://' + path.resolve(senderDir, 'index.html') + (query || '');

async function open(browser, query, init) {
  const page = await browser.newPage({ viewport: { width: 390, height: 844 } });
  const errors = [];
  page.on('pageerror', (e) => errors.push(String(e)));
  page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
  if (init) await page.addInitScript(init);
  await page.goto(url(query));
  return { page, errors };
}

async function connect(page) {
  await page.click('#connect');
  await page.waitForFunction(() => /Connected/.test(document.querySelector('#device-status').textContent));
}

async function sendFile(page, file) {
  await page.click('#tab-routes');
  await page.setInputFiles('#file', path.join(fixtures, file));
  await page.waitForSelector('#preview:not([hidden])');
  await page.click('#send');
  await page.waitForSelector('#result:not([hidden])', { timeout: 15000 });
  return page.$eval('#result', (e) => e.textContent);
}

(async () => {
  const browser = await playwright.chromium.launch();

  // A good send with the fake device.
  {
    const { page, errors } = await open(browser, '?fake=1');
    check(await page.$eval('#send', (e) => e.disabled), 'send disabled before connecting');
    check(await page.$eval('#panel-rides', (e) => !e.hidden), 'Rides is the first tab');
    check(await page.$eval('#panel-routes', (e) => e.hidden), 'Routes hidden at first');
    await connect(page);
    // Tabs share one connection: switching does not ask for the device again.
    await page.click('#tab-device');
    check(await page.$eval('#panel-device', (e) => !e.hidden), 'Device tab shows its panel');
    await page.click('#tab-rides');
    await page.click('#tab-routes');
    check(await page.$eval('#panel-routes', (e) => !e.hidden), 'Routes tab shows its panel');
    check(await page.$eval('#tab-routes', (e) => e.getAttribute('aria-selected')) === 'true', 'Routes tab selected');
    check(/Connected/.test(await page.$eval('#device-status', (e) => e.textContent)), 'still connected after switching tabs');
    check(await page.evaluate(() => window.__fakeRequests) === 1, 'one device request for all tabs');
    await page.setInputFiles('#file', path.join(fixtures, 'nav_route_cues.tcx'));
    await page.waitForSelector('#preview:not([hidden])');
    const name = await page.$eval('#route-name', (e) => e.textContent);
    check(name === 'ComputerHog test route', 'preview name: ' + name);
    const dist = await page.$eval('#stat-distance', (e) => e.textContent);
    check(dist === '21.0 km', 'preview distance: ' + dist);
    const turns = await page.$eval('#stat-turns', (e) => e.textContent);
    check(turns === '8', 'turns from the file: ' + turns);
    await page.click('#send');
    await page.waitForSelector('#result:not([hidden])', { timeout: 15000 });
    const result = await page.$eval('#result', (e) => e.textContent);
    check(/^Saved as ComputerHog_test_route\.tcx/.test(result), 'result: ' + result);
    const progress = await page.$eval('#progress', (e) => e.getAttribute('aria-valuenow'));
    check(progress === '100', 'progress at the end: ' + progress);

    // The fake device received exactly what protocol.js makes for this file.
    const got = await page.evaluate(() => window.__fakeFrames.map((f) => [f.ch, Array.from(f.bytes)]));
    const bytes = new Uint8Array(fs.readFileSync(path.join(fixtures, 'nav_route_cues.tcx')));
    const want = [[0, P.startFrame({ size: bytes.length, crc: P.crc32(bytes), format: 'tcx', name: 'ComputerHog test route' })]]
      .concat(P.dataFrames(bytes, 180).map((f) => [1, f]))
      .concat([[0, P.endFrame()]])
      .map(([ch, f]) => [ch, Array.from(f)]);
    check(JSON.stringify(got) === JSON.stringify(want), 'frames differ from protocol.js: ' + got.length + ' vs ' + want.length);

    // GPX and FIT previews read the same route; sending the same name again keeps both.
    for (const [file, fmt] of [['nav_route.gpx', 'gpx'], ['nav_route.fit', 'fit']]) {
      await page.setInputFiles('#file', path.join(fixtures, file));
      await page.waitForFunction((f) => document.querySelector('#file-status').textContent.includes(f), file);
      const d = await page.$eval('#stat-distance', (e) => e.textContent);
      check(d === '21.0 km', fmt + ' distance: ' + d);
    }
    await page.click('#send');
    await page.waitForFunction(() => /Saved as/.test(document.querySelector('#result').textContent) &&
                               /-2|\.fit/.test(document.querySelector('#result').textContent));
    // Units switch to miles.
    await page.click('#units-mi');
    const mi = await page.$eval('#stat-distance', (e) => e.textContent);
    check(mi === '13.0 mi', 'miles: ' + mi);
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // The device refuses the file.
  {
    const { page, errors } = await open(browser, '?fake=1&fail=5');
    await connect(page);
    const result = await sendFile(page, 'nav_route.gpx');
    check(/^This file is not a route/.test(result), 'error 5 result: ' + result);
    check(await page.$eval('#result', (e) => e.classList.contains('error')), 'error styled as an error');
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // The device fails part way, between acknowledgements (storage full): said at once.
  {
    const { page, errors } = await open(browser, '?fake=1&faildata=6');
    await connect(page);
    await page.click('#tab-routes');
    await page.setInputFiles('#file', path.join(fixtures, 'nav_route.gpx'));
    await page.waitForSelector('#preview:not([hidden])');
    const t0 = Date.now();
    await page.click('#send');
    await page.waitForSelector('#result:not([hidden])', { timeout: 15000 });
    const result = await page.$eval('#result', (e) => e.textContent);
    check(/storage is full/.test(result), 'mid-transfer error result: ' + result);
    check(Date.now() - t0 < 4000, 'mid-transfer error took ' + (Date.now() - t0) + ' ms');
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // A file that is not a route at all is caught before sending.
  {
    const { page } = await open(browser, '?fake=1');
    await page.click('#tab-routes');
    await page.setInputFiles('#file', { name: 'photo.gpx', mimeType: 'image/jpeg', buffer: Buffer.from([0xff, 0xd8, 0xff, 0xe0, 1, 2, 3]) });
    await page.waitForFunction(() => /not a route/.test(document.querySelector('#file-status').textContent));
    check(await page.$eval('#preview', (e) => e.hidden), 'no preview for a bad file');
    await page.close();
  }

  // No Web Bluetooth (Safari, Chrome on iPhone): the page says what to use instead.
  {
    const { page } = await open(browser, '', () => {
      Object.defineProperty(Navigator.prototype, 'bluetooth', { get: () => undefined, configurable: true });
    });
    const note = await page.$eval('#no-bluetooth', (e) => (e.hidden ? '' : e.textContent));
    check(/Bluefy/.test(note), 'no-bluetooth note: ' + note);
    check(await page.$eval('#connect', (e) => e.disabled), 'connect disabled without Bluetooth');
    await page.close();
  }

  await browser.close();
  if (failures.length) {
    console.error(failures.join('\n'));
    process.exit(1);
  }
  console.log('phone page ok');
})().catch((e) => { console.error(e); process.exit(1); });
