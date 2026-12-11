// Copyright (C) 2026 Tencent. All rights reserved.
'use strict';

const assert = require('node:assert/strict');
const { test } = require('node:test');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const gate = require('./svg_browser_gate');
const root = path.resolve(__dirname, '..');
const origin = 'actual-source-frame-oracle';

function clock(values = {}) {
  return { id: 'root/driver/0', animationId: 'selected', parentId: null, scope: 'root',
    durationUs: 1000000, frameRate: 60, loop: 'loop', evaluationOffsetUs: 0,
    initialElapsedUs: 0, playing: true, keyTimesUs: [0, 250000, 1000000], ...values };
}

function clockSource(clocks) {
  return { version: 1, origin, clocks };
}

function entryAt(matrix, timeUs) {
  return matrix.times.find(function sameTime(entry) { return entry.timeUs === timeUs; });
}

function image(width = 8, height = 8) {
  const data = new Uint8Array(width * height * 4);
  data.fill(255);
  return { width, height, data };
}

function pixel(image, x, y, rgba) {
  image.data.set(rgba, (y * image.width + x) * 4);
}

function thresholds() {
  return { maxPixelDiff: 0.01, maxRgbDelta: 1, minSsim: 0.99,
    maxEdgeDistance: 0.25, maxChannelDelta: 1 };
}

function caseValue(values = {}) {
  return gate.normalizeCase({ pagx: 'resources/cli/svg_browser_anim.pagx', mode: 'static',
    expectedEmpty: false, ...values }, root);
}

function draw() {
  return { id: 'source-draw', kind: 'geometry', pathData: 'M2 2L6 2L6 6L2 6Z',
    inkPathData: 'M2 2L6 2L6 6L2 6Z', matrix: [1, 0, 0, 1, 0, 0],
    bounds: { x: 2, y: 2, width: 4, height: 4 }, inkBounds: { x: 2, y: 2, width: 4, height: 4 },
    pathErrorBound: 0, fillRGBA: [0, 0, 0, 255], strokeRGBA: null, strokeWidth: null,
    fillRule: 'nonzero', dependentPaint: false };
}

function frame(values = {}) {
  return { version: 1, origin, stateSource: 'template-static', mode: 'static', rootSelection: 'default',
    animationId: null, timeUs: 0, canvas: { width: 8, height: 8, scale: 1,
      backgroundRGBA: [255, 255, 255, 255], colorSpace: 'srgb' }, fonts: [], clocks: [],
    resources: [], draws: [draw()], ...values };
}

function certifiedGeometry(sourceEdges) {
  return { sourceOrigin: origin, sourceComplete: true, complete: true, dependentPaint: false,
    witnesses: [], textWitnesses: [],
    sourceDraws: [{ passed: true, certificate: { passed: true, bound: 0 } }], sourceEdges };
}

test('loop uses every key plus true microsecond neighbours over the next complete cycle', function loopMatrix() {
  const matrix = gate.animationTimeMatrix(clockSource([clock()]));
  for (const timeUs of [0, 1, 249999, 250000, 250001, 999999, 1000000, 1000001,
    1249999, 1250000, 1250001, 1999999, 2000000, 2000001]) {
    assert.ok(entryAt(matrix, timeUs), String(timeUs));
  }
  assert.equal(entryAt(matrix, 1000000).contentTimesUs[0].timeUs, 0);
  assert.equal(matrix.windows[0].secondCycleStartUs, 1000000);
  assert.equal(matrix.windows[0].secondCycleEndUs, 2000000);
});

test('pingpong D turn and 2D seam keep exact endpoint and cover 2D through 4D', function pingPongMatrix() {
  const matrix = gate.animationTimeMatrix(clockSource([clock({ loop: 'pingPong' })]));
  for (const timeUs of [999999, 1000000, 1000001, 1999999, 2000000, 2000001,
    2249999, 2250000, 2250001, 2999999, 3000000, 3000001, 3749999, 3750000,
    3750001, 3999999, 4000000, 4000001]) assert.ok(entryAt(matrix, timeUs), String(timeUs));
  assert.equal(entryAt(matrix, 999999).contentTimesUs[0].timeUs, 999999);
  assert.equal(entryAt(matrix, 1000000).contentTimesUs[0].timeUs, 1000000);
  assert.equal(entryAt(matrix, 1000001).contentTimesUs[0].timeUs, 999999);
  assert.equal(entryAt(matrix, 2000000).contentTimesUs[0].timeUs, 0);
  assert.equal(matrix.windows[0].secondCycleStartUs, 2000000);
  assert.equal(matrix.windows[0].secondCycleEndUs, 4000000);
});

