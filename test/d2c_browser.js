/**
 * Run from the repository root. See src/pagx/html/d2c/README.md for input formats.
 * The comparison writes the differences for inspection. Missing text and broken references fail.
 */
const assert = require('node:assert/strict');
const { execFileSync } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const puppeteer = require('puppeteer');

async function openPage(browser, file, width, height = 900, deviceScaleFactor = 1) {
  const page = await browser.newPage();
  try {
    await page.setViewport({ width, height, deviceScaleFactor });
    await page.goto(pathToFileURL(path.resolve(file)).href);
    await page.evaluate(() => document.fonts.ready);
    return page;
  } catch (error) {
    await page.close();
    throw error;
  }
}

async function snapshot(browser, file, width, screenshot) {
  const page = await openPage(browser, file, width);
  try {
    const result = await page.evaluate(() => {
      const tree = [], anchors = [], broken = [];
      const occurrences = new Map();
      const properties = ['position', 'display', 'fontSize', 'fontWeight', 'lineHeight',
        'whiteSpace', 'textAlign', 'color', 'backgroundColor', 'flexDirection', 'alignItems',
        'justifyContent', 'marginLeft', 'marginTop', 'padding', 'borderRadius', 'overflow'];
      function visit(el, parent) {
        const { localName: tag, dataset: data } = el;
        const textElement = el.matches('p,h1,h2,h3,h4,h5,h6,span,input');
        const text = textElement ? (tag === 'input' ? el.placeholder : el.textContent) : '';
        const ph = el.hasAttribute('data-ph') ? [data.nodeId, data.export, data.ph, data.src] : null;
        const index = tree.length;
        const box = el.getBoundingClientRect();
        const style = getComputedStyle(el);
        tree.push({ tag, parent, text, component: data.compId, name: data.name, ph,
          id: data.nodeId, ref: data.pagxSourceRef, componentRef: data.pagxComponentRef,
          instance: data.pagxInstancePath, layout: data.pagxLayout,
          box: [box.x, box.y, box.width, box.height],
          style: Object.fromEntries(properties.map(key => [key, style[key]])) });
        function anchor(kind, value) {
          const key = JSON.stringify([kind, value]);
          const count = (occurrences.get(key) || 0) + 1;
          occurrences.set(key, count);
          anchors.push({ kind, key: key + ':' + count, index });
        }
        if (textElement && !el.parentElement.closest('p,h1,h2,h3,h4,h5,h6,span')) anchor('text', text);
        if (ph && data.nodeId) anchor('ph', data.nodeId);
        if (data.compId) anchor('component', data.compId);
        for (const child of el.children) visit(child, index);
      }
      visit(document.querySelector('.page'), -1);
      function checkReferences(root) {
        for (const el of root.querySelectorAll('use,img,[fill],[stroke],[mask],[clip-path]')) {
          if (el.localName === 'img' && (!el.complete || !el.naturalWidth)) {
            // Template content is inert until instantiated.
            if (el.isConnected) broken.push(el.src);
          }
          for (const name of ['href', 'fill', 'stroke', 'mask', 'clip-path']) {
            const value = el.getAttribute(name) || '';
            const match = /^#(.+)$/.exec(name === 'href' ? value : '') || /^url\(#(.+)\)$/.exec(value);
            if (match && !document.getElementById(match[1])) broken.push(value);
          }
        }
      }
      checkReferences(document);
      for (const template of document.querySelectorAll('template')) checkReferences(template.content);
      return { tree, anchors, broken };
    });
    if (screenshot) await page.screenshot({ path: screenshot, fullPage: true });
    return result;
  } finally {
    await page.close();
  }
}

function compare(reference, native) {
  const index = snapshot => new Map(snapshot.anchors.map(a => [a.key, a]));
  const a = index(reference), b = index(native);
  const missing = [], extra = [], geometry = [], styles = [];
  const pairs = new Set(), positioning = [];
  for (const [key, anchor] of a) {
    if (!b.has(key)) {
      missing.push(anchor);
      continue;
    }
    const other = b.get(key);
    const left = reference.tree[anchor.index], right = native.tree[other.index];
    // A component may also be a text or asset anchor. Count each matched element pair once.
    const pair = anchor.index + '/' + other.index;
    if (!pairs.has(pair)) {
      pairs.add(pair);
      if ((left.style.position === 'absolute') !== (right.style.position === 'absolute')) {
        positioning.push({ key, reference: left.style.position, native: right.style.position });
      }
    }
    const delta = Math.max(...left.box.map((v, i) => Math.abs(v - right.box[i])));
    if (delta > 0.5) geometry.push({ key, delta, reference: left.box, native: right.box });
    const changed = Object.keys(left.style).filter(k => left.style[k] !== right.style[k]);
    if (changed.length) styles.push({ key, changed });
  }
  for (const [key, anchor] of b) if (!a.has(key)) extra.push(anchor);
  const structure = s => s.tree.map(n => [n.tag, n.parent, n.text, n.component, n.ph]);
  const equalTree = JSON.stringify(structure(reference)) === JSON.stringify(structure(native));
  return { equalTree, missing, extra, geometry, styles, matchedElements: pairs.size, positioning };
}

// Match anchors across native revisions by their source occurrence. Inserting a recovered
// caption must not shift every later occurrence of the same text in the MJS comparison.
function sourceAnchors(snapshot) {
  const result = new Map(), counts = new Map();
  for (const a of snapshot.anchors) {
    const n = snapshot.tree[a.index];
    const id = a.kind === 'component' ? n.componentRef || n.ref : n.id || n.ref;
    const key = JSON.stringify([a.kind, id, n.instance]);
    const occurrence = (counts.get(key) || 0) + 1;
    counts.set(key, occurrence);
    result.set(key + ':' + occurrence, a);
  }
  return result;
}

function compareRevision(reference, previous, current, source) {
  const before = sourceAnchors(previous), after = sourceAnchors(current);
  const original = new Map(reference.anchors.map(a => [a.key, a]));
  const paired = new Set(), positions = [], geometry = [], missing = [], extra = [];
  const restored = [], unexpected = [], changed = [], reflowed = [];
  const slots = new Set(previous.tree.filter(n => n.ph && n.id).map(n => n.id));
  const oldKeys = new Set(previous.anchors.map(a => a.key));
  for (const a of reference.anchors) {
    if (a.kind === 'text' && !oldKeys.has(a.key)) unexpected.push(a.key);
  }
  for (const [key, a] of before) {
    const left = previous.tree[a.index], b = after.get(key);
    if (!b) {
      missing.push(key);
      if (a.kind !== 'ph') unexpected.push(key);
      continue;
    }
    const right = current.tree[b.index];
    if (a.kind === 'text' && left.text !== right.text) {
      const entry = source[right.id];
      // The old writer replaced some NBSPs with ordinary spaces, independently in each run.
      const restoredSpace = left.text.length === right.text.length &&
        left.text.split('').every((c, i) => c === right.text[i] || (c === ' ' && right.text[i] === '\u00a0'));
      if (!entry || entry.text !== right.text || !restoredSpace) unexpected.push(key);
      changed.push(key);
    }
    const origin = original.get(a.key);
    if (!origin) {
      if (a.kind === 'text') unexpected.push(key);
      continue;
    }
    const ref = reference.tree[origin.index];
    const pair = origin.index + '/' + b.index;
    if (paired.has(pair)) continue;
    paired.add(pair);
    if ((ref.style.position === 'absolute') !== (right.style.position === 'absolute')) {
      const parent = current.tree[right.parent];
      const planned = ref.style.position === 'absolute' && right.style.position === 'relative' &&
        parent?.layout === 'bounded-column' && parent.style.display === 'flex' &&
        parent.style.flexDirection === 'column' && right.id && right.id === left.id;
      (planned ? reflowed : positions).push({ key, id: right.id, from: ref.style.position, to: right.style.position });
    }
    const delta = Math.max(...left.box.map((v, i) => Math.abs(v - right.box[i])));
    if (delta > 0.5) geometry.push({ key, id: right.id, delta, before: left.box, after: right.box });
  }
  for (const [key, b] of after) {
    if (before.has(key)) continue;
    extra.push(key);
    if (b.kind !== 'text') continue;
    const n = current.tree[b.index], entry = source[n.id];
    if (entry && entry.text === n.text && entry.ancestors.some(id => slots.has(id)))
      restored.push(n.id);
    else unexpected.push(key);
  }
  return { matched: paired.size, positions, geometry, missing, extra, restored, unexpected, changed, reflowed };
}

async function readTextSources(browser, file) {
  const page = await browser.newPage();
  try {
    return await page.evaluate(xml => {
      const doc = new DOMParser().parseFromString(xml, 'application/xml');
      if (doc.querySelector('parsererror')) throw Error('Invalid source XML');
      const entries = Object.create(null);
      const id = layer => layer.getAttribute('data-node-id') || layer.id;
      for (const layer of doc.querySelectorAll('Layer')) {
        if (!id(layer)) continue;
        const runs = Array.from(layer.querySelectorAll('Text')).filter(t => t.closest('Layer') === layer);
        if (!runs.length) continue;
        const ancestors = [];
        for (let p = layer.parentElement; p; p = p.parentElement) {
          if (p.tagName === 'Layer' && id(p)) ancestors.push(id(p));
        }
        entries[id(layer)] = { text: runs.map(t => t.getAttribute('text')).join(''), ancestors };
      }
      return entries;
    }, fs.readFileSync(file, 'utf8'));
  } finally { await page.close(); }
}

async function corpus(browser, args) {
  const [nativeDir, referenceDir, out, flag, baseline, inputs] = args;
  const revision = flag === '--baseline';
  assert(out && (!flag || flag === '--screenshots' || (revision && baseline && inputs)),
    'compare NATIVE_DIR REFERENCE_DIR OUT [--screenshots | --baseline PREVIOUS_NATIVE PAGX_DIRECTORY]');
  fs.mkdirSync(out, { recursive: true });
  const summary = [];
  let failures = 0;
  for (const mode of ['default', 'svg']) {
    const pages = dir => fs.readdirSync(path.join(dir, mode)).filter(f => f.endsWith('.html')).sort();
    const files = pages(nativeDir);
    assert(files.length > 0);
    assert.deepEqual(files, pages(referenceDir), mode + ' page selection');
    for (const file of files) {
      const stem = path.basename(file, '.html');
      const source = revision && await readTextSources(browser, path.join(inputs, stem + '.pagx'));
      const reports = dir => fs.readFileSync(path.join(dir, mode, stem + '.log'), 'utf8');
      const nativeFrame = /^frame=(.*?) width=([\d.]+) height=([\d.]+) fit=(\w+)/m.exec(reports(nativeDir));
      const referenceFrame = /^画板: (.*?)\s+([\d.]+)x([\d.]+)\s+适配: (\w+)/m.exec(reports(referenceDir));
      assert(nativeFrame && referenceFrame, stem + ' needs both --report logs');
      assert.equal(nativeFrame[1], referenceFrame[1], file);
      assert.equal(nativeFrame[4], referenceFrame[4], file);
      for (let i = 2; i <= 3; i++) assert(Math.abs(nativeFrame[i] - referenceFrame[i]) <= 0.01, file);
      for (const width of new Set([Math.round(Number(nativeFrame[2])), 375])) {
        const prefix = path.join(out, mode + '-' + stem + '-' + width);
        const capture = (dir, label) => snapshot(browser, path.join(dir, mode, file), width,
          flag === '--screenshots' ? prefix + '-' + label + '.png' : undefined);
        const reference = await capture(referenceDir, 'mjs');
        const native = await capture(nativeDir, 'cpp');
        const diff = compare(reference, native);
        const textChanges = [...diff.missing, ...diff.extra].filter(a => a.kind === 'text').length;
        const audit = revision && compareRevision(reference, await capture(baseline, 'baseline'), native, source);
        failures += native.broken.length + (audit
          ? audit.unexpected.length + audit.positions.length + audit.geometry.length
          : textChanges);
        const row = { mode, frame: stem, width, equalTree: diff.equalTree, textChanges,
          missing: diff.missing.length, extra: diff.extra.length, geometry: diff.geometry.length,
          matchedElements: diff.matchedElements,
          extraAbsolute: diff.positioning.filter(p => p.native === 'absolute').length,
          missingAbsolute: diff.positioning.filter(p => p.reference === 'absolute').length,
          maxDelta: Math.max(0, ...diff.geometry.map(e => e.delta)), broken: native.broken.length };
        if (audit) Object.assign(row, { retained: audit.matched, restored: audit.restored.length,
          unexpected: audit.unexpected.length, repositioned: audit.positions.length,
          moved: audit.geometry.length, reflowed: audit.reflowed.length });
        summary.push(row);
        console.log(JSON.stringify(row));
        fs.writeFileSync(prefix + '.json', JSON.stringify({ row, diff, audit, reference, native }));
      }
    }
  }
  fs.writeFileSync(path.join(out, 'summary.json'), JSON.stringify(summary, null, 2));
  assert.equal(failures, 0, 'unexpected differences, inspect the case reports');
}

