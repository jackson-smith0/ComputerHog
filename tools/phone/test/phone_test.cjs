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
// The page is served from a local web server, as GitHub Pages serves it, not opened as a file:
// Chrome sometimes gives a file:// page fresh storage when it navigates back to itself (as the
// pretend Strava sign-in does at once), which made the sign-in tests flaky.
const http = require('http');
const TYPES = { '.html': 'text/html', '.js': 'text/javascript', '.cjs': 'text/javascript', '.css': 'text/css', '.png': 'image/png', '.svg': 'image/svg+xml', '.json': 'application/json' };
const root = path.resolve(senderDir);
const server = http.createServer((req, res) => {
  const file = path.join(root, decodeURIComponent(new URL(req.url, 'http://x').pathname));
  if (!file.startsWith(root + path.sep) || !fs.existsSync(file) || !fs.statSync(file).isFile()) {
    res.writeHead(404);
    res.end();
    return;
  }
  res.writeHead(200, { 'Content-Type': TYPES[path.extname(file)] || 'application/octet-stream' });
  fs.createReadStream(file).pipe(res);
});
let base = '';
const url = (query) => base + '/index.html' + (query || '');

async function open(browser, query, init, arg) {
  const page = await browser.newPage({ viewport: { width: 390, height: 844 } });
  const errors = [];
  page.on('pageerror', (e) => errors.push(String(e)));
  page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
  if (init) await page.addInitScript(init, arg);
  await page.goto(url(query));
  return { page, errors };
}

async function connect(page) {
  await page.click('#connect');
  await page.waitForFunction(() => /Connected/.test(document.querySelector('#device-status').textContent));
}

async function sendFile(page, file) {
  await page.click('#tab-routes');
  await page.click('#src-file');
  await page.setInputFiles('#file', path.join(fixtures, file));
  await page.waitForSelector('#preview:not([hidden])');
  await page.click('#send');
  await page.waitForSelector('#result:not([hidden])', { timeout: 15000 });
  return page.$eval('#result', (e) => e.textContent);
}