test('actual nested clocks retain offsets paused state and independent finite periods', function nestedClocks() {
  const clocks = [clock(), clock({ id: 'slot/driver/0', animationId: 'nested', scope: 'nested',
    parentId: 'root/driver/0', durationUs: 1500000, keyTimesUs: [0, 500000, 1500000],
    evaluationOffsetUs: -250000 }), clock({ id: 'slot/driver/1', animationId: 'paused', scope: 'nested',
    playing: false, evaluationOffsetUs: -250000 })];
  const source = clockSource(clocks);
  const matrix = gate.animationTimeMatrix(source, 256);
  assert.equal(matrix.windows[1].periodUs, 1500000);
  assert.equal(matrix.windows[1].secondCycleStartUs, 2750000);
  assert.ok(matrix.labels.includes('nested-clock'));
  assert.ok(matrix.labels.includes('negative-offset'));
  assert.ok(matrix.labels.includes('paused'));
  for (const entry of matrix.times) assert.equal(entry.contentTimesUs[2].timeUs, 250000);
  assert.ok(matrix.times.length < 256);
  assert.throws(function finiteBudget() { gate.animationTimeMatrix(source, 4); }, /exceeds/);
});

test('Once content clamps before positive offset and after the delayed terminal', function onceOffset() {
  const driver = clock({ loop: 'once', evaluationOffsetUs: 250000, initialElapsedUs: 0 });
  assert.equal(gate.clockContentTime(driver, 0), 0);
  assert.equal(gate.clockContentTime(driver, 249999), 0);
  assert.equal(gate.clockContentTime(driver, 250000), 0);
  assert.equal(gate.clockContentTime(driver, 250001), 1);
  assert.equal(gate.clockContentTime(driver, 1250000), 1000000);
  const matrix = gate.animationTimeMatrix(clockSource([driver]));
  assert.ok(entryAt(matrix, 250000));
  assert.ok(entryAt(matrix, 1250001));
});

test('Single microsecond and large independent clocks never invent an LCM', function finiteClocks() {
  const one = clock({ durationUs: 1, frameRate: 1000000, keyTimesUs: [0, 1], loop: 'pingPong' });
  assert.ok(entryAt(gate.animationTimeMatrix(clockSource([one])), 4));
  const large = [clock({ durationUs: 1000000007, keyTimesUs: [0, 1000000007] }),
    clock({ id: 'root/driver/1', animationId: 'other', durationUs: 1000000009,
      keyTimesUs: [0, 1000000009] })];
  const matrix = gate.animationTimeMatrix(clockSource(large));
  assert.ok(matrix.times.length < 96);
  assert.ok(matrix.times[matrix.times.length - 1].timeUs <= 2000000019);
  assert.throws(function overflow() {
    gate.animationTimeMatrix(clockSource([clock({ durationUs: Number.MAX_SAFE_INTEGER,
      keyTimesUs: [], loop: 'pingPong' })]));
  }, /exact microsecond range/);
});

test('unselected definitions and malformed actual driver certificates are not inferred from XML', function driverRejects() {
  assert.throws(function noActualDrivers() { gate.animationMetadata(path.join(root, 'resources/cli/svg_browser_anim.pagx')); }, /actual source/);
  assert.throws(function duplicateIdentity() { gate.animationMetadata(clockSource([clock(), clock()])); }, /duplicate actual driver/);
  assert.throws(function foreignParent() { gate.animationMetadata(clockSource([clock({ parentId: 'unmounted' })])); }, /unmounted/);
  assert.throws(function cycle() { gate.animationMetadata(clockSource([clock({ parentId: 'root/driver/0' })])); }, /cycle/);
});

