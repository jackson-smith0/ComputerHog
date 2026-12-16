// ComputerHog page editor. Draws pages exactly as the device does, using only the numbers in
// catalog.js (generated from the firmware's C++ layout code), and reads and writes pages.json.
(function () {
  'use strict';

  const C = window.HOG_CATALOG;
  const SVG = 'http://www.w3.org/2000/svg';
  const fieldByKey = new Map(C.fields.map((f, i) => [f.key, Object.assign({ index: i }, f)]));
  const templateByKey = new Map(C.templates.map((t) => [t.key, t]));
  // Used to fill new slots, skipping fields already on the page.
  const PREFERRED = ['speed', 'power_3s', 'heart_rate', 'distance', 'moving_time', 'avg_speed',
                     'ascent', 'cadence', 'grade', 'avg_power', 'normalized_power', 'altitude'];
  // Page kinds: a data page holds only fields; route pages draw a route view above two fields.
  const KINDS = {
    data: { name: 'Data page', short: 'Data', page: 'PAGE', fields: [] },
    map: { name: 'Map', short: 'Map', page: 'MAP', fields: ['speed', 'dist_remaining'] },
    elevation: { name: 'Elevation', short: 'Elevation', page: 'ELEVATION', fields: ['dist_remaining', 'ascent_remaining'] },
    climb: { name: 'Climb', short: 'Climb', page: 'CLIMB', fields: ['climb_remaining', 'climb_ascent_left'] },
  };
  const kindOf = (page) => page.kind || 'data';
  const templatesFor = (kind) => C.templates.filter((t) => t.kind === kind);

  const state = {
    pages: clonePages(C.defaults),
    selected: 0,
    theme: 'light',
    pickingSlot: null,
  };

  const $ = (id) => document.getElementById(id);

  function clonePages(pages) {
    return pages.map((p) => ({ name: p.name, kind: p.kind || 'data', layout: p.layout, visible: p.visible !== false, fields: p.fields.slice(), styles: stylesOf(p) }));
  }

  // Zone colours per field, as the unit stores them ("zone_styles"). This page doesn't edit them
  // (the unit does), but keeps them; "auto" is the field's default, set again when a field changes.
  function stylesOf(p) {
    const n = p.fields.length;
    const s = Array.isArray(p.zone_styles) ? p.zone_styles : p.styles;
    if (!Array.isArray(s) || s.length !== n || s.some((x) => !['auto', 'off', 'bar', 'number', 'fill', 'gauge'].includes(x))) return new Array(n).fill('auto');
    return s.slice();
  }

  function el(tag, attrs, parent) {
    const node = tag.startsWith('svg:') ? document.createElementNS(SVG, tag.slice(4)) : document.createElement(tag);
    for (const [k, v] of Object.entries(attrs || {})) {
      if (k === 'text') node.textContent = v;
      else node.setAttribute(k, v);
    }
    if (parent) parent.appendChild(node);
    return node;
  }

  function cleanName(name) {
    return String(name || '').toUpperCase().slice(0, C.max_name_chars);
  }

  function fillFields(fields, count) {
    const out = fields.slice(0, count);
    for (const key of PREFERRED.concat(C.fields.map((f) => f.key))) {
      if (out.length >= count) break;
      if (!out.includes(key)) out.push(key);
    }
    return out;
  }

  function notice(text) {
    const n = $('notice');
    n.textContent = text || '';
    n.hidden = !text;
  }

  function checkVisible() {
    if (!state.pages.some((p) => p.visible)) {
      notice('Every page is hidden. The device would fall back to its default pages, so show at least one.');
    } else if ($('notice').dataset.kind === 'visible') {
      notice('');
    }
    $('notice').dataset.kind = state.pages.some((p) => p.visible) ? '' : 'visible';
  }

  // ---------- page list ----------

  function renderPageList() {
    const list = $('page-list');
    list.textContent = '';
    state.pages.forEach((page, i) => {
      const item = el('li', { class: 'page-item' + (i === state.selected ? ' selected' : '') + (page.visible ? '' : ' hidden-page') }, list);
      item.addEventListener('click', () => select(i));

      const name = el('input', { class: 'page-name', maxlength: String(C.max_name_chars), 'aria-label': 'Page name' }, item);
      name.value = page.name;
      name.addEventListener('input', () => {
        const pos = name.selectionStart;
        name.value = cleanName(name.value);
        name.setSelectionRange(pos, pos);
        page.name = name.value;
      });
      name.addEventListener('blur', () => {
        if (!page.name) { page.name = 'PAGE ' + (i + 1); name.value = page.name; }
      });

      const show = el('label', { class: 'page-show' }, item);
      const tools = el('div', { class: 'page-tools' }, item);
      const up = el('button', { type: 'button', title: 'Move up', 'aria-label': 'Move up', text: '↑' }, tools);
      up.disabled = i === 0;
      up.addEventListener('click', (e) => { e.stopPropagation(); move(i, -1); });
      const down = el('button', { type: 'button', title: 'Move down', 'aria-label': 'Move down', text: '↓' }, tools);
      down.disabled = i === state.pages.length - 1;
      down.addEventListener('click', (e) => { e.stopPropagation(); move(i, 1); });
      const dup = el('button', { type: 'button', title: 'Duplicate', text: 'Copy' }, tools);
      dup.disabled = state.pages.length >= C.max_pages;
      dup.addEventListener('click', (e) => { e.stopPropagation(); duplicate(i); });
      const del = el('button', { type: 'button', title: 'Delete', text: 'Delete' }, tools);
      del.disabled = state.pages.length <= 1;
      del.addEventListener('click', (e) => { e.stopPropagation(); remove(i); });

      const box = el('input', { type: 'checkbox', class: 'page-visible' }, show);
      box.checked = page.visible;
      box.addEventListener('click', (e) => e.stopPropagation());
      box.addEventListener('change', () => {
        page.visible = box.checked;
        renderAll();
        checkVisible();
      });
      const t = templateByKey.get(page.layout);
      const kind = kindOf(page) === 'data' ? '' : KINDS[kindOf(page)].short + ' \u00b7 ';
      el('span', { text: 'Show \u00b7 ' + kind + t.slots + (t.slots === 1 ? ' field' : ' fields') }, show);
    });
    $('add-page').disabled = state.pages.length >= C.max_pages;
    if ($('add-page').disabled) $('add-menu').hidden = true;
  }

  function select(i) {
    if (i === state.selected) return;
    state.selected = i;
    renderAll();
  }

  function move(i, delta) {
    const j = i + delta;
    const [page] = state.pages.splice(i, 1);
    state.pages.splice(j, 0, page);
    state.selected = j;
    renderAll();
  }

  function duplicate(i) {
    const copy = clonePages([state.pages[i]])[0];
    copy.name = cleanName(copy.name + ' 2');
    state.pages.splice(i + 1, 0, copy);
    state.selected = i + 1;
    renderAll();
  }

  function remove(i) {
    state.pages.splice(i, 1);
    state.selected = Math.min(state.selected, state.pages.length - 1);
    renderAll();
    checkVisible();
  }

  function addPage(kind) {
    $('add-menu').hidden = true;
    if (state.pages.length >= C.max_pages) return;
    const layout = kind === 'data' ? 'hero_4' : templatesFor(kind)[0].key;
    const name = kind === 'data' ? 'PAGE ' + (state.pages.length + 1) : KINDS[kind].page;
    state.pages.push({
      name,
      kind,
      layout,
      visible: true,
      fields: fillFields(KINDS[kind].fields, templateByKey.get(layout).slots),
    });
    state.pages[state.pages.length - 1].styles = new Array(templateByKey.get(layout).slots).fill('auto');
    state.selected = state.pages.length - 1;
    renderAll();
  }

  // ---------- preview ----------

  function drawStatusBar(svg, theme) {
    const visible = state.pages.filter((p) => p.visible);
    const current = state.pages[state.selected];
    el('svg:text', {
      x: C.text.clock_x, y: C.text.clock_baseline, fill: theme.text,
      'font-family': 'HogText', 'font-size': C.text.clock_size, text: '07:15',
    }, svg);
    const dot = 6, gap = 4;
    const total = visible.length * dot + (visible.length - 1) * gap;
    visible.forEach((p, i) => {
      const active = p === current;
      el('svg:circle', {
        cx: (C.screen.w - total) / 2 + i * (dot + gap) + dot / 2, cy: C.screen.status_h / 2, r: dot / 2,
        fill: active ? theme.text : theme.text_muted, 'fill-opacity': active ? 1 : 0.5,
      }, svg);
    });
    // GPS and Bluetooth marks, in the accent colour as with a fix and sensors connected.
    el('svg:path', { d: 'M 203 4 L 212 14 L 207.5 13 L 205.5 17 Z', fill: theme.accent }, svg);
    el('svg:path', {
      d: 'M 219 6.5 L 225 12.5 L 222 15.5 L 222 3.5 L 225 6.5 L 219 12.5',
      fill: 'none', stroke: theme.accent, 'stroke-width': 1.5, 'stroke-linejoin': 'round',
    }, svg);
  }

  // A fixed sample drawing for route pages, in the device's colours and proportions.
  function drawRouteView(svg, kind, theme, top, layout) {
    // The view fills the page above the layout's fields.
    const w = C.screen.w, h = Math.min(...templateByKey.get(layout).cells.map((c) => c.y)) - C.screen.gap;
    const g = el('svg:g', { class: 'route-view', 'data-kind': kind }, svg);
    el('svg:rect', { x: 0, y: top, width: w, height: h, fill: theme.bg }, g);
    const text = (x, y, size, fill, t, extra) => el('svg:text', Object.assign({
      x, y, fill, 'font-family': 'HogText', 'font-size': size, text: t,
    }, extra || {}), g);

    if (kind === 'map') {
      const sh = C.screen.map_strip_h;
      el('svg:rect', { x: 0, y: top, width: w, height: sh, fill: theme.surface }, g);
      // Right-turn arrow, as drawn by ui/cue_icon.cpp (56 px box scaled to 44 px).
      const k = 44 / 56, ox = 10, oy = top + (sh - 44) / 2;
      const P = (x, y) => (ox + x * k) + ' ' + (oy + y * k);
      el('svg:path', { d: 'M ' + P(22, 50) + ' L ' + P(22, 24) + ' L ' + P(48, 24) + ' M ' + P(38, 13) + ' L ' + P(48, 24) + ' L ' + P(38, 35),
                       fill: 'none', stroke: theme.accent, 'stroke-width': 6 * k * 1.3, 'stroke-linecap': 'round', 'stroke-linejoin': 'round' }, g);
      el('svg:text', { x: 64, y: top + sh / 2 + 16, fill: theme.text, 'font-family': 'HogNum', 'font-size': 44, text: '160' }, g);
      text(64 + 70, top + sh / 2 + 14, 18, theme.text, 'm');
      text(w - 10, top + sh / 2 + 5, 14, theme.text, 'RIGHT', { 'text-anchor': 'end' });
      const mh = h - sh, my = top + sh, cx = w / 2, cy = my + mh * 3 / 4;
      el('svg:path', { d: 'M ' + cx + ' ' + (my + mh) + ' L ' + cx + ' ' + cy, stroke: theme.text_muted, 'stroke-width': 5, 'stroke-linecap': 'round', fill: 'none' }, g);
      const turnY = cy - mh * 0.5;
      el('svg:path', { d: 'M ' + cx + ' ' + cy + ' L ' + cx + ' ' + turnY + ' L ' + (w + 10) + ' ' + turnY,
                       stroke: theme.accent, 'stroke-width': 8, 'stroke-linecap': 'round', 'stroke-linejoin': 'round', fill: 'none' }, g);
      el('svg:circle', { cx, cy: turnY, r: 6, fill: theme.bg, stroke: theme.text, 'stroke-width': 4 }, g);
      el('svg:path', { d: 'M ' + cx + ' ' + (cy - 13) + ' L ' + (cx + 10) + ' ' + (cy + 10) + ' L ' + cx + ' ' + (cy + 4) + ' L ' + (cx - 10) + ' ' + (cy + 10) + ' Z',
                       stroke: theme.text, 'stroke-width': 5, 'stroke-linejoin': 'round', fill: 'none' }, g);
      return;
    }

    // Profiles: bars two pixels wide, as ui/route_pages.cpp draws them.
    const chart = (x, y, cw, ch, heights, colorAt, marker) => {
      const lo = Math.min(...heights), range = Math.max(Math.max(...heights) - lo, 30);
      const n = heights.length;
      heights.forEach((v, i) => {
        const top2 = y + ch - Math.round((v - lo) / range * (ch - 10)) - 2;
        el('svg:rect', { x: x + Math.floor(i * cw / n), y: top2, width: Math.ceil(cw / n), height: y + ch - top2, fill: colorAt(i) }, g);
      });
      if (marker !== undefined) {
        const mx = x + (2 * marker + 1) * cw / (2 * n);
        const my = y + ch - Math.round((heights[marker] - lo) / range * (ch - 10)) - 2;
        el('svg:rect', { x: mx - 1, y, width: 2, height: ch, fill: theme.text }, g);
        el('svg:circle', { cx: mx, cy: my, r: 6, fill: theme.text, stroke: '#FFFFFF', 'stroke-width': 2 }, g);
      }
    };
    const cw = w - 16, n = Math.floor(cw / 2);
    if (kind === 'elevation') {
      text(8, top + 18, 12, theme.text_muted, 'ELEVATION', { 'letter-spacing': 1 });
      text(w - 8, top + 18, 14, theme.text, '82.4 km   1240 m', { 'text-anchor': 'end' });
      const heights = Array.from({ length: n }, (_, i) => {
        const t = i / (n - 1);
        return 200 + 380 * Math.exp(-((t - 0.3) ** 2) / 0.006) + 260 * Math.exp(-((t - 0.68) ** 2) / 0.01) + 40 * Math.sin(t * 19);
      });
      const at = Math.round(n * 0.38);
      chart(8, top + 30, cw, h - 38, heights, (i) => (i <= at ? theme.accent : theme.text_muted), at);
      return;
    }
    text(8, top + 22, 18, theme.text, 'CLIMB 1 of 3');
    text(8, top + 44, 14, theme.text_muted, '1.8 km and 96 m to the top');
    const grades = [3.5, 5, 6, 8, 9.5, 11, 7, 4.5];
    let ele = 0;
    const heights = Array.from({ length: n }, (_, i) => { ele += grades[Math.floor(i * grades.length / n)] / 10; return ele; });
    const band = (g2) => (g2 < 4 ? 0 : g2 < 7 ? 1 : g2 <= 10 ? 2 : 3);
    chart(8, top + 52, cw, h - 60, heights, (i) => C.grade_bands[band(grades[Math.floor(i * grades.length / n)])], Math.round(n * 0.45));
  }

  function renderPreview() {
    const svg = $('preview');
    svg.textContent = '';
    const theme = C.themes[state.theme];
    const page = state.pages[state.selected];
    const t = templateByKey.get(page.layout);
    const top = C.screen.status_h;

    el('svg:rect', { x: 0, y: 0, width: C.screen.w, height: C.screen.h, fill: theme.bg }, svg);
    drawStatusBar(svg, theme);
    el('svg:rect', { x: 0, y: top, width: C.screen.w, height: C.screen.h - top, fill: theme.divider }, svg);
    if (kindOf(page) !== 'data') drawRouteView(svg, kindOf(page), theme, top, page.layout);

    t.cells.forEach((cell, slot) => {
      const field = fieldByKey.get(page.fields[slot]);
      const x = cell.x, y = cell.y + top;
      const rect = el('svg:rect', { class: 'cell', 'data-slot': slot, x, y, width: cell.w, height: cell.h, fill: theme.bg }, svg);
      rect.addEventListener('click', () => openPicker(slot));
      rect.addEventListener('mouseenter', () => hover.setAttribute('visibility', 'visible'));
      rect.addEventListener('mouseleave', () => hover.setAttribute('visibility', 'hidden'));
      if (field.zone_color) {
        el('svg:rect', { x, y, width: 4, height: cell.h, fill: field.zone_color }, svg);
      }
      el('svg:text', {
        class: 'label', x: x + C.text.label_x, y: y + C.text.label_baseline, fill: theme.text_muted,
        'font-family': 'HogText', 'font-size': C.text.label_size, 'letter-spacing': 1, text: field.label,
      }, svg);
      el('svg:text', {
        class: 'unit', x: x + cell.w - C.text.unit_right, y: y + C.text.label_baseline, fill: theme.text_muted,
        'font-family': 'HogText', 'font-size': C.text.label_size, 'text-anchor': 'end', text: field.unit,
      }, svg);
      const [px, baseline] = cell.numeral[field.index];
      el('svg:text', {
        class: 'value', x: x + cell.w / 2, y: y + baseline, fill: theme.text,
        'font-family': 'HogNum', 'font-size': px, 'text-anchor': 'middle', text: field.sample,
      }, svg);
      const hover = el('svg:rect', {
        class: 'cell-hover', x: x + 1, y: y + 1, width: cell.w - 2, height: cell.h - 2,
        fill: 'none', stroke: theme.accent, 'stroke-width': 2, visibility: 'hidden',
      }, svg);
    });
    $('hidden-note').hidden = page.visible;
  }

  // ---------- layouts ----------

  function renderLayouts() {
    const list = $('layout-list');
    list.textContent = '';
    const page = state.pages[state.selected];
    for (const t of templatesFor(kindOf(page))) {
      const b = el('button', { type: 'button', class: 'layout-option' + (t.key === page.layout ? ' on' : ''), 'data-layout': t.key }, list);
      const mini = el('svg:svg', { viewBox: '0 0 240 300', 'aria-hidden': 'true' }, b);
      // Cells inset so the gaps stay visible at thumbnail size; a big first field is darker.
      t.cells.forEach((c, i) => {
        const big = i === 0 && t.cells.length > 1 && c.h > t.cells[1].h;
        el('svg:rect', { x: c.x + 8, y: c.y + 8, width: c.w - 16, height: c.h - 16, rx: 10, fill: big ? '#5b6577' : '#b4bcc8' }, mini);
      });
      el('span', { text: t.name }, b);
      if (!/^\d+ fields?\b/.test(t.name)) el('span', { class: 'layout-count', text: t.slots + ' fields' }, b);
      b.addEventListener('click', () => setLayout(t.key));
    }
  }

  function setLayout(key) {
    const page = state.pages[state.selected];
    if (page.layout === key) return;
    page.layout = key;
    const old = page.fields;
    page.fields = fillFields(page.fields, templateByKey.get(key).slots);
    page.styles = page.fields.map((f, i) => (old[i] === f && page.styles[i]) || 'auto');
    renderAll();
  }

  // ---------- field picker ----------

  function openPicker(slot) {
    state.pickingSlot = slot;
    const page = state.pages[state.selected];
    const t = templateByKey.get(page.layout);
    $('picker-title').textContent = 'Field ' + (slot + 1) + ' of ' + t.slots + ' on ' + page.name;
    const groups = $('picker-groups');
    groups.textContent = '';
    const byGroup = new Map();
    for (const f of C.fields) {
      if (!byGroup.has(f.group)) byGroup.set(f.group, []);
      byGroup.get(f.group).push(f);
    }
    for (const [group, fields] of byGroup) {
      const g = el('div', { class: 'picker-group' }, groups);
      el('h3', { text: group }, g);
      for (const f of fields) {
        const b = el('button', { type: 'button', class: 'field-option' + (f.key === page.fields[slot] ? ' on' : ''), 'data-field': f.key }, g);
        el('span', { text: f.name }, b);
        el('span', { class: 'field-sample', text: f.sample + (f.unit ? ' ' + f.unit : '') }, b);
        b.addEventListener('click', () => pickField(f.key));
      }
    }
    $('picker').hidden = false;
    const current = groups.querySelector('.field-option.on');
    if (current) current.focus();
  }

  function pickField(key) {
    const page = state.pages[state.selected];
    if (page.fields[state.pickingSlot] !== key) page.styles[state.pickingSlot] = 'auto';
    page.fields[state.pickingSlot] = key;
    closePicker();
    renderAll();
  }

  function closePicker() {
    state.pickingSlot = null;
    $('picker').hidden = true;
  }

  // ---------- load and save ----------

  // Same rules as the firmware (ui/pages_file.cpp): bad pages are dropped with a reason.
  function readPages(text) {
    let data;
    try { data = JSON.parse(text); } catch (e) { return { error: 'This is not a pages file (the JSON could not be read).' }; }
    if (!data || typeof data !== 'object' || data.version !== 1 || !Array.isArray(data.pages)) {
      return { error: 'This is not a version 1 pages file.' };
    }
    const pages = [], problems = [];
    data.pages.slice(0, C.max_pages).forEach((p, i) => {
      const where = 'Page ' + (i + 1) + (p && p.name ? ' (' + p.name + ')' : '');
      const kind = (p && p.kind) || 'data';
      if (!KINDS[kind]) { problems.push(where + ': unknown kind, skipped.'); return; }
      const t = p && templateByKey.get(p.layout);
      if (!t) { problems.push(where + ': unknown layout, skipped.'); return; }
      if (t.kind !== kind) { problems.push(where + ': layout does not match the page kind, skipped.'); return; }
      if (!Array.isArray(p.fields) || p.fields.some((k) => !fieldByKey.has(k))) {
        problems.push(where + ': unknown field, skipped.'); return;
      }
      if (p.fields.length !== t.slots) { problems.push(where + ': wrong number of fields, skipped.'); return; }
      pages.push({ name: cleanName(p.name) || 'PAGE ' + (i + 1), kind, layout: p.layout, visible: p.visible !== false, fields: p.fields.slice(), styles: stylesOf(p) });
    });
    if (data.pages.length > C.max_pages) problems.push('Only the first ' + C.max_pages + ' pages are used.');
    if (!pages.length) return { error: 'No usable pages in this file.' };
    return { pages, problems };
  }

  function load(file) {
    const reader = new FileReader();
    reader.onload = () => {
      const result = readPages(String(reader.result));
      if (result.error) { notice(result.error); return; }
      state.pages = result.pages;
      state.selected = 0;
      renderAll();
      notice(result.problems.length ? result.problems.join('\n') : '');
      checkVisible();
    };
    reader.readAsText(file);
  }

  // Same form as the firmware writes: "kind" only for route pages.
  function pagesJson() {
    const data = { version: 1, pages: state.pages.map((p) => Object.assign(
      { name: p.name }, kindOf(p) === 'data' ? {} : { kind: p.kind },
      { layout: p.layout, visible: p.visible, fields: p.fields },
      p.styles.every((x) => x === 'auto') ? {} : { zone_styles: p.styles })) };
    return JSON.stringify(data, null, 2) + '\n';
  }

  // Sends pages.json straight to the bike computer over Bluetooth (tools/phone/device.js).
  let device = null;
  async function sendToDevice() {
    if (!window.HogDevice || !navigator.bluetooth) {
      notice("This browser can't use Bluetooth. Save pages.json and send it from the ComputerHog phone page, or use Chrome.");
      return;
    }
    device = device || new window.HogDevice();
    $('send-device').disabled = true;
    try {
      if (!device.connected && !(await device.connect())) {
        notice('Could not connect to the bike computer. Is it on and close by?');
      } else {
        notice('Sending...');
        await device.sendFile(new TextEncoder().encode(pagesJson()), { format: 'pages', name: 'pages.json' });
        notice('Sent to the device. It shows these pages from its next start.');
      }
    } catch (e) {
      notice((e && e.explain) || 'Sending failed. Try again.');
    }
    $('send-device').disabled = false;
  }

  function save() {
    const blob = new Blob([pagesJson()], { type: 'application/json' });
    const a = el('a', { href: URL.createObjectURL(blob), download: 'pages.json' }, document.body);
    a.click();
    setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 0);
  }

  // ---------- wiring ----------

  function setTheme(name) {
    state.theme = name;
    $('theme-light').classList.toggle('on', name === 'light');
    $('theme-dark').classList.toggle('on', name === 'dark');
    renderPreview();
  }

  function renderAll() {
    renderPageList();
    renderPreview();
    renderLayouts();
  }

  for (const [kind, k] of Object.entries(KINDS)) {
    const b = el('button', { type: 'button', class: 'add-kind', 'data-kind': kind, role: 'menuitem', text: k.name }, $('add-menu'));
    b.addEventListener('click', () => addPage(kind));
  }
  $('add-page').addEventListener('click', () => { $('add-menu').hidden = !$('add-menu').hidden; });
  $('save').addEventListener('click', save);
  $('send-device').addEventListener('click', sendToDevice);
  $('load').addEventListener('click', () => $('load-file').click());
  $('load-file').addEventListener('change', (e) => {
    if (e.target.files[0]) load(e.target.files[0]);
    e.target.value = '';
  });
  $('reset').addEventListener('click', () => {
    if (!window.confirm('Go back to the default pages? Unsaved changes are lost.')) return;
    state.pages = clonePages(C.defaults);
    state.selected = 0;
    notice('');
    renderAll();
  });
  $('theme-light').addEventListener('click', () => setTheme('light'));
  $('theme-dark').addEventListener('click', () => setTheme('dark'));
  $('picker-close').addEventListener('click', closePicker);
  $('picker').addEventListener('click', (e) => { if (e.target === $('picker')) closePicker(); });
  document.addEventListener('keydown', (e) => {
    if (e.key !== 'Escape') return;
    if (!$('picker').hidden) closePicker();
    $('add-menu').hidden = true;
  });

  renderAll();
})();
