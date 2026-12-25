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

function dashColorBytes(color) {
  if (typeof color !== 'string') return [0, 0, 0, 255];
  const hex = color.match(/^#([0-9a-fA-F]{6})$/);
  if (hex) {
    const value = parseInt(hex[1], 16);
    return [(value >> 16) & 255, (value >> 8) & 255, value & 255, 255];
  }
  const rgb = color.match(/^rgba?\(\s*([0-9.]+)[,\s]+([0-9.]+)[,\s]+([0-9.]+)(?:[,\s/]+([0-9.]+))?\s*\)$/);
  if (rgb) {
    return [Math.round(Number(rgb[1])), Math.round(Number(rgb[2])), Math.round(Number(rgb[3])),
      rgb[4] === undefined ? 255 : Math.round(Number(rgb[4]) * 255)];
  }
  return [0, 0, 0, 255];
}

function trimmedDraw(values = {}) {
  return { ...draw(), id: 'rect-draw', pathData: 'M140 60L140 140L60 140',
    inkPathData: 'M140 60L140 140L60 140',
    bounds: { x: 60, y: 60, width: 80, height: 80 },
    inkBounds: { x: 60, y: 60, width: 80, height: 80 },
    fillRGBA: null, strokeRGBA: [204, 34, 0, 255], strokeWidth: 6, ...values };
}

function dashLeaf(values = {}) {
  return { id: 'rect-draw', localName: 'path',
    pathData: 'M140 60L140 140L60 140L60 60L140 60Z',
    fill: 'none', stroke: 'rgb(204, 34, 0)', strokeWidth: '6',
    fillOpacity: '1', strokeOpacity: '1', opacity: '1', fillRule: 'nonzero',
    strokeLinecap: 'butt', strokeLinejoin: 'miter', strokeMiterlimit: '4',
    strokeDasharray: '0.5px, 1px', strokeDashoffset: '0px',
    vectorEffect: 'none', markerStart: 'none', markerMid: 'none', markerEnd: 'none',
    pathLength: '1', children: nativeRevealSmil(), ...values };
}

function nativeRevealSmil(values = {}) {
  return [
    { localName: 'animate', attributes: { attributeName: 'stroke-dasharray', values: '0 1;1 1',
      keyTimes: '0;1', begin: '0s', dur: '1s', calcMode: 'linear', fill: 'freeze', ...values } }
  ];
}

function nativeRevealCloseSet(values = {}) {
  return { localName: 'set', attributes: { attributeName: 'stroke-dasharray', to: '0 0',
    begin: '1s', dur: 'indefinite', fill: 'freeze', ...values } };
}

function withDashSourceDOM(sourceDraws, leafValues, run, options = {}) {
  const saved = { document: global.document, getComputedStyle: global.getComputedStyle,
    flatten: global.svgGateFlattenContour, certify: global.svgGateCertifySegmentContours };
  const identity = { a: 1, b: 0, c: 0, d: 1, e: 0, f: 0,
    inverse: function inverse() { return this; }, multiply: function multiply(other) { return other; } };
  const svg = { localName: 'svg', parentElement: null,
    getScreenCTM: function matrix() { return identity; },
    style: { display: 'inline', visibility: 'visible', opacity: '1', filter: 'none',
      maskImage: 'none', clipPath: 'none', mixBlendMode: 'normal' } };
  const leaves = leafValues.map(function buildLeaf(value) {
    function read(name, fallback) { return value[name] === undefined ? fallback : value[name]; }
    const children = (value.children || []).map(function buildChild(child) {
      return { localName: child.localName,
        getAttribute: function attribute(name) {
          return child.attributes && Object.prototype.hasOwnProperty.call(child.attributes, name) ?
            child.attributes[name] : null;
        },
        getAttributeNames: function attributeNames() {
          return child.attributes ? Object.keys(child.attributes) : [];
        } };
    });
    return { localName: read('localName', 'path'), parentElement: svg,
      getScreenCTM: function matrix() { return identity; },
      getAttribute: function attribute(name) {
        if (name === 'data-pagx-draw-id') return value.id;
        if (name === 'd') return value.pathData;
        if (name === 'pathLength') return read('pathLength', null);
        return null;
      },
      children,
      style: { display: 'inline', visibility: 'visible', opacity: read('opacity', '1'),
        fill: read('fill', 'none'), stroke: read('stroke', 'rgb(204, 34, 0)'),
        strokeWidth: read('strokeWidth', '6'), fillOpacity: read('fillOpacity', '1'),
        strokeOpacity: read('strokeOpacity', '1'), fillRule: read('fillRule', 'nonzero'),
        strokeLinecap: read('strokeLinecap', 'butt'), strokeLinejoin: read('strokeLinejoin', 'miter'),
        strokeMiterlimit: read('strokeMiterlimit', '4'),
        strokeDasharray: read('strokeDasharray', '0.5px, 1px'),
        strokeDashoffset: read('strokeDashoffset', '0px'),
        vectorEffect: read('vectorEffect', 'none'), markerStart: read('markerStart', 'none'),
        markerMid: read('markerMid', 'none'), markerEnd: read('markerEnd', 'none'),
        filter: read('filter', 'none'), maskImage: read('maskImage', 'none'),
        clipPath: read('clipPath', 'none'), mixBlendMode: read('mixBlendMode', 'normal'),
        d: `path("${value.pathData}")` } };
  });
  svg.querySelectorAll = function all() { return leaves; };
  global.document = { querySelector: function rootSvg() { return svg; },
    createElementNS: function canvas() { return { getContext: function context() {
      return { fillStyle: '#000000', fillRect: function fill() {},
        getImageData: function color() { return { data: dashColorBytes(this.fillStyle) }; } };
    } }; } };
  global.getComputedStyle = function style(element) { return element.style; };
  global.svgGateFlattenContour = gate.flattenContour;
  global.svgGateCertifySegmentContours = gate.certifySegmentContours;
  try {
    const result = gate.inspectSourceDraws({ source: frame({ draws: sourceDraws }),
      glyphCandidates: options.glyphCandidates || [], sourceEdges: [],
      maxEdgeDistance: options.maxEdgeDistance || 0.25, maxChannelDelta: options.maxChannelDelta || 1,
      nativeText: Boolean(options.nativeText) });
    run(result);
  } finally {
    global.document = saved.document;
    global.getComputedStyle = saved.getComputedStyle;
    global.svgGateFlattenContour = saved.flatten;
    global.svgGateCertifySegmentContours = saved.certify;
  }
}

test('narrow dashed closed polyline rebuilds the visible prefix for the source draw', function narrowDashPositive() {
  const halfDraw = trimmedDraw();
  withDashSourceDOM([halfDraw], [dashLeaf()], function halfPrefix(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.errors.length, 0);
    assert.equal(result.sourceDraws.length, 1);
    assert.equal(result.sourceDraws[0].passed, true);
    assert.equal(result.sourceDraws[0].certificate.passed, true);
    assert.ok(result.sourceDraws[0].certificate.bound <= 0.25);
  });
  withDashSourceDOM([halfDraw], [dashLeaf({ pathData: 'M140 60L140 140L60 140L60 60Z' })],
    function implicitClosure(result) {
      assert.equal(result.sourceComplete, true);
    });
  withDashSourceDOM([halfDraw], [dashLeaf({ strokeDasharray: '1px 1px', strokeDashoffset: '0.5px' })],
    function spaceSeparatedDash(result) {
      assert.equal(result.sourceComplete, true);
    });
  withDashSourceDOM([halfDraw], [dashLeaf({ strokeDashoffset: '' })], function emptyOffsetDefault(result) {
    assert.equal(result.sourceComplete, true);
  });
  const fullDraw = trimmedDraw({ pathData: 'M140 60L140 140L60 140L60 60L140 60Z',
    inkPathData: 'M140 60L140 140L60 140L60 60L140 60Z' });
  withDashSourceDOM([fullDraw], [dashLeaf({ strokeDasharray: '0.5px, 1px', strokeDashoffset: '0px' })],
    function partialDashIsNotClosed(result) {
      // A mid-reveal dash pattern still paints a dashed contour even when closed in the source.
      assert.equal(result.sourceComplete, false);
      assert.equal(result.sourceDraws[0].passed, false);
      assert.match(result.errors.join(' '), /correspondence failed/);
    });
  withDashSourceDOM([fullDraw], [dashLeaf({ strokeDasharray: '1px, 1px', strokeDashoffset: '0px' })],
    function fullCoverageIsClosed(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
    });
  withDashSourceDOM([fullDraw], [dashLeaf({ strokeDasharray: 'none', strokeDashoffset: '0px' })],
    function fullNoDash(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
    });
});