test('metrics and weak SSIM or extra device slack cannot weaken the product contract', function strictPolicies() {
  assert.throws(function metrics() { caseValue({ pixelPolicy: 'metrics' }); }, /strict/);
  assert.throws(function weakSsim() { caseValue({ thresholds: { minSsim: 0.95 } }); }, /minSsim/);
  assert.throws(function weakColor() { caseValue({ thresholds: { maxChannelDelta: 2 } }); }, /maxChannelDelta/);
  assert.throws(function widerAaBand() { caseValue({ thresholds: { aaBandPx: 4 } }); }, /unknown field/);
  assert.throws(function selfSeed() { caseValue({ witnessSource: 'self-seed' }); }, /source/);
  assert.throws(function emitSelfSeed() { gate.parseArgs(['--emit-witnesses', 'reseed.json']); }, /unknown option/);
});

test('AA band admits the antialiasing ramp while band-outside channels stay at 1/255', function aaBandContract() {
  const reference = image(), actual = image();
  pixel(reference, 2, 2, [0, 0, 0, 255]);
  pixel(actual, 2, 2, [10, 10, 10, 255]);
  const region = { x: 0, y: 0, width: 8, height: 8 };
  const branch = { a: { x: 0, y: 0 }, b: { x: 0, y: 8 }, errorBound: 0 };
  function compare(x) {
    branch.a.x = x; branch.b.x = x;
    return gate.compareRegion(reference, actual, region, thresholds(), 'text', true, [branch]);
  }
  const withinGeometry = compare(2.25);
  assert.equal(withinGeometry.passed, true);
  assert.equal(withinGeometry.edgeBandWidth, 1);
  const withinAaRamp = compare(2);
  assert.equal(withinAaRamp.passed, true);
  assert.equal(withinAaRamp.maxChannelDeltaOutsideBand, 0);
  const atAaEdge = compare(1.5);
  assert.equal(atAaEdge.passed, true);
  branch.errorBound = 0.01;
  const beyondAaEdge = compare(1.5);
  assert.equal(beyondAaEdge.passed, false);
  assert.equal(beyondAaEdge.maxChannelDeltaOutsideBand, 10);
  branch.errorBound = 0;
  const beyondAaBand = compare(1);
  assert.equal(beyondAaBand.passed, false);
  assert.equal(beyondAaBand.maxChannelDeltaOutsideBand, 10);
});

test('a declared raster soft edge band excuses only the halo near the filtered ink edge', function softBandContract() {
  const region = { x: 0, y: 0, width: 8, height: 8 };
  const edge = [{ a: { x: 3.5, y: 0 }, b: { x: 3.5, y: 8 }, errorBound: 0 }];
  const nearHalo = image();
  pixel(nearHalo, 4, 4, [245, 245, 245, 255]);
  const admitted = gate.compareRegion(image(), nearHalo, region, thresholds(), 'raster', false, edge, 2);
  assert.equal(admitted.passed, true);
  assert.equal(admitted.maxChannelDeltaOutsideBand, 0);
  assert.equal(admitted.edgeBandWidth, 2.25);
  assert.ok(admitted.pixelsInBand > 0);
  assert.equal(admitted.softEdgePx, 2);
  const strict = gate.compareRegion(image(), nearHalo, region, thresholds(), 'raster', false, edge, 0);
  assert.equal(strict.passed, false);
  assert.equal(strict.maxChannelDeltaOutsideBand, 10);
  const farHalo = image();
  pixel(farHalo, 7, 7, [245, 245, 245, 255]);
  const rejected = gate.compareRegion(image(), farHalo, region, thresholds(), 'raster', false, edge, 2);
  assert.equal(rejected.passed, false);
  assert.equal(rejected.maxChannelDeltaOutsideBand, 10);
  const widened = gate.compareRegion(image(), farHalo, region, thresholds(), 'raster', false, edge, 6);
  assert.equal(widened.passed, true);
  const nonRaster = gate.compareRegion(image(), nearHalo, region, thresholds(), 'geometry', false, edge, 2);
  assert.equal(nonRaster.passed, false);
  assert.equal(nonRaster.softEdgePx, 0);
});