async function themedPaint(browser, cli, out) {
  const src = path.join(out, 'theme.pagx'), dst = path.join(out, 'theme.html');
  fs.writeFileSync(src, `<pagx width="320" height="140"><Resources>
    <Composition id="icon" width="20" height="20"><Layer width="20" height="20">
      <Group><Rectangle position="10,10" size="20,20"/><Fill><LinearGradient startPoint="0,0" endPoint="1,0">
        <ColorStop offset="0" color="#12345677" data-css-color="stop-color: var(--theme, #123456)"/>
        <ColorStop offset="1" color="#FFFFFF"/></LinearGradient></Fill></Group>
      <Group><Ellipse position="10,10" size="4,4"/><Stroke width="2" data-css-color="var(--theme, #123456)"/></Group>
    </Layer></Composition></Resources>
    <Layer name="A" data-component-id="a" composition="@icon" width="20" height="20"/>
    <Layer name="B" data-component-id="b" composition="@icon" x="40" width="20" height="20"/>
    <Layer id="caption" y="50"><Text text="Brand"/><Fill alpha="0.5" data-css-color="var(--theme, #123456)"/></Layer>
    <Layer id="nested" y="85"><Text text="Nested"/>
      <Fill color="#444444" data-css-color="color: var(--accent, var(--secondary, #334455))"/></Layer>
    </pagx>`);
  execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', 'none', '--html-svg-icons', '--input', src, '--output', dst]);
  const page = await openPage(browser, dst, 320);
  try {
    const values = await page.evaluate(() => {
      const vectors = [...document.querySelectorAll('.page svg')];
      const fallback = getComputedStyle(vectors[0].querySelector('stop')).stopColor;
      const colors = ['rgb(170, 0, 0)', 'rgb(0, 0, 170)'];
      const paints = vectors.map((svg, i) => {
        svg.closest('[data-comp-id]').style.setProperty('--theme', colors[i]);
        const gradient = svg.querySelector('linearGradient'), stop = gradient.querySelector('stop');
        const usage = [...svg.querySelectorAll('[fill]')].find(el => el.getAttribute('fill') === 'url(#' + gradient.id + ')');
        return [getComputedStyle(stop).stopColor, getComputedStyle(stop).stopOpacity,
          getComputedStyle(svg.querySelector('[stroke]')).stroke, Boolean(usage && document.getElementById(gradient.id) === gradient)];
      });
      const caption = document.querySelector('.page [data-node-id="caption"]');
      caption.style.setProperty('--theme', 'rgba(20,40,60,0.5)');
      const label = document.querySelector('.page [data-node-id="nested"]');
      const read = () => getComputedStyle(label).color;
      const nested = [read()];
      for (const [name, color] of [['--secondary', '#112233'], ['--accent', '#123456'],
        ['--accent', ''], ['--secondary', '']]) {
        label.style.setProperty(name, color);
        nested.push(read());
      }
      const canvas = document.createElement('canvas').getContext('2d');
      canvas.fillStyle = getComputedStyle(caption).color;
      canvas.fillRect(0, 0, 1, 1);
      return { fallback, paints, nested, alpha: canvas.getImageData(0, 0, 1, 1).data[3] };
    });
    assert.equal(values.fallback, 'rgb(18, 52, 86)');
    assert.deepEqual(values.nested, ['rgb(51, 68, 85)', 'rgb(17, 34, 51)', 'rgb(18, 52, 86)',
      'rgb(17, 34, 51)', 'rgb(51, 68, 85)']);
    assert.deepEqual(values.paints, ['rgb(170, 0, 0)', 'rgb(0, 0, 170)'].map(c => [c, '1', c, true]));
    assert(Math.abs(values.alpha - 64) <= 1);
  } finally {
    await page.close();
  }
  for (const mode of ['handoff', 'render']) {
    const file = path.join(out, 'theme-' + mode + '.html');
    execFileSync(cli, ['export', '--input', src, '--output', file, '--html-text', 'editable',
      '--html-graphics', mode, '--html-color-bindings', '--html-source-map']);
    const composed = await openPage(browser, file, 320);
    try {
      const colors = await composed.$eval('[data-node-id="nested"]', label => {
        const read = () => getComputedStyle(label).color;
        const states = [read()];
        label.style.setProperty('--secondary', '#112233');
        states.push(read());
        label.style.setProperty('--accent', '#123456');
        states.push(read());
        label.style.removeProperty('--accent');
        label.style.removeProperty('--secondary');
        return [...states, read()];
      });
      const fallback = mode === 'handoff' ? 'rgb(51, 68, 85)' : 'rgb(68, 68, 68)';
      assert.deepEqual(colors, [fallback, 'rgb(17, 34, 51)', 'rgb(18, 52, 86)', fallback]);
    } finally { await composed.close(); }
  }
}

async function editablePaintLayers(browser, cli, out) {
  const src = path.join(out, 'paint-layers.pagx'), dst = path.join(out, 'paint-layers.html');
  fs.writeFileSync(src, `<pagx width="320" height="120">
    <Layer id="board" data-node-type="15" width="320" height="120" layout="vertical" gap="8">
      <Layer id="text" width="240" height="32">
        <Group><Text text="Editable" fontSize="20"/><Fill color="#FFFFFF"/>
          <Fill color="#EC7101"/></Group>
        <Group><Text text="Ink" fontSize="20"/><Fill color="#FF0000"/>
          <Fill color="#0000FF" data-css-color="var(--ink, var(--alternate))"/></Group>
      </Layer>
      <Layer id="line" width="240" height="0"><Path data="M0 -0.5H240"/>
        <Stroke color="#112233" data-css-color="var(--rule)"/></Layer>
      <Layer id="after" width="120" height="16"><Text text="After"/></Layer>
    </Layer></pagx>`);
  execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', 'none',
    '--input', src, '--output', dst]);
  const page = await openPage(browser, dst, 320);
  try {
    const result = await page.evaluate(() => {
      const find = id => document.querySelector('.page [data-node-id="' + id + '"]');
      const label = find('text'), span = label.querySelector('span'), line = find('line');
      const before = getComputedStyle(span).backgroundImage;
      label.style.setProperty('--alternate', 'rgba(1, 2, 3, 0.5)');
      const after = getComputedStyle(span);
      const stroke = getComputedStyle(line, '::before');
      return { text: label.textContent, color: getComputedStyle(label).color, before,
        background: after.backgroundImage, clip: after.backgroundClip, ink: after.color,
        line: [line.offsetHeight, stroke.top, stroke.height, stroke.backgroundColor],
        gap: find('after').getBoundingClientRect().top - line.getBoundingClientRect().top };
    });
    assert.equal(result.text, 'EditableInk');
    assert.equal(result.color, 'rgb(236, 113, 1)');
    assert(result.before.includes('rgb(0, 0, 255)'));
    assert(result.background.includes('rgba(1, 2, 3, 0.5)'));
    assert(result.background.includes('rgb(255, 0, 0)'));
    assert.equal(result.ink, 'rgba(0, 0, 0, 0)');
    assert.equal(result.clip, 'text');
    assert.deepEqual(result.line, [0, '-1px', '1px', 'rgb(17, 34, 51)']);
    assert.equal(result.gap, 8);
  } finally { await page.close(); }
}

async function visibilityLayout(browser, cli, out) {
  const src = path.join(out, 'visibility.pagx'), dst = path.join(out, 'visibility.html');
  fs.writeFileSync(src, `<pagx width="320" height="160"><Layer id="stack" width="240" height="64"
    layout="horizontal" padding="8" gap="-4" alignment="start">
    <Layer id="fixed" width="32" height="16" alpha="0" flex="9"/>
    <Layer id="weighted" flex="3" visible="false" height="20"/>
    <Layer id="excluded" includeInLayout="false" data-stack-positioning="auto" visible="false" width="40" height="12"/>
    <Layer id="visible" flex="1" height="20"><Rectangle position="5,5" size="10,10"/><Fill color="#445566"/></Layer>
    <Layer id="faint" width="20" height="16" alpha="0.00001"><Text text="Faint"/></Layer>
    </Layer></pagx>`);
  execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', 'none', '--input', src, '--output', dst]);
  const page = await openPage(browser, dst, 320);
  try {
    const sizes = await page.evaluate(() => {
      const stack = document.querySelector('.page [data-node-id="stack"]');
      const slots = [...stack.querySelectorAll(':scope > [aria-hidden="true"]')];
      const visible = stack.querySelector('[data-node-id="visible"]');
      const box = e => e.getBoundingClientRect();
      const measure = () => [box(slots[0]).width, box(slots[1]).width, box(visible).width, box(visible).left - box(stack).left];
      const before = measure();
      stack.style.width = '320px';
      return { before, after: measure(), slots: slots.length, opacity: +getComputedStyle(stack.querySelector('[data-node-id="faint"]')).opacity,
        anonymous: slots.every(s => !s.hasAttribute('data-node-id') && !s.textContent.trim()) };
    });
    assert.equal(sizes.slots, 2);
    assert(sizes.anonymous && Math.abs(sizes.opacity - 0.00001) < 1e-10);
    // Available main size minus fixed children and three negative gaps, in a 3:1 ratio.
    for (const [i, width] of [240, 320].entries()) {
      const unit = (width - 16 - 32 - 20 + 12) / 4;
      const measured = i ? sizes.after : sizes.before;
      [32, unit * 3, unit, 8 + 32 + unit * 3 - 8].forEach((v, j) =>
        assert(Math.abs(measured[j] - v) <= 0.5, JSON.stringify({ width, measured, expected: v })));
    }
  } finally {
    await page.close();
  }
}