test('narrow zero-length dash leaf is excluded only when the source has no draw', function narrowDashEmpty() {
  const emptyLeaf = dashLeaf({ strokeDasharray: '0px, 1px', strokeDashoffset: '0px' });
  withDashSourceDOM([], [emptyLeaf], function emptyFrame(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.errors.length, 0);
    assert.equal(result.sourceDraws.length, 0);
  });
  withDashSourceDOM([trimmedDraw()], [emptyLeaf], function fakeDraw(result) {
    assert.equal(result.sourceComplete, false);
    assert.equal(result.sourceDraws.length, 0);
    assert.match(result.errors.join(' '), /missing actual source draw/);
  });
});

test('narrow dash reconstruction rejects a shifted first corner or wrong offset', function narrowDashMismatch() {
  const expected = trimmedDraw();
  withDashSourceDOM([expected], [dashLeaf({
    pathData: 'M140 140L60 140L60 60L140 60L140 140Z' })], function shiftedStart(result) {
      assert.equal(result.sourceComplete, false);
      assert.equal(result.sourceDraws[0].passed, false);
      assert.match(result.errors.join(' '), /correspondence failed/);
    });
  withDashSourceDOM([expected], [dashLeaf({
    strokeDasharray: '1px, 1px', strokeDashoffset: '0.375px' })], function shiftedOffset(result) {
      assert.equal(result.sourceComplete, false);
      assert.equal(result.sourceDraws[0].passed, false);
      assert.match(result.errors.join(' '), /correspondence failed/);
    });
});

