// Writes the README picture of the phone page's Routes tab: node screenshot.cjs <out.png>
// Uses the fake device (?fake=1) and the test route, after a finished send.
const path = require('path');
const { chromium } = require('playwright');

(async () => {
  const out = process.argv[2];
  if (!out) { console.error('usage: node screenshot.cjs <out.png>'); process.exit(2); }
  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 390, height: 1020 }, deviceScaleFactor: 2 });
  await page.goto('file://' + path.join(__dirname, 'index.html') + '?fake=1');
  await page.click('#connect');
  await page.waitForFunction(() => /Connected/.test(document.querySelector('#device-status').textContent));
  await page.click('#tab-routes');
  await page.setInputFiles('#file', path.join(__dirname, '..', '..', 'tests', 'fixtures', 'nav_route_cues.tcx'));
  await page.waitForSelector('#preview:not([hidden])');
  await page.click('#send');
  await page.waitForSelector('#result:not([hidden])');
  await page.evaluate(() => document.fonts.ready);
  await page.screenshot({ path: out, fullPage: true });
  await browser.close();
})();