test('a certified band hides only its own pixels from the global metrics', function certifiedBandOutside() {
  const reference = image(), actual = image();
  pixel(reference, 6, 6, [0, 0, 0, 255]);
  pixel(actual, 6, 6, [0, 0, 0, 255]);
  pixel(actual, 2, 2, [0, 0, 0, 255]);
  const edge = [{ a: { x: 2, y: 0 }, b: { x: 2, y: 8 }, errorBound: 0 }];
  const checks = gate.compareImages(reference, actual, caseValue(), certifiedGeometry(edge));
  assert.equal(checks.passed, true);
  assert.equal(checks.geometryBoundCertified, true);
  assert.equal(checks.pixelMetricsScope, 'certified-band-outside');
  // Only the two columns within one pixel of the declared ink edge are excused; the black pixel
  // inside that band does not reach the global metrics while the other 48 pixels do.
  assert.equal(checks.regions[0].pixelsInBand, 16);
  assert.deepEqual(checks.bandOutsideMetrics, { pixelsOutsideBand: 48, meanRgbDelta: 0, ssim: 1 });
  const fullFrame = { pixelDiffRatio: 0.008, meanRgbDelta: 1.25, ssim: 0.936 };
  const effective = gate.effectivePixelMetrics(fullFrame, checks);
  assert.equal(effective.scope, 'certified-band-outside');
  assert.equal(effective.pixelsOutsideBand, 48);
  assert.ok(effective.meanRgbDelta <= 1);
  assert.ok(effective.ssim >= 0.99);
  assert.equal(effective.pixelDiffRatio, fullFrame.pixelDiffRatio);
  assert.deepEqual(effective.fullFrame, { meanRgbDelta: 1.25, ssim: 0.936 });
  assert.equal(gate.bandOutsidePixelMetrics(reference, actual, new Uint8Array(64).fill(1)), null);
});

test('a band-outside difference keeps the full-frame metrics failing', function bandOutsideRejected() {
  const reference = image(), actual = image();
  pixel(reference, 0, 0, [0, 0, 0, 255]);
  pixel(actual, 0, 0, [0, 0, 0, 255]);
  pixel(actual, 6, 6, [0, 0, 0, 255]);
  const edge = [{ a: { x: 2, y: 0 }, b: { x: 2, y: 8 }, errorBound: 0 }];
  const checks = gate.compareImages(reference, actual, caseValue(), certifiedGeometry(edge));
  assert.equal(checks.geometryBoundCertified, true);
  assert.equal(checks.passed, false);
  assert.equal(checks.regions[0].maxChannelDeltaOutsideBand, 255);
  assert.equal(checks.bandOutsideMetrics, null);
  assert.equal(checks.pixelMetricsScope, 'full-frame');
  const fullFrame = { pixelDiffRatio: 0.02, meanRgbDelta: 1.8, ssim: 0.9 };
  const effective = gate.effectivePixelMetrics(fullFrame, checks);
  assert.equal(effective.scope, 'full-frame');
  assert.equal(effective.meanRgbDelta, 1.8);
  assert.equal(effective.ssim, 0.9);
  assert.ok(effective.meanRgbDelta > 1);
  assert.ok(effective.ssim < 0.99);
});

test('an uncertified source frame keeps full-frame metrics even where a band would apply', function uncertifiedFullFrame() {
  const reference = image(), actual = image();
  pixel(actual, 2, 2, [0, 0, 0, 255]);
  const edge = [{ a: { x: 2, y: 0 }, b: { x: 2, y: 8 }, errorBound: 0 }];
  const geometry = { ...certifiedGeometry(edge),
    sourceDraws: [{ passed: true, certificate: { passed: false, bound: 0 } }] };
  const checks = gate.compareImages(reference, actual, caseValue(), geometry);
  assert.equal(checks.geometryBoundCertified, false);
  // Without the certificate the ink edge is not even an admitted band, so the diff pixel stays in
  // the strict channel check and the full frame remains the metric population.
  assert.equal(checks.regions[0].pixelsInBand, 0);
  assert.equal(checks.regions[0].maxChannelDeltaOutsideBand, 255);
  assert.equal(checks.bandOutsideMetrics, null);
  assert.equal(checks.pixelMetricsScope, 'full-frame');
  const fullFrame = { pixelDiffRatio: 0.02, meanRgbDelta: 1.4, ssim: 0.92 };
  const effective = gate.effectivePixelMetrics(fullFrame, checks);
  assert.equal(effective.scope, 'full-frame');
  assert.equal(effective.meanRgbDelta, fullFrame.meanRgbDelta);
  assert.equal(effective.ssim, fullFrame.ssim);
});