test('dash reconstruction stays disabled unless the DOM proves the narrow polyline form', function narrowDashRejected() {
  const expected = trimmedDraw();
  const legacyChildren = [
    { localName: 'animate', attributes: { attributeName: 'stroke-dashoffset', values: '320;0',
      keyTimes: '0;1', begin: '0s', dur: '2s', calcMode: 'linear', fill: 'freeze' } },
    { localName: 'set', attributes: { attributeName: 'stroke-dasharray', to: 'none',
      begin: '1.999999s', dur: 'indefinite', fill: 'freeze' } }
  ];
  const variants = [
    { name: 'missing pathLength', leaf: dashLeaf({ pathLength: null }) },
    { name: 'zero pathLength', leaf: dashLeaf({ pathLength: '0' }) },
    { name: 'non-numeric pathLength', leaf: dashLeaf({ pathLength: '100px' }) },
    { name: 'legacy dashoffset animation and set', leaf: dashLeaf({ children: legacyChildren }) },
    { name: 'values not starting at 0 1', leaf: dashLeaf({
      children: nativeRevealSmil({ values: '0.1 1;1 1' }) }) },
    { name: 'values not ending at 1 1', leaf: dashLeaf({
      children: nativeRevealSmil({ values: '0 1;0.5 1' }) }) },
    { name: 'three keyframes without hold', leaf: dashLeaf({
      children: nativeRevealSmil({ values: '0 1;0.5 1;1 1', keyTimes: '0;0.5;1', dur: '2s' }) }) },
    { name: 'keyTimes count mismatch', leaf: dashLeaf({
      children: nativeRevealSmil({ keyTimes: '0;0.5;1' }) }) },
    { name: 'keyTimes not increasing', leaf: dashLeaf({
      children: nativeRevealSmil({ values: '0 1;1 1;1 1', keyTimes: '0;1;1', dur: '2s' }) }) },
    { name: 'extra set child', leaf: dashLeaf({
      children: nativeRevealSmil().concat([{ localName: 'set', attributes: {
        attributeName: 'stroke-dasharray', to: 'none', begin: '1s', dur: 'indefinite', fill: 'freeze' } }]) }) },
    { name: 'multiple dashes over outline', leaf: dashLeaf({ strokeDasharray: '0.1px, 0.1px' }) },
    { name: 'zero period dash pair', leaf: dashLeaf({ strokeDasharray: '0px, 0px' }) },
    { name: 'negative dash component', leaf: dashLeaf({ strokeDasharray: '-0.5px, 1px' }) },
    { name: 'percentage dash', leaf: dashLeaf({ strokeDasharray: '50%' }) },
    { name: 'offset lands inside second dash', leaf: dashLeaf({ strokeDashoffset: '1.25px' }) },
    { name: 'pathLength shrinks dash period', leaf: dashLeaf({ pathLength: '100' }) },
    { name: 'curve path', leaf: dashLeaf({ pathData: 'M140 60C140 140 60 140 60 60Z' }) },
    { name: 'multiple subpaths', leaf: dashLeaf({
      pathData: 'M140 60L140 140L60 140L60 60L140 60ZM0 0L10 0L10 10L0 10Z' }) },
    { name: 'triangle prefix', leaf: dashLeaf({ pathData: 'M140 60L140 140L60 140Z' }) },
    { name: 'five edges', leaf: dashLeaf({
      pathData: 'M140 60L140 140L60 140L60 60L100 60L140 60Z' }) },
    { name: 'extra closing point', leaf: dashLeaf({
      pathData: 'M140 60L140 140L60 140L60 60L140 60L140 60Z' }) },
    { name: 'zero-length edge', leaf: dashLeaf({
      pathData: 'M140 60L140 140L140 140L60 60L140 60Z' }) },
    { name: 'visible fill', leaf: dashLeaf({ fill: 'rgb(0, 0, 0)' }) },
    { name: 'round cap', leaf: dashLeaf({ strokeLinecap: 'round' }) },
    { name: 'non-default miter limit', leaf: dashLeaf({ strokeMiterlimit: '10' }) },
    { name: 'non-scaling vector effect', leaf: dashLeaf({ vectorEffect: 'non-scaling-stroke' }) },
    { name: 'marker paint', leaf: dashLeaf({ markerStart: 'url(#arrow)' }) },
    { name: 'leaf filter', leaf: dashLeaf({ filter: 'blur(1px)' }) },
    { name: 'non-path leaf', leaf: dashLeaf({ localName: 'line' }) }
  ];
  for (const variant of variants) {
    withDashSourceDOM([expected], [variant.leaf], function rejected(result) {
      assert.equal(result.sourceComplete, false, variant.name);
      assert.equal(result.sourceDraws[0].passed, false, variant.name);
      assert.ok(result.errors.length > 0, variant.name);
    });
  }
});

test('narrow dash frames keep identity paint stroke width and fill rule checks', function narrowDashChecksStayStrict() {
  const expected = trimmedDraw();
  withDashSourceDOM([expected], [dashLeaf()], function baseline(result) {
    assert.equal(result.sourceComplete, true);
  });
  withDashSourceDOM([expected], [dashLeaf({ id: 'foreign-draw' })], function identity(result) {
    assert.equal(result.sourceComplete, false);
    assert.match(result.errors.join(' '), /missing actual source draw/);
  });
  withDashSourceDOM([expected], [dashLeaf({ stroke: 'rgb(0, 0, 0)' })], function paint(result) {
    assert.equal(result.sourceComplete, false);
    assert.equal(result.sourceDraws[0].passed, false);
    assert.match(result.errors.join(' '), /correspondence failed/);
  });
  withDashSourceDOM([expected], [dashLeaf({ strokeWidth: '8' })], function width(result) {
    assert.equal(result.sourceComplete, false);
    assert.equal(result.sourceDraws[0].passed, false);
  });
  withDashSourceDOM([expected], [dashLeaf({ fillRule: 'evenodd' })], function rule(result) {
    assert.equal(result.sourceComplete, false);
    assert.equal(result.sourceDraws[0].passed, false);
  });
});

test('narrow dash prefix keeps exact vertices across a short edge and sharp corner', function narrowDashExactCorners() {
  const leaf = dashLeaf({ pathData: 'M0 0L0.8 0L0.8 80L0 80L0 0Z', pathLength: '1',
    strokeDasharray: '1px, 1px', strokeDashoffset: '0.4975247524752475px' });
  const expected = trimmedDraw({ pathData: 'M0 0L0.8 0L0.8 80L0.4 80',
    inkPathData: 'M0 0L0.8 0L0.8 80L0.4 80' });
  withDashSourceDOM([expected], [leaf], function exact(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.sourceDraws[0].passed, true);
    assert.equal(result.sourceDraws[0].certificate.passed, true);
    assert.ok(result.sourceDraws[0].certificate.bound < 1e-6);
  });
});