async function visibilityPixels(browser, cli, out) {
  const src = path.join(out, 'coverage.pagx');
  const square = (id, x, attrs = '', radius = 0, effects = '') =>
    `<Layer id="${id}" includeInLayout="false" x="${x}" y="48" width="40" height="40" ${attrs}>
      <Rectangle position="20,20" size="40,40" roundness="${radius}"/>
      <Fill color="${id.startsWith('under') ? '#FF0000' : '#123456'}"/>${effects}</Layer>`;
  fs.writeFileSync(src, `<pagx width="320" height="100">
    <Layer width="320" height="100" data-node-type="15" layout="horizontal" gap="4">
      <Layer id="hidden" width="20" height="20" visible="false"><Text text="Hidden"/></Layer>
      <Layer id="zero" width="30" height="20" alpha="0"><Text text="Invisible"/></Layer>
      <Layer id="visible" width="48" height="20"><Text text="Visible"/></Layer>
      ${square('underSolid', 0)}${square('solid', 0)}
      ${square('underRound', 56)}${square('round', 56, '', 16)}
      ${square('underAlpha', 112)}${square('alpha', 112, 'alpha="0.5"')}
      ${square('underMask', 168)}${square('mask', 168, 'visible="false"', 12)}
      ${square('masked', 168, 'mask="@mask"')}
      ${square('underBlur', 224)}${square('blur', 224, '', 0, '<BackgroundBlurStyle blurX="8" blurY="8"/>')}
      ${square('overBlur', 224)}
    </Layer></pagx>`);
  const shots = [];
  for (const cull of [false, true]) {
    const dst = path.join(out, cull ? 'pruned.html' : 'unpruned.html');
    execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', 'none',
      '--input', src, '--output', dst, ...(cull ? [] : ['--html-no-cull'])]);
    const page = await openPage(browser, dst, 320);
    try {
      const state = await page.evaluate(() => {
        const root = document.querySelector('.page');
        const defs = document.querySelector('template[data-pagx-source-map]').content;
        const ids = ['hidden', 'zero', 'underSolid', 'underRound', 'underAlpha', 'underMask', 'underBlur'];
        const records = ids.map(id => defs.querySelector('[data-node-id="' + id + '"]').dataset);
        return {
          omitted: records.map(d => d.pagxOmitted || null),
          live: records.map(d => Boolean(root.querySelector('[data-node-id="' + d.nodeId +
            '"],[data-pagx-source-ref="' + d.pagxSourceDef + '"]'))),
          text: root.textContent.trim(),
          left: root.querySelector('[data-node-id="visible"]').getBoundingClientRect().left -
            root.getBoundingClientRect().left,
          slots: [...root.querySelectorAll(':scope > [aria-hidden="true"]')].map(e => e.offsetWidth),
        };
      });
      assert.deepEqual(state.omitted, ['hidden', 'zero-opacity', cull ? 'covered' : null, null, null, null, null]);
      assert.deepEqual(state.live, [false, false, !cull, true, true, true, true]);
      assert.deepEqual(state.slots, [20, 30]);
      assert.equal(state.left, 58);
      assert.equal(state.text, 'Visible');
      shots.push(Buffer.from(await page.screenshot({ clip: { x: 0, y: 0, width: 320, height: 100 } })));
    } finally { await page.close(); }
  }
  assert(shots[0].equals(shots[1]), 'occlusion changed visible pixels');
}

// At 375 CSS pixels the shared lower edge is at 39.0625px. Even identical integer
// design bounds can expose the first fill when the browser composites the scaled page.
async function scaledCoverage(browser, cli, out) {
  const src = path.join(out, 'scaled-coverage.pagx');
  const rect = (id, color) => `<Layer id="${id}" width="1920" height="200">
    <Rectangle size="1920,200" position="960,100"/><Fill color="${color}"/></Layer>`;
  fs.writeFileSync(src, `<pagx width="1920" height="240"><Layer data-node-type="15"
    width="1920" height="240">${rect('first', '#FF0000')}${rect('last', '#123456')}</Layer></pagx>`);
  const shots = [];
  for (const cull of [false, true]) {
    const dst = path.join(out, cull ? 'scaled.html' : 'scaled-full.html');
    execFileSync(cli, ['export', '--html-profile', 'd2c', '--input', src, '--output', dst,
      ...(cull ? [] : ['--html-no-cull'])]);
    // Navigate at the final DPR. A live DPR change can re-use tiles from the previous raster.
    for (const dpr of [1, 2]) {
      const page = await openPage(browser, dst, 375, 100, dpr);
      try {
        assert.equal(await page.evaluate(() => document.querySelector(
          'template[data-pagx-source-map]').content.querySelector('[data-node-id="first"]')
          .hasAttribute('data-pagx-omitted')), false);
        await page.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
        const image = await page.screenshot({ clip: { x: 0, y: 0, width: 375, height: 50 } });
        if (cull) assert.deepEqual(image, shots[dpr]);
        else shots[dpr] = image;
      } finally { await page.close(); }
    }
  }
}

async function insetCoverage(browser, cli, out) {
  const src = path.join(out, 'inset-coverage.pagx');
  fs.writeFileSync(src, `<pagx width="1000" height="100">
    <Layer width="1000" height="100" data-node-type="15" layout="horizontal">
      <Layer id="inside" includeInLayout="false" x="8" y="8">
        <Rectangle position="12,12" size="24,24"/><Fill color="#FF0000"/></Layer>
      <Layer id="top" includeInLayout="false">
        <Rectangle position="20,20" size="40,40"/><Fill color="#123456"/></Layer>
      <Layer id="equal" x="100" includeInLayout="false">
        <Rectangle position="20,20" size="40,40"/><Fill color="#FF0000"/></Layer>
      <Layer x="100" includeInLayout="false">
        <Rectangle position="20,20" size="40,40"/><Fill color="#123456"/></Layer>
    </Layer></pagx>`);
  const sizes = [[1000, 1], [375, 1], [375, 2], [250, 1], [641, 1.5]], shots = [];
  for (const cull of [false, true]) {
    const dst = path.join(out, cull ? 'bounded.html' : 'bounded-full.html');
    const log = execFileSync(cli, ['export', '--html-profile', 'd2c', '--input', src,
      '--output', dst, '--html-report', '--html-min-raster-scale', '0.25',
      ...(cull ? [] : ['--html-no-cull'])], { encoding: 'utf8' });
    assert(log.includes('occluded=' + Number(cull)));
    const page = await openPage(browser, dst, 1000);
    try {
      assert.deepEqual(await page.evaluate(() => ['inside', 'equal'].map(id =>
        !!document.querySelector('.page [data-node-id="' + id + '"]'))), [!cull, true]);
      for (const [i, [width, dpr]] of sizes.entries()) {
        await page.setViewport({ width, height: 110, deviceScaleFactor: dpr });
        await page.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
        const image = await page.screenshot();
        if (cull) assert.deepEqual(image, shots[i]);
        else shots.push(image);
      }
    } finally { await page.close(); }
  }
}

async function textBoxLayout(browser, cli, out) {
  const src = path.join(out, 'text-boxes.pagx'), dst = path.join(out, 'text-boxes.html');
  const run = (value, size = 14) => `<Text text="${value}" fontSize="${size}"/>`;
  const paragraph = (id, runs, box = '', resize = 'height') => `<Layer id="${id}" data-text-auto-resize="${resize}">
    <TextBox width="120" lineHeight="20" ${box}>${runs}</TextBox></Layer>`;
  const clip = 'height="44" overflow="hidden" data-max-lines="1" data-text-truncation="1"';
  const fixedText = `<TextBox width="40" height="30" lineHeight="20">${run('Label')}</TextBox>`;
  fs.writeFileSync(src, `<pagx width="320" height="600"><Layer width="240" layout="vertical" alignment="start">
    ${paragraph('plain', run('Label'))}
    ${paragraph('leading', run('&#10;One'))}
    ${paragraph('trailing', run('One&#10;'))}
    ${paragraph('blank', run('&#10;&#10;'))}
    ${paragraph('multi', run('One&#10;') + run('Two&#10;&#10;', 16) + run(''))}
    <Layer id="card" layout="horizontal" padding="6,4" data-cocraft-height-size-type="hug">
      ${paragraph('label', run('Label&#10;'), clip + ' paragraphAlign="middle"', 'none')}
    </Layer>
    ${paragraph('bottom', run('Label'), 'height="44" paragraphAlign="far"', 'none')}
    <Layer id="auto-card" layout="vertical" padding="6" data-cocraft-height-size-type="hug">
      ${paragraph('editable', run('Short'), 'height="44"')}
    </Layer>
    <Layer id="rich"><TextBox width="200">${run('Long first run&#10;')}${run('B&#10;', 28)}</TextBox></Layer>
    <Layer id="allocation" layout="horizontal" width="240" height="84" padding="2">
      <Layer id="ratio" width="40" height="50%">${fixedText}</Layer>
      <Layer id="stretch" width="40" data-stack-child-align-self="stretch">${fixedText}</Layer>
    </Layer>
    </Layer></pagx>`);
  execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', 'none', '--input', src, '--output', dst]);
  const page = await openPage(browser, dst, 320);
  try {
    const values = await page.evaluate(() => {
      const get = id => document.querySelector(`.page [data-node-id="${id}"]`);
      const heights = ids => ids.map(id => get(id).offsetHeight);
      const glyphTop = id => {
        const el = get(id), range = document.createRange();
        range.setStart(el.firstChild, 0);
        range.setEnd(el.firstChild, 1);
        return range.getBoundingClientRect().top - el.getBoundingClientRect().top;
      };
      const lines = heights(['plain', 'leading', 'trailing', 'blank', 'multi']);
      const boxes = heights(['label', 'card', 'bottom', 'editable', 'auto-card']);
      const text = get('multi').textContent;
      const middle = glyphTop('label') - glyphTop('plain'), far = glyphTop('bottom') - glyphTop('plain');
      const edited = ['New\n', 'New', ''].map(value => {
        get('multi').textContent = value;
        return get('multi').offsetHeight;
      });
      const rich = get('rich'), richHeight = rich.offsetHeight;
      rich.querySelector('span').textContent += 'X';
      const allocation = [84, 124].map(h => {
        get('allocation').style.height = h + 'px';
        return heights(['ratio', 'stretch']);
      });
      get('label').textContent = 'Long label '.repeat(20);
      get('editable').textContent = 'Long paragraph '.repeat(20);
      const label = get('label');
      return { lines, boxes, text, middle, far, edited, richHeights: [richHeight, rich.offsetHeight], allocation,
        after: heights(['label', 'card', 'editable', 'auto-card']),
        truncated: label.scrollWidth > label.clientWidth && getComputedStyle(label).textOverflow === 'ellipsis' };
    });
    assert.deepEqual(values.lines, [20, 40, 40, 60, 80]);
    assert.deepEqual(values.boxes, [44, 56, 44, 20, 32]);
    assert.equal(values.text, 'One\nTwo\n\n');
    assert.equal(values.middle, 12);
    assert.equal(values.far, 24);
    assert.deepEqual(values.edited, [40, 20, 0]);
    assert.equal(values.richHeights[0], values.richHeights[1]);
    assert.deepEqual(values.allocation, [[40, 80], [60, 120]]);
    assert.deepEqual(values.after.slice(0, 2), [44, 56]);
    assert(values.truncated && values.after[2] > 44 && values.after[3] === values.after[2] + 12);
  } finally { await page.close(); }
}

