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

  const state = {
    pages: clonePages(C.defaults),
    selected: 0,
    theme: 'light',
    pickingSlot: null,
  };

  const $ = (id) => document.getElementById(id);

  function clonePages(pages) {
    return pages.map((p) => ({ name: p.name, layout: p.layout, visible: p.visible !== false, fields: p.fields.slice() }));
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
      el('span', { text: 'Show \u00b7 ' + t.slots + (t.slots === 1 ? ' field' : ' fields') }, show);
    });
    $('add-page').disabled = state.pages.length >= C.max_pages;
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

  function addPage() {
    if (state.pages.length >= C.max_pages) return;
    const layout = 'hero_4';
    state.pages.push({
      name: 'PAGE ' + (state.pages.length + 1),
      layout,
      visible: true,
      fields: fillFields([], templateByKey.get(layout).slots),
    });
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
    for (const t of C.templates) {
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
    page.fields = fillFields(page.fields, templateByKey.get(key).slots);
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
    state.pages[state.selected].fields[state.pickingSlot] = key;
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
      const t = p && templateByKey.get(p.layout);
      if (!t) { problems.push(where + ': unknown layout, skipped.'); return; }
      if (!Array.isArray(p.fields) || p.fields.some((k) => !fieldByKey.has(k))) {
        problems.push(where + ': unknown field, skipped.'); return;
      }
      if (p.fields.length !== t.slots) { problems.push(where + ': wrong number of fields, skipped.'); return; }
      pages.push({ name: cleanName(p.name) || 'PAGE ' + (i + 1), layout: p.layout, visible: p.visible !== false, fields: p.fields.slice() });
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

  function save() {
    const data = { version: 1, pages: state.pages.map((p) => ({ name: p.name, layout: p.layout, visible: p.visible, fields: p.fields })) };
    const blob = new Blob([JSON.stringify(data, null, 2) + '\n'], { type: 'application/json' });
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

  $('add-page').addEventListener('click', addPage);
  $('save').addEventListener('click', save);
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
  document.addEventListener('keydown', (e) => { if (e.key === 'Escape' && !$('picker').hidden) closePicker(); });

  renderAll();
})();
