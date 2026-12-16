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
  check(JSON.stringify(names) === JSON.stringify(['RIDE', 'MAP', 'POWER', 'CLIMB', 'TIME']), 'default pages: ' + names);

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
  await page.click('.page-item:nth-child(3) .page-visible');
  await page.click('#add-page');
  await page.click('.add-kind[data-kind="data"]');
  const count = await page.$$eval('.page-item', (els) => els.length);
  check(count === 6, 'pages after add: ' + count);
  await page.fill('.page-item:nth-child(6) .page-name', 'climbing day');
  const renamed = await page.$eval('.page-item:nth-child(6) .page-name', (e) => e.value);
  check(renamed === 'CLIMBING DAY', 'names are upper case: ' + renamed);

  // Add a map page: its preview draws a sample map above two fields, and only the map layouts
  // are offered.
  await page.click('#add-page');
  await page.click('.add-kind[data-kind="map"]');
  check(await page.$$eval('.page-item', (els) => els.length) === 7, 'pages after adding a map');
  check(await page.$('#preview .route-view[data-kind="map"]') !== null, 'map preview drawn');
  await checkCells('map_2');
  const offered = await page.$$eval('.layout-option', (els) => els.map((e) => e.dataset.layout));
  check(JSON.stringify(offered) === JSON.stringify(['map_2', 'map_4']), 'layouts offered for a map page: ' + offered);
  await page.click('#preview rect.cell[data-slot="0"]');
  await page.click('.field-option[data-field="speed"]');
  await page.click('#preview rect.cell[data-slot="1"]');
  await page.click('.field-option[data-field="turn_distance"]');
  const mapLabels = await page.$$eval('#preview text.label', (els) => els.map((e) => e.textContent));
  check(JSON.stringify(mapLabels) === JSON.stringify(['SPEED', 'TURN']), 'map labels: ' + mapLabels);
  // The map with four fields: a shorter map over two rows; back to two keeps the first two.
  await page.click('.layout-option[data-layout="map_4"]');
  await checkCells('map_4');
  await page.click('.layout-option[data-layout="map_2"]');
  await checkCells('map_2');

  // The theme toggle repaints the preview.
  await page.click('#theme-dark');
  await page.click('.page-item:nth-child(1)');
  const bg = await page.$eval('#preview rect.cell', (e) => e.getAttribute('fill'));
  check(bg === cat.themes.dark.bg, 'dark cell fill: ' + bg);

  // Save downloads pages.json.
  const [download] = await Promise.all([page.waitForEvent('download'), page.click('#save')]);
  check(download.suggestedFilename() === 'pages.json', 'download name: ' + download.suggestedFilename());
  await download.saveAs(outFile);
  const saved = JSON.parse(fs.readFileSync(outFile, 'utf8'));
  check(saved.version === 1, 'version ' + saved.version);
  check(saved.pages.length === 7, 'saved pages ' + saved.pages.length);
  check(saved.pages[0].kind === undefined, 'data pages are written without a kind');
  check(saved.pages[6].kind === 'map' && saved.pages[6].layout === 'map_2', 'saved map page ' + JSON.stringify(saved.pages[6]));
  check(JSON.stringify(saved.pages[6].fields) === JSON.stringify(['speed', 'turn_distance']),
        'saved map fields ' + saved.pages[6].fields);
  check(saved.pages[0].layout === 'grid_4', 'saved layout ' + saved.pages[0].layout);
  check(JSON.stringify(saved.pages[0].fields) === JSON.stringify(['cadence', 'power_3s', 'heart_rate', 'distance']),
        'saved fields ' + saved.pages[0].fields);
  check(saved.pages[2].visible === false, 'POWER hidden');
  check(saved.pages[5].name === 'CLIMBING DAY', 'saved name ' + saved.pages[5].name);

  // Load reads a file back in.
  await page.setInputFiles('#load-file', outFile);
  await page.waitForFunction(() => document.querySelectorAll('.page-item').length === 7);

  // A file with a climb page (and a page whose kind does not match its layout) loads.
  const climbFile = path.join(outDir, 'climb_pages.json');
  fs.writeFileSync(climbFile, JSON.stringify({ version: 1, pages: [
    { name: 'RIDE', layout: 'full', fields: ['speed'] },
    { name: 'HILL', kind: 'climb', layout: 'climb_2', fields: ['climb_remaining', 'grade'] },
    { name: 'BAD', kind: 'map', layout: 'full', fields: ['speed'] },
  ] }));
  await page.setInputFiles('#load-file', climbFile);
  await page.waitForFunction(() => document.querySelectorAll('.page-item').length === 2);
  await page.click('.page-item:nth-child(2)');
  check(await page.$('#preview .route-view[data-kind="climb"]') !== null, 'climb preview drawn');
  const note = await page.$eval('#notice', (e) => e.textContent);
  check(/BAD/.test(note), 'mismatched page reported: ' + note);

  // Zone colours set on the unit ride along: loaded, then saved as they were.
  const stylesFile = path.join(outDir, 'styles_pages.json');
  fs.writeFileSync(stylesFile, JSON.stringify({ version: 1, pages: [
    { name: 'HR', layout: 'grid_4', fields: ['heart_rate', 'power_3s', 'speed', 'cadence'],
      zone_styles: ['fill', 'number', 'off', 'off'] },
    { name: 'PLAIN', layout: 'full', fields: ['speed'] },
  ] }));
  await page.setInputFiles('#load-file', stylesFile);
  await page.waitForFunction(() => document.querySelectorAll('.page-item').length === 2);
  const [dl2] = await Promise.all([page.waitForEvent('download'), page.click('#save')]);
  const styled = JSON.parse(fs.readFileSync(await dl2.path(), 'utf8'));
  check(JSON.stringify(styled.pages[0].zone_styles) === JSON.stringify(['fill', 'number', 'off', 'off']),
        'zone styles kept: ' + JSON.stringify(styled.pages[0]));
  check(styled.pages[1].zone_styles === undefined, 'no zone styles written for an untouched page');
  await page.setInputFiles('#load-file', outFile);
  await page.waitForFunction(() => document.querySelectorAll('.page-item').length === 7);

  await page.screenshot({ path: outFile.replace(/\.json$/, '.png') });
  check(errors.length === 0, 'browser errors: ' + errors.join(' | '));

  // Send to device: the same JSON as Save goes to the (fake) device as pages.json.
  {
    const sendPage = await browser.newPage({ acceptDownloads: true, viewport: { width: 1200, height: 900 } });
    const sendErrors = [];
    sendPage.on('pageerror', (e) => sendErrors.push(String(e)));
    await sendPage.goto('file://' + path.resolve(editorDir, 'index.html') + '?fake=1');
    await sendPage.waitForSelector('#preview rect.cell');
    await sendPage.setInputFiles('#load-file', outFile);
    await sendPage.waitForFunction(() => document.querySelectorAll('.page-item').length === 7);
    const [dl] = await Promise.all([sendPage.waitForEvent('download'), sendPage.click('#save')]);
    const savedText = fs.readFileSync(await dl.path(), 'utf8');
    await sendPage.click('#send-device');
    await sendPage.waitForFunction(() => /Sent to the device/.test(document.querySelector('#notice').textContent), null, { timeout: 15000 });
    const sent = await sendPage.evaluate(() => {
      const frames = window.__fakeFrames;
      const at = frames.findIndex((x) => x.ch === 0 && x.bytes[0] === 0x01);
      const out = [];
      for (const x of frames.slice(at + 1)) { if (x.ch === 0) break; out.push(...x.bytes.subarray(2)); }
      return { format: frames[at].bytes[9], text: new TextDecoder().decode(Uint8Array.from(out)) };
    });
    check(sent.format === 4, 'sent as pages.json (format 4): ' + sent.format);
    check(sent.text === savedText, 'sent JSON equals saved JSON');
    check(sendErrors.length === 0, 'browser errors (send): ' + sendErrors.join(' | '));
    await sendPage.close();
  }
  await browser.close();

  // The simulator reads the saved file without complaint: 5 visible pages x 2 themes.
  const run = spawnSync(sim, ['--pages', outFile, '--headless', '--at', '900', '--out', path.join(outDir, 'screens')],
                        { encoding: 'utf8' });
  check(run.status === 0, 'hog_sim exit ' + run.status);
  check(!/pages\.json/.test(run.stderr), 'hog_sim reported problems: ' + run.stderr);
  const pngs = fs.existsSync(path.join(outDir, 'screens')) ? fs.readdirSync(path.join(outDir, 'screens')) : [];
  check(pngs.length === 10, 'simulator screenshots: ' + pngs.length);

  if (failures.length) {
    console.error(failures.join('\n'));
    process.exit(1);
  }
  console.log('page editor ok');
})().catch((e) => { console.error(e); process.exit(1); });
