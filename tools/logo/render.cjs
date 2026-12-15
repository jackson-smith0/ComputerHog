// Renders an SVG to a transparent PNG of the given size with the preinstalled Chromium.
// Usage: node render.cjs in.svg out.png size
const { chromium } = require('playwright');
const fs = require('fs');
(async () => {
  const [src, out, size] = process.argv.slice(2);
  const svg = fs.readFileSync(src, 'utf8').replace('<svg ', `<svg width="${size}" height="${size}" `);
  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: +size, height: +size }, deviceScaleFactor: 1 });
  await page.setContent(`<html><body style="margin:0;background:transparent">${svg}</body></html>`);
  await page.locator('svg').screenshot({ path: out, omitBackground: true });
  await browser.close();
})();