test('soft edge bands are declared per case and limited to raster cases', function softBandCase() {
  assert.equal(caseValue({ category: 'raster', softEdgePx: 28 }).softEdgePx, 28);
  assert.equal(caseValue({ category: 'raster' }).softEdgePx, 0);
  assert.throws(function geometryBand() { caseValue({ category: 'geometry', softEdgePx: 4 }); }, /raster/);
  assert.throws(function negativeBand() { caseValue({ category: 'raster', softEdgePx: -1 }); }, /softEdgePx/);
  assert.throws(function excessiveBand() { caseValue({ category: 'raster', softEdgePx: 257 }); }, /softEdgePx/);
});

test('system-font text cases are native while embedded faces stay fidelity', function textModeContract() {
  function loadCase(file, id) {
    const metadata = JSON.parse(fs.readFileSync(path.join(root, file), 'utf8'));
    return metadata.cases.find(function sameId(value) { return value.id === id; });
  }
  assert.equal(loadCase('resources/cli/svg_browser_anim_certified_cases.json', 'text-certified').textMode, 'native');
  assert.equal(loadCase('resources/cli/svg_browser_anim_matrix_cases.json', 'anim-text-matrix').textMode, 'native');
  assert.equal(loadCase('resources/cli/svg_browser_text_case.json', 'text-embedded-anim').textMode, 'fidelity');
  assert.equal(loadCase('resources/cli/svg_browser_anim_certified_cases.json', 'text-certified')
    .thresholds.minSsim, 0.98);
  assert.equal(loadCase('resources/cli/svg_browser_anim_matrix_cases.json', 'anim-text-matrix')
    .thresholds.minSsim, 0.98);
  const shadow = loadCase('resources/cli/svg_browser_anim_matrix_cases.json', 'anim-shadow-matrix');
  assert.equal(shadow.category, 'raster');
  assert.ok(shadow.softEdgePx >= 27);
});

test('only native text may use the documented browser grid-fit SSIM floor', function nativeSsimFloor() {
  const native = caseValue({ textMode: 'native', thresholds: { minSsim: 0.98 } });
  assert.equal(native.thresholds.minSsim, 0.98);
  assert.throws(function belowFloor() {
    caseValue({ textMode: 'native', thresholds: { minSsim: 0.97 } });
  }, /minSsim/);
  assert.throws(function fidelityFloor() {
    caseValue({ textMode: 'fidelity', thresholds: { minSsim: 0.98 } });
  }, /minSsim/);
});

test('browser glyph contours close every subpath for the contour certificate', function glyphClosure() {
  assert.equal(gate.closeGlyphContours('M1 1L2 2'), 'M1 1L2 2Z');
  assert.equal(gate.closeGlyphContours('M1 1L2 2ZM3 3L4 4'), 'M1 1L2 2ZM3 3L4 4Z');
  assert.equal(gate.closeGlyphContours('M1 1L2 2ZM3 3L4 4Z'), 'M1 1L2 2ZM3 3L4 4Z');
});

test('a nonempty unwitnessed case fails even for byte-identical screenshots', function missingWitness() {
  const reference = image(), actual = image();
  pixel(reference, 3, 3, [0, 0, 0, 255]);
  pixel(actual, 3, 3, [0, 0, 0, 255]);
  const result = gate.compareImages(reference, actual, caseValue());
  assert.equal(result.passed, false);
  assert.match(result.failureReason, /actual source frame/);
});