test('narrow dash reconstruction proves the computed on gap interval instead of clamping', function narrowDashApproximationProof() {
  const leaf = dashLeaf({
    pathData: 'M0 0L800 0L800 800L0 800Z',
    pathLength: '1',
    strokeDasharray: '1.00009765625px, 1.00009765625px',
    strokeDashoffset: '0.625px'
  });
  const actualVisible = trimmedDraw({
    pathData: 'M0 0L800 0L800 400.3125',
    inkPathData: 'M0 0L800 0L800 400.3125'
  });
  withDashSourceDOM([actualVisible], [leaf], function actualEndpoints(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.sourceDraws[0].passed, true);
    assert.equal(result.sourceDraws[0].certificate.passed, true);
    assert.ok(result.sourceDraws[0].certificate.bound < 1e-6);
  });
  const clampedVisible = trimmedDraw({
    pathData: 'M0 0L800 0L800 400',
    inkPathData: 'M0 0L800 0L800 400'
  });
  withDashSourceDOM([clampedVisible], [leaf], function clampedMismatch(result) {
    assert.equal(result.sourceComplete, false);
    assert.equal(result.sourceDraws[0].passed, false);
    assert.equal(result.sourceDraws[0].certificate.passed, false);
    assert.ok(result.sourceDraws[0].certificate.bound === null ||
      result.sourceDraws[0].certificate.bound > 0.25);
    assert.match(result.errors.join(' '), /correspondence failed/);
  });
});

test('narrow dash excludes zero ink only by proof and preserves a 0.01 visible prefix', function narrowDashShortVisible() {
  const leaf = dashLeaf({
    pathLength: '1',
    strokeDasharray: '1.00003125px, 1.00003125px',
    strokeDashoffset: '1px'
  });
  const shortPrefix = trimmedDraw({ pathData: 'M140 60L140 60.01',
    inkPathData: 'M140 60L140 60.01' });
  withDashSourceDOM([shortPrefix], [leaf], function visibleShortPrefix(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.sourceDraws[0].passed, true);
    assert.equal(result.sourceDraws[0].certificate.passed, true);
    assert.ok(result.sourceDraws[0].certificate.bound < 1e-6);
  });
  withDashSourceDOM([], [leaf], function visibleLeafNotExcluded(result) {
    assert.equal(result.sourceComplete, false);
    assert.match(result.errors.join(' '), /visible SVG leaf has no actual source draw/);
  });
  const emptyLeaf = dashLeaf({ pathLength: '1', strokeDasharray: '1px, 1px', strokeDashoffset: '1px' });
  withDashSourceDOM([], [emptyLeaf], function exactEmpty(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.errors.length, 0);
    assert.equal(result.sourceDraws.length, 0);
  });
});

test('narrow dash rejects a separated second dash instead of reusing the full d', function narrowDashSeparatedRejected() {
  const expected = trimmedDraw({ pathData: 'M140 60L140 60.01',
    inkPathData: 'M140 60L140 60.01' });
  withDashSourceDOM([expected], [dashLeaf({ pathLength: '1',
    strokeDasharray: '0.99996875px, 0.99996875px', strokeDashoffset: '0.99996875px' })],
    function separated(result) {
      assert.equal(result.sourceComplete, false);
      assert.equal(result.sourceDraws[0].passed, false);
      assert.match(result.errors.join(' '), /correspondence failed/);
    });
});

test('near closure requires the computed dash state to match the source path closure', function narrowDashClosure() {
  const openPrefix = trimmedDraw({
    pathData: 'M140 60L140 140L60 140L60 60L139.99968 60',
    inkPathData: 'M140 60L140 140L60 140L60 60L139.99968 60'
  });
  const closedFull = trimmedDraw({
    pathData: 'M140 60L140 140L60 140L60 60L140 60Z',
    inkPathData: 'M140 60L140 140L60 140L60 60L140 60Z'
  });
  withDashSourceDOM([openPrefix], [dashLeaf({
    strokeDasharray: '1px, 1px', strokeDashoffset: '0.000001px' })], function openDash(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.sourceDraws[0].certificate.passed, true);
    assert.ok(result.sourceDraws[0].certificate.bound < 1e-6);
  });
  withDashSourceDOM([closedFull], [dashLeaf({
    strokeDasharray: '1px, 1px', strokeDashoffset: '0.0000005px' })],
    function closedSourceOpenDash(result) {
      assert.equal(result.sourceComplete, false);
      assert.equal(result.sourceDraws[0].passed, false);
      assert.match(result.errors.join(' '), /correspondence failed/);
    });
  withDashSourceDOM([closedFull], [dashLeaf({ strokeDasharray: '0.5px, 1px', strokeDashoffset: '0px' })],
    function closedSourceMidDash(result) {
      assert.equal(result.sourceComplete, false);
      assert.equal(result.sourceDraws[0].passed, false);
      assert.match(result.errors.join(' '), /correspondence failed/);
    });
  withDashSourceDOM([closedFull], [dashLeaf({
    strokeDasharray: '1px, 1px', strokeDashoffset: '0px' })],
    function completeDashCoversClosed(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
    });
  withDashSourceDOM([openPrefix], [dashLeaf({ strokeDasharray: 'none', strokeDashoffset: '0px',
    children: nativeRevealSmil() })], function openSourceClosedDom(result) {
      assert.equal(result.sourceComplete, false);
      assert.equal(result.sourceDraws[0].passed, false);
      assert.match(result.errors.join(' '), /correspondence failed/);
    });
  withDashSourceDOM([closedFull], [dashLeaf({ strokeDasharray: 'none', strokeDashoffset: '0px',
    children: nativeRevealSmil() })], function closedSourceClosedDom(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
    });
  withDashSourceDOM([closedFull], [dashLeaf({ strokeDasharray: '0px, 0px', strokeDashoffset: '0px',
    children: nativeRevealSmil() })], function closedSourceZeroDashAnimate(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
    });
  withDashSourceDOM([closedFull], [dashLeaf({ strokeDasharray: '0px, 0px', strokeDashoffset: '0px',
    children: nativeRevealSmil().concat([nativeRevealCloseSet()]) })],
    function closedSourceZeroDashCloseSet(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
    });
  withDashSourceDOM([openPrefix], [dashLeaf({ strokeDasharray: '0px, 0px', strokeDashoffset: '0px',
    children: nativeRevealSmil().concat([nativeRevealCloseSet()]) })],
    function openSourceZeroDashCloseSet(result) {
      assert.equal(result.sourceComplete, false);
      assert.equal(result.sourceDraws[0].passed, false);
      assert.match(result.errors.join(' '), /correspondence failed/);
    });
  withDashSourceDOM([closedFull], [dashLeaf({ strokeDasharray: '0.5px, 1px', strokeDashoffset: '0px',
    children: nativeRevealSmil().concat([nativeRevealCloseSet()]) })],
    function closedSourceMidDashCloseSet(result) {
      assert.equal(result.sourceComplete, false);
      assert.equal(result.sourceDraws[0].passed, false);
      assert.match(result.errors.join(' '), /correspondence failed/);
    });
});

