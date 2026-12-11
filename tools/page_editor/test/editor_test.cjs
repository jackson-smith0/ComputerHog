// Drives the page editor in Chromium the way a rider would, saves pages.json, then checks the
// simulator accepts that file and shows its visible pages.
// Usage: node editor_test.cjs <tools/page_editor dir> <out dir> <hog_sim>
// Exits 77 (skipped) when Playwright is not installed.
const fs = require('fs');
const { spawnSync } = require('child_process');
const path = require('path');

let playwright;
try {
  playwright = require('playwright');
} catch (e) {
  console.log('playwright not installed: skipping');
  process.exit(77);
}

const [editorDir, outDir, sim] = process.argv.slice(2);
fs.rmSync(outDir, { recursive: true, force: true });
fs.mkdirSync(outDir, { recursive: true });
const outFile = path.join(outDir, 'pages.json');
const failures = [];
function check(cond, msg) {
  if (!cond) failures.push(msg);
}

(async () => {
  const browser = await playwright.chromium.launch();
  const page = await browser.newPage({ acceptDownloads: true, viewport: { width: 1200, height: 900 } });
  const errors = [];
  page.on('pageerror', (e) => errors.push(String(e)));
  page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
  await page.goto('file://' + path.resolve(editorDir, 'index.html'));
  await page.waitForSelector('#preview rect.cell');
  const cat = await page.evaluate(() => window.HOG_CATALOG);

  // Default pages are listed and the first is shown.
  const names = await page.$$eval('.page-item .page-name', (els) => els.map((e) => e.value));
  check(JSON.stringify(names) === JSON.stringify(['RIDE', 'POWER', 'CLIMB', 'TIME']), 'default pages: ' + names);

  // Preview cells match the catalogue exactly (preview is drawn at 2x).
  async function checkCells(layoutKey) {
    const t = cat.templates.find((x) => x.key === layoutKey);
    const boxes = await page.$$eval('#preview rect.cell', (els) => {
      const svg = document.querySelector('#preview').getBoundingClientRect();
      return els.map((e) => { const r = e.getBoundingClientRect(); return [r.x - svg.x, r.y - svg.y, r.width, r.height]; });
    });
    check(boxes.length === t.slots, layoutKey + ': ' + boxes.length + ' cells, expected ' + t.slots);
    t.cells.forEach((c, i) => {
      const want = [c.x * 2, (c.y + cat.screen.status_h) * 2, c.w * 2, c.h * 2];
      const got = boxes[i] || [];
      check(want.every((v, k) => Math.abs(v - got[k]) < 0.5), layoutKey + ' cell ' + i + ': ' + got + ' vs ' + want);
    });
  }
  await checkCells('hero_6');

  // Switch RIDE to the 4-field grid: the first four fields are kept.
  await page.click('.layout-option[data-layout="grid_4"]');
  await checkCells('grid_4');
  const labels = await page.$$eval('#preview text.label', (els) => els.map((e) => e.textContent));
  check(JSON.stringify(labels) === JSON.stringify(['SPEED', 'PWR 3S', 'HR', 'DIST']), 'grid_4 labels: ' + labels);

  // Put cadence in the first slot.
  await page.click('#preview rect.cell[data-slot="0"]');
  await page.click('.field-option[data-field="cadence"]');
  const first = await page.$eval('#preview text.label', (e) => e.textContent);
  check(first === 'CAD', 'first label after picking cadence: ' + first);

  // Hide POWER, add a page, rename it.
  await page.click('.page-item:nth-child(2) .page-visible');
  await page.click('#add-page');
  const count = await page.$$eval('.page-item', (els) => els.length);
  check(count === 5, 'pages after add: ' + count);
  await page.fill('.page-item:nth-child(5) .page-name', 'climbing day');
  const renamed = await page.$eval('.page-item:nth-child(5) .page-name', (e) => e.value);
  check(renamed === 'CLIMBING DAY', 'names are upper case: ' + renamed);

  // The theme toggle repaints the preview.
  await page.click('#theme-dark');
  const bg = await page.$eval('#preview rect.cell', (e) => e.getAttribute('fill'));
  check(bg === cat.themes.dark.bg, 'dark cell fill: ' + bg);

  // Save downloads pages.json.
  const [download] = await Promise.all([page.waitForEvent('download'), page.click('#save')]);
  check(download.suggestedFilename() === 'pages.json', 'download name: ' + download.suggestedFilename());
  await download.saveAs(outFile);
  const saved = JSON.parse(fs.readFileSync(outFile, 'utf8'));
  check(saved.version === 1, 'version ' + saved.version);
  check(saved.pages.length === 5, 'saved pages ' + saved.pages.length);
  check(saved.pages[0].layout === 'grid_4', 'saved layout ' + saved.pages[0].layout);
  check(JSON.stringify(saved.pages[0].fields) === JSON.stringify(['cadence', 'power_3s', 'heart_rate', 'distance']),
        'saved fields ' + saved.pages[0].fields);
  check(saved.pages[1].visible === false, 'POWER hidden');
  check(saved.pages[4].name === 'CLIMBING DAY', 'saved name ' + saved.pages[4].name);

  // Load reads a file back in.
  await page.setInputFiles('#load-file', outFile);
  await page.waitForFunction(() => document.querySelectorAll('.page-item').length === 5);

  await page.screenshot({ path: outFile.replace(/\.json$/, '.png') });
  check(errors.length === 0, 'browser errors: ' + errors.join(' | '));
  await browser.close();

  // The simulator reads the saved file without complaint: 4 visible pages x 2 themes.
  const run = spawnSync(sim, ['--pages', outFile, '--headless', '--at', '900', '--out', path.join(outDir, 'screens')],
                        { encoding: 'utf8' });
  check(run.status === 0, 'hog_sim exit ' + run.status);
  check(!/pages\.json/.test(run.stderr), 'hog_sim reported problems: ' + run.stderr);
  const pngs = fs.existsSync(path.join(outDir, 'screens')) ? fs.readdirSync(path.join(outDir, 'screens')) : [];
  check(pngs.length === 8, 'simulator screenshots: ' + pngs.length);

  if (failures.length) {
    console.error(failures.join('\n'));
    process.exit(1);
  }
  console.log('page editor ok');
})().catch((e) => { console.error(e); process.exit(1); });
