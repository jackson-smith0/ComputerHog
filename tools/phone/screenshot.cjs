// Writes the README pictures of the phone page, one per tab: node screenshot.cjs <out dir>
// phone-rides.png: two rides synced to the fake Strava; phone-routes.png: after sending the
// test route file; phone-device.png: the settings form; phone-rwgps.png: Ride with GPS routes. Uses ?fake=1 and ?fake_strava=1.
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');

const STRAVA = { relay: 'https://relay.fake', client_id: '999', access_token: 'A1', refresh_token: 'R1',
  expires_at: 4102444800, athlete: 'Sam' };

(async () => {
  const dir = process.argv[2];
  if (!dir) { console.error('usage: node screenshot.cjs <out dir>'); process.exit(2); }
  fs.mkdirSync(dir, { recursive: true });
  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 390, height: 844 }, deviceScaleFactor: 2 });
  await page.addInitScript((s) => {
    if (sessionStorage.getItem('shot')) return;
    sessionStorage.setItem('shot', '1');
    localStorage.setItem('hog.strava', JSON.stringify(s));
  }, STRAVA);
  await page.goto('file://' + path.join(__dirname, 'index.html') + '?fake=1&fake_strava=1');
  await page.click('#connect');
  await page.waitForFunction(() => {
    const s = [...document.querySelectorAll('#rides-list .ride-status')].map((e) => e.textContent);
    return s.length === 2 && s.every((t) => t === 'On Strava');
  });
  await page.evaluate(() => document.fonts.ready);
  const shot = (name) => page.screenshot({ path: path.join(dir, name), fullPage: true });
  await shot('phone-rides.png');

  await page.click('#tab-routes');
  await page.click('#src-file');
  await page.setInputFiles('#file', path.join(__dirname, '..', '..', 'tests', 'fixtures', 'nav_route_cues.tcx'));
  await page.waitForSelector('#preview:not([hidden])');
  await page.click('#send');
  await page.waitForSelector('#result:not([hidden])');
  await shot('phone-routes.png');

  await page.click('#tab-device');
  await page.waitForSelector('#settings-send:not([disabled])');
  await shot('phone-device.png');

  // Ride with GPS, signed in to the fake relay, on its own page.
  const rw = await browser.newPage({ viewport: { width: 390, height: 844 }, deviceScaleFactor: 2 });
  await rw.addInitScript(() => {
    if (sessionStorage.getItem('rwshot')) return;
    sessionStorage.setItem('rwshot', '1');
    localStorage.setItem('hog.rwgps', JSON.stringify({ relay: 'https://rwrelay.fake', client_id: 'rw1', redirect_uri: 'x', token: 'RWTOKEN', user_name: 'Sam' }));
    localStorage.setItem('hog-units', 'km');
  });
  await rw.goto('file://' + path.join(__dirname, 'index.html') + '?fake=1&fake_rwgps=1');
  await rw.click('#connect');
  await rw.click('#tab-routes');
  await rw.click('#src-rwgps');
  await rw.waitForFunction(() => document.querySelectorAll('#rw-list li').length === 20);
  await rw.waitForTimeout(500);
  await rw.evaluate(() => { for (const li of [...document.querySelectorAll('#rw-list li')].slice(5)) li.remove(); document.querySelector('#rw-more').hidden = false; });
  await rw.evaluate(() => document.fonts.ready);
  await rw.screenshot({ path: path.join(dir, 'phone-rwgps.png'), fullPage: true });
  await browser.close();
})();