async function localFlow(browser, cli, out) {
  const src = path.join(out, 'local-flow.pagx'), dst = path.join(out, 'local-flow.html');
  const rect = (id, x, y, w, h) => `<Layer id="${id}" x="${x}" y="${y}" width="${w}" height="${h}"><Rectangle position="${w/2},${h/2}" size="${w},${h}"/><Fill color="#334455"/></Layer>`;
  fs.writeFileSync(src, `<pagx width="140" height="120"><Layer id="panel" width="120" height="100" scrollRect="0,0,120,100">
    ${rect('under', 8, 60, 20, 16)}${rect('back', -10, 0, 160, 40)}
    <Layer id="time" x="6" y="4" width="22" height="12"><Text text="9:41" fontSize="9"/></Layer>
    ${rect('icon', 88, 7, 8, 6)}${rect('end', 102, 6, 12, 8)}${rect('front', 16, 70, 80, 28)}
    </Layer></pagx>`);
  execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', 'none', '--input', src, '--output', dst]);
  for (const width of [140, 375]) {
    const page = await openPage(browser, dst, width);
    try {
      const result = await page.evaluate(() => {
        const get = id => document.querySelector('.page [data-node-id="' + id + '"]');
        const panel = get('panel').getBoundingClientRect();
        const box = id => { const r = get(id).getBoundingClientRect(); return [r.x-panel.x, r.y-panel.y, r.width, r.height]; };
        const hit = (x, y) => document.elementFromPoint(panel.x+x, panel.y+y)?.dataset.nodeId;
        const before = box('icon'), gap = hit(60, 10), overlap = hit(20, 74);
        const text = get('time'), edit = 'office e\u0301 👩‍💻 '.repeat(20);
        text.textContent = edit;
        return { before, after: box('icon'), gap, overlap, edited: text.textContent === edit,
          flex: [text, get('icon'), get('end')].every(n => getComputedStyle(n.parentElement).display === 'flex' && getComputedStyle(n).position !== 'absolute') };
      });
      assert.deepEqual(result.before, [88, 7, 8, 6]);
      assert.equal(result.gap, 'back');
      assert.equal(result.overlap, 'front');
      assert(result.flex && result.edited && result.after[0] > result.before[0] + 100);
    } finally { await page.close(); }
  }
}

async function boundedColumn(browser, cli, out) {
  const src = path.join(out, 'column.pagx'), dst = path.join(out, 'column.html');
  // A full-panel backing group also owns the fixed control. Its outer bounds alone
  // don't describe the space available to the editable siblings above it.
  fs.writeFileSync(src, `<pagx width="400" height="300">
    <Layer id="panel" width="400" height="300" data-node-type="15">
      <Layer id="mask"><Rectangle position="200,150" size="400,300"/><Fill color="#ffffff"/></Layer>
      <Layer id="back" width="400" height="300" mask="@mask">
        <Layer id="paper"><Rectangle position="200,150" size="400,300"/><Fill color="#eeeeee"/></Layer>
        <Layer id="actions" x="24" y="210" width="100" height="40" layout="horizontal">
          <Layer id="cta" name="button" width="100" height="40" layout="horizontal">
            <Layer id="label"><Text text="More" fontSize="14"/></Layer>
          </Layer>
        </Layer>
      </Layer>
      <Layer id="heading" x="20" y="30"><TextBox width="120" lineHeight="20"><Text text="Title" fontSize="16"/></TextBox></Layer>
      <Layer id="copy" x="20" y="65"><TextBox width="180" lineHeight="20"><Text text="Small" fontSize="14"/></TextBox></Layer>
      <Layer id="list" x="16" y="105" width="150" height="60" layout="vertical" gap="10">
        <Layer id="a" height="25"><TextBox width="100" height="25"><Text text="Item A"/></TextBox></Layer>
        <Layer id="b" height="25"><TextBox width="100" height="25"><Text text="Item B"/></TextBox></Layer>
      </Layer>
    </Layer></pagx>`);
  for (const fit of ['none', 'scale', 'vw', 'rem', 'zoom']) {
    execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', fit, '--input', src, '--output', dst]);
    const page = await openPage(browser, dst, fit === 'none' ? 400 : 337);
    try {
      const metrics = await page.evaluate(async () => {
        const get = id => document.querySelector('.page [data-node-id="' + id + '"]');
        const rect = el => el.getBoundingClientRect();
        const copy = get('copy'), list = get('list'), button = get('cta'), host = copy.parentElement;
        const original = copy.textContent;
        const next = () => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
        const rows = [];
        for (const count of [1, 4, 22, 1]) {
          copy.textContent = Array(count).fill(original).join('\n');
          copy.style.whiteSpace = 'pre-line';
          await next();
          const btn = rect(button);
          const hit = () => button.contains(document.elementFromPoint(btn.x + btn.width/2, btn.y + btn.height/2));
          const row = { hit: hit(), flow: host === list.parentElement && getComputedStyle(host).display === 'flex',
            y: [get('heading'), copy, list, button].map(e => rect(e).y),
            gap: rect(list).top - rect(copy).bottom, left: btn.top - rect(list).bottom,
            overflow: getComputedStyle(host).overflowY, gapInside: getComputedStyle(list).rowGap };
          host.scrollTop = host.scrollHeight;
          row.last = rect(get('b')).bottom <= btn.top + 0.5 && hit();
          rows.push(row);
        }
        return rows;
      });
      const [initial, edited, long, restored] = metrics;
      assert(initial.flow && initial.hit && initial.last, fit + JSON.stringify(initial));
      if (fit === 'none') {
        assert.deepEqual(initial.y, [30, 65, 105, 210]);
        assert.equal(initial.gapInside, '10px');
      }
      assert(edited.gap > 0 && edited.left > 0 && edited.hit && edited.last, JSON.stringify(edited));
      assert.equal(edited.y[3], initial.y[3]);
      assert.equal(long.overflow, 'auto');
      assert(long.hit && long.last);
      assert.deepEqual(restored, initial);
    } finally { await page.close(); }
  }
  const fixture = fs.readFileSync(src, 'utf8');
  for (const [from, to] of [
    ['id="copy"', 'id="copy" data-stack-positioning="absolute"'],
    ['id="copy"', 'id="copy" data-interactive="true"'],
    ['width="180"', 'width="180" height="20"'],
    ['id="list"', 'id="list" data-interactive="true"'],
    ['y="210"', 'y="102"'],
  ]) {
    const file = path.join(out, 'blocked-column.pagx');
    fs.writeFileSync(file, fixture.replace(from, to));
    const output = path.join(out, 'blocked-column.html');
    execFileSync(cli, ['export', '--html-profile', 'd2c', '--input', file, '--output', output]);
    const check = await openPage(browser, output, 400);
    try {
      const items = await check.$$eval('.page [data-pagx-layout="bounded-column"] > [data-node-id]',
        els => els.map(el => el.dataset.nodeId));
      // A separate interactive list can bound the two preceding text items.
      assert.deepEqual(items, from === 'id="list"' ? ['heading', 'copy'] : [], to);
    } finally { await check.close(); }
  }
}

async function paintedLayout(browser, cli, out) {
  const src = path.join(out, 'painted.pagx'), dst = path.join(out, 'painted.html');
  const paint = `<Rectangle position="60,70" size="120,140"/><Fill color="#FFFFFF"/>
    <Stroke color="#123456" width="2" align="inside" placement="foreground"/>`;
  const label = (id, x, y, w) => `<Layer id="${id}" x="${x}" y="${y}">
    <TextBox width="${w}" height="20" overflow="hidden"><Text text="${id}"/></TextBox></Layer>`;
  fs.writeFileSync(src, `<pagx width="320" height="200">
    <Layer data-node-type="15" width="320" height="200" layout="horizontal" gap="16">
      <Layer id="card" width="120" height="140">${paint}
        ${label('start', 5, 8, 42)}${label('end', 52, 10, 55)}${label('note', 6, 40, 105)}
      </Layer>
      <Layer id="clip" width="120" height="140" scrollRect="-4,-6,128,152">${paint}
        ${label('title', 0, 0, 100)}${label('footer', 0, 120, 120)}${label('body', 0, 20, 110)}
      </Layer>
      <Layer id="explicit" width="40" height="40" layout="vertical">
        <Rectangle position="20,20" size="40,40"/><Fill color="#FFFFFF"/>
        <Stroke color="#123456" width="1" placement="foreground"/>${label('ok', 0, 0, 32)}
      </Layer>
    </Layer></pagx>`);
  execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', 'none', '--input', src, '--output', dst]);
  for (const width of [320, 375]) {
    const page = await openPage(browser, dst, width);
    try {
      const result = await page.evaluate(() => {
        const get = id => document.querySelector('.page [data-node-id="' + id + '"]');
        const ids = ['start', 'end', 'note', 'title', 'footer', 'body'];
        const measure = () => ids.map((id, i) => {
          const host = get(i < 3 ? 'card' : 'clip').getBoundingClientRect();
          const r = get(id).getBoundingClientRect();
          return [r.x - host.x, r.y - host.y, r.width, r.height];
        });
        const hit = [...ids, 'ok'].map(id => {
          const r = get(id).getBoundingClientRect();
          return document.elementFromPoint(r.x + 2, r.y + 2)?.dataset.nodeId;
        });
        const before = measure();
        get('start').textContent = 'longer label '.repeat(30);
        get('body').textContent = 'more text '.repeat(30);
        const edited = measure();
        for (const id of ['start', 'body']) get(id).textContent = id;
        return { before, edited, restored: measure(), hit, ids,
          flow: ids.every(id => getComputedStyle(get(id)).position !== 'absolute'),
          layout: ['card', 'clip'].map(id => getComputedStyle(get(id)).display),
          order: [...get('clip').children].map(el => el.dataset.nodeId),
          clipped: getComputedStyle(get('clip')).overflow,
          border: getComputedStyle(get('card').lastElementChild).boxShadow };
      });
      assert(result.flow && result.border.includes('inset'));
      assert.deepEqual(result.layout, ['flex', 'grid']);
      assert.equal(result.clipped, 'hidden');
      assert.deepEqual(result.order, ['clip', 'title', 'footer', 'body', 'clip']);
      assert.deepEqual(result.hit, [...result.ids, 'ok']);
      assert.deepEqual(result.before, [[5, 8, 42, 20], [52, 10, 55, 20], [6, 40, 105, 20],
        [4, 6, 100, 20], [4, 126, 120, 20], [4, 26, 110, 20]]);
      assert.deepEqual(result.edited, result.before);
      assert.deepEqual(result.restored, result.before);
    } finally { await page.close(); }
  }
}