test('traditional closed four-edge paths keep the original certificate path', function traditionalFourEdgeCertificate() {
  const openNear = trimmedDraw({
    pathData: 'M140 60L140 140L60 140L60 60L139.99968 60',
    inkPathData: 'M140 60L140 140L60 140L60 60L139.99968 60'
  });
  const filledFull = { ...draw(), id: 'rect-draw',
    pathData: 'M140 60L140 140L60 140L60 60L140 60Z',
    inkPathData: 'M140 60L140 140L60 140L60 60L140 60Z',
    fillRGBA: [0, 0, 0, 255], strokeRGBA: null, strokeWidth: null };
  withDashSourceDOM([filledFull], [dashLeaf({ pathLength: null, fill: 'rgb(0, 0, 0)', stroke: 'none',
    strokeDasharray: 'none', strokeDashoffset: '0px', children: [] })], function filledClosed(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
      assert.ok(result.sourceDraws[0].certificate.bound < 0.01);
    });
  withDashSourceDOM([openNear], [dashLeaf({ pathLength: null, strokeLinecap: 'round',
    strokeDashoffset: '0.00032px', children: [] })], function roundClosed(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
      assert.ok(result.sourceDraws[0].certificate.bound < 0.01);
    });
  withDashSourceDOM([openNear], [dashLeaf({ pathLength: null, strokeDasharray: 'none',
    strokeDashoffset: '0px', children: [] })], function strokeOnlyClosed(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
      assert.ok(result.sourceDraws[0].certificate.bound < 0.01);
    });
  const staticClosedFull = trimmedDraw({
    pathData: 'M140 60L140 140L60 140L60 60L140 60Z',
    inkPathData: 'M140 60L140 140L60 140L60 60L140 60Z'
  });
  withDashSourceDOM([staticClosedFull], [dashLeaf({ pathLength: null, strokeDashoffset: '0px', children: [] })],
    function staticDashedClosed(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
    });
  const perimeter = 60 + Math.hypot(40, 80) + 100 + 80;
  const visible = perimeter / 2;
  const remaining = visible - 60 - Math.hypot(40, 80);
  const slantedX = 100 - remaining;
  const slantedPrefix = trimmedDraw({
    pathData: `M0 0L60 0L100 80L${slantedX} 80`,
    inkPathData: `M0 0L60 0L100 80L${slantedX} 80`
  });
  withDashSourceDOM([slantedPrefix], [dashLeaf({
    pathLength: null,
    pathData: 'M0 0L60 0L100 80L0 80Z',
    strokeDasharray: `${perimeter}px, ${perimeter}px`,
    strokeDashoffset: `${perimeter / 2}px`,
    children: []
  })], function slantedNotNarrow(result) {
    assert.equal(result.sourceComplete, false);
    assert.equal(result.sourceDraws[0].passed, false);
  });
});

test('native runner with an unprovable non-none dash never certifies closed and is not empty', function nativeRunnerBadDashRegression() {
  const closedFull = trimmedDraw({
    pathData: 'M140 60L140 140L60 140L60 60L140 60Z',
    inkPathData: 'M140 60L140 140L60 140L60 60L140 60Z'
  });
  const badDashLeaf = dashLeaf({
    strokeDasharray: '0.99996875px, 0.99996875px', strokeDashoffset: '0.99996875px'
  });
  withDashSourceDOM([closedFull], [badDashLeaf], function closedFullRejected(result) {
    assert.equal(result.sourceDraws.length, 1);
    assert.equal(result.sourceComplete, false);
    assert.equal(result.sourceDraws[0].passed, false);
    assert.match(result.errors.join(' '), /correspondence failed/);
  });
  withDashSourceDOM([], [badDashLeaf], function notExcludedAsEmpty(result) {
    assert.equal(result.sourceComplete, false);
    assert.match(result.errors.join(' '), /visible SVG leaf has no actual source draw/);
  });
});