test('source contours enclose all subpaths and reject tampered serialization and certificates', function brokenContours() {
  const expected = gate.flattenContour('M0 0L8 0L8 8L0 8ZM2 2L6 2L6 6L2 6Z', [1, 0, 0, 1, 0, 0]);
  const actual = gate.flattenContour('M0 0L8 0L8 8L0 8ZM2 2L6 2L6 6L2 6Z', [1, 0, 0, 1, 0, 0]);
  assert.equal(gate.certifySegmentContours(actual, expected, 0.25).passed, true);
  actual[0].b.x += 2;
  assert.equal(gate.certifySegmentContours(actual, expected, 0.25).passed, false);
  assert.equal(gate.certifySegmentContours(expected, expected, 0.25, 0, 0.3).passed, false);
  expected[0].errorBound = -1;
  assert.equal(gate.certifySegmentContours(expected, expected, 0.25).passed, false);
  assert.throws(function unboundedCurve() {
    gate.flattenContour('M0 0C1000 1000 -1000 1000 0 0', [1, 0, 0, 1, 0, 0], 0.001, 2);
  }, /budget exhausted/);
});

test('source metadata validates root canvas color font resource identities and exact time', function brokenSource() {
  const item = caseValue();
  assert.equal(gate.validateSourceFrame(frame(), item, null).origin, origin);
  assert.throws(function noIndependentOrigin() { gate.validateSourceFrame(frame({ origin: 'svg-self-seed' }), item, null); }, /actual source/);
  assert.throws(function wrongRoot() { gate.validateSourceFrame(frame({ rootSelection: 'all' }), item, null); }, /selection/);
  assert.throws(function shiftedTime() { gate.validateSourceFrame(frame({ timeUs: 1 }), item, null); }, /microsecond/);
  assert.throws(function wrongColorSpace() {
    const source = frame(); source.canvas.colorSpace = 'display-p3'; gate.validateSourceFrame(source, item, null);
  }, /color space/);
  assert.throws(function wrongFontSupply() { gate.validateSourceFrame(frame({ fonts: ['host-font.ttf'] }), item, null); }, /font list/);
  assert.throws(function duplicateDraw() { gate.validateSourceFrame(frame({ draws: [draw(), draw()] }), item, null); }, /duplicate actual/);
});

test('the browser SMIL clock truncation drives the reference microsecond exactly', function browserClock() {
  assert.equal(gate.effectiveMicroseconds(null, 0), 0);
  assert.equal(gate.effectiveMicroseconds(1.25, 1.25), 1250000);
  // Chromium keeps 1.25s for a requested 1.250001s: float narrowing truncates the extra microsecond.
  assert.equal(gate.effectiveMicroseconds(1.250001, 1.25), 1250000);
  // 1.2500011s reaches 1250001us internally; getCurrentTime() only exposes the float32 projection.
  assert.equal(gate.effectiveMicroseconds(1.2500011, Math.fround(1250001 / 1e6)), 1250001);
  assert.throws(function unprojectedClock() {
    gate.effectiveMicroseconds(15.000001, 15.000001);
  }, /does not match/);
  assert.throws(function negativeTime() { gate.effectiveMicroseconds(-1, 0); }, /microsecond/);
});

test('report surfaces the svg clock, source witness failures and command stderr', function reportDetails() {
  const outDir = fs.mkdtempSync(path.join(os.tmpdir(), 'svg-gate-report-'));
  try {
    gate.writeMarkdownReport({ passed: false, witnessSources: { source: 0, missing: 2 }, cases: [],
      results: [
        { case: { id: 'clock-sample' }, time: 1.25, effectiveUs: 1250000, svgCurrentTime: 1.25,
          witnessSource: 'missing', sourceWitness: { failed: ['missing actual source draw'] },
          metrics: { pixelDiffRatio: 0, meanRgbDelta: 0, ssim: 1, scope: 'certified-band-outside' },
          checks: { failureReason: 'witness source correspondence failed' },
          failureReason: 'witness source correspondence failed', passed: false },
        { case: { id: 'failed-command' }, time: 0, witnessSource: 'missing', passed: false,
          error: 'Command failed: pagx render', stderr: 'pagx render: error: font reshape failed' },
      ] }, outDir);
    const report = fs.readFileSync(path.join(outDir, 'report.md'), 'utf8');
    assert.match(report, /1\.25 \(1250000us\)/);
    assert.match(report, /certified-band-outside/);
    assert.match(report, /sourceWitness: missing actual source draw/);
    assert.match(report, /stderr: pagx render: error: font reshape failed/);
  } finally {
    fs.rmSync(outDir, { recursive: true, force: true });
  }
});