async function frozenStack(browser, cli, out) {
  const src = path.join(out, 'frozen.pagx'), dst = path.join(out, 'frozen.html');
  fs.writeFileSync(src, `<pagx width="360" height="260">
    <Layer id="shell" width="320" height="220" x="20" y="20" data-node-type="15" layout="vertical">
      <Layer id="body" width="320" height="180" top="40" left="0" includeInLayout="false"
             data-stack-positioning="auto" data-stack-child-align-self="stretch"
             data-cocraft-height-size-type="fill" data-stack-child-primary-grow="1">
        <Rectangle size="320,180" position="160,90"/><Fill color="#EEEEEE"/>
      </Layer>
      <Layer id="bar" width="320" height="40" top="0" left="0" includeInLayout="false"
             data-stack-positioning="auto" data-cocraft-width-size-type="fill">
        <Layer name="__layout" left="0" right="0" top="0" bottom="0" layout="horizontal"
               alignment="center" padding="0,12" arrangement="spaceBetween">
          <Layer id="logo" width="120" height="32" left="0" top="4" includeInLayout="false"
                 data-stack-positioning="auto" layout="horizontal" padding="0,8">
            <Layer id="label" width="50" height="20" left="0" top="6" includeInLayout="false"
                   data-stack-positioning="auto"><Text text="Title"/></Layer>
            <Layer id="badge" width="20" height="20" left="54" top="6" includeInLayout="false"
                   data-stack-positioning="auto"><Rectangle size="20,20" position="10,10"/>
              <Fill color="#ABCDEF"/></Layer>
          </Layer>
          <Layer id="end" width="24" height="24" left="272" top="8" includeInLayout="false"
                 data-stack-positioning="auto"><Rectangle size="24,24" position="12,12"/>
            <Fill color="#123456"/></Layer>
          <Layer id="rule" width="320" height="1" left="-12" top="39" includeInLayout="false"
                 data-stack-positioning="absolute"><Rectangle size="320,1" position="160,0.5"/>
            <Fill color="#000000"/></Layer>
        </Layer>
      </Layer>
    </Layer></pagx>`);
  for (const scope of [[], ['--html-document']]) {
    execFileSync(cli, ['export', '--html-profile', 'd2c', ...scope, '--html-fit', 'none',
      '--input', src, '--output', dst]);
    const page = await openPage(browser, dst, 400);
    try {
      const actual = await page.evaluate(() => {
        const get = id => document.querySelector('[data-node-id="' + id + '"]');
        const shell = get('body').parentElement;
        const bounds = el => el.getBoundingClientRect();
        const measure = () => {
          const { x, y } = bounds(shell);
          const bar = bounds(get('bar')), body = bounds(get('body'));
          const xs = ['logo', 'label', 'badge', 'end', 'rule'].map(id => bounds(get(id)).x - x);
          const hit = document.elementFromPoint(x + 290, y + 14)?.dataset.nodeId;
          return [bar.y - y, bar.height, body.y - y, body.height, ...xs, hit];
        };
        const before = measure();
        shell.style.height = '320px';
        return [before, measure()];
      });
      assert.deepEqual(actual, [[0, 40, 40, 180, 12, 20, 74, 284, 0, 'end'],
        [0, 40, 40, 280, 12, 20, 74, 284, 0, 'end']]);
    } finally { await page.close(); }
  }
}

async function implicitVectorBounds(browser, cli, out) {
  const src = path.join(out, 'implicit.pagx'), dst = path.join(out, 'implicit.html');
  // The icon spans two groups. The mask viewport is larger than the child it clips.
  fs.writeFileSync(src, `<pagx width="180" height="80">
    <Layer id="frame" width="180" height="80" data-node-type="15">
      <Rectangle position="90,40" size="180,80"/><Fill color="#FFFFFF"/>
      <Layer id="icon" matrix="1,0,0,1,10,24">
        <Group><Path data="M2 4H12V24H2Z"/><Fill color="#FF0000"/></Group>
        <Group position="18,4"><Path data="M0 0H10V20H0Z"/><Fill color="#0000FF"/></Group>
      </Layer>
      <Layer id="panel" width="100" height="60" matrix="1,0,0,1,60,10" data-node-type="4">
        <Layer id="under" data-role="button" x="80" y="40" width="12" height="12">
          <Rectangle size="12,12" position="6,6"/><Fill color="#FF6600"/>
        </Layer>
        <Layer id="mask" name="__clip_mask" visible="false">
          <Path data="M20 0H80Q100 0 100 20V40Q100 60 80 60H20Q0 60 0 40V20Q0 0 20 0Z"/>
          <Fill color="#FFFFFF"/>
        </Layer>
        <Layer id="clip" name="__clip" layout="horizontal" alignment="start" left="0" right="0" top="0" bottom="0"
          scrollRect="0,0,100,60" mask="@mask" maskType="contour">
          <Layer id="tile" width="70" height="30">
            <Rectangle size="70,30" position="35,15"/><Fill color="#00FF00"/>
          </Layer>
        </Layer>
      </Layer>
    </Layer></pagx>`);
  execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', 'none', '--html-svg-icons',
    '--input', src, '--output', dst]);
  for (const scale of [1, 2]) {
    const page = await openPage(browser, dst, 180, 80, scale);
    try {
      const png = await page.screenshot({ encoding: 'base64' });
      const { boxes, pixels, hits } = await page.evaluate(async png => {
        const boxes = ['icon', 'clip', 'tile'].map(id => {
          const rect = document.querySelector('.page [data-node-id="' + id + '"]').getBoundingClientRect();
          return [rect.x, rect.y, rect.width, rect.height];
        });
        const img = new Image();
        img.src = 'data:image/png;base64,' + png;
        await img.decode();
        const ctx = new OffscreenCanvas(180, 80).getContext('2d');
        ctx.drawImage(img, 0, 0, 180, 80);
        // Both icon paths, the space between them, the clipped corner and the mask interior.
        const pixels = [[16, 36], [32, 36], [25, 36], [61, 11], [85, 25]].map(([x, y]) =>
          [...ctx.getImageData(x, y, 1, 1).data]);
        const hits = [[145, 55], [85, 25]].map(([x, y]) =>
          document.elementFromPoint(x, y).closest('[data-node-id]')?.dataset.nodeId);
        return { boxes, pixels, hits };
      }, png);
      assert.deepEqual(hits, ['under', 'tile']);
      assert.deepEqual(boxes, [[12, 28, 26, 20], [60, 10, 100, 60], [60, 10, 70, 30]]);
      assert.deepEqual(pixels, [[255, 0, 0, 255], [0, 0, 255, 255], [255, 255, 255, 255],
        [255, 255, 255, 255], [0, 255, 0, 255]]);
    } finally { await page.close(); }
  }
}

async function responsive(browser, args) {
  const [cli, fragmentPair, out] = args;
  assert(out, 'responsive PAGX_CLI FRAGMENT_PAIR OUTPUT_DIR');
  fs.mkdirSync(out, { recursive: true });
  await themedPaint(browser, cli, out);
  await editablePaintLayers(browser, cli, out);
  await visibilityLayout(browser, cli, out);
  await visibilityPixels(browser, cli, out);
  await scaledCoverage(browser, cli, out);
  await insetCoverage(browser, cli, out);
  await textBoxLayout(browser, cli, out);
  await localFlow(browser, cli, out);
  await boundedColumn(browser, cli, out);
  await paintedLayout(browser, cli, out);
  await frozenStack(browser, cli, out);
  await implicitVectorBounds(browser, cli, out);
  const near = (v, expected) => assert(Math.abs(v - expected) <= 0.5, v + ' differs from ' + expected);
  const page = await openPage(browser, fragmentPair, 900);
  try {
    const values = await page.evaluate(() => {
      const [a, b] = document.querySelectorAll('[data-pagx-d2c]');
      const box = e => e.getBoundingClientRect();
      const offset = root => box(root.querySelectorAll('p')[1]).top - box(root).top;
      const before = [offset(a), offset(b)];
      a.querySelector('p').textContent = 'Change the text length. '.repeat(30);
      const ids = Array.from(document.querySelectorAll('[id]'), e => e.id);
      return { before, after: [offset(a), offset(b)],
        widths: [a, b].map(root => box(root.querySelector('.page')).width),
        font: getComputedStyle(document.documentElement).fontSize,
        hostMargin: getComputedStyle(document.querySelector('#host')).marginTop,
        unique: ids.length === new Set(ids).size,
        local: [a, b].every(root => Array.from(root.querySelectorAll('use')).every(
          use => root.contains(document.getElementById(use.getAttribute('href').slice(1))))) };
    });
    near(values.widths[0], 240);
    near(values.widths[1], 375);
    assert(values.after[0] > values.before[0] + 100);
    near(values.after[1], values.before[1]);
    assert.equal(values.font, '19px');
    assert(parseFloat(values.hostMargin) > 0 && values.unique && values.local);
  } finally {
    await page.close();
  }
  const layoutSource = path.join(out, 'layout.pagx');
  const layoutPage = path.join(out, 'layout.html');
  fs.writeFileSync(layoutSource, `<pagx width="320" height="180">
    <Layer name="Layout" width="320" height="180" data-node-type="15" layout="vertical" gap="-4">
      <Layer width="100" height="20" data-node-type="13"><TextBox width="100" lineHeight="20" data-max-lines="1" data-text-truncation="1"><Text text="Short" fontSize="16"/></TextBox></Layer>
      <Layer width="100" height="30" scrollRect="0,0,100,30" data-component-id="viewport" layout="vertical">
        <Layer width="100" height="20" data-node-type="13"><TextBox width="100" lineHeight="20"><Text text="Body text" fontSize="16"/></TextBox></Layer>
        <Layer width="50" height="20" data-node-type="13" includeInLayout="false" x="80" y="30"><Text text="Edge" fontSize="16"/></Layer>
      </Layer>
    </Layer></pagx>`);
  execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', 'none',
    '--input', layoutSource, '--output', layoutPage]);
  const layout = await openPage(browser, layoutPage, 375);
  try {
    const dimensions = await layout.evaluate(() => {
      const single = document.querySelector('.page p');
      const clip = document.querySelector('[data-comp-id="viewport"]');
      const text = clip.querySelector('p');
      const before = single.offsetHeight;
      single.textContent = 'Long single-line title '.repeat(40);
      text.textContent = 'Wrapped body '.repeat(30);
      return { before, after: single.offsetHeight, ellipsis: getComputedStyle(single).textOverflow,
        truncated: single.scrollWidth > single.clientWidth, clipped: getComputedStyle(clip).overflow,
        window: clip.clientHeight, body: clip.scrollHeight,
        gap: clip.getBoundingClientRect().top - single.getBoundingClientRect().bottom };
    });
    near(dimensions.gap, -4);
    near(dimensions.after, dimensions.before);
    near(dimensions.window, 30);
    assert.equal(dimensions.ellipsis, 'ellipsis');
    assert.equal(dimensions.clipped, 'hidden');
    assert(dimensions.truncated && dimensions.body > dimensions.window);
  } finally {
    await layout.close();
  }
  for (const design of [750, 751]) {
    const src = path.join(out, design + '.pagx');
    fs.writeFileSync(src, '<pagx width="' + design + '" height="100"><Layer><Text text="Fit"/></Layer></pagx>');
    for (const fit of ['auto', 'rem', 'vw', 'scale', 'zoom', 'none']) {
      const dst = path.join(out, design + '-' + fit + '.html');
      execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', fit, '--input', src, '--output', dst]);
      for (const viewport of [375, 1000]) {
        const fitPage = await openPage(browser, dst, viewport);
        try {
          const actual = await fitPage.$eval('.page', el => el.getBoundingClientRect().width);
          near(actual, fit === 'none' ? design : Math.min(viewport, design));
        } finally {
          await fitPage.close();
        }
      }
    }
  }
  console.log('Passed theme fallbacks, visibility pixels, flex and grid hit testing, fragment isolation, text sizing and 24 viewport/fit checks.');
}