test('narrow dash reconstructs zero mid and full reveal with pathLength normalization', function narrowDashNormalizedStates() {
  const halfDraw = trimmedDraw();
  const prefix240 = trimmedDraw({
    pathData: 'M140 60L140 140L60 140L60 60',
    inkPathData: 'M140 60L140 140L60 140L60 60'
  });
  const fullDraw = trimmedDraw({
    pathData: 'M140 60L140 140L60 140L60 60L140 60Z',
    inkPathData: 'M140 60L140 140L60 140L60 60L140 60Z'
  });
  const undefinedOffsetLeaf = dashLeaf();
  delete undefinedOffsetLeaf.strokeDashoffset;
  withDashSourceDOM([], [dashLeaf({ strokeDasharray: '0px, 1px', strokeDashoffset: '0px' })],
    function zeroReveal(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.errors.length, 0);
      assert.equal(result.sourceDraws.length, 0);
    });
  withDashSourceDOM([halfDraw], [undefinedOffsetLeaf], function defaultOffset(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.sourceDraws[0].passed, true);
  });
  withDashSourceDOM([prefix240], [dashLeaf({
    strokeDasharray: '1px, 1px', strokeDashoffset: '0.25px' })], function phaseOffset(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.sourceDraws[0].passed, true);
  });
  const negativeOffsetDraw = trimmedDraw({
    pathData: 'M140 60L140 140L60 140L60 108',
    inkPathData: 'M140 60L140 140L60 140L60 108'
  });
  withDashSourceDOM([negativeOffsetDraw], [dashLeaf({
    strokeDasharray: '0.5px, 1px', strokeDashoffset: '-0.1px' })], function negativeOffset(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.sourceDraws[0].passed, true);
  });
  withDashSourceDOM([fullDraw], [dashLeaf({
    strokeDasharray: '1px, 1px', strokeDashoffset: '0px' })], function fullReveal(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.sourceDraws[0].passed, true);
    assert.equal(result.sourceDraws[0].certificate.passed, true);
  });
  withDashSourceDOM([fullDraw], [dashLeaf({
    strokeDasharray: '2px, 0.5px', strokeDashoffset: '0px' })], function overlongOn(result) {
    assert.equal(result.sourceComplete, true);
    assert.equal(result.sourceDraws[0].passed, true);
  });
  withDashSourceDOM([halfDraw], [dashLeaf({
    pathLength: '100', strokeDasharray: '50px, 100px', strokeDashoffset: '0px' })],
    function pathLengthNormalizedMid(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
    });
  withDashSourceDOM([fullDraw], [dashLeaf({
    pathLength: '100', strokeDasharray: '100px, 100px', strokeDashoffset: '0px' })],
    function pathLengthNormalizedClosed(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
    });
  withDashSourceDOM([halfDraw], [dashLeaf({
    pathLength: '0.5', strokeDasharray: '0.25px, 0.5px', strokeDashoffset: '0px' })],
    function fractionalPathLength(result) {
      assert.equal(result.sourceComplete, true);
      assert.equal(result.sourceDraws[0].passed, true);
    });
});