(async () => {
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  base = 'http://127.0.0.1:' + server.address().port;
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
    await page.click('#src-file');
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
    // The Rides tab lists rides on connecting; the route send starts at START.
    const all = await page.evaluate(() => window.__fakeFrames.map((f) => [f.ch, Array.from(f.bytes)]));
    const got = all.slice(all.findIndex(([ch, b]) => ch === 0 && b[0] === 0x01));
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
    let result2 = await sendFile(page, 'nav_route.fit');
    check(/^Saved as ComputerHog_test_route\.fit\./.test(result2), 'fit result: ' + result2);
    result2 = await sendFile(page, 'nav_route.fit');  // the same name and format again
    check(/^Saved as ComputerHog_test_route-2\.fit\./.test(result2), 'second fit result: ' + result2);
    // Units switch to miles.
    await page.click('#units-mi');
    const mi = await page.$eval('#stat-distance', (e) => e.textContent);
    check(mi === '13.0 mi', 'miles: ' + mi);
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // The phone's screen is kept on while a route goes across, and let go once it is saved.
  {
    const { page, errors } = await open(browser, '?fake=1', () => {
      window.__wake = { taken: 0, released: 0, held: 0 };
      const fake = {
        request: async (type) => {
          window.__wake.taken += 1;
          window.__wake.held += 1;
          const lock = new EventTarget();
          lock.type = type;
          lock.release = async () => {
            window.__wake.released += 1;
            window.__wake.held -= 1;
            lock.dispatchEvent(new Event('release'));
          };
          return lock;
        },
      };
      Object.defineProperty(navigator, 'wakeLock', { value: fake, configurable: true });
    });
    await connect(page);
    await page.waitForFunction(() => window.__wake.held === 0);  // the ride list read on connecting
    const before = await page.evaluate(() => window.__wake.taken);
    const result = await sendFile(page, 'nav_route_cues.tcx');
    check(/^Saved as /.test(result), 'wake lock send result: ' + result);
    const w = await page.evaluate(() => window.__wake);
    check(w.taken > before, 'screen wake lock taken for the send');
    check(w.held === 0, 'screen wake lock let go after the send: ' + JSON.stringify(w));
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
    await page.click('#src-file');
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

  // An end write that fails leaves no wait behind to swallow the next send's device error.
  {
    const { page, errors } = await open(browser, '?fake=1&throwend=1&faildata=6&faildataon=2');
    await connect(page);
    // First send: the radio drops the end write. Second: the device fails part way.
    const first = await sendFile(page, 'nav_flat_noele.gpx');
    check(/^Sending failed/.test(first), 'first result: ' + first);
    const t0 = Date.now();
    const second = await sendFile(page, 'nav_route.gpx');
    check(/storage is full/.test(second), 'second send error result: ' + second);
    check(Date.now() - t0 < 4000, 'second send error took ' + (Date.now() - t0) + ' ms');
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // Reconnect closes the old connection and keeps one notification listener.
  {
    const { page, errors } = await open(browser, '?fake=1');
    await connect(page);
    await page.click('#connect');
    await page.waitForFunction(() => window.__fakeDisconnects === 1);
    await page.waitForTimeout(50);
    const status = await page.$eval('#device-status', (e) => e.textContent);
    check(/Connected/.test(status), 'status after reconnect: ' + status);
    check(await page.evaluate(() => window.__fakeListeners()) === 1, 'listeners after reconnect');
    const result = await sendFile(page, 'nav_flat_noele.gpx');
    check(/^Saved as Flat_no_elevation\.gpx\./.test(result), 'send after reconnect: ' + result);
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // A file that is not a route at all is caught before sending.
  {
    const { page } = await open(browser, '?fake=1');
    await page.click('#tab-routes');
    await page.click('#src-file');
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

  // ---- Rides tab: sync on open and upload to Strava ----

  const CONNECTED = { relay: 'https://relay.fake', client_id: '999', access_token: 'A1', refresh_token: 'R1', expires_at: 4102444800 };
  // Init script: the device was paired before, and Strava is set up as given (or not at all).
  const remember = (s) => {
    if (sessionStorage.getItem('hog.test.init')) return;  // only on the first load, not after Strava redirects
    sessionStorage.setItem('hog.test.init', '1');
    localStorage.setItem('hog.device', 'fake-computerhog');
    if (s) localStorage.setItem('hog.strava', JSON.stringify(s));
  };
  const rideStatus = (page) => page.$$eval('#rides-list li', (lis) => lis.map((li) => [li.dataset.name, li.querySelector('.ride-status').textContent]));
  const markFrames = (page) => page.evaluate(() => window.__fakeFrames.filter((f) => f.ch === 0 && f.bytes[0] === 6)
    .map((f) => new TextDecoder().decode(f.bytes.subarray(2))));
  const waitStatuses = (page, re, n) => page.waitForFunction(([src, count]) => {
    const r = new RegExp(src);
    const s = [...document.querySelectorAll('#rides-list .ride-status')].map((e) => e.textContent);
    return s.length === count && s.every((t) => r.test(t));
  }, [re.source, n], { timeout: 15000 });

  // Opening the page syncs two new rides with no taps.
  {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=1', remember, CONNECTED);
    await waitStatuses(page, /On Strava/, 2);
    const uploads = await page.evaluate(() => window.__fakeUploads);
    const rides = await page.evaluate(() => Object.fromEntries(Object.entries(window.__fakeRides).map(([k, v]) => [k, Array.from(v)])));
    check(uploads.length === 2, 'two uploads: ' + uploads.length);
    for (const u of uploads) {
      check(u.type === 'fit.gz', 'upload type ' + u.type);
      check(JSON.stringify(u.bytes) === JSON.stringify(rides[u.name]), 'uploaded bytes match the ride ' + u.name);
    }
    const marks = await markFrames(page);
    check(marks.length === 2 && marks.includes('2026-12-11-073000.fit') && marks.includes('2026-12-10-073000.fit'), 'both rides marked: ' + marks);
    check(!(await page.evaluate(() => window.__fakeRequests)), 'no device picker needed');
    const links = await page.$$eval('#rides-list a.view', (as) => as.map((a) => a.href));
    check(links.length === 2 && links.every((h) => /^https:\/\/www\.strava\.com\/activities\/900\d$/.test(h)), 'view links: ' + links);
    const first = await page.$eval('#rides-list li', (li) => li.textContent);
    check(/42\.2 km/.test(first) && /1:30:00/.test(first), 'ride row shows distance and time: ' + first);
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // A ride already synced is not uploaded again.
  {
    const { page } = await open(browser, '?fake=1&fake_strava=1&synced=1', remember, CONNECTED);
    await waitStatuses(page, /On Strava|Synced/, 2);
    await page.waitForTimeout(200);
    const uploads = await page.evaluate(() => window.__fakeUploads.map((u) => u.name));
    check(JSON.stringify(uploads) === '["2026-12-11-073000.fit"]', 'only the new ride uploaded: ' + uploads);
    await page.close();
  }

  // Strava says duplicate: counted as synced, linked to the existing activity.
  {
    const { page } = await open(browser, '?fake=1&fake_strava=duplicate&rides=1', remember, CONNECTED);
    await waitStatuses(page, /On Strava/, 1);
    const link = await page.$eval('#rides-list a.view', (a) => a.href);
    check(link === 'https://www.strava.com/activities/4242', 'duplicate link: ' + link);
    check((await markFrames(page)).length === 1, 'duplicate marked synced');
    await page.close();
  }

  // Strava refuses the file: the ride stays unsynced with a Retry button.
  {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=error&rides=1', remember, CONNECTED);
    await waitStatuses(page, /Time information is missing/, 1);
    check(await page.$('#rides-list button.retry') !== null, 'retry button shown');
    check((await markFrames(page)).length === 0, 'failed ride not marked');
    await page.click('#rides-list button.retry');
    await page.waitForFunction(() => window.__fakeUploads.length === 2);
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // The link drops part way through copying the first of three rides: after reconnecting, all
  // three upload with no Retry taps.
  {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=1&rides=3&dropget=1', remember, CONNECTED);
    await page.waitForFunction(() => /Disconnected|Not connected/.test(document.querySelector('#device-status').textContent));
    await page.waitForTimeout(200);
    check((await markFrames(page)).length === 0, 'nothing marked before reconnecting');
    await connect(page);
    await waitStatuses(page, /On Strava/, 3);
    check((await markFrames(page)).length === 3, 'all three marked after reconnecting');
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // An expired sign-in is renewed before uploading.
  {
    const { page } = await open(browser, '?fake=1&fake_strava=1&rides=1', remember, { ...CONNECTED, access_token: 'OLD', expires_at: 1000 });
    await waitStatuses(page, /On Strava/, 1);
    check(await page.evaluate(() => window.__fakeRefreshes) === 1, 'renewed once');
    check(await page.evaluate(() => window.__fakeUploads[0].token) === 'A2', 'uploaded with the new token');
    await page.close();
  }

  // Renewal refused: asks to connect Strava again, uploads and marks nothing.
  {
    const { page } = await open(browser, '?fake=1&fake_strava=refreshfail&rides=1', remember, { ...CONNECTED, access_token: 'OLD', expires_at: 1000 });
    await page.waitForSelector('#strava-connect:not([hidden])', { timeout: 15000 });
    const msg = await page.$eval('#strava-status', (e) => e.textContent);
    check(/Connect Strava again/.test(msg), 'reconnect message: ' + msg);
    check(await page.evaluate(() => window.__fakeUploads.length) === 0, 'nothing uploaded');
    check((await markFrames(page)).length === 0, 'nothing marked');
    await page.close();
  }

  // Strava answers 401 to a token whose expiry has not passed (a wrong phone clock, or a token
  // ended early): the page renews once and uploads, and the rider stays connected.
  {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=revoke&rides=1', remember, CONNECTED);
    await waitStatuses(page, /On Strava/, 1);
    check(await page.evaluate(() => window.__fakeRefreshes) === 1, 'renewed once after the 401');
    check(await page.evaluate(() => window.__fakeUploads.map((u) => u.token).join()) === 'A2', 'uploaded with the renewed token');
    check(await page.evaluate(() => HogStrava.connected()), 'still connected to Strava');
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // Renewals asked for at the same time are one renewal: Strava would refuse the second one's
  // refresh token and sign the rider out. Within one page, and across two tabs.
  {
    const { page } = await open(browser, '?fake=1&fake_strava=1&rides=0', remember, { ...CONNECTED, access_token: 'OLD', expires_at: 1000 });
    const tokens = await page.evaluate(() => Promise.all([HogStrava.token(), HogStrava.token(), HogStrava.token()]));
    check(tokens.join() === 'A2,A2,A2', 'one token for all: ' + tokens);
    check(await page.evaluate(() => window.__fakeRefreshes) === 1, 'renewed once');
    check(await page.evaluate(() => HogStrava.connected()), 'still connected after parallel renewals');
    await page.close();

    const ctx = await browser.newContext();
    const tabs = [];
    for (let i = 0; i < 2; i++) {
      const tab = await ctx.newPage();
      await tab.addInitScript((s) => {
        localStorage.setItem('hog.device', 'fake-computerhog');
        if (!localStorage.getItem('hog.strava.seeded')) {
          localStorage.setItem('hog.strava.seeded', '1');
          localStorage.setItem('hog.strava', JSON.stringify(s));
        }
      }, { ...CONNECTED, access_token: 'OLD', expires_at: 1000 });
      await tab.goto(url('?fake=1&fake_strava=1&rides=0&refreshms=300'));
      tabs.push(tab);
    }
    await Promise.all(tabs.map((t) => t.evaluate(() => HogStrava.token())));
    const renewals = (await Promise.all(tabs.map((t) => t.evaluate(() => window.__fakeRefreshes)))).reduce((a, b) => a + b, 0);
    check(renewals === 1, 'one renewal across two tabs: ' + renewals);
    check(await tabs[1].evaluate(() => HogStrava.connected()), 'still connected after two tabs renewed');
    await ctx.close();
  }

  // Retry while the same ride is already being synced again does not upload it twice.
  {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=errorthenslow&rides=1', remember, CONNECTED);
    await page.waitForSelector('#rides-list button.retry', { timeout: 15000 });
    await page.click('#rides-list button.retry');
    await page.waitForFunction(() => window.__fakeUploads.length === 2);
    await page.waitForSelector('#rides-refresh:not([hidden])');
    await page.click('#rides-refresh');
    await page.waitForFunction(() => window.__fakeLists >= 2);
    await page.waitForTimeout(400);
    check(await page.evaluate(() => window.__fakeUploads.length) === 2, 'not uploaded a third time');
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // Strava has the ride but marking it on the device fails: Retry only marks it.
  {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=1&rides=1&failmark=1', remember, CONNECTED);
    await page.waitForSelector('#rides-list button.retry', { timeout: 15000 });
    check(await page.evaluate(() => window.__fakeUploads.length) === 1, 'uploaded once');
    await page.click('#rides-list button.retry');
    await waitStatuses(page, /On Strava/, 1);
    check(await page.evaluate(() => window.__fakeUploads.length) === 1, 'not uploaded again for the mark');
    check((await markFrames(page)).length === 2, 'mark sent again');
    const link = await page.$eval('#rides-list a.view', (a) => a.href);
    check(/\/activities\/9001$/.test(link), 'link to the first upload: ' + link);
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // The device is still reading older rides: the page lists again until it has them all.
  {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=1&rides=3&pending=2', remember, CONNECTED);
    await waitStatuses(page, /On Strava/, 3);
    check((await markFrames(page)).length === 3, 'all three marked');
    check(await page.evaluate(() => window.__fakeLists) === 3, 'listed until nothing was pending: ' + await page.evaluate(() => window.__fakeLists));
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // The device never gets further with the rides it has not read: the page stops listing.
  {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=1&rides=3&pending=2&stuck=1', remember, CONNECTED);
    await page.waitForFunction(() => /could not read 2 rides/.test(document.querySelector('#rides-summary').textContent), null, { timeout: 15000 });
    await page.waitForTimeout(300);
    const lists = await page.evaluate(() => window.__fakeLists);
    check(lists === 2, 'listed twice, then stopped: ' + lists);
    check(await page.$eval('#rides-refresh', (e) => !e.hidden), 'Refresh offered');
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // More rides waiting than the device lists at once: the rest are listed and uploaded after.
  {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=1&rides=8&listmax=5', remember, CONNECTED);
    await page.waitForFunction(() => /Every ride is on Strava/.test(document.querySelector('#rides-summary').textContent), null, { timeout: 30000 });
    check((await markFrames(page)).length === 8, 'all eight marked: ' + (await markFrames(page)).length);
    const summaryText = await page.$eval('#rides-summary', (e) => e.textContent);
    check(/3 older rides are on Strava and not shown/.test(summaryText), 'summary: ' + summaryText);
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // The same, but every upload fails: the page stops after one list and says rides are left out.
  {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=error&rides=8&listmax=5', remember, CONNECTED);
    await page.waitForFunction(() => document.querySelectorAll('#rides-list button.retry').length === 5, null, { timeout: 15000 });
    await page.waitForSelector('#rides-refresh:not([hidden])');
    const summaryText = await page.$eval('#rides-summary', (e) => e.textContent);
    check(/8 rides to upload\. 3 of them are not shown yet\./.test(summaryText), 'summary: ' + summaryText);
    check(!/on Strava and not shown/.test(summaryText), 'rides left out are not called on Strava: ' + summaryText);
    check(await page.evaluate(() => window.__fakeLists) === 1, 'listed once');
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // A relay call that never answers: the ride gets Retry, and the renewal lock is let go.
  for (const [mode, strava] of [['hang', { ...CONNECTED, access_token: 'OLD', expires_at: 1000 }], ['hangupload', CONNECTED]]) {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=' + mode + '&rides=1&relaytimeout=300', remember, strava);
    await page.waitForSelector('#rides-list button.retry', { timeout: 15000 });
    const s = await rideStatus(page);
    check(/did not answer in time/.test(s[0][1]), mode + ': status ' + s[0][1]);
    await page.waitForSelector('#rides-refresh:not([hidden])');
    check(await page.evaluate(() => HogStrava.connected()), mode + ': still connected');
    const held = await page.evaluate(async () => (await navigator.locks.query()).held.length);
    check(held === 0, mode + ': renewal lock let go: ' + held);
    check(errors.length === 0, mode + ': browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // The relay's own Strava settings are refused: the rider is not signed out.
  {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=relayfault&rides=1', remember, { ...CONNECTED, access_token: 'OLD', expires_at: 1000 });
    await page.waitForSelector('#rides-list button.retry', { timeout: 15000 });
    const s = await rideStatus(page);
    check(/STRAVA_CLIENT_SECRET/.test(s[0][1]), 'relay fault shown: ' + s[0][1]);
    check(await page.evaluate(() => HogStrava.connected()), 'refresh token kept');
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // An older sign-in sent late by another tab does not replace a newer one.
  {
    const ctx = await browser.newContext();
    const a = await ctx.newPage();
    const b = await ctx.newPage();
    await a.goto(url('?fake_strava=1'));
    await b.goto(url('?fake_strava=1'));
    await b.evaluate((s) => localStorage.setItem('hog.strava', JSON.stringify(s)), { ...CONNECTED, refresh_token: 'R5', access_token: 'A5', expires_at: 2000000000 });
    await a.evaluate((s) => new BroadcastChannel('hog.strava').postMessage(s), { ...CONNECTED, refresh_token: 'R3', access_token: 'A3', expires_at: 1900000000 });
    await b.waitForTimeout(300);
    const kept = await b.evaluate(() => JSON.parse(localStorage.getItem('hog.strava')).refresh_token);
    check(kept === 'R5', 'newer sign-in kept: ' + kept);
    await a.evaluate((s) => new BroadcastChannel('hog.strava').postMessage(s), { ...CONNECTED, refresh_token: 'R6', access_token: 'A6', expires_at: 2100000000 });
    await b.waitForFunction(() => JSON.parse(localStorage.getItem('hog.strava')).refresh_token === 'R6');
    await ctx.close();
  }

  // The simulator's address (with its token) is not sent to Strava, and comes back after. The page
  // leaves for Strava itself (location.href), as when the rider taps Connect Strava.
  {
    const bridge = 'ws://127.0.0.1:9/?t=SECRETTOKEN';
    const { page } = await open(browser, '?fake_strava=1&bridge=' + encodeURIComponent(bridge), remember, { relay: 'https://relay.fake', client_id: '999' });
    const [redirect, kept] = await page.evaluate(() => {
      let got = null;
      window.__hogFakeAuthorize = (q) => {
        got = q.get('redirect_uri');
        const back = new URL(got);
        back.searchParams.set('code', 'X');
        back.searchParams.set('state', q.get('state'));
        back.searchParams.set('scope', 'activity:write');
        return back.toString();
      };
      const to = HogStrava.connectUrl();
      setTimeout(() => { location.href = to; }, 0);
      return [got, JSON.parse(sessionStorage.getItem('hog.bridge')).bridge];
    });
    check(redirect && !/bridge|SECRETTOKEN/.test(redirect), 'redirect without the bridge: ' + redirect);
    check(kept === bridge, 'kept for the sign-in: ' + kept);
    const signedIn = await page.waitForFunction(() => /Connected to Strava/.test(document.querySelector('#strava-status').textContent), null, { timeout: 15000 }).then(() => true, () => false);
    check(signedIn, 'connected after the sign-in: ' + await page.$eval('#strava-status', (e) => e.textContent));
    const back = new URL(page.url());
    check(back.searchParams.get('bridge') === bridge, 'bridge back in the address: ' + page.url());
    check(!back.searchParams.has('code'), 'code removed: ' + page.url());
    check(await page.evaluate(() => sessionStorage.getItem('hog.bridge')) === null, 'kept address removed once used');
    await page.close();
  }

  // Closing the page while Strava is still processing marks nothing.
  {
    const { page } = await open(browser, '?fake=1&fake_strava=slow&rides=1', remember, CONNECTED);
    await page.waitForFunction(() => window.__fakeUploads.length === 1);
    await page.waitForTimeout(300);
    check((await markFrames(page)).length === 0, 'not marked before Strava answers');
    const s = await rideStatus(page);
    check(/Strava is processing/.test(s[0][1]), 'processing status: ' + s[0][1]);
    await page.close();
  }

  // Without Strava: rides are listed, nothing is marked, Download FIT gives the ride's bytes.
  {
    const { page, errors } = await open(browser, '?fake=1', remember, null);
    await waitStatuses(page, /Not uploaded/, 2);
    check((await markFrames(page)).length === 0, 'nothing marked without Strava');
    check(await page.$eval('#strava-setup-form', (e) => !e.hidden), 'Strava setup offered');
    const [download] = await Promise.all([page.waitForEvent('download'), page.click('#rides-list li:first-child button.download')]);
    check(download.suggestedFilename() === '2026-12-11-073000.fit', 'download name ' + download.suggestedFilename());
    const got = fs.readFileSync(await download.path());
    const want = await page.evaluate(() => Array.from(window.__fakeRides['2026-12-11-073000.fit']));
    check(Buffer.compare(got, Buffer.from(want)) === 0, 'downloaded bytes match the ride');
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // Setting up Strava from the page: relay address, Connect, back from Strava, then sync.
  {
    const { page, errors } = await open(browser, '?fake=1&fake_strava=1', remember, null);
    await page.fill('#relay-url', 'https://relay.fake');
    await page.click('#strava-save');
    await page.waitForSelector('#strava-connect:not([hidden])');
    await page.click('#strava-connect');
    const connectedOk = await page.waitForFunction(() => /Connected to Strava/.test(document.querySelector('#strava-status').textContent), null, { timeout: 15000 }).then(() => true, () => false);
    check(connectedOk, 'connected after the sign-in: ' + await page.$eval('#strava-status', (e) => e.textContent) + ' at ' + page.url() + ' errors ' + errors.join(' | '));
    check(!/code=/.test(page.url()), 'code removed from the address: ' + page.url());
    await waitStatuses(page, /On Strava/, 2);
    await page.click('#strava-disconnect');
    check(await page.$eval('#strava-connect', (e) => !e.hidden), 'Connect shown after disconnecting');
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // ---- Device tab: settings and pages ----

  // Bytes of the file sent with START format `fmt` (3 settings, 4 pages), from the fake's record.
  const sentFile = (page, fmt) => page.evaluate((f) => {
    const frames = window.__fakeFrames;
    const at = frames.map((x) => x.ch === 0 && x.bytes[0] === 0x01 && x.bytes[9] === f).lastIndexOf(true);
    if (at < 0) return null;
    const out = [];
    for (const x of frames.slice(at + 1)) {
      if (x.ch === 0) break;
      out.push(...x.bytes.subarray(2));
    }
    return new TextDecoder().decode(Uint8Array.from(out));
  }, fmt);

  const settingsLoaded = (page) => page.waitForSelector('#settings-send:not([disabled])', { timeout: 15000 });
  {
    const { page, errors } = await open(browser, '?fake=1');
    await page.click('#tab-device');
    check(await page.$eval('#settings-send', (e) => e.disabled), 'send settings disabled before the device is read');
    await connect(page);
    await settingsLoaded(page);
    await page.selectOption('#set-units', 'imperial');
    await page.selectOption('#set-theme', 'dark');
    await page.selectOption('#set-utc', '-300');
    await page.fill('#set-ftp', '280');
    await page.fill('#set-maxhr', '184');
    await page.fill('#set-wheel', '2096');
    await page.fill('#set-autopause-kmh', '4');
    await page.uncheck('#set-autopause');
    check(await page.$eval('#set-autopause-kmh', (e) => e.disabled), 'speed greyed out without auto-pause');
    await page.click('#settings-send');
    await page.waitForFunction(() => /Saved on the device/.test(document.querySelector('#settings-result').textContent), null, { timeout: 15000 });
    const sent = JSON.parse(await sentFile(page, 3));
    const want = { version: 1, units: 'imperial', theme: 'dark', utc_offset_min: -300, ftp_w: 280, max_hr: 184,
      hr_zones_pct: [60, 70, 80, 90], power_zones_pct: [55, 75, 90, 105, 120, 150], wheel_mm: 2096, auto_pause: false, auto_pause_kmh: 4 };
    check(JSON.stringify(sent) === JSON.stringify(want), 'settings sent: ' + JSON.stringify(sent));
    check(fs.existsSync(path.join(fixtures, '..', '..', 'core')), 'repo layout');

    // A value out of range is caught on the phone and nothing is sent.
    const before = await page.evaluate(() => window.__fakeFrames.length);
    await page.fill('#set-ftp', '20');
    await page.click('#settings-send');
    const msg = await page.$eval('#settings-result', (e) => e.textContent);
    check(/FTP/.test(msg) && /50 to 600/.test(msg), 'range message: ' + msg);
    check(await page.evaluate(() => window.__fakeFrames.length) === before, 'nothing sent for a bad value');

    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // The form shows what the device holds, and sending changes only what the form shows: zones and
  // keys the form doesn't know stay as they were on the device.
  {
    const { page, errors } = await open(browser, '?fake=1&devsettings=1');
    await connect(page);
    await page.click('#tab-device');
    await settingsLoaded(page);
    check(await page.$eval('#set-ftp', (e) => e.value) === '300', 'FTP read from the device');
    check(await page.$eval('#set-units', (e) => e.value) === 'imperial', 'units read from the device');
    check(await page.$eval('#set-autopause', (e) => e.checked) === false, 'auto-pause read from the device');
    await page.selectOption('#set-utc', '60');
    await page.click('#settings-send');
    await page.waitForFunction(() => /Saved on the device/.test(document.querySelector('#settings-result').textContent), null, { timeout: 15000 });
    const sent = JSON.parse(await sentFile(page, 3));
    check(sent.utc_offset_min === 60 && sent.ftp_w === 300 && sent.units === 'imperial' && sent.auto_pause === false,
      'changed only the time zone: ' + JSON.stringify(sent));
    check(JSON.stringify(sent.hr_zones_pct) === '[50,65,80,92]', 'zones kept: ' + JSON.stringify(sent.hr_zones_pct));
    check(sent.future_key === 'kept', 'unknown key kept: ' + JSON.stringify(sent));
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // The device refuses the settings: its reason is shown.
  {
    const { page } = await open(browser, '?fake=1&fail=9');
    await connect(page);
    await page.click('#tab-device');
    await settingsLoaded(page);
    await page.click('#settings-send');
    await page.waitForFunction(() => /errors in that file/.test(document.querySelector('#settings-result').textContent), null, { timeout: 15000 });
    check(await page.$eval('#settings-result', (e) => e.classList.contains('error')), 'refusal styled as an error');
    await page.close();
  }

  // The device's own reason for refusing the file is shown.
  {
    const { page } = await open(browser, '?fake=1&fail=9&failmsg=' + encodeURIComponent('max_hr: 300 is outside 100 to 230, using 190'));
    await connect(page);
    await page.click('#tab-device');
    await settingsLoaded(page);
    await page.click('#settings-send');
    await page.waitForFunction(() => /max_hr: 300 is outside 100 to 230/.test(document.querySelector('#settings-result').textContent), null, { timeout: 15000 });
    await page.close();
  }

  // Values the device ignores are not sent back to be refused: zones that don't rise are left
  // out (the device keeps using its defaults) and an unknown unit shows as the default.
  {
    const { page, errors } = await open(browser, '?fake=1&devsettings=bad');
    await connect(page);
    await page.click('#tab-device');
    await settingsLoaded(page);
    check(await page.$eval('#set-units', (e) => e.value) === 'metric', 'unknown unit shown as the default');
    await page.click('#settings-send');
    await page.waitForFunction(() => /Saved on the device/.test(document.querySelector('#settings-result').textContent), null, { timeout: 15000 });
    const sent = JSON.parse(await sentFile(page, 3));
    check(!('hr_zones_pct' in sent), 'bad zones left out: ' + JSON.stringify(sent));
    check(JSON.stringify(sent.power_zones_pct) === '[55,75,90,105,120,150]', 'good zones kept: ' + JSON.stringify(sent));
    check(sent.units === 'metric' && sent.ftp_w === 300 && sent.version === 1, 'the rest as read: ' + JSON.stringify(sent));
    check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
    await page.close();
  }

  // Send a pages.json made with the page editor.
  {
    const { page } = await open(browser, '?fake=1');
    await connect(page);
    await page.click('#tab-device');
    const pages = '{"version":1,"pages":[{"name":"A","layout":"full","visible":true,"fields":["speed"]}]}\n';
    await page.setInputFiles('#pages-file', { name: 'pages.json', mimeType: 'application/json', buffer: Buffer.from(pages) });
    await page.click('#pages-send');
    await page.waitForFunction(() => /Saved on the device/.test(document.querySelector('#pages-result').textContent), null, { timeout: 15000 });
    check(await sentFile(page, 4) === pages, 'pages.json sent as is');
    await page.close();
  }

  // Ride with GPS: set up the relay, sign in, list, search, pinned, pick, send, paste a link,
  // sign out.
  const rwSignIn = async (page) => {
    await page.click('#tab-routes');
    check(await page.$eval('#src-rwgps', (e) => e.getAttribute('aria-pressed')) === 'true', 'Ride with GPS is the first source');
    await page.fill('#rw-relay-url', 'https://rwrelay.fake/');
    await page.click('#rw-save');
    await page.waitForSelector('#rw-connect:not([hidden])');
    await page.click('#rw-connect');
    await page.waitForSelector('#rw-list li', { timeout: 15000 });
  };
  {
    const { page, errors } = await open(browser, '?fake=1&fake_rwgps=1');
    await connect(page);
    await rwSignIn(page);
    check(!/code=/.test(page.url()), 'code removed from the address: ' + page.url());
    check(await page.$eval('#panel-routes', (e) => !e.hidden), 'back on the Routes tab after signing in');
    const who = await page.$eval('#rw-who', (e) => e.textContent);
    check(/Signed in as Jackson/.test(who) && /45 routes/.test(who), 'who: ' + who);
    check(await page.$$eval('#rw-list li', (l) => l.length) === 20, 'first page of 20');
    check(!(await page.$eval('#rw-more', (e) => e.hidden)), 'show more offered');
    await page.click('#rw-more');
    await page.waitForFunction(() => document.querySelectorAll('#rw-list li').length === 40);
    await page.click('#rw-more');
    await page.waitForFunction(() => document.querySelectorAll('#rw-list li').length === 45);
    check(await page.$eval('#rw-more', (e) => e.hidden), 'no more after the last page');
    await page.fill('#rw-search', 'blue');
    await page.waitForFunction(() => document.querySelectorAll('#rw-list li').length === 1);
    check(await page.$eval('#rw-list .n', (e) => e.textContent) === 'Blue Hills climbs', 'search finds the route');
    await page.fill('#rw-search', 'nothing like this');
    await page.waitForFunction(() => /No routes match/.test(document.querySelector('#rw-list-status').textContent));
    await page.fill('#rw-search', '');
    await page.waitForFunction(() => document.querySelectorAll('#rw-list li').length === 20);
    await page.click('#rw-pinned');
    await page.waitForFunction(() => document.querySelectorAll('#rw-list li').length === 2);
    check(await page.$eval('#rw-search', (e) => e.hidden), 'no search box for pinned routes');
    await page.click('#rw-list li:first-child button');
    await page.waitForSelector('#preview:not([hidden])');
    check(await page.$eval('#route-name', (e) => e.textContent) === 'Blue Hills climbs', 'preview of the picked route');
    check(await page.$eval('#stat-turns', (e) => e.textContent) === '2', 'cues from Ride with GPS counted');
    check(/Turn cues from Ride with GPS/.test(await page.$eval('#rw-route-note', (e) => e.textContent)), 'cue note');
    await page.click('#send');
    await page.waitForSelector('#result:not([hidden])', { timeout: 15000 });
    const result = await page.$eval('#result', (e) => e.textContent);
    check(/^Saved as Blue_Hills_climbs\.tcx/.test(result), 'rwgps send result: ' + result);
    const reads = await page.evaluate(() => window.__fakeRwReads);
    check(reads.includes('routes/1001.tcx'), 'downloaded as TCX: ' + reads.join(' '));
    await page.click('#rw-back');
    await page.waitForSelector('#rw-list li');
    check(/Sent/.test(await page.$eval('#rw-list li:first-child', (e) => e.textContent)), 'sent route marked');
    // A shared private link.
    await page.fill('#rw-link', 'https://ridewithgps.com/routes/777?privacy_code=abc');
    await page.click('#rw-open');
    await page.waitForSelector('#preview:not([hidden])');
    check(await page.$eval('#route-name', (e) => e.textContent) === 'Shared secret loop', 'pasted private link opens');
    await page.click('#rw-back');
    await page.fill('#rw-link', 'https://example.com/routes/5');
    await page.click('#rw-open');
    check(/Paste a link like/.test(await page.$eval('#rw-link-status', (e) => e.textContent)), 'bad link explained');
    await page.fill('#rw-link', 'ridewithgps.com/routes/5');
    await page.click('#rw-open');
    await page.waitForFunction(() => /no such route/.test(document.querySelector('#rw-route-status').textContent));
    await page.click('#rw-back');
    // The file source keeps its own route and Send follows the source shown.
    await page.click('#src-file');
    check(await page.$eval('#send', (e) => e.disabled), 'no file picked yet, so nothing to send');
    await page.click('#src-rwgps');
    // The sign-in handed to the bike computer for its own sync.
    await page.click('#rw-unit');
    await page.waitForSelector('#rw-unit-status:not([hidden])');
    check(/^Sent/.test(await page.$eval('#rw-unit-status', (e) => e.textContent)), 'sign-in sent to the unit');
    const handed = JSON.parse(await page.evaluate(() => window.__fakeRwgpsJson));
    check(handed.relay === 'https://rwrelay.fake' && handed.token === 'RWTOKEN' && handed.oauth === true &&
          handed.user_name === 'Jackson', 'rwgps.json for the unit: ' + JSON.stringify(handed));
    await page.click('#rw-signout');
    await page.waitForSelector('#rw-connect:not([hidden])');
    check((await page.evaluate(() => window.__fakeRwRevoked)).join() === 'RWTOKEN', 'token revoked on sign out');
    check(errors.length === 0, 'rwgps errors: ' + errors.join('; '));
    await page.close();
  }
  // A Ride with GPS sign-in that ended, and one the rider refused. A Strava answer is not taken for
  // a Ride with GPS one.
  {
    const { page } = await open(browser, '?fake=1&fake_rwgps=expired');
    await page.click('#tab-routes');
    await page.fill('#rw-relay-url', 'https://rwrelay.fake');
    await page.click('#rw-save');
    await page.waitForSelector('#rw-connect:not([hidden])');
    await page.click('#rw-connect');
    await page.waitForFunction(() => /signed you out/.test(document.querySelector('#rw-status').textContent), null, { timeout: 15000 });
    check(!(await page.$eval('#rw-connect', (e) => e.hidden)), 'connect offered again');
    await page.close();
  }
  {
    const { page } = await open(browser, '?fake=1&fake_rwgps=denied');
    await page.click('#tab-routes');
    await page.fill('#rw-relay-url', 'https://rwrelay.fake');
    await page.click('#rw-save');
    await page.waitForSelector('#rw-connect:not([hidden])');
    await page.click('#rw-connect');
    await page.waitForFunction(() => /not allowed/.test(document.querySelector('#rw-status').textContent), null, { timeout: 15000 });
    await page.close();
  }
  {
    const { page } = await open(browser, '?fake=1&fake_rwgps=1&code=STRAVACODE&state=xyz&scope=activity:write',
      () => localStorage.setItem('hog.rwgps.pending', String(Date.now())));
    await page.waitForTimeout(300);
    check(await page.evaluate(() => !window.HogRwgps.pendingReturn() && !window.HogRwgps.connected()), 'a Strava answer is left to Strava');
    await page.close();
  }

  // Pairing: an unpaired bike computer asks for its code; a wrong one says how many tries are
  // left, the right one connects, and the next visit goes straight through.
  {
    const { page, errors } = await open(browser, '?fake=1&unpaired=1');
    await page.click('#connect');
    await page.waitForSelector('#pair-card:not([hidden])');
    check(/Found ComputerHog/.test(await page.textContent('#device-status')), 'found, not connected');
    check(await page.$eval('nav.tabs', (e) => e.hidden), 'tabs hidden while pairing');
    check(await page.$eval('#panel-rides', (e) => e.hidden), 'rides hidden while pairing');
    check((await page.textContent('#connect')).trim() === 'Cancel', 'the button cancels pairing');
    await page.fill('#pair-form .code6 input >> nth=0', '111111');  // a pasted code fills every box
    await page.waitForFunction(() => /2 tries left/.test(document.querySelector('#device-status').textContent));
    check(await page.$eval('#pair-steps', (e) => e.hidden), 'steps make room for the retry hint');
    for (const [i, d] of Array.from('482913').entries()) await page.fill('#pair-form .code6 input >> nth=' + i, d);
    await page.waitForFunction(() => /Connected/.test(document.querySelector('#device-status').textContent));
    check(await page.$eval('#pair-card', (e) => e.hidden), 'pair card gone once paired');
    check(await page.$eval('#panel-rides', (e) => !e.hidden), 'rides back once paired');
    await page.waitForFunction(() => window.__fakeLists > 0);
    const frames = await page.evaluate(() => window.__fakeFrames.filter((f) => f.ch === 0).map((f) => Array.from(f.bytes)));
    check(frames[0][0] === 0x09 && frames[0][1] === 16, 'HELLO first, with a 16 byte key');
    const pair = frames.filter((f) => f[0] === 0x0a);
    check(pair.length === 2 && pair[1].slice(5, 21).join() === frames[0].slice(2).join(), 'PAIR carries the same key as HELLO');
    const key = await page.evaluate(() => localStorage.getItem('hog.pairKey'));
    check(/^[0-9a-f]{32}$/.test(key), 'key kept: ' + key);
    check(!errors.length, 'pairing page errors: ' + errors.join('; '));
    await page.close();
  }
  {
    const { page } = await open(browser, '?fake=1&unpaired=1');
    await page.click('#connect');
    await page.waitForSelector('#pair-card:not([hidden])');
    await page.click('#connect');  // Cancel
    await page.waitForFunction(() => document.querySelector('#device-status').textContent === 'Not connected');
    check(await page.$eval('#pair-card', (e) => e.hidden), 'cancel hides the pair card');
    check(await page.$eval('#panel-rides', (e) => !e.hidden), 'cancel shows the tabs again');
    check((await page.textContent('#connect')).trim() === 'Connect', 'cancel leaves Connect');
    await page.close();
  }

  await browser.close();
  server.close();
  if (failures.length) {
    console.error(failures.join('\n'));
    process.exit(1);
  }
  console.log('phone page ok');
})().catch((e) => { console.error(e); process.exit(1); });