async function editableTextBoxes(browser, cli, out) {
  const source = path.join(out, 'editable-boxes.pagx');
  const html = path.join(out, 'editable-boxes.html');
  const copy = '<Text text="Alpha Beta Gamma Delta" fontFamily="Arial" fontSize="16"/><Fill color="#002244"/>';
  fs.writeFileSync(source, '<pagx width="330" height="600"><Layer layout="vertical" width="330">' +
    '<Layer id="fixed" width="250" height="120"><TextBox width="75" height="100" lineHeight="22">' + copy + '</TextBox></Layer>' +
    '<Layer id="percent" width="250" height="100"><TextBox width="50%" left="7" padding="3,4" lineHeight="22">' + copy + '</TextBox></Layer>' +
    '<Layer id="edges" width="250" height="100"><TextBox left="10" right="20" top="8">' + copy + '</TextBox></Layer>' +
    '<Layer id="intrinsic" width="60" height="30"><TextBox>' + copy + '</TextBox></Layer>' +
    '<Layer id="anchor" width="250" height="30"><TextBox left="125" width="0" textAlign="center">' + copy + '</TextBox></Layer>' +
    '<Layer id="grow" width="250" data-text-auto-resize="height"><TextBox width="75" lineHeight="22">' + copy + '</TextBox></Layer>' +
    '<Layer id="next" width="30" height="10"><Rectangle size="30,10"/><Fill color="#000000"/></Layer></Layer></pagx>');
  execFileSync(cli, ['export', '--input', source, '--output', html, '--html-layout', 'infer',
    '--html-text', 'editable', '--html-semantics', '--html-fit', 'none']);
  const page = await openPage(browser, html, 330);
  try {
    const result = await page.evaluate(async () => {
      await document.fonts.ready;
      const byId = id => document.getElementById(id);
      const text = id => byId(id).querySelector('[data-pagx-editable]');
      const rect = el => el.getBoundingClientRect();
      const settle = () => new Promise(done => requestAnimationFrame(() => requestAnimationFrame(done)));
      const range = document.createRange();
      const lineCount = id => {
        range.selectNodeContents(text(id));
        return new Set(Array.from(range.getClientRects(), r => r.top)).size;
      };
      const anchor = rect(text('anchor'));
      const anchorCenter = anchor.left + anchor.width / 2 - rect(byId('anchor')).left;
      const boxes = () => ['percent', 'edges'].map(id => {
        const r = rect(text(id)), owner = rect(byId(id));
        return [r.width, r.left - owner.left, r.top - owner.top];
      });
      const before = boxes();
      for (const id of ['percent', 'edges']) byId(id).style.width = '180px';
      await settle();
      const after = boxes();
      const growing = text('grow'), original = growing.textContent;
      const measure = () => [rect(byId('grow')).height, rect(byId('next')).top];
      const initial = measure();
      growing.textContent = original.repeat(3);
      await settle();
      const edited = measure();
      growing.textContent = original;
      await settle();
      return { lines: ['fixed', 'intrinsic', 'anchor'].map(lineCount), anchorCenter,
        fixed: [rect(byId('fixed')).width, rect(text('fixed')).width], before, after,
        padding: getComputedStyle(text('percent')).paddingLeft, initial, edited, restored: measure() };
    });
    assert.deepEqual(result.lines, [4, 1, 1]);
    assert(Math.abs(result.anchorCenter - 125) < 0.5);
    assert.deepEqual(result.fixed, [250, 75]);
    assert.deepEqual(result.before, [[125, 7, 0], [220, 10, 8]]);
    assert.deepEqual(result.after, [[90, 7, 0], [150, 10, 8]]);
    assert.equal(result.padding, '4px');
    assert(result.edited[0] > result.initial[0]);
    assert.equal(result.edited[0] - result.initial[0], result.edited[1] - result.initial[1]);
    assert.deepEqual(result.restored, result.initial);
  } finally { await page.close(); }
}

async function roundedShadow(browser, cli, out) {
  const source = path.join(out, 'rounded-shadow.pagx');
  const html = path.join(out, 'rounded-shadow.html');
  fs.writeFileSync(source, '<pagx width="200" height="140"><Layer width="80" height="60" matrix="1,0,0,1,60,40">' +
    '<Rectangle position="40,30" size="80,60" roundness="20"/><Fill color="#FFFFFF"/>' +
    '<DropShadowStyle color="#002244" spread="15"/></Layer></pagx>');
  execFileSync(cli, ['export', '--input', source, '--output', html, '--html-fit', 'none']);
  const page = await openPage(browser, html, 200);
  try {
    const png = await page.screenshot({clip: {x: 0, y: 0, width: 200, height: 140}, encoding: 'base64'});
    const colors = await page.evaluate(async data => {
      const img = new Image();
      img.src = 'data:image/png;base64,' + data;
      await img.decode();
      const ctx = new OffscreenCanvas(200, 140).getContext('2d');
      ctx.drawImage(img, 0, 0);
      // Sample both sides of the rounded outline at all four corners.
      return [[50, 33], [60, 35]].map(([x, y]) =>
        [[x, y], [199 - x, y], [x, 139 - y], [199 - x, 139 - y]].map(([cx, cy]) =>
          Array.from(ctx.getImageData(cx, cy, 1, 1).data)));
    }, png);
    for (const pixel of colors[0]) assert.deepEqual(pixel, [255, 255, 255, 255]);
    for (const pixel of colors[1]) assert.deepEqual(pixel, [0, 34, 68, 255]);
  } finally { await page.close(); }
}

// Exercises the shared paint writer with independently selected design features. An optional
// corpus directory adds the real artboard edit to the self-contained fragment and fit fixtures.
async function integrated(browser, [cli, fragmentPair, out, corpusDir]) {
  assert(out, 'integrated PAGX_CLI FRAGMENT_PAIR OUTPUT_DIR [PAGXTEST_DIRECTORY]');
  fs.mkdirSync(out, { recursive: true });
  await editableTextBoxes(browser, cli, out);
  await roundedShadow(browser, cli, out);
  const pair = await openPage(browser, fragmentPair, 900);
  try {
    const result = await pair.evaluate(() => {
      const roots = Array.from(document.querySelectorAll('[data-pagx-scope]'));
      const uses = roots.map(root => root.querySelector('use'));
      roots[0].style.setProperty('--brand', '#abcdef');
      return {
        widths: roots.map(r => r.querySelector('[data-pagx-version]').getBoundingClientRect().width),
        colors: uses.map(u => getComputedStyle(u).fill),
        ids: Array.from(document.querySelectorAll('[id]'), e => e.id),
        local: uses.every((u, i) => roots[i].contains(document.getElementById(u.getAttribute('href').slice(1)))),
        templates: roots.map(r => r.querySelectorAll('template[data-comp]').length),
        hostFont: getComputedStyle(document.body).fontSize,
      };
    });
    assert.deepEqual(result.widths.map(Math.round), [240, 375]);
    assert.deepEqual(result.colors, ['rgb(171, 205, 239)', 'rgb(18, 52, 86)']);
    assert.deepEqual(result.templates, [1, 1]);
    assert.equal(new Set(result.ids).size, result.ids.length);
    assert(result.local);
    assert.equal(result.hostFont, '19px');
  } finally { await pair.close(); }
  for (const design of [750, 751]) {
    const input = path.join(out, 'fit-' + design + '.pagx');
    fs.writeFileSync(input, '<pagx width="' + design + '" height="90"><Layer><Text text="Fit"/></Layer></pagx>');
    for (const fit of ['auto', 'rem', 'vw', 'scale', 'zoom', 'none']) {
      const output = path.join(out, 'fit-' + design + '-' + fit + '.html');
      const report = execFileSync(cli, ['export', '--input', input, '--output', output, '--html-fit', fit, '--html-report'], {encoding:'utf8'});
      const expected = fit === 'auto' ? (design <= 750 ? 'rem' : 'scale') : fit;
      assert(report.includes('fit=' + expected));
      const page = await openPage(browser, output, 375);
      try {
        const width = await page.$eval('[data-pagx-version]', e => e.getBoundingClientRect().width);
        assert(Math.abs(width - (fit === 'none' ? design : 375)) <= 0.5, design + '/' + fit + ' width ' + width);
      } finally { await page.close(); }
    }
  }
  const labels = path.join(out, 'labels.pagx');
  const labelsHTML = path.join(out, 'labels.html');
  fs.writeFileSync(labels, '<pagx width="220" height="60"><Layer width="220" height="60">' +
    '<Layer id="first-label" x="12" y="10" width="60" height="20"><Text text="One"/><Fill color="#222222"/></Layer>' +
    '<Layer id="next-label" x="92" y="15" width="50" height="20"><Text text="Two"/><Fill color="#222222"/></Layer>' +
    '</Layer></pagx>');
  execFileSync(cli, ['export', '--input', labels, '--output', labelsHTML, '--html-layout', 'infer',
    '--html-semantics', '--html-text', 'editable']);
  const labelPage = await openPage(browser, labelsHTML, 220);
  try {
    const origins = await labelPage.$$eval('p[data-pagx-editable]', items => items.map(e => {
      const rect = e.getBoundingClientRect();
      return [rect.left, rect.top];
    }));
    assert.deepEqual(origins, [[12, 10], [92, 15]]);
  } finally { await labelPage.close(); }
  if (corpusDir) {
    const input = path.join(corpusDir, '行业-零售.pagx');
    const output = path.join(out, 'retail.html');
    execFileSync(cli, ['export','--input',input,'--output',output,'--html-frame-index','1','--html-fit','none',
      '--html-layout','infer','--html-text','editable','--html-semantics','--html-source-map']);
    const page = await openPage(browser, output, 1920);
    try {
      const sizes = await page.evaluate(async () => {
        const text = document.querySelector('p[data-node-id="301:4546"]');
        const next = document.querySelector('[data-node-id="301:4572"]');
        const original = text.textContent;
        if (!original.startsWith('冲破纸质流转') || document.querySelector('.ph')) throw Error('missing real content');
        const measure = () => [text.offsetHeight, next.getBoundingClientRect().top];
        const settle = () => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
        const before = measure();
        text.textContent = original.repeat(3);
        await settle();
        const after = measure();
        text.textContent = original;
        await settle();
        return [before, after, measure()];
      });
      assert.deepEqual(sizes[0], sizes[2]);
      assert(sizes[1][0] - sizes[0][0] > 0);
      assert.equal(sizes[1][0] - sizes[0][0], sizes[1][1] - sizes[0][1]);
      console.log('Retail paragraph and downstream heading', sizes);
    } finally { await page.close(); }
    const form = path.join(out, 'form.html');
    execFileSync(cli, ['export', '--input', path.join(corpusDir, '1111.pagx'), '--output', form,
      '--html-frame-index', '1', '--html-controls']);
    const formPage = await openPage(browser, form, 1920);
    try {
      const fields = await formPage.$$eval('input', inputs => inputs.map(input =>
        ({id: input.id, type: input.type, hint: input.placeholder, label: input.getAttribute('aria-label')})));
      assert.deepEqual(fields.map(field => field.type), ['text', 'email', 'text']);
      assert(fields.every(field => field.hint && field.hint === field.label));
      const restored = path.join(out, 'form-roundtrip.pagx');
      execFileSync(cli, ['import', form, '--html-no-snapshot', '--output', restored]);
      const texts = await formPage.evaluate((xml, ids) => {
        const doc = new DOMParser().parseFromString(xml, 'application/xml');
        const layers = Array.from(doc.getElementsByTagName('Layer'));
        return ids.map(id => layers.filter(l => l.getAttribute('id') === id).map(l =>
          Array.from(l.getElementsByTagName('Text'), t => t.getAttribute('text'))));
      }, fs.readFileSync(restored, 'utf8'), fields.map(field => field.id));
      assert.deepEqual(texts, fields.map(field => [[field.hint]]));
    } finally { await formPage.close(); }
  }
  console.log('Passed shared writer fragment isolation, themed symbols, templates and 12 viewport configurations.');
}