test('native reveal SMIL accepts only the normalized single animate dasharray format with optional close set', function nativeRevealSmilFormat() {
  function accepted(children, label, pathLength = '1', dasharray = '0px, 1px') {
    withDashSourceDOM([], [dashLeaf({ pathLength, strokeDasharray: dasharray,
      strokeDashoffset: '0px', children })], function checkAccepted(result) {
      assert.equal(result.sourceComplete, true, label);
      assert.equal(result.errors.length, 0, label);
      assert.equal(result.sourceDraws.length, 0, label);
    });
  }
  function rejected(children, label, pathLength = '1') {
    withDashSourceDOM([], [dashLeaf({ pathLength, strokeDasharray: '0px, 1px',
      strokeDashoffset: '0px', children })], function checkRejected(result) {
      assert.equal(result.sourceComplete, false, label);
      assert.ok(result.errors.length > 0, label);
    });
  }
  accepted(nativeRevealSmil(), 'two keyframes');
  accepted(nativeRevealSmil({ values: '0 1;1 1;1 1', keyTimes: '0;0.9999995;1', dur: '2s' }),
    'three keyframes with hold');
  accepted(nativeRevealSmil({ dur: '0.5s' }), 'fractional positive duration');
  accepted(nativeRevealSmil(), 'custom pathLength', '100', '0px, 100px');
  accepted(nativeRevealSmil(), 'fractional pathLength', '0.5', '0px, 0.5px');
  accepted(nativeRevealSmil().concat([nativeRevealCloseSet()]), 'close set at duration');
  accepted(nativeRevealSmil({ dur: '2s' }).concat([nativeRevealCloseSet({ begin: '2s' })]),
    'close set begin equals duration');
  accepted(nativeRevealSmil({ values: '0 1;1 1;1 1', keyTimes: '0;0.9999995;1', dur: '2s' })
    .concat([nativeRevealCloseSet({ begin: '1.999999s' })]), 'close set at early close time');
  rejected(nativeRevealSmil(), 'missing pathLength', null);
  rejected(nativeRevealSmil(), 'empty pathLength', '');
  rejected(nativeRevealSmil(), 'zero pathLength', '0');
  rejected(nativeRevealSmil(), 'negative pathLength', '-1');
  rejected(nativeRevealSmil(), 'non-numeric pathLength', 'abc');
  rejected(nativeRevealSmil(), 'unit suffix pathLength', '1px');
  rejected(nativeRevealSmil({ values: '1 1;0 1' }), 'values reversed');
  rejected(nativeRevealSmil({ values: '0 1;0 1' }), 'values end not 1 1');
  rejected(nativeRevealSmil({ values: '0 1;1 0' }), 'values end off not 1');
  rejected(nativeRevealSmil({ values: '0 1;0.5 1;1 1', keyTimes: '0;0.5;1', dur: '2s' }),
    'three pairs middle not hold');
  rejected(nativeRevealSmil({ values: '0 1;1 1;1 1;1 1', keyTimes: '0;0.3;0.7;1', dur: '2s' }),
    'four pairs');
  rejected(nativeRevealSmil({ values: '0 1' }), 'single pair');
  rejected(nativeRevealSmil({ values: '0 1;' }), 'trailing semicolon');
  rejected(nativeRevealSmil({ values: '-0.1 1;1 1' }), 'negative on');
  rejected(nativeRevealSmil({ values: '0 1;1 -1' }), 'negative off');
  rejected(nativeRevealSmil({ values: '0 1;1 Infinity' }), 'non-finite off');
  rejected(nativeRevealSmil({ values: '0 1;1' }), 'pair missing off');
  rejected(nativeRevealSmil({ values: '0 1 1;1 1' }), 'pair with three numbers');
  rejected(nativeRevealSmil({ keyTimes: '0;0.5' }), 'keyTimes ending before 1');
  rejected(nativeRevealSmil({ keyTimes: '0.5;1' }), 'keyTimes starting after 0');
  rejected(nativeRevealSmil({ keyTimes: '0;1;1' }), 'keyTimes count mismatch');
  rejected(nativeRevealSmil({ values: '0 1;1 1;1 1', keyTimes: '0;1;1', dur: '2s' }),
    'keyTimes not strictly increasing');
  rejected(nativeRevealSmil({ keyTimes: '0;1.1' }), 'keyTimes above 1');
  rejected(nativeRevealSmil({ keyTimes: '-0.1;1' }), 'keyTimes below 0');
  rejected(nativeRevealSmil({ keyTimes: '0;abc' }), 'non-numeric keyTimes');
  rejected(nativeRevealSmil({ keyTimes: '' }), 'empty keyTimes');
  rejected(nativeRevealSmil({ attributeName: 'stroke-dashoffset' }), 'dashoffset animation');
  rejected(nativeRevealSmil({ begin: '0.1s' }), 'delayed begin');
  rejected(nativeRevealSmil({ dur: '0s' }), 'zero duration');
  rejected(nativeRevealSmil({ dur: '-1s' }), 'negative duration');
  rejected(nativeRevealSmil({ dur: '1' }), 'duration without seconds unit');
  rejected(nativeRevealSmil({ dur: 'abc' }), 'non-numeric duration');
  rejected(nativeRevealSmil({ calcMode: 'discrete' }), 'non-linear calcMode');
  rejected(nativeRevealSmil({ fill: 'remove' }), 'non-freeze fill');
  rejected([
    { localName: 'animate', attributes: { attributeName: 'stroke-dashoffset', values: '320;0',
      keyTimes: '0;1', begin: '0s', dur: '2s', calcMode: 'linear', fill: 'freeze' } },
    { localName: 'set', attributes: { attributeName: 'stroke-dasharray', to: 'none',
      begin: '1.999999s', dur: 'indefinite', fill: 'freeze' } }
  ], 'legacy animate and set');
  rejected(nativeRevealSmil().concat(nativeRevealSmil()), 'duplicate animate');
  rejected(nativeRevealSmil().concat([{ localName: 'set', attributes: {
    attributeName: 'stroke-dasharray', to: 'none', begin: '1s', dur: 'indefinite', fill: 'freeze' } }]),
    'extra set child');
  rejected(nativeRevealSmil().concat([{ localName: 'desc', attributes: {} }]), 'extra element child');
  rejected([{ localName: 'set', attributes: { attributeName: 'stroke-dasharray', to: 'none',
    begin: '1s', dur: 'indefinite', fill: 'freeze' } }], 'only set child');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ to: 'none' })]), 'close set to none');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ to: '1 1' })]),
    'close set to nonzero dash');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ to: '0px, 0px' })]),
    'close set to pixel dash');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ begin: '2s' })]),
    'close set begin beyond duration');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ begin: '1.000001s' })]),
    'close set begin past duration');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ begin: '1' })]),
    'close set begin without seconds unit');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ begin: '0s' })]), 'close set zero begin');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ begin: '-1s' })]),
    'close set negative begin');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ begin: 'abc' })]),
    'close set non-numeric begin');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ begin: '' })]), 'close set empty begin');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ attributeName: 'stroke-dashoffset' })]),
    'close set wrong attributeName');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ dur: '1s' })]),
    'close set finite duration');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ fill: 'remove' })]),
    'close set non-freeze fill');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet({ calcMode: 'linear' })]),
    'close set extra attribute');
  rejected(nativeRevealSmil().concat([{ localName: 'set', attributes: {
    attributeName: 'stroke-dasharray', to: '0 0', begin: '1s', fill: 'freeze' } }]),
    'close set missing dur');
  rejected(nativeRevealSmil().concat([{ localName: 'set', attributes: {
    attributeName: 'stroke-dasharray', to: '0 0', begin: '1s', dur: 'indefinite' } }]),
    'close set missing fill');
  rejected(nativeRevealSmil().concat([{ localName: 'set', attributes: {
    attributeName: 'stroke-dasharray', to: '0 0', dur: 'indefinite', fill: 'freeze' } }]),
    'close set missing begin');
  rejected([nativeRevealCloseSet()].concat(nativeRevealSmil()), 'close set before animate');
  rejected(nativeRevealSmil().concat([nativeRevealCloseSet(), nativeRevealCloseSet()]),
    'two set children');
  rejected([nativeRevealCloseSet()], 'only valid set child');
  rejected([], 'no children');
});

test('reveal sample seconds hit the intended runtime microseconds and keep manifest cases split', function revealSampleClock() {
  assert.equal(gate.effectiveMicroseconds(0.9999995, Math.fround(999999 / 1e6)), 999999);
  assert.equal(gate.effectiveMicroseconds(1.0000011, Math.fround(1000001 / 1e6)), 1000001);
  assert.equal(gate.effectiveMicroseconds(1.99999857, Math.fround(1999998 / 1e6)), 1999998);
  assert.equal(gate.effectiveMicroseconds(1.9999995, Math.fround(1999999 / 1e6)), 1999999);
  assert.equal(gate.effectiveMicroseconds(2, Math.fround(2000000 / 1e6)), 2000000);
  assert.equal(gate.effectiveMicroseconds(2.5, Math.fround(2500000 / 1e6)), 2500000);
  const metadata = JSON.parse(fs.readFileSync(path.join(root, 'resources/cli/svg_browser_anim_matrix_cases.json'), 'utf8'));
  function findCase(id) {
    return metadata.cases.find(function sameId(value) { return value.id === id; });
  }
  const empty = findCase('anim-trim-reveal-empty');
  assert.deepEqual(empty.times, [0]);
  assert.equal(empty.expectedEmpty, true);
  assert.equal(empty.pixelPolicy, 'strict');
  const shortNonempty = findCase('anim-trim-reveal-nonempty');
  assert.deepEqual(shortNonempty.times, [0.125, 0.25, 0.5, 0.75, 0.9999995, 1, 1.0000011, 1.5]);
  assert.equal(shortNonempty.expectedEmpty, false);
  assert.equal(shortNonempty.pixelPolicy, 'strict');
  assert.equal(shortNonempty.timesFromAnimation, undefined);
  const longNonempty = findCase('anim-trim-reveal-long-nonempty');
  assert.ok(longNonempty);
  assert.equal(longNonempty.pagx, 'svg_browser_trim_reveal_long_anim.pagx');
  assert.equal(longNonempty.mode, 'animated');
  assert.equal(longNonempty.expectedEmpty, false);
  assert.equal(longNonempty.pixelPolicy, 'strict');
  assert.equal(longNonempty.timesFromAnimation, undefined);
  assert.deepEqual(longNonempty.times, [1.99999857, 1.9999995, 2, 2.5]);
});