test('export and source render receive identical supplied font files and selected roots', function cliFontProtocol() {
  const item = caseValue({ mode: 'animated', times: [0], rootSelection: 'named', animationId: 'pulse',
    fonts: ['resources/font/NotoSansSC-Regular.otf'] });
  const commands = gate.buildCommands(item, 0, '/tmp/output.svg', '/tmp/reference.png', '/tmp/source.json');
  for (const args of [commands.exportArgs, commands.renderArgs]) {
    assert.equal(args[args.indexOf('--font') + 1], item.fonts[0]);
    assert.equal(args[args.indexOf('--svg-animation') + 1], 'pulse');
  }
  assert.equal(commands.renderArgs[commands.renderArgs.indexOf('--svg-source-witness') + 1], '/tmp/source.json');
});

function withSourceDOM(sourceDraws, leafValues, run, options = {}) {
  const saved = { document: global.document, getComputedStyle: global.getComputedStyle,
    flatten: global.svgGateFlattenContour, certify: global.svgGateCertifySegmentContours };
  const identity = { a: 1, b: 0, c: 0, d: 1, e: 0, f: 0,
    inverse: function inverse() { return this; }, multiply: function multiply(other) { return other; } };
  const svg = { localName: 'svg', parentElement: null,
    getScreenCTM: function matrix() { return identity; } };
  const leaves = leafValues.map(function leaf(value) {
    const element = { localName: value.localName || 'path', parentElement: svg,
      getScreenCTM: function matrix() { return identity; },
      getAttribute: function attribute(name) {
        return name === 'data-pagx-draw-id' ? value.id : value.pathData;
      },
      style: { display: 'inline', visibility: 'visible', opacity: '1', fill: 'rgb(0, 0, 0)', stroke: 'none',
        fillOpacity: '1', strokeOpacity: '1', fillRule: 'nonzero', filter: 'none', maskImage: 'none',
        clipPath: 'none', mixBlendMode: 'normal', d: `path("${value.pathData}")` } };
    if (element.localName === 'text') {
      element.getNumberOfChars = function characterCount() { return value.characters; };
    }
    return element;
  });
  svg.querySelectorAll = function all() { return leaves; };
  svg.style = { display: 'inline', visibility: 'visible', opacity: '1' };
  global.document = { querySelector: function rootSvg() { return svg; },
    createElementNS: function canvas() { return { getContext: function context() {
      return { fillRect: function fill() {}, getImageData: function color() { return { data: [0, 0, 0, 255] }; } };
    } }; } };
  global.getComputedStyle = function style(element) { return element.style; };
  global.svgGateFlattenContour = gate.flattenContour;
  global.svgGateCertifySegmentContours = gate.certifySegmentContours;
  try {
    const result = gate.inspectSourceDraws({ source: frame({ draws: sourceDraws }),
      glyphCandidates: options.glyphCandidates || [], sourceEdges: [], maxEdgeDistance: 0.25,
      maxChannelDelta: 1, nativeText: Boolean(options.nativeText) });
    run(result);
  } finally {
    global.document = saved.document;
    global.getComputedStyle = saved.getComputedStyle;
    global.svgGateFlattenContour = saved.flatten;
    global.svgGateCertifySegmentContours = saved.certify;
  }
}

function glyphDraw(values = {}) {
  return { ...draw(), kind: 'glyph', id: 'run/glyph[0]/base', pathData: 'M1 1L9 1L9 9L1 9Z',
    inkPathData: 'M1 1L9 1L9 9L1 9Z', matrix: [1, 0, 0, 1, 10, 20], fontSize: 16, glyphId: 7,
    glyphOrdinal: 0, runId: 'run/glyph[0]/base', runIndex: 0, runGlyphCount: 1,
    fontResourceId: 'font-0', ...values };
}