// Export the first artboard of each input through the public CLI. Capture the full design
// rectangle rather than the original document canvas, which can be mostly empty.
async function fidelityCorpus(browser, [cli, inputs, out]) {
  assert(cli && inputs && out, 'fidelity CLI PAGX_DIRECTORY OUTPUT_DIRECTORY');
  const files = fs.readdirSync(inputs).filter(name => name.endsWith('.pagx')).sort();
  assert(files.length > 0, 'no PAGX inputs');
  const modes = {
    source: [],
    mapped: ['--html-source-map'],
    editable: ['--html-layout', 'infer', '--html-text', 'editable', '--html-semantics', '--html-source-map'],
  };
  for (const mode of Object.keys(modes)) fs.mkdirSync(path.join(out, mode), { recursive: true });
  const counts = [];
  const viewer = await browser.newPage();
  try {
    for (const file of files) {
      const stem = path.basename(file, '.pagx');
      const stats = { file, editable: 0, layouts: 0, placeholders: 0 };
      const snapshots = {};
      for (const [mode, flags] of Object.entries(modes)) {
        const base = path.join(out, mode, stem);
        const log = execFileSync(cli, ['export', '--input', path.join(inputs, file), '--output', base + '.html',
          '--html-frame-index', '1', '--html-fit', 'none', '--html-report', ...flags], {encoding: 'utf8'});
        fs.writeFileSync(base + '.log', log);
        const size = / width=([\d.]+) height=([\d.]+)/.exec(log);
        assert(size, 'missing frame dimensions for ' + file);
        const width = Math.ceil(Number(size[1])), height = Math.ceil(Number(size[2]));
        const page = await openPage(browser, base + '.html', width);
        try {
          await page.setViewport({width, height, deviceScaleFactor: 1});
          await page.evaluate(async () => {
            await Promise.all(Array.from(document.fonts, face => face.load()));
            await document.fonts.ready;
            await new Promise(done => requestAnimationFrame(() => requestAnimationFrame(done)));
          });
          if (mode === 'editable') {
            Object.assign(stats, await page.evaluate(() => ({
              editable: document.querySelectorAll('[data-pagx-editable]').length,
              layouts: document.querySelectorAll('[data-pagx-layout]').length,
              placeholders: document.querySelectorAll('.ph').length,
            })));
            assert.equal(stats.placeholders, 0, file + ' render mode created an asset slot');
          }
          const png = await page.screenshot({path: base + '.png', omitBackground: true});
          snapshots[mode] = Buffer.from(png).toString('base64');
        } finally { await page.close(); }
      }
      const differences = await viewer.evaluate(async data => {
        const contexts = [];
        let width, height;
        for (const name of ['source', 'mapped', 'editable']) {
          const img = new Image();
          img.src = 'data:image/png;base64,' + data[name];
          await img.decode();
          width = img.naturalWidth;
          height = img.naturalHeight;
          const canvas = new OffscreenCanvas(width, height);
          const ctx = canvas.getContext('2d', {willReadFrequently: true});
          ctx.fillStyle = 'white';
          ctx.fillRect(0, 0, width, height);
          ctx.drawImage(img, 0, 0);
          contexts.push(ctx);
        }
        const changes = [0, 0];
        for (let y = 0; y < height; y += 128) {
          const rows = contexts.map(c => c.getImageData(0, y, width, Math.min(128, height - y)).data);
          for (let i = 0; i < rows[0].length; i += 4) {
            for (let k = 1; k < rows.length; k++) {
              for (let ch = 0; ch < 3; ch++) {
                if (Math.abs(rows[0][i + ch] - rows[k][i + ch]) > 16) { ++changes[k - 1]; break; }
              }
            }
          }
        }
        return {width, height, mappedPixelsOver16: changes[0], editablePixelsOver16: changes[1]};
      }, snapshots);
      Object.assign(stats, differences);
      counts.push(stats);
      console.log(stats.file, stats);
    }
  } finally { await viewer.close(); }
  fs.writeFileSync(path.join(out, 'summary.json'), JSON.stringify(counts, null, 2) + '\n');
}

// Exercise the slot contract locally. pagx render supplies a known composite instead of
// requiring editor credentials or a network connection. Only this test needs a render device.
async function sharedHandoff(browser, cli, out, resources, badge, adapter, png) {
  const src = path.join(out, 'shared.pagx'), dst = path.join(out, 'shared.html');
  const instance = (id, x, flag) => `<Layer id="${id}" name="Same" x="${x}" y="8" width="80" height="60"
    data-component-id="m" data-component-name="Master" composition="@tile"
    data-component-properties="{&quot;flag&quot;:${flag}}"/>`;
  fs.writeFileSync(src, `<pagx width="260" height="100"><Resources>${resources}
    <Composition id="tile" data-component-id="m" width="80" height="60">${badge}</Composition>
    </Resources><Layer id="root" width="260" height="100" data-node-type="15">
    ${instance('first', 10, false)}
    <Layer id="cover" width="100" height="80"><Rectangle size="100,80" position="50,40"/>
      <Fill color="#FFFFFF"/></Layer>
    ${instance('second', 135, true)}</Layer></pagx>`);
  execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', 'none', '--input', src, '--output', dst]);
  const page = await openPage(browser, dst, 260);
  try {
    const data = await page.evaluate(async (adapter, png) => {
      const { fillHandoff } = await import(adapter);
      const root = document.querySelector('.page');
      const slots = [...root.querySelectorAll('[data-export]')];
      const defs = document.querySelector('template[data-pagx-source-map]').content;
      const def = ref => defs.querySelector('[data-pagx-source-def="' + ref + '"]').dataset;
      const origins = slots.map(({ dataset: d }) => {
        const source = def(d.pagxSourceRef);
        return [d.nodeId, source.nodeId, source.name, d.componentName, def(source.pagxCompositionRef).nodeId,
          JSON.parse(d.componentProperties).flag, source.componentProperties === d.componentProperties];
      });
      const hit = el => {
        const { left, top, width, height } = el.getBoundingClientRect();
        return document.elementFromPoint(left + width / 2, top + height / 2).closest('[data-node-id]').dataset.nodeId;
      };
      const before = slots.map(hit);
      const attempt = await fillHandoff(root, async requests =>
        new Map(requests.filter(r => r.nodeId === 'second').map(r => [r.key, png])));
      const image = slots[1].firstElementChild;
      const retry = await fillHandoff(root, async requests => new Map(requests.map(r => [r.key, png])));
      return { origins, owners: new Set(slots.map(s => s.dataset.pagxOwner)).size,
        before, after: slots.map(hit), failed: attempt.failed.map(f => f.request.nodeId),
        retry: [retry.requests, retry.filled], preserved: image?.complete && image === slots[1].firstElementChild };
    }, adapter, png);
    assert.deepEqual(data, {
      origins: [['first', 'first', 'Same', 'Master', 'tile', false, true],
        ['second', 'second', 'Same', 'Master', 'tile', true, true]],
      owners: 2, before: ['cover', 'second'], after: ['cover', 'second'],
      failed: ['first'], retry: [1, 1], preserved: true,
    });
  } finally { await page.close(); }
}

async function ardotHandoff(page, adapter, ardot, png) {
  const entry = fs.readFileSync(path.resolve(__dirname, '../tools/pagx2html/ardot-page.mjs'), 'utf8')
    .replace('./ardot.mjs', ardot).replace('./handoff.mjs', adapter);
  const mod = 'data:text/javascript;base64,' + Buffer.from(entry).toString('base64');
  const result = await page.evaluate(async (mod, png) => {
    const { exportArdotPage, fillArdotPage } = await import(mod);
    const outer = '7:8', inner = '7:8;9:2', id = '7:8;9:2;3:4';
    const scoped = [outer, inner, id].join('__');
    const mount = document.createElement('div');
    document.body.append(mount);
    mount.innerHTML = `<div class="page-wrap">
      <div class="page" data-node-id="clip" data-pagx-source-ref="2">
        <div class="ph" data-node-type="4" data-export="png" data-node-id="${scoped}"
          data-pagx-owner="2" data-pagx-source-ref="5" style="width:80px;height:60px"></div>
      </div></div>
      <template data-comp="unused"></template>
      <template data-pagx-source-map>
        <span data-pagx-source-ref="1"></span>
        <span data-pagx-source-def="1" data-node-id="1:2"><span data-pagx-source-ref="2"></span></span>
        <span data-pagx-source-def="2" data-node-id="clip"><span data-pagx-source-ref="3"></span></span>
        <span data-pagx-source-def="3" data-node-id="${outer}" data-node-type="16">
          <span data-pagx-source-ref="4"></span></span>
        <span data-pagx-source-def="4" data-node-id="${outer}__${inner}" data-node-type="16">
          <span data-pagx-source-ref="5"></span></span>
        <span data-pagx-source-def="5" data-node-id="${scoped}" data-node-type="4"></span>
      </template>`;
    const frame = mount.querySelector('.page'), slot = frame.firstElementChild;
    const defs = mount.querySelector('[data-pagx-source-map]').content;
    const def = defs.querySelector('[data-pagx-source-def="5"]');
    const calls = [];
    const options = {
      frameId: '1:2', revision: () => 'day-v1',
      callTool({arguments: args}) {
        calls.push([args.format, ...args.nodeIds]);
        return {exportedFiles: args.format === 'pagx' ? {'1:2': 'frame.pagx'} : {[id]: 'badge.png'}};
      },
      assetURL: file => file === 'badge.png' ? png : undefined,
      openPage: file => file === 'frame.pagx' ? frame : undefined,
    };
    const legacy = {...options, allowLegacyScopedIds: true};
    const blocked = async opts => {
      const result = await fillArdotPage(frame, opts);
      return result.failed.length === 1 && slot.matches('.ph:empty') && !calls.length;
    };
    const rejected = [await blocked(options)];
    def.dataset.ardotNodeId = '7:8;9:2;3:5';
    rejected.push(await blocked(legacy));
    delete def.dataset.ardotNodeId;
    for (const bad of ['7:8__7:80;9:2__7:80;9:2;3:4', '7:8__7:8;9:2', scoped + '__slot',
      '7:8__7:8;9:2__7:8;9:20;3:4']) {
      slot.dataset.nodeId = def.dataset.nodeId = bad;
      rejected.push(await blocked(legacy));
    }
    slot.dataset.nodeId = def.dataset.nodeId = scoped;
    const alias = def.cloneNode();
    alias.dataset.pagxSourceDef = '6';
    defs.append(alias);
    rejected.push(await blocked(legacy));
    alias.remove();
    const edge = defs.querySelector('[data-pagx-source-ref="5"]').cloneNode();
    def.append(edge);
    rejected.push(await blocked(legacy));
    edge.remove();
    def.dataset.ardotNodeId = id;
    const backup = slot.cloneNode();
    const current = await exportArdotPage(options);
    const placed = !!slot.querySelector('img');
    slot.replaceWith(backup);
    delete def.dataset.ardotNodeId;
    const previous = await fillArdotPage(frame, legacy);
    // A 32x24 design slot displayed at twice its original size. The 2x PNG
    // includes asymmetric effect outsets and must not enlarge the layout box.
    const expanded = backup.cloneNode(false);
    expanded.classList.add('ph');
    expanded.dataset.pagxAssetWidth = '32';
    expanded.dataset.pagxAssetHeight = '24';
    expanded.style.cssText = 'width:64px;height:48px';
    backup.replaceWith(expanded);
    const render = bounds => fillArdotPage(frame, {...legacy, scale: 2, assetURL: () => ({url: png, bounds})});
    const bounds = {x: -5, y: -2, width: 40, height: 30};
    const failures = [];
    for (const invalid of [undefined, {...bounds, x: NaN}, {...bounds, height: 31}]) {
      const attempt = await render(invalid);
      failures.push(attempt.failed.length === 1 && expanded.matches('.ph:empty'));
    }
    const correct = await render(bounds);
    const rect = () => {
      const box = expanded.getBoundingClientRect(), img = expanded.firstChild.getBoundingClientRect();
      return [box.width, box.height, img.x - box.x, img.y - box.y, img.width, img.height].map(Math.round);
    };
    const large = rect();
    expanded.style.width = '32px';
    expanded.style.height = '24px';
    return {calls, placed, rejected, filled: [current.filled, previous.filled, correct.filled],
      failures, large, small: rect()};
  }, mod, png);
  assert.deepEqual(result, {calls: [['pagx', '1:2'], ...Array(6).fill(['png', '7:8;9:2;3:4'])],
    placed: true, rejected: Array(8).fill(true), filled: [1, 1, 1], failures: [true, true, true],
    large: [64, 48, -10, -4, 80, 60], small: [32, 24, -5, -2, 40, 30]});
}