test('source metadata never guesses the built-in tgfx tree without explicit evidence', async function tgfxSourceMetadataMock() {
  let fingerprintCalls = 0, gitCalls = 0;
  const options = {
    fingerprint: async function fakeFingerprint(file) {
      fingerprintCalls++;
      return { path: file, sha256: 'archive-sha', bytes: 123 };
    },
    gitReport: function fakeGitReport(directory) {
      gitCalls++;
      return { sha: '1111111111111111111111111111111111111111', dirty: false };
    }
  };
  const absent = await gate.tgfxSourceMetadata({}, options);
  assert.equal(absent.source, 'unknown');
  assert.equal(absent.sha, null);
  assert.equal(absent.dirty, null);
  assert.equal(absent.archive, null);
  assert.equal(absent.include, null);
  assert.equal(absent.runtimeWorkspace, false);
  assert.equal(fingerprintCalls, 0);
  assert.equal(gitCalls, 0);
  const incomplete = await gate.tgfxSourceMetadata({ SVG_GATE_TGFX_SOURCE: 'prebuilt' }, options);
  assert.equal(incomplete.source, 'unknown');
  assert.equal(incomplete.sha, null);
  assert.equal(incomplete.dirty, null);
  const prebuilt = await gate.tgfxSourceMetadata({
    SVG_GATE_TGFX_SOURCE: 'prebuilt',
    SVG_GATE_TGFX_LIB: '/tmp/tgfx dir/libtgfx.a',
    SVG_GATE_TGFX_INCLUDE: '/tmp/tgfx include dir'
  }, options);
  assert.equal(prebuilt.source, 'prebuilt');
  assert.equal(prebuilt.sha, null);
  assert.equal(prebuilt.dirty, null);
  assert.equal(prebuilt.archive.path, '/tmp/tgfx dir/libtgfx.a');
  assert.equal(prebuilt.include, '/tmp/tgfx include dir');
  assert.equal(prebuilt.runtimeWorkspace, false);
  assert.equal(fingerprintCalls, 1);
  assert.equal(gitCalls, 0);
  const source = await gate.tgfxSourceMetadata({
    SVG_GATE_TGFX_SOURCE: 'source',
    SVG_GATE_TGFX_DIR: '/tmp/tgfx source dir'
  }, options);
  assert.equal(source.source, 'source');
  assert.equal(source.sha, '1111111111111111111111111111111111111111');
  assert.equal(source.dirty, false);
  assert.equal(source.archive, null);
  assert.equal(source.include, null);
  assert.equal(source.directory, '/tmp/tgfx source dir');
  assert.equal(source.runtimeWorkspace, true);
  assert.match(source.provenance, /runtime workspace/);
  assert.equal(gitCalls, 1);
  const headless = await gate.tgfxSourceMetadata({ SVG_GATE_TGFX_SOURCE: 'source',
    SVG_GATE_TGFX_DIR: '/tmp/headless source dir' }, {
    fingerprint: options.fingerprint,
    gitReport: function fakeHeadless() { return { sha: null, dirty: null }; }
  });
  assert.equal(headless.source, 'source');
  assert.equal(headless.sha, null);
  assert.equal(headless.dirty, null);
});

test('git repo report returns null unless the directory is an independent worktree with HEAD', function gitRepoReportMock() {
  const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'svg-gate-repo-'));
  try {
    const valid = gate.gitRepoReport(directory, function fakeGit(args) {
      if (args[0] === 'rev-parse' && args[1] === '--show-toplevel') return directory + '\n';
      if (args[0] === 'rev-parse' && args[1] === '--verify') {
        return '2222222222222222222222222222222222222222\n';
      }
      if (args[0] === 'status') return ' M test.js\n';
      throw new Error('unexpected git query');
    });
    assert.equal(valid.sha, '2222222222222222222222222222222222222222');
    assert.equal(valid.dirty, true);
    const nested = gate.gitRepoReport(directory, function fakeParent(args) {
      if (args[0] === 'rev-parse' && args[1] === '--show-toplevel') return path.dirname(directory) + '\n';
      throw new Error('must not query parent HEAD');
    });
    assert.equal(nested.sha, null);
    assert.equal(nested.dirty, null);
    const headless = gate.gitRepoReport(directory, function fakeHeadless(args) {
      if (args[0] === 'rev-parse' && args[1] === '--show-toplevel') return directory + '\n';
      if (args[0] === 'rev-parse' && args[1] === '--verify') throw new Error('no commits');
      throw new Error('unexpected git query');
    });
    assert.equal(headless.sha, null);
    assert.equal(headless.dirty, null);
  } finally {
    fs.rmSync(directory, { recursive: true, force: true });
  }
});