test('native text certifies pinned glyph identity and placement instead of browser hinting', function nativeTextCertificate() {
  const glyph = glyphDraw();
  const leaf = { id: glyph.id, localName: 'text', characters: 1 };
  const candidate = { id: glyph.id, fontSize: 16,
    glyphs: [{ pathData: 'M0 0L20 0L20 20L0 20Z', matrix: [1, 0, 0, 1, 10, 20], glyphId: 7 }] };
  withSourceDOM([glyph], [leaf], function native(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.sourceDraws[0].certificate.method, 'native-text-grid-fit');
    assert.equal(result.sourceDraws[0].certificate.bound, 0);
  }, { glyphCandidates: [candidate], nativeText: true });
  withSourceDOM([glyph], [leaf], function fidelity(result) {
    assert.equal(result.sourceComplete, false);
    assert.match(result.errors.join(' '), /correspondence failed/);
  }, { glyphCandidates: [candidate] });
  const wrongGlyph = { ...candidate,
    glyphs: [{ ...candidate.glyphs[0], glyphId: 8 }] };
  withSourceDOM([glyph], [leaf], function glyphIdentity(result) {
    assert.equal(result.sourceComplete, false);
    assert.match(result.errors.join(' '), /pinned source glyph/);
  }, { glyphCandidates: [wrongGlyph], nativeText: true });
  const movedGlyph = { ...candidate,
    glyphs: [{ ...candidate.glyphs[0], matrix: [1, 0, 0, 1, 30, 20] }] };
  withSourceDOM([glyph], [leaf], function placement(result) {
    assert.equal(result.sourceComplete, false);
    assert.match(result.errors.join(' '), /placement/);
  }, { glyphCandidates: [movedGlyph], nativeText: true });
  withSourceDOM([glyph], [leaf], function fontSize(result) {
    assert.equal(result.sourceComplete, false);
    assert.match(result.errors.join(' '), /font size/);
  }, { glyphCandidates: [{ ...candidate, fontSize: 20 }], nativeText: true });
});

test('fidelity text records whitespace glyphs without inventing a contour', function emptyGlyph() {
  const space = glyphDraw({ id: 'run/glyph[3]/base', pathData: '', inkPathData: '', runIndex: 3,
    runGlyphCount: 4, glyphId: 3 });
  withSourceDOM([space], [], function skipped(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.sourceDraws.length, 1);
    assert.equal(result.sourceDraws[0].certificate.method, 'empty-glyph');
  });
});

test('the actual inspection path rejects changed serialization identity and painter order', function actualFailures() {
  const expected = draw();
  withSourceDOM([expected], [{ id: expected.id, pathData: expected.pathData }], function exact(result) {
    assert.equal(result.sourceComplete, true);
  });
  withSourceDOM([expected], [{ id: expected.id, pathData: 'M4 2L8 2L8 6L4 6Z' }], function changedGeometry(result) {
    assert.equal(result.sourceComplete, false);
    assert.match(result.errors.join(' '), /correspondence failed/);
  });
  withSourceDOM([expected], [{ id: 'foreign-draw', pathData: expected.pathData }], function changedIdentity(result) {
    assert.equal(result.sourceComplete, false);
    assert.match(result.errors.join(' '), /missing actual source draw/);
  });
  const second = { ...draw(), id: 'second-painter' };
  withSourceDOM([expected, second], [{ id: second.id, pathData: second.pathData },
    { id: expected.id, pathData: expected.pathData }], function changedOrder(result) {
    assert.equal(result.sourceComplete, false);
    assert.match(result.errors.join(' '), /painter order/);
  });
});

test('a false or invalid serialized certificate never falls back to screenshot metrics', function invalidCertificate() {
  const reference = image(), actual = image();
  pixel(reference, 3, 3, [0, 0, 0, 255]);
  pixel(actual, 3, 3, [0, 0, 0, 255]);
  for (const certificate of [{ passed: false, bound: 0 }, { passed: true, bound: -1 },
    { passed: true, bound: NaN }, { passed: true, bound: 0.26 }]) {
    const geometry = { sourceOrigin: origin, sourceComplete: true, complete: true,
      dependentPaint: false, witnesses: [], textWitnesses: [], sourceDraws: [{ passed: true, certificate }] };
    assert.equal(gate.compareImages(reference, actual, caseValue(), geometry).passed, false);
  }
});

test('CI summary fails when a gate never produced results', function missingCIResults() {
  const result = spawnSync(process.execPath, [path.join(__dirname, 'svg_browser_ci_summary.js'),
    path.join(__dirname, 'nonexistent-svg-gate-result')], { encoding: 'utf8' });
  assert.equal(result.status, 1);
  assert.match(result.stdout, /::error::missing/);
});