async function handoff(browser, [cli, out]) {
  assert(out, 'handoff PAGX_CLI OUTPUT_DIR');
  fs.mkdirSync(out, { recursive: true });
  for (const [name, color] of [['base', '#FF0000'], ['overlay', '#0000FF']]) {
    const file = path.join(out, name + '.pagx');
    fs.writeFileSync(file, `<pagx width="80" height="60"><Layer>
      <Rectangle position="40,30" size="80,60"/><Fill color="${color}"/></Layer></pagx>`);
    execFileSync(cli, ['render', file, '-o', path.join(out, name + '.png')]);
  }
  const src = path.join(out, 'compound.pagx'), dst = path.join(out, 'compound.html');
  const resources = '<Image id="base" source="base.png"/><Image id="overlay" source="overlay.png"/>';
  const badge = `<Layer id="20:1" name="Photo badge" width="80" height="60" data-node-type="4">
      <Layer id="20:2" width="80" height="60"><Rectangle size="80,60" position="40,30"/>
        <Fill><ImagePattern image="@base"/></Fill></Layer>
      <Layer id="20:3" x="20" y="20" alpha="0.5" width="40" height="40">
        <Ellipse size="40,40" position="20,20"/><Fill><ImagePattern image="@overlay"/></Fill></Layer>
    </Layer>`;
  fs.writeFileSync(src, `<pagx width="260" height="100"><Resources>${resources}</Resources>
    <Layer width="260" height="100" layout="horizontal" gap="8" data-node-type="15">
    ${badge}<Layer id="caption"><TextBox width="140" height="20"><Text text="Badge caption"/></TextBox></Layer>
    </Layer></pagx>`);
  execFileSync(cli, ['export', '--html-profile', 'd2c', '--html-fit', 'none', '--input', src, '--output', dst]);
  const page = await openPage(browser, dst, 260);
  try {
    const slot = await page.evaluate(() => {
      const slots = document.querySelectorAll('.page [data-export]');
      const d = slots[0].dataset;
      const defs = document.querySelector('template[data-pagx-source-map]').content;
      const def = ref => defs.querySelector('[data-pagx-source-def="' + ref + '"]');
      const root = def(d.pagxSourceRef);
      return { count: slots.length, id: d.nodeId, name: d.ph, format: d.export, source: root.dataset.nodeId,
        children: [...root.children].map(e => def(e.dataset.pagxSourceRef).dataset.nodeId),
        caption: document.querySelector('.page [data-node-id="caption"]').textContent };
    });
    assert.deepEqual(slot, { count: 1, id: '20:1', name: 'Photo badge', format: 'png', source: '20:1',
      children: ['20:2', '20:3'], caption: 'Badge caption' });
    const image = path.join(out, 'badge.png');
    execFileSync(cli, ['render', src, '--id', slot.id, '-o', image]);
    const adapter = 'data:text/javascript;base64,' + fs.readFileSync(
      path.resolve(__dirname, '../tools/pagx2html/handoff.mjs'), 'base64');
    const ardot = 'data:text/javascript;base64,' + fs.readFileSync(
      path.resolve(__dirname, '../tools/pagx2html/ardot.mjs'), 'base64');
    const png = 'data:image/png;base64,' + fs.readFileSync(image, 'base64');
    const sizes = await page.evaluate(async (adapter, png) => {
      const { fillHandoff } = await import(adapter);
      const slot = document.querySelector('.page [data-export]');
      const measure = () => [slot.offsetWidth, slot.offsetHeight, slot.nextElementSibling.offsetLeft];
      const before = measure();
      const failed = await fillHandoff(document, async () => new Map());
      const untouched = slot.matches('.ph:empty') && failed.failed[0]?.slot === slot;
      const afterFailure = measure();
      let request;
      const success = await fillHandoff(slot, async ([r]) => {
        request = r;
        return new Map([[r.key, png]]);
      });
      const img = slot.querySelector('img');
      return { before, afterFailure, untouched, after: measure(), size: [img.naturalWidth, img.naturalHeight],
        id: request.nodeId, space: request.space, filled: success.filled };
    }, adapter, png);
    assert.deepEqual(sizes, { before: [80, 60, 88], afterFailure: [80, 60, 88], untouched: true,
      after: [80, 60, 88], size: [80, 60], id: '20:1', space: 'bounds', filled: 1 });
    const pixels = await page.screenshot({ clip: { x: 0, y: 0, width: 80, height: 60 }, encoding: 'base64' });
    const samples = await page.evaluate(async png => {
      const img = new Image();
      img.src = 'data:image/png;base64,' + png;
      await img.decode();
      const ctx = new OffscreenCanvas(80, 60).getContext('2d');
      ctx.drawImage(img, 0, 0);
      return [[5, 5], [21, 21], [40, 40]].map(([x, y]) => [...ctx.getImageData(x, y, 1, 1).data]);
    }, pixels);
    assert.deepEqual(samples.slice(0, 2), [[255, 0, 0, 255], [255, 0, 0, 255]]);
    assert(samples[2].every((v, i) => Math.abs(v - [128, 0, 128, 255][i]) <= 1), JSON.stringify(samples));
    const batches = await page.evaluate(async (adapter, png) => {
      const { fillHandoff } = await import(adapter);
      const root = document.querySelector('.page');
      const template = root.querySelector('[data-export]');
      for (const instance of ['1', '1', '2', '3']) {
        const slot = template.cloneNode(false);
        slot.dataset.pagxInstancePath = instance;
        slot.classList.add('ph', 'ph-img');
        root.append(slot);
      }
      const receiver = async requests => new Map(requests.map(r =>
        [r.key, r.instancePath === '2' ? 'data:image/png;base64,AA==' : png]));
      const options = { batchSize: 2, revision: 'v1', appearanceKey: () => 'unchanged' };
      const first = await fillHandoff(root, receiver, options);
      const retry = await fillHandoff(root, async requests => new Map(requests.map(r => [r.key, png])));
      const done = await fillHandoff(root, receiver, options);
      return [first.requests, first.batches, first.filled, first.failed.length,
        first.failed[0]?.request.instancePath, retry.requests, retry.filled, done.requests];
    }, adapter, png);
    assert.deepEqual(batches, [3, 2, 3, 1, '2', 1, 1, 0]);
    const bridge = await page.evaluate(async (adapter, ardot, png) => {
      const { fillHandoff } = await import(adapter);
      const { createArdotExporter } = await import(ardot);
      const root = document.querySelector('.page');
      const template = root.querySelector('[data-export]');
      const create = () => {
        const copy = template.cloneNode(false);
        copy.classList.add('ph', 'ph-img');
        root.append(copy);
        return copy;
      };
      const slot = create(), calls = [];
      const client = createArdotExporter({
        fileUrl: 'https://test.ardot.tencent.com/file/123',
        callTool: async ({name, arguments: args}) => {
          calls.push([name, args.nodeIds, args.format, args.scale, args.taskId || '']);
          return {content: [{type: 'text', text: args.taskId
            ? 'Exported 1 file(s):\n  20:1 → /art/badge 1.png' : 'status: pending\ntaskId: job-123\nWaiting'}]};
        },
        assetURL: file => file === '/art/badge 1.png' ? png : null,
      });
      let revision = 1;
      const options = {revision: () => revision, appearanceKey: el => el.dataset.theme};
      const stale = [];
      for (const mutate of [() => ++revision, () => slot.dataset.theme = 'night',
        () => slot.dataset.pagxOwner = 'new', () => slot.style.width = '79px']) {
        const r = await fillHandoff(slot, async requests => {
          mutate();
          return new Map([[requests[0].key, png]]);
        }, options);
        stale.push(r.failed.length === 1 && slot.matches('.ph:empty'));
      }
      slot.style.width = '';
      const pending = create();
      let finish;
      const old = fillHandoff(pending, ([r]) => new Promise(resolve => {
        finish = () => resolve(new Map([[r.key, png]]));
      }), options);
      ++revision;
      const newer = await fillHandoff(pending, async ([r]) => new Map([[r.key, png]]), options);
      finish();
      const late = await old;
      const instance = create();
      instance.dataset.pagxInstancePath = '2 3';
      const unresolved = await fillHandoff(instance, client, options);
      const wrongScale = await fillHandoff(slot, client, { ...options, scale: 2 });
      const retry = await fillHandoff(slot, client, options);
      return {stale, calls, unresolved: unresolved.failed.length, filled: retry.filled,
        wrongScale: wrongScale.failed.length, race: [newer.filled, late.failed.length]};
    }, adapter, ardot, png);
    assert.deepEqual(bridge, {stale: [true, true, true, true], unresolved: 1, filled: 1,
      wrongScale: 1, race: [1, 1], calls: [2, 1].flatMap(scale => ['', 'job-123'].map(task =>
        ['export_nodes', ['20:1'], 'png', scale, task]))});
    await ardotHandoff(page, adapter, ardot, png);
    await sharedHandoff(browser, cli, out, resources, badge, adapter, png);
    console.log('Passed compound image handoff, shared instances, source references, geometry and blended pixels.');
  } finally { await page.close(); }
}

async function main() {
  const [mode, ...args] = process.argv.slice(2);
  assert(['compare', 'responsive', 'integrated', 'fidelity', 'handoff'].includes(mode),
    'expected compare, responsive, integrated, fidelity or handoff');
  const browser = await puppeteer.launch({ headless: true, args: ['--no-sandbox', '--hide-scrollbars'] });
  try {
    if (mode === 'compare') await corpus(browser, args);
    else if (mode === 'handoff') await handoff(browser, args);
    else if (mode === 'fidelity') await fidelityCorpus(browser, args);
    else if (mode === 'integrated') await integrated(browser, args);
    else await responsive(browser, args);
  } finally {
    await browser.close();
  }
}
main().catch(error => { console.error(error); process.exitCode = 1; });
