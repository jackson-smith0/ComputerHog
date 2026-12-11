// Writes the README picture of the page editor: node screenshot.cjs <out.png>
// Needs Playwright (preinstalled in the dev container, or `npm i playwright`).
const path = require('path');
const { chromium } = require('playwright');

(async () => {
  const out = process.argv[2];
  if (!out) { console.error('usage: node screenshot.cjs <out.png>'); process.exit(2); }
  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 1200, height: 860 } });
  await page.goto('file://' + path.join(__dirname, 'index.html'));
  await page.evaluate(() => document.fonts.ready);
  await page.screenshot({ path: out });
  await browser.close();
})();
