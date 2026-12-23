#!/usr/bin/env node
/** Fixed Chromium comparison against independently prepared source frames and selected clocks. */
'use strict';

const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const { pathToFileURL, fileURLToPath } = require('url');
const { execFileSync } = require('child_process');

const repoRoot = path.resolve(__dirname, '..');
const snapshotRoot = path.join(repoRoot, 'tools/html-snapshot');
const defaultMaxMatrixSamples = 96;
const maxClockCount = 256;
const sourceWitnessOrigin = 'actual-source-frame-oracle';
const defaultThresholds = {
  maxPixelDiff: 0.01,
  maxRgbDelta: 1,
  minSsim: 0.99,
  maxEdgeDistance: 0.25,
  maxChannelDelta: 1,
};
// Antialiasing ramps about one device pixel past the geometry tolerance, so the band-outside
// channel check excludes that ramp while contour and area tolerances stay at maxEdgeDistance.
const aaBandPx = 0.75;

function checkKeys(value, allowed, label) {
  if (!value || typeof value !== 'object' || Array.isArray(value)) {
    throw new Error(`${label} must be an object`);
  }
  for (const key of Object.keys(value)) {
    if (!allowed.includes(key)) throw new Error(`${label}: unknown field '${key}'`);
  }
}

function finiteNumber(value, label, min, max, integer = false) {
  if (typeof value !== 'number' || !Number.isFinite(value) || value < min || value > max ||
      (integer && !Number.isInteger(value))) {
    throw new Error(`${label} must be ${integer ? 'an integer' : 'finite'} in [${min}, ${max}]`);
  }
  return value;
}

function cliNumber(value, label, min, max, integer = false) {
  if (!/^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/.test(value)) {
    throw new Error(`${label} requires a numeric value`);
  }
  return finiteNumber(Number(value), label, min, max, integer);
}

function enumValue(value, values, label) {
  if (!values.includes(value)) throw new Error(`${label} must be ${values.join(' | ')}`);
  return value;
}

function nonemptyString(value, label) {
  if (typeof value !== 'string' || !value.trim()) throw new Error(`${label} must be a nonempty string`);
  return value;
}

function stringList(value, label) {
  if (!Array.isArray(value)) throw new Error(`${label} must be an array`);
  return value.map(function validateString(item) { return nonemptyString(item, label); });
}

function thresholdValues(value, nativeText = false) {
  checkKeys(value, Object.keys(defaultThresholds), 'thresholds');
  const result = { ...defaultThresholds, ...value };
  // Native text is shaped and grid-fit by the browser rather than by the source font engine, so a
  // sub-pixel hinting shift lowers whole-canvas SSIM without changing the text it draws. Only that
  // one documented floor is reachable below the fidelity default; pixel-diff and channel deltas
  // stay at the strict values, and the contour certificate still verifies glyph identity/placement.
  const ssimFloor = nativeText ? 0.98 : defaultThresholds.minSsim;
  finiteNumber(result.maxPixelDiff, 'maxPixelDiff', 0, defaultThresholds.maxPixelDiff);
  finiteNumber(result.maxRgbDelta, 'maxRgbDelta', 0, defaultThresholds.maxRgbDelta);
  finiteNumber(result.minSsim, 'minSsim', ssimFloor, 1);
  finiteNumber(result.maxEdgeDistance, 'maxEdgeDistance', 0, 0.25);
  finiteNumber(result.maxChannelDelta, 'maxChannelDelta', 0, 1, true);
  return result;
}

function checkedTime(value, label) {
  const limit = BigInt(Number.MAX_SAFE_INTEGER);
  if (value < -limit || value > limit) throw new Error(`${label} exceeds exact microsecond range`);
  return Number(value);
}

function positiveModulo(value, period) {
  const remainder = value % period;
  return remainder < 0n ? remainder + period : remainder;
}

/** Validates only drivers actually selected and mounted by the source runtime. */
function animationMetadata(source) {
  if (!source || source.version !== 1 || source.origin !== sourceWitnessOrigin ||
      !Array.isArray(source.clocks) || !source.clocks.length || source.clocks.length > maxClockCount) {
    throw new Error('animation matrix requires actual source driver metadata');
  }
  const ids = new Set();
  const clocks = source.clocks.map(function validateClock(clock) {
    const id = nonemptyString(clock.id, 'clock.id');
    if (ids.has(id)) throw new Error(`duplicate actual driver '${id}'`);
    ids.add(id);
    if (typeof clock.animationId !== 'string') throw new Error('clock.animationId must retain its authored string');
    const animationId = clock.animationId;
    const parentId = clock.parentId === null ? null : nonemptyString(clock.parentId, 'clock.parentId');
    const scope = enumValue(clock.scope === undefined ? (parentId === null ? 'root' : 'nested') :
      clock.scope, ['root', 'nested'], 'clock.scope');
    const durationUs = finiteNumber(clock.durationUs, 'clock.durationUs', 1, Number.MAX_SAFE_INTEGER, true);
    const frameRate = finiteNumber(clock.frameRate, 'clock.frameRate', Number.MIN_VALUE, Number.MAX_VALUE);
    const loop = enumValue(clock.loop, ['once', 'loop', 'pingPong'], 'clock.loop');
    const evaluationOffsetUs = finiteNumber(clock.evaluationOffsetUs, 'clock.evaluationOffsetUs',
      -Number.MAX_SAFE_INTEGER, Number.MAX_SAFE_INTEGER, true);
    const initialElapsedUs = finiteNumber(clock.initialElapsedUs, 'clock.initialElapsedUs',
      0, Number.MAX_SAFE_INTEGER, true);
    if (typeof clock.playing !== 'boolean') throw new Error('clock.playing must be boolean');
    if (!Array.isArray(clock.keyTimesUs) || clock.keyTimesUs.length > 4096) {
      throw new Error('clock.keyTimesUs requires a bounded array');
    }
    const keys = clock.keyTimesUs.map(function validateKey(timeUs) {
      return finiteNumber(timeUs, 'clock.keyTimesUs', 0, durationUs, true);
    });
    if (new Set(keys).size !== keys.length) throw new Error('duplicate actual key boundary');
    keys.sort(function ascending(first, second) { return first - second; });
    const periodUs = checkedTime(BigInt(durationUs) * (loop === 'pingPong' ? 2n : 1n), 'clock period');
    return { id, animationId, parentId, scope, durationUs, frameRate, loop, periodUs,
      evaluationOffsetUs, initialElapsedUs, playing: clock.playing, keyTimesUs: keys };
  });
  for (const clock of clocks) {
    const ancestors = new Set([clock.id]);
    let current = clock;
    while (current.parentId !== null) {
      if (ancestors.has(current.parentId)) throw new Error('actual driver parent cycle');
      ancestors.add(current.parentId);
      current = clocks.find(function parent(candidate) { return candidate.id === current.parentId; });
      if (!current) throw new Error('actual driver has an unmounted parent');
    }
  }
  return { clocks };
}

function clockContentTime(clock, timeUs) {
  finiteNumber(timeUs, 'sample.timeUs', 0, Number.MAX_SAFE_INTEGER, true);
  const elapsed = BigInt(clock.initialElapsedUs) + (clock.playing ? BigInt(timeUs) : 0n);
  checkedTime(elapsed, 'clock elapsed');
  const offset = BigInt(clock.evaluationOffsetUs), duration = BigInt(clock.durationUs);
  if (clock.loop === 'once') {
    if (elapsed <= offset) return 0;
    const content = elapsed - offset;
    return Number(content < duration ? content : duration);
  }
  const period = duration * (clock.loop === 'pingPong' ? 2n : 1n);
  const phase = positiveModulo(positiveModulo(elapsed, period) - positiveModulo(offset, period), period);
  return Number(clock.loop === 'pingPong' && phase > duration ? period - phase : phase);
}

/** Unions each selected clock's integer events over two complete periods without an LCM. */
function animationTimeMatrix(source, maxSamples = defaultMaxMatrixSamples) {
  finiteNumber(maxSamples, 'maxMatrixSamples', 1, 4096, true);
  const metadata = animationMetadata(source);
  const entries = new Map();
  function add(value, label, clock) {
    if (value < 0n) return;
    const timeUs = checkedTime(value, 'matrix time');
    if (!entries.has(timeUs)) entries.set(timeUs, { timeUs, time: timeUs / 1e6, labels: [], clockIds: [] });
    const entry = entries.get(timeUs);
    for (const tag of [label, clock.scope === 'root' ? 'root-clock' : 'nested-clock',
      clock.playing ? 'playing' : 'paused', clock.evaluationOffsetUs > 0 ? 'positive-offset' :
        (clock.evaluationOffsetUs < 0 ? 'negative-offset' : 'zero-offset')]) {
      if (!entry.labels.includes(tag)) entry.labels.push(tag);
    }
    if (!entry.clockIds.includes(clock.id)) entry.clockIds.push(clock.id);
    if (entries.size > maxSamples) throw new Error(`actual clock matrix exceeds ${maxSamples} samples`);
  }
  function neighbours(value, label, clock) {
    add(value - 1n, `${label}-left`, clock);
    add(value, label, clock);
    add(value + 1n, `${label}-right`, clock);
  }
  const windows = [];
  for (const clock of metadata.clocks) {
    const duration = BigInt(clock.durationUs), period = BigInt(clock.periodUs);
    add(0n, 'start', clock);
    if (!clock.playing) {
      add(period / 2n, 'paused-mid', clock);
      neighbours(period, 'paused-period', clock);
      add(period * 2n, 'paused-second-cycle-end', clock);
      windows.push({ clockId: clock.id, playing: false, periodUs: clock.periodUs,
        contentTimeUs: clockContentTime(clock, 0) });
      continue;
    }
    const shift = BigInt(clock.evaluationOffsetUs) - BigInt(clock.initialElapsedUs);
    const start = clock.loop === 'once' ? shift : positiveModulo(shift, period);
    const phases = new Set([0, clock.durationUs]);
    if (clock.loop === 'pingPong') phases.add(clock.periodUs);
    for (const key of clock.keyTimesUs) {
      phases.add(key);
      if (clock.loop === 'pingPong') phases.add(clock.periodUs - key);
    }
    const sorted = Array.from(phases).sort(function ascending(first, second) { return first - second; });
    const cycles = clock.loop === 'once' ? 1 : 2;
    for (let cycle = 0; cycle < cycles; cycle++) {
      const base = start + BigInt(cycle) * period;
      for (const phaseUs of sorted) {
        const phase = BigInt(phaseUs), time = base + phase;
        neighbours(time, cycle === 0 ? 'key' : 'second-cycle-key', clock);
        if (phase === duration) neighbours(time, clock.loop === 'pingPong' ? 'turn' : 'end', clock);
        if (clock.loop !== 'once' && (phase === 0n || phase === period)) neighbours(time, 'seam', clock);
      }
      for (let index = 1; index < sorted.length; index++) {
        const left = base + BigInt(sorted[index - 1]), right = base + BigInt(sorted[index]);
        if (right - left > 1n) {
          add(left + (right - left) / 2n, cycle === 0 ? 'interval-mid' : 'second-cycle-mid', clock);
        }
      }
    }
    const end = start + BigInt(cycles) * period;
    add(end, clock.loop === 'once' ? 'once-terminal' : 'second-cycle-end', clock);
    if (clock.loop === 'once' && end < 0n) add(duration, 'once-terminal', clock);
    windows.push({ clockId: clock.id, playing: true, periodUs: clock.periodUs,
      firstCycleStartUs: checkedTime(start, 'first cycle start'),
      secondCycleStartUs: clock.loop === 'once' ? null : checkedTime(start + period, 'second cycle start'),
      secondCycleEndUs: clock.loop === 'once' ? null : checkedTime(end, 'second cycle end') });
  }
  const times = Array.from(entries.values()).sort(function ascending(first, second) {
    return first.timeUs - second.timeUs;
  });
  const labels = [];
  for (const entry of times) {
    entry.contentTimesUs = metadata.clocks.map(function content(clock) {
      return { clockId: clock.id, timeUs: clockContentTime(clock, entry.timeUs) };
    });
    for (const label of entry.labels) if (!labels.includes(label)) labels.push(label);
  }
  const durationUs = Math.max.apply(null, metadata.clocks.map(function duration(clock) { return clock.durationUs; }));
  const frameRate = Math.max.apply(null, metadata.clocks.map(function rate(clock) { return clock.frameRate; }));
  return { times, duration: durationUs / 1e6, frame: 1e-6, frameRate, windows, clocks: metadata.clocks,
    loops: Array.from(new Set(metadata.clocks.map(function mode(clock) { return clock.loop; }))), labels };
}

function parseArgs(argv) {
  const args = {
    inputs: [], cases: null,
    pagxBin: path.join(repoRoot, 'cmake-build-debug/pagx'),
    outDir: path.join(repoRoot, 'test/out/svg-browser-gate'),
    defaults: { thresholds: {}, fonts: [] },
    timeoutMs: 30000, validateCases: false, help: false,
    maxMatrixSamples: defaultMaxMatrixSamples,
  };
  const seen = new Set();
  const thresholdFlags = {
    '--max-pixel-diff': 'maxPixelDiff', '--max-rgb-delta': 'maxRgbDelta',
    '--min-ssim': 'minSsim', '--max-edge-distance': 'maxEdgeDistance',
    '--max-channel-delta': 'maxChannelDelta',
  };
  for (let index = 0; index < argv.length; index++) {
    const flag = argv[index];
    if (!flag.startsWith('-')) {
      args.inputs.push(nonemptyString(flag, 'case'));
      continue;
    }
    if (flag === '--validate-cases' || flag === '--help' || flag === '--times-from-animation') {
      if (flag === '--times-from-animation') args.defaults.timesFromAnimation = true;
      else args[flag === '--help' ? 'help' : 'validateCases'] = true;
      continue;
    }
    if (flag !== '--pagx' && flag !== '--font' && seen.has(flag)) {
      throw new Error(`duplicate option '${flag}'`);
    }
    seen.add(flag);
    const known = ['--pagx', '--cases', '--pagx-bin', '--out', '--time', '--mode',
      '--root-selection', '--animation-id', '--text-mode', '--category', '--font', '--timeout-ms',
      '--max-matrix-samples'];
    if (!known.includes(flag) && !Object.hasOwn(thresholdFlags, flag)) {
      throw new Error(`unknown option '${flag}'`);
    }
    if (index + 1 >= argv.length || argv[index + 1].startsWith('--')) {
      throw new Error(`missing value for '${flag}'`);
    }
    const value = nonemptyString(argv[++index], flag);
    if (flag === '--pagx') args.inputs.push(value);
    else if (flag === '--cases') args.cases = path.resolve(value);
    else if (flag === '--pagx-bin') args.pagxBin = path.resolve(value);
    else if (flag === '--out') args.outDir = path.resolve(value);
    else if (flag === '--time') args.defaults.times = [cliNumber(value, flag, 0, Number.MAX_SAFE_INTEGER)];
    else if (flag === '--mode') args.defaults.mode = enumValue(value, ['static', 'animated'], flag);
    else if (flag === '--root-selection') {
      args.defaults.rootSelection = enumValue(value, ['default', 'named', 'all'], flag);
    } else if (flag === '--animation-id') args.defaults.animationId = value;
    else if (flag === '--text-mode') args.defaults.textMode = enumValue(value, ['fidelity', 'native'], flag);
    else if (flag === '--category') args.defaults.category = enumValue(value, ['geometry', 'text', 'raster'], flag);
    else if (flag === '--font') args.defaults.fonts.push(path.resolve(value));
    else if (flag === '--timeout-ms') args.timeoutMs = cliNumber(value, flag, 1, 300000, true);
    else if (flag === '--max-matrix-samples') {
      args.maxMatrixSamples = cliNumber(value, flag, 1, 4096, true);
      args.defaults.maxMatrixSamples = args.maxMatrixSamples;
    } else args.defaults.thresholds[thresholdFlags[flag]] = cliNumber(value, flag, 0, 255);
  }
  thresholdValues(args.defaults.thresholds);
  if (args.cases && args.inputs.length) throw new Error('--cases cannot be combined with single-case inputs');
  if (args.defaults.timesFromAnimation && args.defaults.times) {
    throw new Error('--times-from-animation cannot be combined with --time');
  }
  return args;
}

/** Validates optional pinned raster signatures; they are not independent frame witnesses. */
function normalizeSourceSignature(value, label) {
  if (value === undefined) return undefined;
  checkKeys(value, ['pixels', 'coverage'], label);
  return { pixels: finiteNumber(value.pixels, `${label}.pixels`, 0, Number.MAX_SAFE_INTEGER, true),
    coverage: finiteNumber(value.coverage, `${label}.coverage`, 0, 1) };
}

function normalizeRegion(value, label) {
  checkKeys(value, ['x', 'y', 'width', 'height', 'contourColor'], label);
  const result = {};
  for (const key of ['x', 'y', 'width', 'height']) {
    result[key] = finiteNumber(value[key], `${label}.${key}`, key === 'x' || key === 'y' ? 0 : 1,
      Number.MAX_SAFE_INTEGER, true);
  }
  if (value.contourColor !== undefined) {
    if (!Array.isArray(value.contourColor) || value.contourColor.length !== 3) {
      throw new Error(`${label}.contourColor must contain three RGB bytes`);
    }
    result.contourColor = value.contourColor.map(function validateChannel(channel) {
      return finiteNumber(channel, `${label}.contourColor`, 0, 255, true);
    });
  }
  return result;
}

function validatePathData(data) {
  const pattern = /[a-zA-Z]|[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?/g;
  const tokens = data.match(pattern) || [];
  const arity = { M: 2, L: 2, H: 1, V: 1, C: 6, S: 4, Q: 4, T: 2, A: 7, Z: 0 };
  if (!tokens.length || tokens[0].toUpperCase() !== 'M' ||
      data.replace(pattern, '').replace(/[\s,]/g, '') || /,\s*(?:,|[a-zA-Z])|[a-zA-Z]\s*,/.test(data)) {
    throw new Error('invalid contour.pathData syntax');
  }
  let index = 0;
  while (index < tokens.length) {
    const command = tokens[index++].toUpperCase();
    if (!Object.hasOwn(arity, command)) throw new Error('unknown contour.pathData command');
    const values = [];
    while (index < tokens.length && !/^[a-zA-Z]$/.test(tokens[index])) {
      values.push(finiteNumber(Number(tokens[index++]), 'pathData coordinate', -Number.MAX_VALUE, Number.MAX_VALUE));
    }
    if (arity[command] === 0 ? values.length !== 0 : !values.length || values.length % arity[command] !== 0) {
      throw new Error('contour.pathData command has incomplete parameters');
    }
    if (command === 'A') {
      for (let offset = 0; offset < values.length; offset += 7) {
        for (const flag of [values[offset + 3], values[offset + 4]]) {
          if (flag !== 0 && flag !== 1) throw new Error('contour.pathData arc flag must be zero or one');
        }
      }
    }
  }
}

function normalizeCase(value, baseDir = repoRoot, defaults = {}, requireExpectations = true) {
  checkKeys(value, ['id', 'pagx', 'mode', 'rootSelection', 'animationId', 'times', 'textMode',
    'category', 'roi', 'expectedEmpty', 'colors', 'contours', 'texts', 'fonts', 'canvas',
    'thresholds', 'coverage', 'timesFromAnimation', 'witnessSource', 'witnessTimes',
    'sourceEvidence', 'pixelPolicy', 'witnessLabels', 'maxMatrixSamples', 'softEdgePx'], 'case');
  const input = { ...defaults, ...value };
  for (const key of ['times', 'roi', 'colors', 'contours', 'texts', 'fonts', 'coverage']) {
    if (input[key] !== undefined && !Array.isArray(input[key])) throw new Error(`case.${key} must be an array`);
  }
  if (input.canvas !== undefined) checkKeys(input.canvas, ['width', 'height', 'background', 'scale', 'colorSpace'], 'canvas');
  if (input.thresholds !== undefined) checkKeys(input.thresholds, Object.keys(defaultThresholds), 'thresholds');
  const pagx = path.resolve(baseDir, nonemptyString(input.pagx, 'case.pagx'));
  const derivedId = path.basename(pagx, path.extname(pagx)).replace(/[^a-zA-Z0-9_-]/g, '_');
  const id = nonemptyString(input.id === undefined ? derivedId : input.id, 'case.id');
  if (!/^[a-zA-Z0-9_-]+$/.test(id)) throw new Error('case.id may only contain letters digits underscores and hyphens');
  const mode = enumValue(input.mode === undefined ? (input.times ? 'animated' : 'static') : input.mode,
    ['static', 'animated'], 'case.mode');
  const rootSelection = enumValue(input.rootSelection === undefined ? 'default' : input.rootSelection,
    ['default', 'named', 'all'], 'rootSelection');
  const animationId = input.animationId === undefined || input.animationId === null ? null :
    nonemptyString(input.animationId, 'animationId');
  if ((rootSelection === 'named') !== (animationId !== null)) {
    throw new Error('named rootSelection requires animationId and other selections forbid it');
  }
  const noStaticTime = input.times === undefined || (input.times.length === 1 && input.times[0] === null);
  const timesFromAnimation = input.timesFromAnimation === undefined ? false : input.timesFromAnimation;
  if (typeof timesFromAnimation !== 'boolean') throw new Error('timesFromAnimation must be boolean');
  const witnessSource = enumValue(input.witnessSource === undefined ? 'source' : input.witnessSource,
    ['source'], 'witnessSource');
  let sourceEvidence = null;
  if (input.sourceEvidence !== undefined) {
    checkKeys(input.sourceEvidence, ['reference', 'time', 'signatures'], 'sourceEvidence');
    if (!Array.isArray(input.sourceEvidence.signatures)) {
      throw new Error('sourceEvidence.signatures must be an array');
    }
    sourceEvidence = input.sourceEvidence;
  }
  if (mode === 'static' && (!noStaticTime || rootSelection !== 'default' || timesFromAnimation)) {
    throw new Error('static cases forbid playback times animation selection and derived time matrices');
  }
  const maxMatrixSamples = finiteNumber(input.maxMatrixSamples === undefined ? defaultMaxMatrixSamples :
    input.maxMatrixSamples, 'maxMatrixSamples', 1, 4096, true);
  let times;
  if (mode === 'static') {
    times = [null];
  } else if (timesFromAnimation) {
    if (input.times !== undefined) {
      throw new Error('timesFromAnimation cannot be combined with explicit times');
    }
    times = [0];
  } else {
    times = input.times || [0];
  }
  if (!Array.isArray(times) || !times.length) throw new Error('animated times must be a nonempty array');
  if (mode === 'animated') {
    for (const time of times) finiteNumber(time, 'time', 0, Number.MAX_SAFE_INTEGER);
    if (new Set(times).size !== times.length) throw new Error('duplicate case times');
  }
  let witnessTimes = null;
  let witnessLabels = null;
  if (input.witnessTimes !== undefined && input.witnessLabels !== undefined) {
    throw new Error('use either witnessTimes or witnessLabels');
  }
  if (input.witnessLabels !== undefined) {
    if (!timesFromAnimation) throw new Error('witnessLabels requires timesFromAnimation');
    witnessLabels = stringList(input.witnessLabels, 'witnessLabels');
    if (!witnessLabels.length) throw new Error('witnessLabels must not be empty');
  } else if (input.witnessTimes !== undefined) {
    if (mode !== 'animated' || !Array.isArray(input.witnessTimes) || !input.witnessTimes.length) {
      throw new Error('witnessTimes requires a nonempty array on an animated case');
    }
    witnessTimes = input.witnessTimes.map(function validateWitnessTime(time) {
      const result = finiteNumber(time, 'witnessTimes', 0, Number.MAX_SAFE_INTEGER);
      if (!timesFromAnimation && !times.some(function sampled(value) { return Math.abs(value - result) <= 1e-9; })) {
        throw new Error('witnessTimes must be one of the sampled case times');
      }
      return result;
    });
    if (new Set(witnessTimes).size !== witnessTimes.length) throw new Error('duplicate witnessTimes');
  }
  const textMode = enumValue(input.textMode === undefined ? 'fidelity' : input.textMode, ['fidelity', 'native'], 'textMode');
  const category = enumValue(input.category === undefined ? 'geometry' : input.category, ['geometry', 'text', 'raster'], 'category');
  // Filtered and blurred layers have no serialized contour to compare, so a raster case may declare
  // the halo radius; only that band is excused from the 1/255 channel check.
  const softEdgePx = input.softEdgePx === undefined ? 0 :
    finiteNumber(input.softEdgePx, 'softEdgePx', 0, 256);
  if (softEdgePx > 0 && category !== 'raster') {
    throw new Error('softEdgePx is only valid for raster cases');
  }
  const pixelPolicy = enumValue(input.pixelPolicy === undefined ? 'strict' : input.pixelPolicy,
    ['strict'], 'pixelPolicy');
  const thresholds = thresholdValues({ ...(defaults.thresholds || {}), ...(value.thresholds || {}) },
    textMode === 'native');
  if (textMode === 'native' && thresholds.minSsim < 0.98) {
    throw new Error('Native text cannot fall below the documented browser grid-fit SSIM floor');
  }
  if (requireExpectations && typeof input.expectedEmpty !== 'boolean') {
    throw new Error('metadata cases require an explicit expectedEmpty boolean');
  }
  if (input.expectedEmpty !== undefined && typeof input.expectedEmpty !== 'boolean') {
    throw new Error('expectedEmpty must be boolean');
  }
  const roi = input.roi || [];
  if (!Array.isArray(roi)) throw new Error('roi must be an array');
  const regions = roi.map(function validateRegion(region, index) {
    return normalizeRegion(region, `roi[${index}]`);
  });
  const colors = input.colors || [];
  if (!Array.isArray(colors)) throw new Error('colors must be an array');
  const colorSamples = colors.map(function validateColor(sample) {
    checkKeys(sample, ['x', 'y', 'rgba'], 'color sample');
    const x = finiteNumber(sample.x, 'color.x', 0, Number.MAX_SAFE_INTEGER, true);
    const y = finiteNumber(sample.y, 'color.y', 0, Number.MAX_SAFE_INTEGER, true);
    if (!Array.isArray(sample.rgba) || sample.rgba.length !== 4) throw new Error('color.rgba requires four bytes');
    const rgba = sample.rgba.map(function validateByte(channel) {
      return finiteNumber(channel, 'color.rgba', 0, 255, true);
    });
    return { x, y, rgba };
  });
  const contours = input.contours || [];
  if (!Array.isArray(contours)) throw new Error('contours must be an array');
  const contourSamples = contours.map(function validateContour(contour) {
    checkKeys(contour, ['roi', 'bounds', 'area', 'selector', 'pathData', 'matrix', 'positionTolerance',
      'paintRGBA', 'strokeRGBA', 'strokeWidth', 'dashArray', 'fillRule', 'source'], 'contour');
    const region = finiteNumber(contour.roi === undefined ? 0 : contour.roi, 'contour.roi',
      0, Math.max(0, regions.length - 1), true);
    checkKeys(contour.bounds, ['x', 'y', 'width', 'height'], 'contour.bounds');
    const bounds = {};
    for (const key of ['x', 'y', 'width', 'height']) {
      bounds[key] = finiteNumber(contour.bounds[key], `contour.bounds.${key}`,
        key === 'x' || key === 'y' ? -Number.MAX_SAFE_INTEGER : 0, Number.MAX_SAFE_INTEGER);
    }
    const selector = nonemptyString(contour.selector, 'contour.selector');
    const pathData = contour.pathData === undefined || contour.pathData === null ? null :
      nonemptyString(contour.pathData, 'contour.pathData');
    if (pathData) validatePathData(pathData);
    const matrix = contour.matrix === undefined ? [1, 0, 0, 1, 0, 0] : contour.matrix;
    if (!Array.isArray(matrix) || matrix.length !== 6) throw new Error('contour.matrix requires six finite components');
    for (const component of matrix) finiteNumber(component, 'contour.matrix', -Number.MAX_SAFE_INTEGER, Number.MAX_SAFE_INTEGER);
    const positionTolerance = finiteNumber(contour.positionTolerance === undefined ? 0.0001 : contour.positionTolerance,
      'contour.positionTolerance', 0, 0.25);
    const paintRGBA = contour.paintRGBA === undefined ? [0, 0, 0, 255] : contour.paintRGBA;
    if (paintRGBA !== null && (!Array.isArray(paintRGBA) || paintRGBA.length !== 4)) {
      throw new Error('contour.paintRGBA requires four bytes or null');
    }
    if (paintRGBA !== null) {
      for (const channel of paintRGBA) finiteNumber(channel, 'contour.paintRGBA', 0, 255, true);
    }
    const strokeRGBA = contour.strokeRGBA === undefined ? null : contour.strokeRGBA;
    if (strokeRGBA !== null && (!Array.isArray(strokeRGBA) || strokeRGBA.length !== 4)) {
      throw new Error('contour.strokeRGBA requires four bytes or null');
    }
    if (strokeRGBA !== null) {
      for (const channel of strokeRGBA) finiteNumber(channel, 'contour.strokeRGBA', 0, 255, true);
    }
    const strokeWidth = contour.strokeWidth === undefined || contour.strokeWidth === null ? null :
      finiteNumber(contour.strokeWidth, 'contour.strokeWidth', 0, 16384);
    const dashArray = contour.dashArray === undefined || contour.dashArray === null ? null :
      nonemptyString(contour.dashArray, 'contour.dashArray');
    const fillRule = enumValue(contour.fillRule === undefined ? 'nonzero' : contour.fillRule,
      ['nonzero', 'evenodd'], 'contour.fillRule');
    return { roi: region, bounds, selector, pathData, matrix: matrix.slice(), positionTolerance,
      paintRGBA: paintRGBA === null ? null : paintRGBA.slice(), strokeRGBA: strokeRGBA === null ? null :
        strokeRGBA.slice(), strokeWidth, dashArray, fillRule,
      area: contour.area === undefined || contour.area === null ? null :
        finiteNumber(contour.area, 'contour.area', 0, Number.MAX_SAFE_INTEGER),
      source: normalizeSourceSignature(contour.source, 'contour.source') };
  });
  const texts = input.texts || [];
  if (!Array.isArray(texts)) throw new Error('texts must be an array');
  const textWitnesses = texts.map(function validateText(witness) {
    checkKeys(witness, ['selector', 'bounds', 'text', 'fontSize', 'fontFamily',
      'positionTolerance', 'paintRGBA', 'source'], 'text');
    const selector = nonemptyString(witness.selector, 'text.selector');
    checkKeys(witness.bounds, ['x', 'y', 'width', 'height'], 'text.bounds');
    const bounds = {};
    for (const key of ['x', 'y', 'width', 'height']) {
      bounds[key] = finiteNumber(witness.bounds[key], `text.bounds.${key}`,
        key === 'x' || key === 'y' ? -Number.MAX_SAFE_INTEGER : 0, Number.MAX_SAFE_INTEGER);
    }
    const text = nonemptyString(witness.text, 'text.text');
    const fontSize = finiteNumber(witness.fontSize, 'text.fontSize', Number.MIN_VALUE, 16384);
    const fontFamily = witness.fontFamily === undefined ? null :
      nonemptyString(witness.fontFamily, 'text.fontFamily');
    const positionTolerance = finiteNumber(
      witness.positionTolerance === undefined ? 0.25 : witness.positionTolerance,
      'text.positionTolerance', 0, 0.25);
    const paintRGBA = witness.paintRGBA === undefined ? [0, 0, 0, 255] : witness.paintRGBA;
    if (!Array.isArray(paintRGBA) || paintRGBA.length !== 4) {
      throw new Error('text.paintRGBA requires four bytes');
    }
    for (const channel of paintRGBA) finiteNumber(channel, 'text.paintRGBA', 0, 255, true);
    return { selector, bounds, text, fontSize, fontFamily, positionTolerance,
      paintRGBA: paintRGBA.slice(),
      source: normalizeSourceSignature(witness.source, 'text.source') };
  });
  const canvas = input.canvas || {};
  checkKeys(canvas, ['width', 'height', 'background', 'scale', 'colorSpace'], 'canvas');
  const normalizedCanvas = { background: '#FFFFFF', scale: 1, colorSpace: 'srgb', ...canvas };
  if (normalizedCanvas.background !== '#FFFFFF' || normalizedCanvas.colorSpace !== 'srgb') {
    throw new Error('D6 fixes a white sRGB canvas');
  }
  finiteNumber(normalizedCanvas.scale, 'canvas.scale', Number.MIN_VALUE, Number.MAX_SAFE_INTEGER);
  for (const key of ['width', 'height']) {
    if (normalizedCanvas[key] !== undefined) finiteNumber(normalizedCanvas[key], `canvas.${key}`, 1, 16384, true);
  }
  for (const region of regions) {
    if ((normalizedCanvas.width !== undefined && region.x + region.width > normalizedCanvas.width) ||
        (normalizedCanvas.height !== undefined && region.y + region.height > normalizedCanvas.height)) {
      throw new Error('ROI exceeds the declared canvas');
    }
  }
  for (const sample of colorSamples) {
    if ((normalizedCanvas.width !== undefined && sample.x >= normalizedCanvas.width) ||
        (normalizedCanvas.height !== undefined && sample.y >= normalizedCanvas.height)) {
      throw new Error('color sample exceeds the declared canvas');
    }
  }
  const fonts = stringList(input.fonts || [], 'fonts').map(function resolveFont(file) {
    return path.resolve(baseDir, file);
  });
  return { id, pagx, mode, rootSelection, animationId, times: times.slice(), textMode, category,
    softEdgePx, roi: regions, expectedEmpty: input.expectedEmpty || false, colors: colorSamples,
    contours: contourSamples, texts: textWitnesses, fonts, canvas: normalizedCanvas, thresholds,
    coverage: stringList(input.coverage || [], 'coverage'), timesFromAnimation,
    witnessTimes: witnessTimes ? witnessTimes.slice() : null, witnessLabels,
    witnessSource, sourceEvidence, pixelPolicy, maxMatrixSamples,
    timeMatrixPending: timesFromAnimation, timeMatrix: null };
}

function loadCases(args) {
  let cases;
  if (args.cases) {
    const source = JSON.parse(fs.readFileSync(args.cases, 'utf8'));
    if (!Array.isArray(source)) {
      checkKeys(source, ['version', 'cases'], 'case metadata');
      if (source.version !== 1) throw new Error('case metadata version must be 1');
    }
    const values = Array.isArray(source) ? source : source.cases;
    if (!Array.isArray(values) || !values.length) throw new Error('case metadata list must not be empty');
    cases = values.map(function parseCase(value) {
      return normalizeCase(value, path.dirname(args.cases), args.defaults);
    });
  } else {
    const inputs = args.inputs.length ? args.inputs : [path.join(repoRoot, 'resources/layout/constraint_textbox.pagx')];
    cases = inputs.map(function parseSingle(input, index) {
      const value = { pagx: input };
      const at = input.lastIndexOf('@');
      if (at >= 0) {
        if (args.defaults.times) throw new Error('case@time conflicts with --time');
        value.pagx = input.slice(0, at);
        value.times = [cliNumber(input.slice(at + 1), 'case@time', 0, Number.MAX_SAFE_INTEGER)];
      }
      if (inputs.length > 1) {
        const stem = path.basename(value.pagx, path.extname(value.pagx)).replace(/[^a-zA-Z0-9_-]/g, '_');
        value.id = `${stem}-${index}`;
      }
      const defaults = { ...args.defaults, category: args.defaults.category || 'raster' };
      return normalizeCase(value, process.cwd(), defaults, false);
    });
  }
  const ids = new Set();
  for (const item of cases) {
    if (ids.has(item.id)) throw new Error(`duplicate case id '${item.id}'`);
    ids.add(item.id);
  }
  return cases;
}

function buildCommands(item, time, svgPath, refPath, witnessPath) {
  const selection = [];
  if (item.mode === 'static') selection.push('--svg-no-animation');
  else if (item.rootSelection === 'named') selection.push('--svg-animation', item.animationId);
  else if (item.rootSelection === 'all') selection.push('--svg-all-animations');
  const exportArgs = ['export', '--input', item.pagx, '--format', 'svg', '--output', svgPath,
    '--svg-text-mode', item.textMode, '--svg-provenance', ...selection];
  const renderArgs = ['render', item.pagx, '--svg-reference', '--output', refPath,
    '--svg-source-witness', witnessPath,
    '--background', item.canvas.background, '--scale', String(item.canvas.scale), ...selection];
  if (item.mode === 'animated') renderArgs.push('--time', String(time));
  for (const font of item.fonts) {
    exportArgs.push('--font', font);
    renderArgs.push('--font', font);
  }
  return { exportArgs, renderArgs };
}

function fontDataUri(value) {
  const comma = value.indexOf(',');
  if (!value.startsWith('data:') || comma < 0 || !value.slice(5, comma).endsWith(';base64')) return value;
  const head = Buffer.from(value.slice(comma + 1, comma + 25), 'base64');
  const signature = head.subarray(0, 4).toString('ascii');
  let mime = 'application/octet-stream';
  if (signature === 'OTTO') mime = 'font/otf';
  else if (signature === 'wOFF') mime = 'font/woff';
  else if (signature === 'wOF2') mime = 'font/woff2';
  else if (signature === 'ttcf' || signature === 'true' ||
           (head[0] === 0 && head[1] === 1 && head[2] === 0 && head[3] === 0)) mime = 'font/ttf';
  return value.replace(/^data:[^;,]*/, 'data:' + mime);
}

function sourceFontFaces(source) {
  const faces = [];
  for (const resource of source.resources) {
    if (resource.kind !== 'font' || !resource.family || !resource.dataUri) continue;
    faces.push({ family: resource.family, style: resource.style || 'Regular',
      source: fontDataUri(resource.dataUri) });
  }
  return faces;
}

function prepareCaseTimeMatrix(args, item) {
  if (!item.timesFromAnimation) return;
  const witnessPath = path.join(args.outDir, item.id + '.source-clock.json');
  const commands = buildCommands(item, 0, path.join(args.outDir, item.id + '.unused.svg'),
    path.join(args.outDir, item.id + '.unused.png'), witnessPath);
  runPagx(args, [...commands.renderArgs, '--svg-source-metadata-only']);
  const source = validateSourceFrame(JSON.parse(fs.readFileSync(witnessPath, 'utf8')), item, 0);
  const matrix = animationTimeMatrix(source, item.maxMatrixSamples);
  item.times = matrix.times.map(function matrixTime(entry) { return entry.time; });
  item.timeMatrixPending = false;
  item.timeMatrix = { duration: matrix.duration, frame: matrix.frame, frameRate: matrix.frameRate,
    loops: matrix.loops, labels: matrix.labels, samples: matrix.times.length, windows: matrix.windows,
    clocks: matrix.clocks, entries: matrix.times };
  if (item.witnessLabels) {
    item.witnessTimes = matrix.times.filter(function labelled(entry) {
      return entry.labels.some(function matches(label) { return item.witnessLabels.includes(label); });
    }).map(function entryTime(entry) { return entry.time; });
    if (!item.witnessTimes.length) throw new Error('witnessLabels matched no actual clock sample');
  }
  if (item.witnessTimes && item.witnessTimes.some(function absent(time) { return !item.times.includes(time); })) {
    throw new Error('pinned witness time is not in the actual clock matrix');
  }
}

function runPagx(args, commandArgs) {
  const output = execFileSync(args.pagxBin, commandArgs, {
    encoding: 'utf8', timeout: args.timeoutMs, maxBuffer: 8 * 1024 * 1024,
    stdio: ['ignore', 'pipe', 'pipe'],
  });
  return output;
}

function parseReferenceMetadata(stdout) {
  const lines = stdout.split(/\r?\n/);
  const matches = lines.filter(function metadataLine(line) { return line.startsWith('svg-reference: '); });
  if (matches.length !== 1) throw new Error('--svg-reference must report one svg-reference JSON metadata line');
  const result = JSON.parse(matches[0].slice('svg-reference: '.length));
  if (!result || typeof result !== 'object' || typeof result.backend !== 'string' || !result.backend) {
    throw new Error('SVG reference did not report its actual rendering backend');
  }
  enumValue(result.mode, ['static', 'animated'], 'reference.mode');
  enumValue(result.rootSelection, ['default', 'named', 'all'], 'reference.rootSelection');
  if (result.mode === 'static' ? result.time !== null :
      typeof result.time !== 'number' || !Number.isFinite(result.time) || result.time < 0) {
    throw new Error('reference.time must be null for static output or a finite animation time');
  }
  finiteNumber(result.timeUs, 'reference.timeUs', 0, Number.MAX_SAFE_INTEGER, true);
  if (result.time !== null && Math.round(result.time * 1e6) !== result.timeUs) {
    throw new Error('reference fractional seconds disagree with exact microseconds');
  }
  if (!Array.isArray(result.fonts)) throw new Error('reference must report its effective font supply');
  if (!result.canvas || result.canvas.colorSpace !== 'srgb') throw new Error('reference must report its actual sRGB canvas');
  for (const key of ['width', 'height', 'scale']) finiteNumber(result.canvas[key], `reference.canvas.${key}`,
    Number.MIN_VALUE, Number.MAX_SAFE_INTEGER);
  return result;
}

function validateSourceFrame(value, item, time) {
  if (!value || value.version !== 1 || value.origin !== sourceWitnessOrigin) {
    throw new Error('source witness must come from the actual source frame oracle');
  }
  const timeUs = Math.round((time === null ? 0 : time) * 1e6);
  finiteNumber(timeUs, 'source requested timeUs', 0, Number.MAX_SAFE_INTEGER, true);
  if (value.mode !== item.mode || value.stateSource !== (item.mode === 'static' ? 'template-static' : 'selected-runtime') ||
      value.rootSelection !== item.rootSelection || value.animationId !== item.animationId || value.timeUs !== timeUs) {
    throw new Error('source state selection or exact microsecond time differs from the case');
  }
  if (!value.canvas || value.canvas.colorSpace !== item.canvas.colorSpace || value.canvas.scale !== item.canvas.scale ||
      !Array.isArray(value.canvas.backgroundRGBA) || value.canvas.backgroundRGBA.join(',') !== '255,255,255,255') {
    throw new Error('source canvas background scale or color space differs from the fixed environment');
  }
  for (const key of ['width', 'height']) {
    finiteNumber(value.canvas[key], `source.canvas.${key}`, 1, 16384);
    if (item.canvas[key] !== undefined && item.canvas[key] !== value.canvas[key]) {
      throw new Error(`source.canvas.${key} differs from the declared canvas`);
    }
  }
  if (!Array.isArray(value.fonts) || JSON.stringify(value.fonts) !== JSON.stringify(item.fonts)) {
    throw new Error('source effective supplied font list differs from export supply');
  }
  if (!Array.isArray(value.resources) || value.resources.length > 65536 ||
      !Array.isArray(value.draws) || value.draws.length > 262144 || !Array.isArray(value.clocks)) {
    throw new Error('source frame arrays are missing or exceed their finite quota');
  }
  const resources = new Map();
  for (const resource of value.resources) {
    const id = nonemptyString(resource.id, 'source.resource.id');
    if (resources.has(id)) throw new Error('duplicate source resource identity');
    resources.set(id, resource);
    enumValue(resource.kind, ['font', 'image', 'glyph-bitmap'], 'source.resource.kind');
    if (resource.dataUri !== undefined) nonemptyString(resource.dataUri, 'source.resource.dataUri');
    if (value.rasterEvidence && value.rasterEvidence.complete === true && resource.kind !== 'font' && !resource.dataUri) {
      throw new Error('rendered source resource is missing its actual pixel fingerprint');
    }
  }
  const identities = new Set();
  for (const draw of value.draws) {
    const id = nonemptyString(draw.id, 'source.draw.id');
    if (identities.has(id)) throw new Error('duplicate actual source draw identity');
    identities.add(id);
    enumValue(draw.kind, ['geometry', 'glyph', 'raster'], 'source.draw.kind');
    if (typeof draw.dependentPaint !== 'boolean') throw new Error('source draw must declare paint dependency');
    if (!Array.isArray(draw.matrix) || draw.matrix.length !== 6) throw new Error('source draw requires an affine matrix');
    for (const component of draw.matrix) finiteNumber(component, 'source.draw.matrix', -Number.MAX_SAFE_INTEGER, Number.MAX_SAFE_INTEGER);
    for (const key of ['bounds', 'inkBounds']) {
      if (!draw[key]) throw new Error('source draw is missing coverage bounds');
      for (const component of ['x', 'y', 'width', 'height']) finiteNumber(draw[key][component],
        `source.draw.${key}.${component}`, component === 'x' || component === 'y' ? -Number.MAX_SAFE_INTEGER : 0,
        Number.MAX_SAFE_INTEGER);
    }
    finiteNumber(draw.pathErrorBound, 'source.draw.pathErrorBound', 0, 0.25);
    for (const key of ['pathData', 'inkPathData']) {
      if (typeof draw[key] !== 'string') throw new Error('source draw requires owned path data');
      if (draw[key]) validatePathData(draw[key]);
    }
    for (const key of ['fillRGBA', 'strokeRGBA']) {
      if (draw[key] !== null) {
        if (!Array.isArray(draw[key]) || draw[key].length !== 4) throw new Error('source draw paint requires four components');
        for (const component of draw[key]) finiteNumber(component, 'source.draw.paint', 0, 255, true);
      }
    }
    if (draw.strokeWidth !== null) finiteNumber(draw.strokeWidth, 'source.draw.strokeWidth', 0, 16384);
    enumValue(draw.fillRule, ['nonzero', 'evenodd'], 'source.draw.fillRule');
    if (draw.kind === 'raster' && !resources.has(draw.resourceId)) throw new Error('source raster has no owned resource');
    if (draw.kind === 'glyph') {
      if (!resources.has(draw.fontResourceId)) throw new Error('source glyph has no effective font resource');
      finiteNumber(draw.fontSize, 'source.glyph.fontSize', Number.MIN_VALUE, 16384);
      finiteNumber(draw.glyphOrdinal, 'source.glyph.glyphOrdinal', 0, Number.MAX_SAFE_INTEGER, true);
      finiteNumber(draw.runIndex, 'source.glyph.runIndex', 0, Number.MAX_SAFE_INTEGER, true);
      finiteNumber(draw.runGlyphCount, 'source.glyph.runGlyphCount', 1, Number.MAX_SAFE_INTEGER, true);
      if (draw.runIndex >= draw.runGlyphCount) throw new Error('source glyph is outside its actual run');
      nonemptyString(draw.runId, 'source.glyph.runId');
    }
  }
  if (item.mode === 'animated') {
    const metadata = animationMetadata(value);
    const rootClocks = metadata.clocks.filter(function rootClock(clock) { return clock.scope === 'root'; });
    if (item.rootSelection === 'named' && (rootClocks.length !== 1 || rootClocks[0].animationId !== item.animationId)) {
      throw new Error('Named source includes an unselected or missing root driver');
    }
    if (item.rootSelection === 'default' && rootClocks.length > 1) {
      throw new Error('Default source cannot report multiple selected root drivers');
    }
    for (let index = 0; index < metadata.clocks.length; index++) {
      if (clockContentTime(metadata.clocks[index], timeUs) !== value.clocks[index].contentTimeUs) {
        throw new Error('reported source content time disagrees with the integer driver clock');
      }
    }
  } else if (value.clocks.length) throw new Error('template static source must not activate clocks');
  return value;
}

function hashBytes(bytes) {
  return crypto.createHash('sha256').update(bytes).digest('hex');
}

async function fingerprint(file) {
  const hash = crypto.createHash('sha256');
  const stream = fs.createReadStream(file);
  let size = 0;
  for await (const chunk of stream) { hash.update(chunk); size += chunk.length; }
  return { path: fs.realpathSync(file), sha256: hash.digest('hex'), bytes: size };
}

async function lockedChromium() {
  const lockPath = path.join(snapshotRoot, 'package-lock.json');
  const lock = JSON.parse(fs.readFileSync(lockPath, 'utf8'));
  const packages = {};
  for (const name of ['playwright', 'playwright-core']) {
    const expected = lock.packages && lock.packages[`node_modules/${name}`];
    const installed = JSON.parse(fs.readFileSync(path.join(snapshotRoot, 'node_modules', name, 'package.json'), 'utf8'));
    if (!expected || installed.version !== expected.version) {
      throw new Error(`${name} does not match package-lock.json; install the locked dependencies`);
    }
    packages[name] = { version: installed.version, integrity: expected.integrity };
  }
  const coreRoot = path.join(snapshotRoot, 'node_modules/playwright-core');
  const manifestPath = path.join(coreRoot, 'browsers.json');
  const manifest = JSON.parse(fs.readFileSync(manifestPath, 'utf8'));
  const descriptor = manifest.browsers.find(function chromiumEntry(value) { return value.name === 'chromium'; });
  if (!descriptor) throw new Error('locked Playwright has no Chromium descriptor');
  const { chromium } = require(path.join(snapshotRoot, 'node_modules/playwright'));
  const executable = chromium.executablePath();
  if (!fs.existsSync(executable)) {
    throw new Error('locked Playwright Chromium is missing; install its matching browser binary before running this gate');
  }
  const revision = executable.match(/chromium[-_]([0-9]+)/);
  const revisions = [descriptor.revision, ...Object.values(descriptor.revisionOverrides || {})];
  if (!revision || !revisions.includes(revision[1])) throw new Error('Chromium executable revision does not match locked Playwright');
  return { chromium, expectedVersion: descriptor.browserVersion, environment: {
    packages, lockfileVersion: lock.lockfileVersion, lockfile: await fingerprint(lockPath),
    browserManifest: await fingerprint(manifestPath), revision: revision[1],
    executable: await fingerprint(executable),
  } };
}

/** Convex control-point bounds certify every flattened segment, including separate subpaths. */
function flattenContour(data, matrix, tolerance = 0.01, maxSegments = 65536) {
  const tokens = data.match(/[a-zA-Z]|[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?/g) || [];
  const segments = [];
  let index = 0, current = { x: 0, y: 0 }, start = current, command = null;
  function transform(point) {
    return { x: matrix[0] * point.x + matrix[2] * point.y + matrix[4],
      y: matrix[1] * point.x + matrix[3] * point.y + matrix[5] };
  }
  function emit(points, depth = 0) {
    let errorBound = 0;
    const chord = { a: points[0], b: points[points.length - 1] };
    for (const point of points) errorBound = Math.max(errorBound, distanceToSegment(point, chord));
    if (errorBound <= tolerance) {
      if (segments.length >= maxSegments) throw new Error('source contour subdivision budget exhausted');
      segments.push({ ...chord, errorBound });
      return;
    }
    if (depth === 24) throw new Error('source contour cannot be certified within the subdivision depth');
    const left = [points[0]], right = [points[points.length - 1]];
    let level = points;
    while (level.length > 1) {
      const next = [];
      for (let offset = 1; offset < level.length; offset++) {
        next.push({ x: (level[offset - 1].x + level[offset].x) / 2,
          y: (level[offset - 1].y + level[offset].y) / 2 });
      }
      left.push(next[0]);
      right.unshift(next[next.length - 1]);
      level = next;
    }
    emit(left, depth + 1);
    emit(right, depth + 1);
  }
  function number() {
    if (index >= tokens.length || /^[A-Za-z]$/.test(tokens[index])) throw new Error('incomplete certified path');
    const value = Number(tokens[index++]);
    if (!Number.isFinite(value)) throw new Error('non-finite certified path');
    return value;
  }
  while (index < tokens.length) {
    if (/^[A-Za-z]$/.test(tokens[index])) command = tokens[index++];
    if (!command || !['M', 'L', 'H', 'V', 'Q', 'C', 'A', 'Z'].includes(command.toUpperCase())) {
      throw new Error('source contour requires bounded M L H V Q C A Z commands');
    }
    const relative = command !== command.toUpperCase(), upper = command.toUpperCase();
    function point() {
      const x = number(), y = number();
      return { x: x + (relative ? current.x : 0), y: y + (relative ? current.y : 0) };
    }
    if (upper === 'Z') {
      emit([transform(current), transform(start)]);
      current = start;
      command = null;
      continue;
    }
    if (upper === 'M') {
      current = point();
      start = current;
      command = relative ? 'l' : 'L';
      continue;
    }
    if (upper === 'A') {
      let rx = Math.abs(number()), ry = Math.abs(number());
      const rotation = number() * Math.PI / 180, large = number(), sweep = number(), end = point();
      if ((large !== 0 && large !== 1) || (sweep !== 0 && sweep !== 1)) throw new Error('invalid certified arc flags');
      if (rx === 0 || ry === 0) emit([transform(current), transform(end)]);
      else if (current.x !== end.x || current.y !== end.y) {
        const cosine = Math.cos(rotation), sine = Math.sin(rotation);
        const dx = (current.x - end.x) / 2, dy = (current.y - end.y) / 2;
        const px = cosine * dx + sine * dy, py = -sine * dx + cosine * dy;
        const radiusScale = Math.sqrt(px * px / (rx * rx) + py * py / (ry * ry));
        if (radiusScale > 1) { rx *= radiusScale; ry *= radiusScale; }
        const denominator = rx * rx * py * py + ry * ry * px * px;
        const factor = (large === sweep ? -1 : 1) * Math.sqrt(Math.max(0,
          (rx * rx * ry * ry - denominator) / denominator));
        const localX = factor * rx * py / ry, localY = -factor * ry * px / rx;
        const cx = cosine * localX - sine * localY + (current.x + end.x) / 2;
        const cy = sine * localX + cosine * localY + (current.y + end.y) / 2;
        const ux = (px - localX) / rx, uy = (py - localY) / ry;
        const vx = (-px - localX) / rx, vy = (-py - localY) / ry;
        const startAngle = Math.atan2(uy, ux);
        let delta = Math.atan2(ux * vy - uy * vx, ux * vx + uy * vy);
        if (!sweep && delta > 0) delta -= 2 * Math.PI;
        if (sweep && delta < 0) delta += 2 * Math.PI;
        const norm = Math.hypot(matrix[0], matrix[1], matrix[2], matrix[3]);
        const acceleration = Math.max(rx, ry) * norm;
        const count = Math.max(1, Math.ceil(Math.abs(delta) * Math.sqrt(acceleration / (8 * tolerance))));
        if (!Number.isFinite(count) || count + segments.length > maxSegments) {
          throw new Error('source arc subdivision budget exhausted');
        }
        let previous = transform(current);
        for (let sample = 1; sample <= count; sample++) {
          const angle = startAngle + delta * sample / count;
          const x = rx * Math.cos(angle), y = ry * Math.sin(angle);
          const next = sample === count ? transform(end) : transform({ x: cx + cosine * x - sine * y,
            y: cy + sine * x + cosine * y });
          segments.push({ a: previous, b: next, errorBound: acceleration * (delta / count) ** 2 / 8 });
          previous = next;
        }
      }
      current = end;
      continue;
    }
    const controls = [current];
    if (upper === 'H') controls.push({ x: number() + (relative ? current.x : 0), y: current.y });
    else if (upper === 'V') controls.push({ x: current.x, y: number() + (relative ? current.y : 0) });
    else {
      const count = upper === 'C' ? 3 : (upper === 'Q' ? 2 : 1);
      for (let offset = 0; offset < count; offset++) controls.push(point());
    }
    current = controls[controls.length - 1];
    emit(controls.map(transform));
  }
  return segments;
}

function certifySegmentContours(actual, expected, tolerance, actualError = 0, expectedError = 0) {
  if (!Number.isFinite(tolerance) || tolerance < 0 || !Number.isFinite(actualError) || actualError < 0 ||
      !Number.isFinite(expectedError) || expectedError < 0) {
    return { passed: false, bound: null, reason: 'invalid contour certificate inputs' };
  }
  let residual = actualError + expectedError;
  for (const contour of [actual, expected]) {
    let error = 0;
    for (const segment of contour) {
      if (!Number.isFinite(segment.errorBound) || segment.errorBound < 0) {
        return { passed: false, bound: null, reason: 'missing segment enclosure proof' };
      }
      error = Math.max(error, segment.errorBound);
    }
    residual += error;
  }
  if (residual > tolerance) return { passed: false, bound: residual, reason: 'serialization error exceeds tolerance' };
  const distance = contourDistance(actual, expected, tolerance - residual);
  const bound = Number.isFinite(distance) ? distance + residual : null;
  return { passed: bound !== null && bound <= tolerance, bound,
    segments: actual.length + expected.length, method: 'control-hull-hausdorff-bound' };
}

/** Arc-length speed bounds cover every point between probes; insufficient budget cannot certify. */
function certifyArcContour(actual, expected, tolerance, maxIntervals = 16384) {
  function matrixNorm(matrix) {
    const a = matrix[0], b = matrix[1], c = matrix[2], d = matrix[3];
    const first = a * a + b * b, second = c * c + d * d, cross = a * c + b * d;
    return Math.sqrt((first + second + Math.hypot(first - second, 2 * cross)) / 2);
  }
  function transformed(model, fraction) {
    const point = model.pointAt(fraction);
    const m = model.matrix;
    return { x: m[0] * point.x + m[2] * point.y + m[4],
      y: m[1] * point.x + m[3] * point.y + m[5] };
  }
  if (actual.sameGeometry && actual.localBounds) {
    const box = actual.localBounds;
    const x = Math.max(Math.abs(box.x), Math.abs(box.x + box.width));
    const y = Math.max(Math.abs(box.y), Math.abs(box.y + box.height));
    const a = actual.matrix, b = expected.matrix;
    const dx = Math.abs(a[0] - b[0]) * x + Math.abs(a[2] - b[2]) * y + Math.abs(a[4] - b[4]);
    const dy = Math.abs(a[1] - b[1]) * x + Math.abs(a[3] - b[3]) * y + Math.abs(a[5] - b[5]);
    const bound = Math.hypot(dx, dy);
    return { passed: Number.isFinite(bound) && bound <= tolerance, bound: Number.isFinite(bound) ? bound : null,
      intervals: 0, method: 'identical-geometry-affine-bound' };
  }
  const speed = actual.arcLength * matrixNorm(actual.matrix) + expected.arcLength * matrixNorm(expected.matrix);
  if (!Number.isFinite(speed) || speed < 0) return { passed: false, bound: null, reason: 'non-finite geometry' };
  const pending = [{ start: 0, end: 1, depth: 0 }];
  let intervals = 0, bound = 0;
  while (pending.length) {
    if (++intervals > maxIntervals) return { passed: false, bound: null, intervals, reason: 'contour budget exhausted' };
    const interval = pending.pop();
    const middle = (interval.start + interval.end) / 2;
    const a = transformed(actual, middle), b = transformed(expected, middle);
    const distance = Math.hypot(a.x - b.x, a.y - b.y);
    if (!Number.isFinite(distance) || distance > tolerance) {
      return { passed: false, bound: Number.isFinite(distance) ? distance : null, intervals, reason: 'contour displacement' };
    }
    const upper = distance + speed * (interval.end - interval.start) / 2;
    if (upper <= tolerance) { bound = Math.max(bound, upper); continue; }
    if (interval.depth === 24) return { passed: false, bound: null, intervals, reason: 'contour subdivision exhausted' };
    pending.push({ start: interval.start, end: middle, depth: interval.depth + 1 },
      { start: middle, end: interval.end, depth: interval.depth + 1 });
  }
  return { passed: true, bound, intervals, method: 'svg-arclength-lipschitz-bound' };
}

function freezeAtDocumentReady() {
  function freezeSvg() {
    const svg = document.querySelector('svg');
    if (svg) { svg.pauseAnimations(); svg.setCurrentTime(0); }
  }
  document.addEventListener('DOMContentLoaded', freezeSvg, { once: true });
}

/**
 * Seeks the exported SVG to the requested sample time and reports the clock the browser actually
 * kept. Chromium narrows setCurrentTime() to float seconds and truncates the result to whole
 * microseconds, so the requested time and the animated time can differ by a microsecond.
 */
function seekSvgTime(options) {
  const svg = document.querySelector('svg');
  if (!svg) throw new Error('export did not produce an SVG root');
  svg.pauseAnimations();
  svg.setCurrentTime(options.time);
  return { currentTime: svg.getCurrentTime() };
}

/**
 * Recovers the exact microsecond the browser seeks to. getCurrentTime() returns a lossy float32,
 * so inverting it (floor or round of currentTime * 1e6) is off by a microsecond for ordinary
 * sample times; apply the same float-narrowing and microsecond truncation to the requested time
 * and verify the browser clock projects back onto it.
 */
function effectiveMicroseconds(requestedTime, currentTime) {
  const requested = requestedTime === null ? 0 : requestedTime;
  const effectiveUs = Math.floor(Math.fround(requested) * 1e6);
  if (!Number.isSafeInteger(effectiveUs) || effectiveUs < 0) {
    throw new Error('requested SVG time is not a finite non-negative microsecond count');
  }
  if (typeof currentTime !== 'number' || !Number.isFinite(currentTime) ||
      Math.fround(effectiveUs / 1e6) !== currentTime) {
    throw new Error(`browser SVG clock ${currentTime} does not match ${effectiveUs}us after truncation`);
  }
  return effectiveUs;
}

async function settleSvg(options) {
  const svg = document.querySelector('svg');
  if (!svg) throw new Error('export did not produce an SVG root');
  function visitFontFaces(rules, callback) {
    for (const rule of rules) {
      if (rule.type !== CSSRule.FONT_FACE_RULE) {
        if (rule.cssRules) visitFontFaces(rule.cssRules, callback);
        continue;
      }
      callback(rule);
    }
  }
  function familyName(value) {
    return value.trim().replace(/^["']|["']$/g, '');
  }
  // A fidelity text export names the source family without embedding the file; use the
  // byte-identical witness font as the fixed @font-face so host fonts cannot change the glyphs.
  if (options.fontFaces && options.fontFaces.length) {
    const declared = new Set();
    for (const style of document.querySelectorAll('style')) {
      if (style.sheet) visitFontFaces(style.sheet.cssRules, function declaredFamily(rule) {
        declared.add(familyName(rule.style.getPropertyValue('font-family')));
      });
    }
    const textFamilies = new Set(Array.from(svg.querySelectorAll('text')).map(function textFamily(element) {
      return familyName(getComputedStyle(element).fontFamily.split(',')[0]);
    }));
    function cssString(value) {
      return '"' + String(value).replace(/\\/g, '\\\\').replace(/"/g, '\\"') + '"';
    }
    const css = [];
    for (const face of options.fontFaces) {
      if (!textFamilies.has(face.family) || declared.has(face.family)) continue;
      css.push('@font-face{font-family:' + cssString(face.family) +
        ';font-style:' + (/italic|oblique/i.test(face.style) ? 'italic' : 'normal') +
        ';font-weight:' + (/bold/i.test(face.style) ? '700' : '400') +
        ';src:url(' + cssString(face.source) + ')}');
    }
    if (css.length) {
      const style = document.createElementNS('http://www.w3.org/2000/svg', 'style');
      style.textContent = css.join('\n');
      svg.insertBefore(style, svg.firstChild);
    }
  }
  document.documentElement.style.background = '#fff';
  document.documentElement.style.margin = '0';
  if (document.body) { document.body.style.background = '#fff'; document.body.style.margin = '0'; }
  svg.style.background = '#fff';
  svg.style.display = 'block';
  const initialBounds = svg.getBoundingClientRect();
  if (options.scale !== 1) {
    if (!svg.hasAttribute('viewBox')) throw new Error('scaled SVG reference requires a viewBox');
    svg.style.width = `${initialBounds.width * options.scale}px`;
    svg.style.height = `${initialBounds.height * options.scale}px`;
  }
  const resources = [];
  for (const element of svg.querySelectorAll('image')) {
    const href = element.getAttribute('href') || element.getAttributeNS('http://www.w3.org/1999/xlink', 'href');
    if (!href) throw new Error('SVG image has no resource');
    const source = new URL(href, document.baseURI).href;
    const image = new Image();
    await new Promise(function awaitImage(resolve, reject) {
      const timer = setTimeout(function imageTimeout() { reject(new Error('SVG image load timed out')); }, options.timeoutMs);
      image.onload = function imageLoaded() { clearTimeout(timer); resolve(); };
      image.onerror = function imageFailed() { clearTimeout(timer); reject(new Error('SVG image failed to load')); };
      image.src = source;
    });
    await image.decode();
    if (!image.naturalWidth || !image.naturalHeight) throw new Error('SVG image decoded empty pixels');
    resources.push({ source, width: image.naturalWidth, height: image.naturalHeight });
  }
  const fontLoads = [];
  for (const face of document.fonts) fontLoads.push(face.load());
  fontLoads.push(document.fonts.ready);
  let fontTimer;
  await Promise.race([Promise.all(fontLoads), new Promise(function awaitFonts(resolve, reject) {
    fontTimer = setTimeout(function fontsTimeout() { reject(new Error('SVG font loading timed out')); }, options.timeoutMs);
  })]);
  clearTimeout(fontTimer);
  const fonts = [];
  for (const face of document.fonts) {
    if (face.status === 'error') throw new Error(`SVG font failed: ${face.family}`);
    fonts.push({ family: face.family, style: face.style, weight: face.weight, status: face.status });
  }
  svg.pauseAnimations();
  if (options.seekTime !== undefined) svg.setCurrentTime(options.seekTime);
  await new Promise(function firstPaint(resolve) { requestAnimationFrame(resolve); });
  await new Promise(function secondPaint(resolve) { requestAnimationFrame(resolve); });
  const rect = svg.getBoundingClientRect();
  const fontRules = [], fontSources = [];
  let localFontSources = false;
  function collectFontRules(rules) {
    for (const rule of rules) {
      if (rule.type !== CSSRule.FONT_FACE_RULE) {
        if (rule.cssRules) collectFontRules(rule.cssRules);
        continue;
      }
      fontRules.push(rule.cssText);
      const sourceList = rule.style.getPropertyValue('src');
      if (/local\s*\(/i.test(sourceList)) localFontSources = true;
      const urls = /url\((?:"([^"]*)"|'([^']*)'|([^)]*))\)/g;
      let match;
      while ((match = urls.exec(sourceList)) !== null) {
        const source = match[1] || match[2] || match[3].trim();
        fontSources.push({ source: new URL(source, document.baseURI).href,
          family: rule.style.getPropertyValue('font-family').trim().replace(/^["']|["']$/g, '') });
      }
    }
  }
  for (const style of document.querySelectorAll('style')) {
    if (style.sheet) collectFontRules(style.sheet.cssRules);
  }
  // The gate loads a standalone SVG document, so createElement would return a null-namespace
  // element without canvas APIs; create the probe canvases in the XHTML namespace instead.
  const colorCanvas = document.createElementNS('http://www.w3.org/1999/xhtml', 'canvas');
  const colorContext = colorCanvas.getContext('2d', { colorSpace: 'srgb' });
  const gl = document.createElementNS('http://www.w3.org/1999/xhtml', 'canvas').getContext('webgl');
  const debug = gl && gl.getExtension('WEBGL_debug_renderer_info');
  return { currentTime: svg.getCurrentTime(),
    box: { x: rect.x, y: rect.y, width: rect.width, height: rect.height },
    resources, fonts, fontRules, fontSources, localFontSources,
    deviceScaleFactor: devicePixelRatio,
    canvasColorAttributes: colorContext.getContextAttributes(),
    browserGpu: gl ? { version: gl.getParameter(gl.VERSION),
      renderer: gl.getParameter(debug ? debug.UNMASKED_RENDERER_WEBGL : gl.RENDERER) } : null,
  };
}

function collectBrowserTextLayout() {
  const svg = document.querySelector('svg');
  const rootInverse = svg.getScreenCTM().inverse();
  const result = [];
  for (const element of svg.querySelectorAll('text[data-pagx-draw-id]')) {
    const style = getComputedStyle(element);
    const matrix = rootInverse.multiply(element.getScreenCTM());
    const characters = Array.from(element.textContent);
    if (characters.length !== element.getNumberOfChars()) throw new Error('browser glyph indexing is not one codepoint per glyph');
    const positions = [];
    for (let index = 0; index < characters.length; index++) {
      const position = element.getStartPositionOfChar(index);
      const rotation = element.getRotationOfChar(index) * Math.PI / 180;
      const cosine = Math.cos(rotation), sine = Math.sin(rotation);
      positions.push([matrix.a * cosine + matrix.c * sine, matrix.b * cosine + matrix.d * sine,
        -matrix.a * sine + matrix.c * cosine, -matrix.b * sine + matrix.d * cosine,
        matrix.a * position.x + matrix.c * position.y + matrix.e,
        matrix.b * position.x + matrix.d * position.y + matrix.f]);
    }
    result.push({ id: element.getAttribute('data-pagx-draw-id'), characters, positions,
      family: style.fontFamily.split(',')[0].trim().replace(/^["']|["']$/g, ''),
      fontSize: parseFloat(style.fontSize) });
  }
  return result;
}

/**
 * TrueType and CFF glyph outlines are closed contours, but opentype.js only emits `Z` when the
 * path is stroked, so a filled glyph path arrives as an open polyline. SVG fill implicitly closes
 * each subpath; make that closing edge explicit for the contour certificate.
 */
function closeGlyphContours(pathData) {
  return pathData.split(/(?=M)/).filter(Boolean).map(function closeSubpath(subpath) {
    return /Z$/i.test(subpath) ? subpath : subpath + 'Z';
  }).join('');
}

async function decodeBrowserGlyphs(state, layouts) {
  const opentype = require(path.join(snapshotRoot, 'node_modules/opentype.js'));
  const fonts = new Map(), candidates = [];
  for (const layout of layouts) {
    let font = fonts.get(layout.family);
    if (!font) {
      const sources = state.fontSources.filter(function family(source) {
        return source.family === layout.family;
      });
      if (sources.length !== 1) throw new Error(`browser text requires one fixed font source for '${layout.family}'`);
      const source = sources[0].source;
      let bytes;
      if (source.startsWith('data:')) {
        const comma = source.indexOf(',');
        bytes = source.slice(0, comma).endsWith(';base64') ? Buffer.from(source.slice(comma + 1), 'base64') :
          Buffer.from(decodeURIComponent(source.slice(comma + 1)));
      } else if (source.startsWith('file:')) bytes = fs.readFileSync(fileURLToPath(source));
      else throw new Error('browser font must be an embedded or local fixed resource');
      if (bytes.length > 64 * 1024 * 1024) throw new Error('browser font resource exceeds decode quota');
      if (bytes.subarray(0, 4).toString('ascii') === 'wOF2') {
        const wawoff2 = require(path.join(snapshotRoot, 'node_modules/wawoff2'));
        bytes = Buffer.from(await wawoff2.decompress(bytes));
      }
      font = opentype.parse(bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength));
      fonts.set(layout.family, font);
    }
    const glyphs = [];
    for (let index = 0; index < layout.characters.length; index++) {
      const glyph = font.charToGlyph(layout.characters[index]);
      if (!glyph || glyph.index === 0) throw new Error('browser fixed font has an unresolved glyph');
      glyphs.push({ pathData: closeGlyphContours(glyph.getPath(0, 0, layout.fontSize).toPathData(12)),
        matrix: layout.positions[index], glyphId: glyph.index });
    }
    candidates.push({ id: layout.id, glyphs, fontSize: layout.fontSize });
  }
  return candidates;
}

function inspectSourceDraws(options) {
  const svg = document.querySelector('svg'), rootInverse = svg.getScreenCTM().inverse();
  function visible(element) {
    for (let current = element; current; current = current.parentElement) {
      if (['defs', 'mask', 'clippath', 'pattern', 'symbol'].includes(current.localName.toLowerCase())) return false;
      const style = getComputedStyle(current);
      if (style.display === 'none' || style.visibility === 'hidden' || Number(style.opacity) === 0) return false;
      if (current === svg) break;
    }
    return true;
  }
  function pathOf(element) {
    function value(name, fallback = 0) {
      return element[name] && element[name].animVal ? element[name].animVal.value :
        parseFloat(element.getAttribute(name) || String(fallback));
    }
    if (element.localName === 'path') {
      const computed = getComputedStyle(element).d;
      const match = computed && computed.match(/^path\((?:nonzero,\s*|evenodd,\s*)?(["'])(.*)\1\)$/);
      return match ? match[2] : element.getAttribute('d');
    }
    if (element.localName === 'rect') {
      const x = value('x'), y = value('y'), w = value('width'), h = value('height');
      const rx = Math.min(value('rx'), w / 2), ry = Math.min(value('ry'), h / 2);
      if (rx <= 0 || ry <= 0) return `M${x} ${y}H${x + w}V${y + h}H${x}Z`;
      return `M${x + rx} ${y}H${x + w - rx}A${rx} ${ry} 0 0 1 ${x + w} ${y + ry}` +
        `V${y + h - ry}A${rx} ${ry} 0 0 1 ${x + w - rx} ${y + h}H${x + rx}` +
        `A${rx} ${ry} 0 0 1 ${x} ${y + h - ry}V${y + ry}A${rx} ${ry} 0 0 1 ${x + rx} ${y}Z`;
    }
    if (element.localName === 'circle' || element.localName === 'ellipse') {
      const x = value('cx'), y = value('cy'), rx = value(element.localName === 'circle' ? 'r' : 'rx');
      const ry = value(element.localName === 'circle' ? 'r' : 'ry');
      return `M${x - rx} ${y}A${rx} ${ry} 0 1 0 ${x + rx} ${y}A${rx} ${ry} 0 1 0 ${x - rx} ${y}Z`;
    }
    return null;
  }
  function paintOf(element, property) {
    const style = getComputedStyle(element);
    const color = style[property];
    if (color === 'none' || color.includes('url(')) return null;
    const canvas = document.createElementNS('http://www.w3.org/1999/xhtml', 'canvas');
    canvas.width = canvas.height = 1;
    const context = canvas.getContext('2d', { colorSpace: 'srgb' });
    context.fillStyle = color;
    context.fillRect(0, 0, 1, 1);
    const rgba = Array.from(context.getImageData(0, 0, 1, 1).data);
    let alpha = parseFloat(property === 'stroke' ? style.strokeOpacity : style.fillOpacity);
    for (let current = element; current; current = current.parentElement) {
      alpha *= parseFloat(getComputedStyle(current).opacity);
      if (current === svg) break;
    }
    rgba[3] = Math.round(rgba[3] * alpha);
    return rgba;
  }
  function parseDashPair(value) {
    if (typeof value !== 'string') return null;
    const number = '[+-]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][+-]?\\d+)?';
    const match = value.match(new RegExp('^\\s*(' + number + ')(?:px)?(?:\\s*,\\s*|\\s+)(' +
      number + ')(?:px)?\\s*$'));
    if (!match) return null;
    const first = Number(match[1]), second = Number(match[2]);
    if (!Number.isFinite(first) || !Number.isFinite(second) || first < 0 || second < 0) return null;
    return [first, second];
  }
  function parseDashOffset(value) {
    if (typeof value !== 'string') return null;
    if (!value.trim()) return 0;
    const match = value.match(/^\s*([+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)(?:px)?\s*$/);
    if (!match) return null;
    const number = Number(match[1]);
    return Number.isFinite(number) ? number : null;
  }
  function parseClosedFourEdgePolyline(data) {
    if (typeof data !== 'string' || !data.trim()) return null;
    const tokenPattern = /[a-zA-Z]|[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?/g;
    const tokens = data.match(tokenPattern) || [];
    if (!tokens.length || data.replace(tokenPattern, '').replace(/[\s,]/g, '') !== '') return null;
    const numberPattern = /^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/;
    let index = 0;
    function nextNumber() {
      if (index >= tokens.length || !numberPattern.test(tokens[index])) return null;
      const value = Number(tokens[index++]);
      return Number.isFinite(value) ? value : null;
    }
    if (tokens[index++] !== 'M') return null;
    const firstX = nextNumber(), firstY = nextNumber();
    if (firstX === null || firstY === null) return null;
    const points = [{ x: firstX, y: firstY }];
    while (tokens[index] === 'L') {
      index++;
      const x = nextNumber(), y = nextNumber();
      if (x === null || y === null) return null;
      points.push({ x, y });
    }
    if (tokens[index++] !== 'Z' || index !== tokens.length) return null;
    if (points.length === 5) {
      const closing = points.pop();
      if (closing.x !== points[0].x || closing.y !== points[0].y) return null;
    } else if (points.length !== 4) return null;
    const edges = [];
    let length = 0;
    for (let vertex = 0; vertex < 4; vertex++) {
      const current = points[vertex], next = points[(vertex + 1) % 4];
      const edgeLength = Math.hypot(next.x - current.x, next.y - current.y);
      if (!Number.isFinite(edgeLength) || edgeLength <= 0) return null;
      edges.push(edgeLength);
      length += edgeLength;
    }
    if (!Number.isFinite(length) || length <= 0) return null;
    return { points, edges, length };
  }
  function directElementChildren(element) {
    const raw = element.children !== undefined ? element.children : element.childNodes;
    const result = [];
    if (!raw) return result;
    for (let index = 0; index < raw.length; index++) {
      const child = raw[index];
      if (child && typeof child.localName === 'string') result.push(child);
    }
    return result;
  }
  function elementAttributeNames(element) {
    if (!element) return null;
    if (typeof element.getAttributeNames === 'function') {
      const names = element.getAttributeNames();
      return Array.isArray(names) ? names : Array.from(names);
    }
    const attributes = element.attributes;
    if (!attributes || typeof attributes !== 'object') return null;
    if (typeof attributes.length === 'number') {
      const names = [];
      for (let index = 0; index < attributes.length; index++) {
        const attribute = attributes[index];
        if (!attribute || typeof attribute.name !== 'string') return null;
        names.push(attribute.name);
      }
      return names;
    }
    return Object.keys(attributes);
  }
  function hasValidCloseSet(element, durSeconds) {
    if (!element || element.localName !== 'set') return false;
    const allowed = ['attributeName', 'to', 'begin', 'dur', 'fill'];
    const names = elementAttributeNames(element);
    if (!names || names.length !== allowed.length) return false;
    for (let index = 0; index < names.length; index++) {
      if (!allowed.includes(names[index])) return false;
    }
    if (element.getAttribute('attributeName') !== 'stroke-dasharray' ||
        element.getAttribute('to') !== '0 0' || element.getAttribute('dur') !== 'indefinite' ||
        element.getAttribute('fill') !== 'freeze') return false;
    const begin = element.getAttribute('begin');
    const secondsPattern = /^\d+(?:\.\d+)?s$/;
    if (typeof begin !== 'string' || !secondsPattern.test(begin)) return false;
    const beginSeconds = Number(begin.slice(0, -1));
    if (!Number.isFinite(beginSeconds) || beginSeconds <= 0) return false;
    return beginSeconds <= durSeconds;
  }
  function hasNativeRevealSmil(element) {
    const numberPattern = /^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/;
    const secondsPattern = /^\d+(?:\.\d+)?s$/;
    if (element.localName !== 'path') return false;
    const pathLengthValue = element.getAttribute('pathLength');
    if (typeof pathLengthValue !== 'string') return false;
    const pathLengthText = pathLengthValue.trim();
    if (!numberPattern.test(pathLengthText)) return false;
    const pathLength = Number(pathLengthText);
    if (!Number.isFinite(pathLength) || pathLength <= 0) return false;
    const children = directElementChildren(element);
    if (children.length < 1 || children.length > 2 || children[0].localName !== 'animate') return false;
    const animate = children[0];
    function attribute(name) { return animate.getAttribute(name); }
    if (attribute('attributeName') !== 'stroke-dasharray' || attribute('begin') !== '0s' ||
        attribute('calcMode') !== 'linear' || attribute('fill') !== 'freeze') return false;
    const dur = attribute('dur');
    if (typeof dur !== 'string' || !secondsPattern.test(dur)) return false;
    const durSeconds = Number(dur.slice(0, -1));
    if (!Number.isFinite(durSeconds) || !(durSeconds > 0)) return false;
    const values = attribute('values');
    if (typeof values !== 'string') return false;
    const pairTexts = values.split(';');
    if (pairTexts.length !== 2 && pairTexts.length !== 3) return false;
    const pairs = [];
    for (let index = 0; index < pairTexts.length; index++) {
      const parts = pairTexts[index].trim().split(/\s+/);
      if (parts.length !== 2 || !numberPattern.test(parts[0]) || !numberPattern.test(parts[1])) return false;
      const on = Number(parts[0]), off = Number(parts[1]);
      if (!Number.isFinite(on) || !Number.isFinite(off) || on < 0 || off < 0) return false;
      pairs.push([on, off]);
    }
    const first = pairs[0], last = pairs[pairs.length - 1];
    if (first[0] !== 0 || first[1] !== 1 || last[0] !== 1 || last[1] !== 1) return false;
    if (pairs.length === 3 && (pairs[1][0] !== 1 || pairs[1][1] !== 1)) return false;
    const keyTimes = attribute('keyTimes');
    if (typeof keyTimes !== 'string') return false;
    const keyParts = keyTimes.split(';');
    if (keyParts.length !== pairs.length) return false;
    let previous = -Infinity;
    for (let index = 0; index < keyParts.length; index++) {
      const text = keyParts[index].trim();
      if (!numberPattern.test(text)) return false;
      const key = Number(text);
      if (!Number.isFinite(key) || key < 0 || key > 1 || !(key > previous)) return false;
      if (index === 0 && key !== 0) return false;
      if (index === keyParts.length - 1 && key !== 1) return false;
      previous = key;
    }
    if (children.length === 2 && !hasValidCloseSet(children[1], durSeconds)) return false;
    return true;
  }
  function isAxisAlignedRectangle(outline) {
    if (!outline || !outline.points || outline.points.length !== 4) return false;
    const points = outline.points, xs = [], ys = [];
    for (let index = 0; index < 4; index++) {
      const x = points[index].x, y = points[index].y;
      if (!Number.isFinite(x) || !Number.isFinite(y)) return false;
      if (!xs.includes(x)) xs.push(x);
      if (!ys.includes(y)) ys.push(y);
      for (let previous = 0; previous < index; previous++) {
        if (points[previous].x === x && points[previous].y === y) return false;
      }
    }
    if (xs.length !== 2 || ys.length !== 2) return false;
    let previousHorizontal = null;
    for (let index = 0; index < 4; index++) {
      const current = points[index], next = points[(index + 1) % 4];
      const horizontal = current.y === next.y;
      const vertical = current.x === next.x;
      if (horizontal === vertical) return false;
      if (previousHorizontal !== null && previousHorizontal === horizontal) return false;
      previousHorizontal = horizontal;
    }
    return true;
  }
  function parseSourcePathTopology(data) {
    if (typeof data !== 'string' || !data.trim()) return null;
    const tokenPattern = /[a-zA-Z]|[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?/g;
    const tokens = data.match(tokenPattern) || [];
    if (!tokens.length || data.replace(tokenPattern, '').replace(/[\s,]/g, '') !== '') return null;
    const numberPattern = /^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/;
    let index = 0, contours = 0, currentClosed = false;
    function nextNumber() {
      if (index >= tokens.length || !numberPattern.test(tokens[index])) return null;
      const value = Number(tokens[index++]);
      return Number.isFinite(value) ? value : null;
    }
    function trailingNumbersValid(pair) {
      let count = 0;
      while (index < tokens.length && numberPattern.test(tokens[index])) {
        if (nextNumber() === null) return false;
        count++;
      }
      return pair ? count % 2 === 0 : true;
    }
    while (index < tokens.length) {
      const command = tokens[index++];
      if (!/^[a-zA-Z]$/.test(command)) return null;
      const upper = command.toUpperCase();
      if (upper === 'Z') {
        if (contours === 0 || currentClosed) return null;
        currentClosed = true;
        if (index < tokens.length && !/^[a-zA-Z]$/.test(tokens[index])) return null;
        continue;
      }
      if (upper === 'M') {
        if (currentClosed) return { singleContour: false, closed: false };
        if (nextNumber() === null || nextNumber() === null) return null;
        contours++;
        if (contours > 1) return { singleContour: false, closed: false };
        if (!trailingNumbersValid(true)) return null;
        continue;
      }
      if (upper === 'L' || upper === 'H' || upper === 'V') {
        if (contours !== 1 || currentClosed) return null;
        if (nextNumber() === null) return null;
        if (upper === 'L') {
          if (nextNumber() === null || !trailingNumbersValid(true)) return null;
        } else if (!trailingNumbersValid(false)) return null;
        continue;
      }
      return null;
    }
    if (contours !== 1) return null;
    return { singleContour: true, closed: currentClosed };
  }
  function narrowStrokeShape(element) {
    if (element.localName !== 'path' || !visible(element)) return null;
    const style = getComputedStyle(element);
    if (style.fill !== 'none') return null;
    if (style.strokeLinecap !== 'butt' || style.strokeLinejoin !== 'miter') return null;
    if (Number(style.strokeMiterlimit) !== 4) return null;
    if (Number(style.strokeOpacity) !== 1 || Number(style.fillOpacity) !== 1) return null;
    if (style.vectorEffect !== 'none') return null;
    if (style.markerStart !== 'none' || style.markerMid !== 'none' || style.markerEnd !== 'none') return null;
    const strokeWidth = parseFloat(style.strokeWidth);
    if (!Number.isFinite(strokeWidth) || strokeWidth <= 0) return null;
    const pathLength = element.getAttribute('pathLength');
    if (pathLength !== null && pathLength !== '') {
      if (typeof pathLength !== 'string') return null;
      const text = pathLength.trim();
      const parsed = Number(text);
      if (!/^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/.test(text) ||
          !Number.isFinite(parsed) || parsed <= 0) return null;
    }
    for (let current = element; current; current = current.parentElement) {
      const currentStyle = getComputedStyle(current);
      if (currentStyle.filter !== 'none' || currentStyle.maskImage !== 'none' ||
          currentStyle.clipPath !== 'none' || currentStyle.mixBlendMode !== 'normal') return null;
      if (Number(currentStyle.opacity) !== 1) return null;
      if (current === svg) break;
    }
    const outline = parseClosedFourEdgePolyline(pathOf(element));
    if (!outline || !isAxisAlignedRectangle(outline)) return null;
    if (paintOf(element, 'stroke') === null) return null;
    return { outline, style };
  }
  function narrowDashReconstruction(element) {
    if (element.localName !== 'path' || !visible(element)) return null;
    if (!hasNativeRevealSmil(element)) return null;
    if (getComputedStyle(element).strokeDasharray === 'none') return null;
    const pathLengthValue = element.getAttribute('pathLength');
    if (typeof pathLengthValue !== 'string') return null;
    const pathLength = Number(pathLengthValue.trim());
    if (!Number.isFinite(pathLength) || pathLength <= 0) return null;
    const shape = narrowStrokeShape(element);
    if (!shape) return null;
    const style = shape.style, outline = shape.outline;
    const dashPair = parseDashPair(style.strokeDasharray);
    if (!dashPair) return null;
    const rawOffset = parseDashOffset(style.strokeDashoffset);
    if (rawOffset === null) return null;
    const scale = outline.length / pathLength;
    if (!Number.isFinite(scale) || scale <= 0) return null;
    const on = dashPair[0] * scale, off = dashPair[1] * scale, offset = rawOffset * scale;
    if (!Number.isFinite(on) || !Number.isFinite(off) || !Number.isFinite(offset) ||
        on < 0 || off < 0) return null;
    const period = on + off;
    if (!Number.isFinite(period) || period <= 0) return null;
    const phase = offset % period;
    let visibleLength = 0;
    // phase(s) = (s + offset) mod period; certify only one on-interval prefix from s = 0 or a
    // provably empty on-interval gap over [0, L).
    if (phase < on) {
      if (!(period - phase >= outline.length)) return null;
      const remaining = on - phase;
      if (!(remaining > 0)) return null;
      visibleLength = Math.min(outline.length, remaining);
    } else {
      if (!(period - phase >= outline.length)) return null;
      visibleLength = 0;
    }
    if (!Number.isFinite(visibleLength) || visibleLength < 0 || visibleLength > outline.length) return null;
    let maxCoordinate = 0;
    for (let index = 0; index < outline.points.length; index++) {
      maxCoordinate = Math.max(maxCoordinate, Math.abs(outline.points[index].x),
        Math.abs(outline.points[index].y));
    }
    // Double-precision rounding bound for parsed coordinates, edge lengths, dash phase and prefix interpolation.
    const magnitude = maxCoordinate + outline.length + on + off + Math.abs(offset) + visibleLength;
    const errorBound = 128 * (Number.EPSILON / 2) * magnitude;
    if (!Number.isFinite(errorBound) || errorBound < 0) return null;
    return { points: outline.points, edges: outline.edges, length: outline.length,
      visibleLength, errorBound };
  }
  function visibleDashPrefix(outline, visibleLength) {
    if (visibleLength >= outline.length) {
      return [outline.points[0], outline.points[1], outline.points[2], outline.points[3],
        outline.points[0]];
    }
    const points = [outline.points[0]];
    let consumed = 0;
    for (let edge = 0; edge < 4; edge++) {
      const edgeLength = outline.edges[edge];
      const start = outline.points[edge], end = outline.points[(edge + 1) % 4];
      if (consumed + edgeLength < visibleLength) {
        points.push(end);
        consumed += edgeLength;
        continue;
      }
      const fraction = (visibleLength - consumed) / edgeLength;
      if (fraction >= 1) points.push(end);
      else if (fraction > 0) points.push({ x: start.x + (end.x - start.x) * fraction,
        y: start.y + (end.y - start.y) * fraction });
      break;
    }
    return points;
  }
  function pathDataFromPoints(points) {
    let data = '';
    for (let index = 0; index < points.length; index++) {
      const point = points[index];
      if (!Number.isFinite(point.x) || !Number.isFinite(point.y)) return null;
      data += (index === 0 ? 'M' : 'L') + point.x + ' ' + point.y;
    }
    return data;
  }
  const narrowLeaves = new Map();
  const leaves = Array.from(svg.querySelectorAll('path,rect,circle,ellipse,line,polyline,polygon,text,image,use,foreignObject'))
    .filter(function visibleLeaf(element) {
      if (!visible(element)) return false;
      const narrow = narrowDashReconstruction(element);
      if (!narrow) return true;
      if (narrow.visibleLength <= 0) return false;
      narrowLeaves.set(element, narrow);
      return true;
    });
  const byId = new Map(), covered = new Set(), witnesses = [], errors = [], sourceOrder = [];
  let dependentPaint = options.source.draws.some(function dependent(draw) { return draw.dependentPaint; });
  for (const leaf of leaves) {
    const identity = leaf.getAttribute('data-pagx-draw-id');
    if (!identity) { errors.push('visible SVG leaf has no actual source draw identity'); continue; }
    if (byId.has(identity)) errors.push('duplicate emitted source draw identity');
    byId.set(identity, leaf);
    for (let current = leaf; current && current !== svg; current = current.parentElement) {
      const style = getComputedStyle(current);
      if (style.filter !== 'none' || style.maskImage !== 'none' || style.clipPath !== 'none' ||
          style.mixBlendMode !== 'normal') dependentPaint = true;
    }
  }
  for (const draw of options.source.draws) {
    let element = byId.get(draw.id), glyphIndex = 0;
    // A whitespace glyph paints no outline and a fidelity export emits no element for it. Mapping
    // it onto the run's first glyph would compare an empty contour against that glyph's outline.
    if (!element && draw.kind === 'glyph' && draw.pathData === '' && draw.inkPathData === '' &&
        !options.nativeText) {
      witnesses.push({ id: draw.id, kind: 'glyph', certificate: { passed: true, bound: 0,
        method: 'empty-glyph' }, paintError: 0, strokeError: null, passed: true });
      continue;
    }
    if (!element && draw.kind === 'glyph') { element = byId.get(draw.runId); glyphIndex = draw.runIndex; }
    if (!element) { errors.push(`missing actual source draw ${draw.id}`); continue; }
    if (!covered.has(element)) sourceOrder.push(element);
    covered.add(element);
    const style = getComputedStyle(element);
    const actualFill = paintOf(element, 'fill'), actualStroke = paintOf(element, 'stroke');
    let paintError = 0;
    if (!draw.dependentPaint) {
      for (const pair of [[draw.fillRGBA, actualFill], [draw.strokeRGBA, actualStroke]]) {
        if ((pair[0] === null) !== (pair[1] === null)) paintError = Infinity;
        else if (pair[0]) for (let channel = 0; channel < 4; channel++) {
          paintError = Math.max(paintError, Math.abs(pair[0][channel] - pair[1][channel]));
        }
      }
    }
    let actualPath = pathOf(element);
    const narrow = narrowLeaves.get(element) || null;
    let closureError = null;
    if (element.localName === 'path' && draw.pathData) {
      const sourceTopology = parseSourcePathTopology(draw.pathData);
      if (sourceTopology && sourceTopology.singleContour) {
        if (narrow) {
          // Full on-interval coverage paints the closed outline as a solid contour.
          const coversOutline = narrow.visibleLength >= narrow.length - narrow.errorBound;
          if (sourceTopology.closed && !coversOutline) {
            closureError = 'source path is closed while the computed dash pattern still paints a dashed contour';
          }
        } else if (hasNativeRevealSmil(element)) {
          const runnerShape = narrowStrokeShape(element);
          if (runnerShape) {
            const computedDashPair = parseDashPair(style.strokeDasharray);
            const solidDash = style.strokeDasharray === 'none' ||
              (computedDashPair !== null && computedDashPair[0] === 0 && computedDashPair[1] === 0);
            if (solidDash) {
              if (!sourceTopology.closed) {
                closureError = 'source path is open while the DOM paints a closed non-dashed narrow contour';
              }
            } else {
              closureError = 'source path cannot be certified while the narrow runner dash pattern is not a provable single prefix';
            }
          }
        }
      }
    }
    if (narrow && actualPath !== null) {
      const prefix = pathDataFromPoints(visibleDashPrefix(narrow, narrow.visibleLength));
      if (prefix === null) closureError = closureError || 'reconstructed dash prefix is not finite';
      else actualPath = prefix;
    }
    if (draw.kind === 'raster' && element.localName === 'image') {
      const x = element.x.animVal.value, y = element.y.animVal.value;
      const width = element.width.animVal.value, height = element.height.animVal.value;
      actualPath = `M${x} ${y}H${x + width}V${y + height}H${x}Z`;
    }
    const m = rootInverse.multiply(element.getScreenCTM());
    let actualMatrix = [m.a, m.b, m.c, m.d, m.e, m.f], certificate = null;
    let nativeTextGlyph = false, nativeTextIdentity = true, nativeTextPlacementError = 0;
    if (draw.kind === 'glyph' && element.localName === 'text') {
      const candidate = options.glyphCandidates.find(function sameIdentity(item) {
        return item.id === element.getAttribute('data-pagx-draw-id');
      });
      const glyph = candidate && candidate.glyphs[glyphIndex];
      if (!glyph) { errors.push(`missing fixed-font glyph ${draw.id}`); continue; }
      if (byId.has(draw.id) && candidate.glyphs.length > 1 && draw.runIndex > 0) glyphIndex = draw.runIndex;
      const selected = candidate.glyphs[glyphIndex];
      actualPath = selected.pathData;
      actualMatrix = selected.matrix;
      if (element.getNumberOfChars() !== candidate.glyphs.length) {
        errors.push('serialized text character count differs from resolved fixed-font glyphs');
      }
      if (options.nativeText) {
        // Native text is shaped and grid-fit by the browser, so its outline is not expected to
        // match the source's hinting pixel for pixel. The font file, glyph identity, placement and
        // the raster contract already pin the run; the outline certificate would only measure the
        // cross-engine hinting grid.
        nativeTextGlyph = true;
        if (selected.glyphId !== draw.glyphId) {
          nativeTextIdentity = false;
          errors.push(`native text glyph ${draw.id} differs from the pinned source glyph`);
        }
        const span = Math.max(1, Math.hypot(selected.matrix[0], selected.matrix[1],
          selected.matrix[2], selected.matrix[3]));
        nativeTextPlacementError = Math.hypot(selected.matrix[4] - draw.matrix[4],
          selected.matrix[5] - draw.matrix[5]);
        if (nativeTextPlacementError > options.maxEdgeDistance) {
          nativeTextIdentity = false;
          errors.push(`native text placement differs from the source run at ${draw.id}`);
        }
        for (let component = 0; component < 4; component++) {
          if (Math.abs(selected.matrix[component] - draw.matrix[component]) > 1e-3 * span) {
            nativeTextIdentity = false;
            errors.push(`native text scale or rotation differs from the source run at ${draw.id}`);
            break;
          }
        }
        if (Math.abs(candidate.fontSize - draw.fontSize) > 1e-3) {
          nativeTextIdentity = false;
          errors.push(`native text font size differs from the source run at ${draw.id}`);
        }
      }
    }
    if (nativeTextGlyph) {
      certificate = { passed: nativeTextIdentity, bound: nativeTextIdentity ? nativeTextPlacementError : null,
        method: 'native-text-grid-fit' };
    } else if (actualPath !== null && draw.pathData) {
      const narrowError = narrow ? narrow.errorBound *
        Math.max(1, Math.hypot(actualMatrix[0], actualMatrix[1], actualMatrix[2], actualMatrix[3])) : 0;
      certificate = globalThis.svgGateCertifySegmentContours(
        globalThis.svgGateFlattenContour(actualPath, actualMatrix),
        globalThis.svgGateFlattenContour(draw.pathData, draw.matrix), options.maxEdgeDistance,
        narrowError, draw.pathErrorBound);
    } else if (draw.pathData === '' && actualPath === '') {
      certificate = { passed: true, bound: 0, method: 'empty-glyph' };
    }
    if (closureError !== null) {
      certificate = { passed: false, bound: null, reason: closureError };
    }
    const strokeWidth = style.stroke === 'none' ? null : parseFloat(style.strokeWidth);
    const strokeError = draw.strokeWidth === null ? (strokeWidth === null ? 0 : Infinity) :
      (strokeWidth === null ? Infinity : Math.abs(draw.strokeWidth - strokeWidth));
    const matrixScale = Math.hypot(actualMatrix[0], actualMatrix[1], actualMatrix[2], actualMatrix[3]);
    const paintedBound = certificate && Number.isFinite(certificate.bound) ?
      certificate.bound + strokeError * matrixScale / 2 : Infinity;
    const passed = certificate && certificate.passed && paintedBound <= options.maxEdgeDistance &&
      paintError <= options.maxChannelDelta && style.fillRule === draw.fillRule;
    if (certificate && Number.isFinite(paintedBound)) certificate.bound = paintedBound;
    witnesses.push({ id: draw.id, kind: draw.kind, certificate, paintError: Number.isFinite(paintError) ? paintError : null,
      strokeError: Number.isFinite(strokeError) ? strokeError : null, passed: Boolean(passed) });
    if (!passed) {
      errors.push(`source geometry glyph or paint correspondence failed: ${draw.id}` +
        (closureError !== null ? ` (${closureError})` : ''));
    }
  }
  for (const leaf of leaves) {
    if (covered.has(leaf)) continue;
    const identity = leaf.getAttribute('data-pagx-draw-id');
    if (identity) errors.push(`visible SVG leaf has no actual source draw: ${identity}`);
  }
  if (sourceOrder.length === leaves.length && sourceOrder.some(function outOfOrder(element, index) {
    return element !== leaves[index];
  })) errors.push('serialized draw order differs from the actual source painter order');
  const complete = errors.length === 0 && covered.size === leaves.length &&
    witnesses.length === options.source.draws.length;
  return { sourceOrigin: options.source.origin, sourceComplete: complete,
    complete, dependentPaint, sourceDraws: witnesses, errors,
    sourceEdges: options.sourceEdges, witnesses: [], textWitnesses: [],
    geometryCount: options.source.draws.filter(function shape(draw) { return draw.kind === 'geometry'; }).length,
    textCount: options.source.draws.filter(function glyph(draw) { return draw.kind === 'glyph'; }).length };
}

function inspectSvgGeometry(options) {
  const svg = document.querySelector('svg');
  function paintVisible(element) {
    for (let current = element; current; current = current.parentElement) {
      if (['defs', 'mask', 'clippath', 'pattern', 'symbol'].includes(current.localName.toLowerCase())) return false;
      const style = getComputedStyle(current);
      if (style.display === 'none' || style.visibility === 'hidden' || Number(style.opacity) === 0) return false;
      if (current === svg) break;
    }
    return true;
  }
  function canonicalPath(data) {
    if (!data) return null;
    const tokens = data.match(/[a-zA-Z]|[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?/g);
    return tokens.map(function canonicalToken(token) { return /^[a-zA-Z]$/.test(token) ? token : String(Number(token)); }).join(' ');
  }
  function elementPathData(element) {
    if (element.localName === 'path') return element.getAttribute('d');
    const read = function readAttribute(name, fallback) {
      const value = element.getAttribute(name);
      return value === null ? fallback : parseFloat(value);
    };
    if (element.localName === 'rect') {
      const x = read('x', 0), y = read('y', 0), width = read('width', 0), height = read('height', 0);
      const rx = Math.min(read('rx', 0), width / 2), ry = Math.min(read('ry', 0), height / 2);
      if (rx <= 0 || ry <= 0) return `M${x} ${y}H${x + width}V${y + height}H${x}Z`;
      return `M${x + rx} ${y}H${x + width - rx}A${rx} ${ry} 0 0 1 ${x + width} ${y + ry}` +
        `V${y + height - ry}A${rx} ${ry} 0 0 1 ${x + width - rx} ${y + height}` +
        `H${x + rx}A${rx} ${ry} 0 0 1 ${x} ${y + height - ry}V${y + ry}` +
        `A${rx} ${ry} 0 0 1 ${x + rx} ${y}Z`;
    }
    if (element.localName === 'circle') {
      const r = read('r', 0), cx = read('cx', 0), cy = read('cy', 0);
      return `M${cx - r} ${cy}A${r} ${r} 0 1 0 ${cx + r} ${cy}A${r} ${r} 0 1 0 ${cx - r} ${cy}Z`;
    }
    if (element.localName === 'ellipse') {
      const rx = read('rx', 0), ry = read('ry', 0), cx = read('cx', 0), cy = read('cy', 0);
      return `M${cx - rx} ${cy}A${rx} ${ry} 0 1 0 ${cx + rx} ${cy}A${rx} ${ry} 0 1 0 ${cx - rx} ${cy}Z`;
    }
    return null;
  }
  function transformedBounds(box, matrix) {
    const points = [new DOMPoint(box.x, box.y), new DOMPoint(box.x + box.width, box.y),
      new DOMPoint(box.x, box.y + box.height), new DOMPoint(box.x + box.width, box.y + box.height)];
    let left = Infinity, top = Infinity, right = -Infinity, bottom = -Infinity;
    for (const point of points) {
      const mapped = point.matrixTransform(matrix);
      left = Math.min(left, mapped.x); top = Math.min(top, mapped.y);
      right = Math.max(right, mapped.x); bottom = Math.max(bottom, mapped.y);
    }
    return { x: left, y: top, width: right - left, height: bottom - top };
  }
  function solidPaintRGBA(element, property = 'fill') {
    const style = getComputedStyle(element);
    const value = property === 'stroke' ? style.stroke : style.fill;
    let color = value === 'currentcolor' ? style.color : value;
    if (color === 'none' || color.includes('url(')) return null;
    let colorAlpha = 1;
    const rgb = color.match(/^rgba?\((.*)\)$/i);
    if (rgb) {
      const parts = rgb[1].trim().split(/[\s,/]+/);
      if (parts.length === 4) {
        colorAlpha = parseFloat(parts[3]) / (parts[3].endsWith('%') ? 100 : 1);
      }
      color = `rgb(${parts.slice(0, 3).join(' ')})`;
    } else if (color.includes('/')) {
      const slash = color.lastIndexOf('/');
      const alpha = color.slice(slash + 1, color.lastIndexOf(')')).trim();
      colorAlpha = parseFloat(alpha) / (alpha.endsWith('%') ? 100 : 1);
      color = color.slice(0, slash).trim() + ')';
    }
    const canvas = document.createElementNS('http://www.w3.org/1999/xhtml', 'canvas');
    canvas.width = canvas.height = 1;
    const context = canvas.getContext('2d', { colorSpace: 'srgb' });
    context.fillStyle = color;
    context.fillRect(0, 0, 1, 1);
    const rgba = Array.from(context.getImageData(0, 0, 1, 1).data);
    const opacityValue = property === 'stroke' ? style.strokeOpacity : style.fillOpacity;
    let opacity = colorAlpha * parseFloat(opacityValue) / (opacityValue.endsWith('%') ? 100 : 1);
    for (let current = element; current; current = current.parentElement) {
      const value = getComputedStyle(current).opacity;
      opacity *= parseFloat(value) / (value.endsWith('%') ? 100 : 1);
      if (current === svg) break;
    }
    if (!Number.isFinite(opacity)) throw new Error('non-finite SVG paint opacity');
    rgba[3] = Math.round(rgba[3] * Math.max(0, Math.min(1, opacity)));
    return rgba;
  }
  const geometries = Array.from(svg.querySelectorAll('path,rect,circle,ellipse,line,polyline,polygon')).filter(paintVisible);
  const textElements = Array.from(svg.querySelectorAll('text')).filter(paintVisible);
  const otherPaint = Array.from(svg.querySelectorAll('image,use,foreignObject')).filter(paintVisible);
  let dependentPaint = false;
  for (const element of geometries) {
    const paint = getComputedStyle(element);
    if (paint.fill.includes('url(') || paint.stroke.includes('url(') ||
        [paint.markerStart, paint.markerMid, paint.markerEnd].some(function marker(value) { return value && value !== 'none'; })) {
      dependentPaint = true;
    }
    for (let current = element; current; current = current.parentElement) {
      const style = getComputedStyle(current);
      if ((style.clipPath && style.clipPath !== 'none') || (style.maskImage && style.maskImage !== 'none') ||
          (style.filter && style.filter !== 'none')) dependentPaint = true;
      if (current === svg) break;
    }
  }
  const covered = new Set();
  const witnesses = [];
  const rootInverse = svg.getScreenCTM().inverse();
  for (const witness of options.contours) {
    const matches = svg.querySelectorAll(witness.selector);
    if (matches.length !== 1) throw new Error(`contour selector must match exactly one geometry: ${witness.selector}`);
    const element = matches[0];
    if (!geometries.includes(element) || typeof element.getTotalLength !== 'function') {
      throw new Error(`contour selector is not visible SVG geometry: ${witness.selector}`);
    }
    const local = element.getBBox();
    const matrix = rootInverse.multiply(element.getScreenCTM());
    const actualMatrix = [matrix.a, matrix.b, matrix.c, matrix.d, matrix.e, matrix.f];
    const bounds = transformedBounds(local, matrix);
    const style = getComputedStyle(element);
    const fillRGBA = solidPaintRGBA(element, 'fill');
    const strokeRGBA = solidPaintRGBA(element, 'stroke');
    const strokeWidth = parseFloat(style.strokeWidth);
    const hasStroke = strokeRGBA !== null && Number.isFinite(strokeWidth) && strokeWidth > 0 &&
      Number(style.strokeOpacity) > 0;
    const dashArray = style.strokeDasharray && style.strokeDasharray !== 'none' ?
      style.strokeDasharray : null;
    let paintError = 0;
    if ((fillRGBA === null) !== (witness.paintRGBA === null)) {
      paintError = Infinity;
    } else if (fillRGBA) {
      for (let channel = 0; channel < 4; channel++) paintError = Math.max(paintError,
        Math.abs(fillRGBA[channel] - witness.paintRGBA[channel]));
    }
    let strokeError = 0;
    if (hasStroke) {
      if (witness.strokeRGBA === null || witness.strokeWidth === null) {
        strokeError = Infinity;
      } else {
        for (let channel = 0; channel < 4; channel++) strokeError = Math.max(strokeError,
          Math.abs(strokeRGBA[channel] - witness.strokeRGBA[channel]));
        strokeError = Math.max(strokeError, Math.abs(strokeWidth - witness.strokeWidth));
      }
    } else if (witness.strokeRGBA !== null || witness.strokeWidth !== null) {
      strokeError = Infinity;
    }
    const dashMatches = dashArray === witness.dashArray;
    const fillRuleMatches = style.fillRule === witness.fillRule;
    let positionError = Math.max(Math.abs(bounds.x - witness.bounds.x), Math.abs(bounds.y - witness.bounds.y),
      Math.abs(bounds.x + bounds.width - witness.bounds.x - witness.bounds.width),
      Math.abs(bounds.y + bounds.height - witness.bounds.y - witness.bounds.height));
    let certificate = null;
    if (witness.pathData) {
      const expected = document.createElementNS('http://www.w3.org/2000/svg', 'path');
      expected.setAttribute('d', witness.pathData);
      const actualLength = element.getTotalLength(), expectedLength = expected.getTotalLength();
      const computed = getComputedStyle(element).d;
      const match = computed && computed.match(/^path\((?:nonzero,\s*|evenodd,\s*)?(["'])(.*)\1\)$/);
      const actualPath = match ? match[2] : elementPathData(element);
      const animatedGeometry = svg.querySelector('animate[attributeName="d"],set[attributeName="d"]');
      const sameGeometry = actualPath !== null && (!animatedGeometry || Boolean(match)) &&
        canonicalPath(actualPath) === canonicalPath(witness.pathData);
      const discontinuous = (witness.pathData.match(/[mM]/g) || []).length !== 1 ||
        (actualPath && (actualPath.match(/[mM]/g) || []).length !== 1);
      const actualModel = { arcLength: actualLength, matrix: actualMatrix, sameGeometry,
        localBounds: { x: local.x, y: local.y, width: local.width, height: local.height },
        pointAt: function actualPoint(fraction) { return element.getPointAtLength(fraction * actualLength); } };
      const expectedModel = { arcLength: expectedLength, matrix: witness.matrix,
        pointAt: function expectedPoint(fraction) { return expected.getPointAtLength(fraction * expectedLength); } };
      certificate = discontinuous && !sameGeometry ?
        { passed: false, bound: null, reason: 'changed discontinuous contour needs per-subpath witnesses' } :
        globalThis.svgGateCertifyContour(actualModel, expectedModel, options.maxEdgeDistance);
      if (certificate.passed) covered.add(element);
    }
    let strokePath = null;
    if (hasStroke) {
      const length = element.getTotalLength();
      if (Number.isFinite(length) && length > 0) {
        const count = Math.min(4096, Math.max(2, Math.ceil(length / 2)));
        strokePath = [];
        for (let i = 0; i <= count; i++) {
          const localPoint = element.getPointAtLength(length * i / count);
          strokePath.push({ x: matrix.a * localPoint.x + matrix.c * localPoint.y + matrix.e,
            y: matrix.b * localPoint.x + matrix.d * localPoint.y + matrix.f });
        }
      }
    }
    if (!Number.isFinite(positionError)) positionError = null;
    witnesses.push({ selector: witness.selector, bounds, positionError, certificate,
      paintRGBA: fillRGBA, strokeRGBA, strokeWidth: hasStroke ? strokeWidth : null, dashArray,
      strokePath,
      paintError: Number.isFinite(paintError) ? paintError : null,
      strokeError: Number.isFinite(strokeError) ? strokeError : null, dashMatches, fillRuleMatches,
      passed: positionError !== null && positionError <= witness.positionTolerance &&
        paintError <= options.maxChannelDelta && strokeError <= options.maxChannelDelta &&
        dashMatches && fillRuleMatches && (!certificate || certificate.passed) });
  }
  const textWitnesses = [];
  const coveredText = new Set();
  for (const witness of options.texts) {
    const matches = svg.querySelectorAll(witness.selector);
    if (matches.length !== 1) throw new Error(`text selector must match exactly one element: ${witness.selector}`);
    const element = matches[0];
    if (!textElements.includes(element)) throw new Error(`text selector is not visible SVG text: ${witness.selector}`);
    const local = element.getBBox();
    const matrix = rootInverse.multiply(element.getScreenCTM());
    const bounds = transformedBounds(local, matrix);
    const paintElement = element.querySelector('tspan') || element;
    const paintRGBA = solidPaintRGBA(paintElement, 'fill');
    let paintError = paintRGBA ? 0 : Infinity;
    if (paintRGBA) {
      for (let channel = 0; channel < 4; channel++) paintError = Math.max(paintError,
        Math.abs(paintRGBA[channel] - witness.paintRGBA[channel]));
    }
    const style = getComputedStyle(paintElement);
    const fontSize = parseFloat(style.fontSize);
    const fontFamily = style.fontFamily.split(',')[0].trim().replace(/^["']|["']$/g, '');
    const textMatches = element.textContent.trim() === witness.text;
    const fontMatches = witness.fontFamily === null || fontFamily === witness.fontFamily;
    let positionError = Math.max(Math.abs(bounds.x - witness.bounds.x), Math.abs(bounds.y - witness.bounds.y),
      Math.abs(bounds.x + bounds.width - witness.bounds.x - witness.bounds.width),
      Math.abs(bounds.y + bounds.height - witness.bounds.y - witness.bounds.height));
    if (!Number.isFinite(positionError)) positionError = null;
    const passed = positionError !== null && positionError <= witness.positionTolerance &&
      Math.abs(fontSize - witness.fontSize) <= 1e-3 && textMatches && fontMatches &&
      paintError <= options.maxChannelDelta;
    if (passed) coveredText.add(element);
    textWitnesses.push({ selector: witness.selector, bounds, positionError, fontSize, fontFamily,
      textMatches, fontMatches, paintRGBA, paintError: Number.isFinite(paintError) ? paintError : null,
      passed });
  }
  const textFamilies = textElements.filter(function nativeText(element) { return element.localName === 'text'; })
    .map(function textFamily(element) { return getComputedStyle(element).fontFamily.split(',')[0].trim().replace(/^["']|["']$/g, ''); });
  return { witnesses, textWitnesses, textFamilies, dependentPaint, geometryCount: geometries.length,
    textCount: textElements.length, coveredCount: covered.size, coveredTextCount: coveredText.size,
    complete: (geometries.length + textElements.length > 0) && covered.size === geometries.length &&
      coveredText.size === textElements.length && otherPaint.length === 0 && !dependentPaint };
}

async function rejectExternalResource(route) {
  await route.abort('blockedbyclient');
}

async function resourceFingerprint(resource) {
  if (resource.source.startsWith('data:')) {
    const comma = resource.source.indexOf(',');
    const header = resource.source.slice(5, comma);
    const bytes = header.endsWith(';base64') ? Buffer.from(resource.source.slice(comma + 1), 'base64') :
      Buffer.from(decodeURIComponent(resource.source.slice(comma + 1)));
    return { mime: header.split(';')[0], sha256: hashBytes(bytes), bytes: bytes.length,
      width: resource.width, height: resource.height };
  }
  if (!resource.source.startsWith('file:')) throw new Error('gate resources must be bundled data or local files');
  return { ...await fingerprint(fileURLToPath(resource.source)), width: resource.width, height: resource.height };
}

function compositePixel(data, index) {
  const alpha = data[index + 3] / 255;
  return [Math.round(data[index] * alpha + 255 * (1 - alpha)),
    Math.round(data[index + 1] * alpha + 255 * (1 - alpha)),
    Math.round(data[index + 2] * alpha + 255 * (1 - alpha)), 255];
}

function pixelDeviation(pixel, index = 0) {
  return Math.max(255 - pixel[index], 255 - pixel[index + 1], 255 - pixel[index + 2]);
}

function regionPixels(image, region) {
  if (region.x + region.width > image.width || region.y + region.height > image.height) {
    throw new Error('ROI exceeds the rendered canvas');
  }
  const pixels = new Uint8Array(region.width * region.height * 4);
  for (let y = 0; y < region.height; y++) {
    for (let x = 0; x < region.width; x++) {
      const source = ((y + region.y) * image.width + x + region.x) * 4;
      const target = (y * region.width + x) * 4;
      const alpha = image.data[source + 3] / 255;
      for (let channel = 0; channel < 3; channel++) {
        pixels[target + channel] = Math.round(image.data[source + channel] * alpha + 255 * (1 - alpha));
      }
      pixels[target + 3] = 255;
    }
  }
  return pixels;
}

function coverageAt(coverage, width, height, x, y) {
  return x < 0 || y < 0 || x >= width || y >= height ? 0 : coverage[y * width + x];
}

function crossing(first, second, a, b) {
  const t = (0.5 - first) / (second - first);
  return { x: a.x + t * (b.x - a.x), y: a.y + t * (b.y - a.y) };
}

function contourSegments(coverage, width, height) {
  const segments = [];
  for (let y = -1; y < height; y++) {
    for (let x = -1; x < width; x++) {
      const v0 = coverageAt(coverage, width, height, x, y);
      const v1 = coverageAt(coverage, width, height, x + 1, y);
      const v2 = coverageAt(coverage, width, height, x + 1, y + 1);
      const v3 = coverageAt(coverage, width, height, x, y + 1);
      if ((v0 >= 0.5) === (v1 >= 0.5) && (v0 >= 0.5) === (v2 >= 0.5) &&
          (v0 >= 0.5) === (v3 >= 0.5)) continue;
      const points = [{ x: x + 0.5, y: y + 0.5 }, { x: x + 1.5, y: y + 0.5 },
        { x: x + 1.5, y: y + 1.5 }, { x: x + 0.5, y: y + 1.5 }];
      const values = [v0, v1, v2, v3];
      const hits = [];
      for (let edge = 0; edge < 4; edge++) {
        const next = (edge + 1) % 4;
        if ((values[edge] >= 0.5) !== (values[next] >= 0.5)) {
          hits.push(crossing(values[edge], values[next], points[edge], points[next]));
        }
      }
      if (hits.length === 2) segments.push({ a: hits[0], b: hits[1] });
      else if (hits.length === 4) {
        const center = (values[0] + values[1] + values[2] + values[3]) / 4;
        if ((center >= 0.5) === (values[0] >= 0.5)) {
          segments.push({ a: hits[0], b: hits[1] }, { a: hits[2], b: hits[3] });
        } else segments.push({ a: hits[0], b: hits[3] }, { a: hits[1], b: hits[2] });
      }
    }
  }
  return segments;
}

function segmentIndex(segments) {
  const buckets = new Map();
  let entries = 0;
  for (const segment of segments) {
    const dx = segment.b.x - segment.a.x, dy = segment.b.y - segment.a.y;
    const steps = Math.max(1, Math.ceil(Math.max(Math.abs(dx), Math.abs(dy))));
    if (!Number.isFinite(steps) || steps > 65536) throw new Error('source contour indexing budget exhausted');
    const visited = new Set();
    for (let sample = 0; sample <= steps; sample++) {
      const x = Math.floor(segment.a.x + dx * sample / steps);
      const y = Math.floor(segment.a.y + dy * sample / steps);
      for (let offsetY = -1; offsetY <= 1; offsetY++) {
        for (let offsetX = -1; offsetX <= 1; offsetX++) {
          const key = `${x + offsetX},${y + offsetY}`;
          if (visited.has(key)) continue;
          visited.add(key);
          if (++entries > 8388608) throw new Error('source contour indexing budget exhausted');
          if (!buckets.has(key)) buckets.set(key, []);
          buckets.get(key).push(segment);
        }
      }
    }
  }
  return buckets;
}

function nearbySegments(point, index, radius = 1) {
  const result = new Set();
  const x = Math.floor(point.x), y = Math.floor(point.y);
  for (let dy = -radius; dy <= radius; dy++) {
    for (let dx = -radius; dx <= radius; dx++) {
      for (const segment of index.get(`${x + dx},${y + dy}`) || []) result.add(segment);
    }
  }
  return result;
}

function distanceToSegment(point, segment) {
  const dx = segment.b.x - segment.a.x, dy = segment.b.y - segment.a.y;
  const length = dx * dx + dy * dy;
  const t = length ? Math.max(0, Math.min(1, ((point.x - segment.a.x) * dx + (point.y - segment.a.y) * dy) / length)) : 0;
  return Math.hypot(point.x - segment.a.x - t * dx, point.y - segment.a.y - t * dy);
}

function distanceToContour(point, index, radius = 1) {
  let distance = Infinity;
  for (const segment of nearbySegments(point, index, radius)) distance = Math.min(distance, distanceToSegment(point, segment));
  return distance;
}

/**
 * A filtered draw owns no serialized contour, so the band is centred on its ink outline. The
 * edge list is small (dependent draws only), and the box test keeps each query cheap.
 */
function withinSoftEdgeBand(point, segments, width) {
  for (const segment of segments) {
    if (!Number.isFinite(segment.errorBound) || segment.errorBound < 0) continue;
    if (point.x < Math.min(segment.a.x, segment.b.x) - width ||
        point.x > Math.max(segment.a.x, segment.b.x) + width ||
        point.y < Math.min(segment.a.y, segment.b.y) - width ||
        point.y > Math.max(segment.a.y, segment.b.y) + width) continue;
    if (distanceToSegment(point, segment) + segment.errorBound <= width) return true;
  }
  return false;
}

function withinContourEdgeBand(point, index, width) {
  for (const segment of nearbySegments(point, index, Math.ceil(width) + 1)) {
    if (Number.isFinite(segment.errorBound) && segment.errorBound >= 0 &&
        distanceToSegment(point, segment) + segment.errorBound <= width) return true;
  }
  return false;
}

/** Convex distance bounds cover entire contour segments, not only sampled endpoints. */
function boundSegmentDistance(a, b, index, tolerance, budget, depth = 0) {
  if (--budget.remaining < 0) return Infinity;
  const midpoint = { x: (a.x + b.x) / 2, y: (a.y + b.y) / 2 };
  let upper = Infinity;
  const radius = Math.ceil(tolerance) + 2;
  for (const segment of nearbySegments(midpoint, index, radius)) {
    upper = Math.min(upper, Math.max(distanceToSegment(a, segment), distanceToSegment(b, segment)));
  }
  if (upper <= tolerance) return upper;
  if (distanceToContour(midpoint, index, radius) > tolerance || depth === 16) return Infinity;
  return Math.max(boundSegmentDistance(a, midpoint, index, tolerance, budget, depth + 1),
    boundSegmentDistance(midpoint, b, index, tolerance, budget, depth + 1));
}

function contourDistance(first, second, tolerance) {
  if (!first.length || !second.length) return first.length === second.length ? 0 : Infinity;
  const firstIndex = segmentIndex(first), secondIndex = segmentIndex(second);
  let upper = 0;
  const budget = { remaining: 1048576 };
  for (const segment of first) {
    upper = Math.max(upper, boundSegmentDistance(segment.a, segment.b, secondIndex, tolerance, budget));
    if (!Number.isFinite(upper)) return Infinity;
  }
  for (const segment of second) {
    upper = Math.max(upper, boundSegmentDistance(segment.a, segment.b, firstIndex, tolerance, budget));
    if (!Number.isFinite(upper)) return Infinity;
  }
  return upper;
}

function contourBounds(segments, region) {
  if (!segments.length) return null;
  let left = Infinity, top = Infinity, right = -Infinity, bottom = -Infinity;
  for (const segment of segments) {
    for (const point of [segment.a, segment.b]) {
      left = Math.min(left, point.x); top = Math.min(top, point.y);
      right = Math.max(right, point.x); bottom = Math.max(bottom, point.y);
    }
  }
  return { x: left + region.x, y: top + region.y, width: right - left, height: bottom - top };
}

function compareRegion(reference, actual, region, thresholds, category = 'geometry', allowEdgeBand = false,
                       sourceEdges = [], softEdgePx = 0, captureBandMask = false) {
  const first = regionPixels(reference, region), second = regionPixels(actual, region);
  let contrast = region.contourColor ? pixelDeviation(region.contourColor) : 0;
  if (!region.contourColor) {
    for (let index = 0; index < first.length; index += 4) contrast = Math.max(contrast, pixelDeviation(first, index));
  }
  const count = first.length / 4;
  const firstCoverage = new Float64Array(count), secondCoverage = new Float64Array(count);
  let firstArea = 0, secondArea = 0, firstNonempty = false, secondNonempty = false;
  for (let index = 0; index < count; index++) {
    const a = pixelDeviation(first, index * 4), b = pixelDeviation(second, index * 4);
    firstNonempty = firstNonempty || a > 0;
    secondNonempty = secondNonempty || b > 0;
    const ca = contrast ? Math.min(1, a / contrast) : 0;
    const cb = contrast ? Math.min(1, b / contrast) : 0;
    firstCoverage[index] = ca; secondCoverage[index] = cb;
    firstArea += ca; secondArea += cb;
  }
  const firstContour = category === 'raster' ? [] : contourSegments(firstCoverage, region.width, region.height);
  const secondContour = category === 'raster' ? [] : contourSegments(secondCoverage, region.width, region.height);
  const edgeDistance = contourDistance(firstContour, secondContour, thresholds.maxEdgeDistance);
  // Raster comparisons derive no contour from the screenshot, so a declared soft edge band is the
  // only allowance around a filtered draw's ink outline; certification still governs other classes.
  const softBand = category === 'raster' && softEdgePx > 0;
  const contour = softBand ? null : segmentIndex(sourceEdges);
  const edgeBandWidth = thresholds.maxEdgeDistance + (softBand ? softEdgePx : aaBandPx);
  const bandMask = captureBandMask ? new Uint8Array(count) : null;
  let maxChannelDeltaOutsideBand = 0, pixelsInBand = 0;
  for (let index = 0; index < count; index++) {
    const point = { x: index % region.width + region.x + 0.5,
      y: Math.floor(index / region.width) + region.y + 0.5 };
    let inBand = false;
    if (softBand) {
      inBand = withinSoftEdgeBand(point, sourceEdges, edgeBandWidth);
    } else if (allowEdgeBand && category !== 'raster') {
      inBand = withinContourEdgeBand(point, contour, edgeBandWidth);
    }
    if (inBand) {
      pixelsInBand++;
      if (bandMask) bandMask[index] = 1;
    } else {
      for (let channel = 0; channel < 4; channel++) {
        maxChannelDeltaOutsideBand = Math.max(maxChannelDeltaOutsideBand,
          Math.abs(first[index * 4 + channel] - second[index * 4 + channel]));
      }
    }
  }
  let perimeter = 0;
  for (const segment of sourceEdges) perimeter += Math.hypot(segment.a.x - segment.b.x, segment.a.y - segment.b.y);
  const areaDelta = Math.abs(firstArea - secondArea);
  const areaTolerance = perimeter * thresholds.maxEdgeDistance + Math.PI * thresholds.maxEdgeDistance ** 2;
  const passed = maxChannelDeltaOutsideBand <= thresholds.maxChannelDelta &&
    (!allowEdgeBand || (sourceEdges.length > 0 && areaDelta <= areaTolerance));
  const result = { region, passed, rasterEdgeDistance: Number.isFinite(edgeDistance) ? edgeDistance : null,
    rasterContourBounded: Number.isFinite(edgeDistance), allowEdgeBand, softEdgePx: softBand ? softEdgePx : 0,
    pixelsInBand, edgeBandWidth, sourceEdgeCount: sourceEdges.length,
    maxChannelDeltaOutsideBand, areaDelta, areaTolerance, referenceArea: firstArea, browserArea: secondArea,
    referenceBounds: contourBounds(firstContour, region), browserBounds: contourBounds(secondContour, region),
    referenceNonempty: firstNonempty, browserNonempty: secondNonempty };
  // The mask is canvas-sized, so keep it out of JSON result artifacts while compareImages can use it.
  if (bandMask) Object.defineProperty(result, 'bandMask', { value: bandMask, enumerable: false });
  return result;
}

/**
 * Global perceptual metrics over the pixels the certified 1px ink edge band does not cover.
 *
 * The shared tools/html-snapshot/eval/compare.js SSIM is a single window over the whole canvas, so
 * the band-outside form keeps that same global window and only restricts its population: band
 * pixels contribute to neither the sums nor the count (they are not neutralized into perfect
 * matches, which would let the band inflate the reference variance). Every band-outside pixel is
 * included, so any difference outside the band still moves meanRgbDelta and SSIM; when the channel
 * contract held at 0 they are exactly 0 and 1. Alpha is flattened over white and luma uses BT.709,
 * matching pixelMetrics.
 */
function bandOutsidePixelMetrics(reference, actual, bandMask) {
  if (reference.width !== actual.width || reference.height !== actual.height) {
    throw new Error('browser and oracle canvas dimensions differ');
  }
  const count = reference.width * reference.height;
  if (!bandMask || bandMask.length !== count) throw new Error('band mask must cover the rendered canvas');
  const lumaA = new Float32Array(count), lumaB = new Float32Array(count);
  let pixelsOutsideBand = 0, rgbDeltaTotal = 0, sumA = 0, sumB = 0;
  for (let index = 0; index < count; index++) {
    if (bandMask[index]) continue;
    const base = index * 4;
    const alphaA = reference.data[base + 3] / 255, alphaB = actual.data[base + 3] / 255;
    const ar = Math.round(reference.data[base] * alphaA + 255 * (1 - alphaA));
    const ag = Math.round(reference.data[base + 1] * alphaA + 255 * (1 - alphaA));
    const ab = Math.round(reference.data[base + 2] * alphaA + 255 * (1 - alphaA));
    const br = Math.round(actual.data[base] * alphaB + 255 * (1 - alphaB));
    const bg = Math.round(actual.data[base + 1] * alphaB + 255 * (1 - alphaB));
    const bb = Math.round(actual.data[base + 2] * alphaB + 255 * (1 - alphaB));
    rgbDeltaTotal += (Math.abs(ar - br) + Math.abs(ag - bg) + Math.abs(ab - bb)) / 3;
    const a = 0.2126 * ar + 0.7152 * ag + 0.0722 * ab;
    const b = 0.2126 * br + 0.7152 * bg + 0.0722 * bb;
    lumaA[pixelsOutsideBand] = a;
    lumaB[pixelsOutsideBand] = b;
    sumA += a;
    sumB += b;
    pixelsOutsideBand++;
  }
  if (!pixelsOutsideBand) return null;
  const muA = sumA / pixelsOutsideBand, muB = sumB / pixelsOutsideBand;
  let varA = 0, varB = 0, covAB = 0;
  for (let index = 0; index < pixelsOutsideBand; index++) {
    const dA = lumaA[index] - muA, dB = lumaB[index] - muB;
    varA += dA * dA;
    varB += dB * dB;
    covAB += dA * dB;
  }
  varA /= pixelsOutsideBand;
  varB /= pixelsOutsideBand;
  covAB /= pixelsOutsideBand;
  const c1 = (0.01 * 255) * (0.01 * 255);
  const c2 = (0.03 * 255) * (0.03 * 255);
  const num = (2 * muA * muB + c1) * (2 * covAB + c2);
  const den = (muA * muA + muB * muB + c1) * (varA + varB + c2);
  return { pixelsOutsideBand, meanRgbDelta: rgbDeltaTotal / pixelsOutsideBand,
    ssim: den === 0 ? 1 : num / den };
}

function compareImages(reference, actual, item,
                       geometry = { complete: false, witnesses: [], textWitnesses: [] },
                       witnessSpec = null) {
  if (reference.width !== actual.width || reference.height !== actual.height) throw new Error('browser and oracle canvas dimensions differ');
  const expectedContours = witnessSpec ? witnessSpec.contours : item.contours;
  const expectedTexts = witnessSpec ? witnessSpec.texts : item.texts;
  const scale = item.canvas.scale;
  for (const key of ['width', 'height']) {
    if (item.canvas[key] !== undefined && reference[key] !== Math.ceil(item.canvas[key] * scale)) {
      throw new Error(`canvas.${key} differs from metadata`);
    }
  }
  if (geometry.witnesses.length !== expectedContours.length) throw new Error('missing direct SVG geometry witnesses');
  if (geometry.textWitnesses.length !== expectedTexts.length) throw new Error('missing direct SVG text witnesses');
  const sourceDraws = geometry.sourceDraws || [];
  const correspondenceValid = sourceDraws.every(function sourceCertificateValid(value) {
    return value.passed && value.certificate && value.certificate.passed === true &&
      Number.isFinite(value.certificate.bound) && value.certificate.bound >= 0 &&
      value.certificate.bound <= item.thresholds.maxEdgeDistance;
  });
  const independent = geometry.sourceOrigin === sourceWitnessOrigin && geometry.sourceComplete === true &&
    correspondenceValid && (item.expectedEmpty || sourceDraws.length > 0);
  const certified = independent && geometry.complete && !geometry.dependentPaint && sourceDraws.length > 0;
  const thresholds = { ...item.thresholds, maxEdgeDistance: item.thresholds.maxEdgeDistance * scale };
  const whole = { x: 0, y: 0, width: reference.width, height: reference.height };
  const pixelRegions = item.roi.map(function scaledRegion(region) {
    const x = Math.floor(region.x * scale), y = Math.floor(region.y * scale);
    return { x, y, width: Math.ceil((region.x + region.width) * scale) - x,
      height: Math.ceil((region.y + region.height) * scale) - y, contourColor: region.contourColor };
  });
  const sourceEdges = (geometry.sourceEdges || []).map(function scaleSourceEdge(segment) {
    return { a: { x: segment.a.x * scale, y: segment.a.y * scale },
      b: { x: segment.b.x * scale, y: segment.b.y * scale }, errorBound: segment.errorBound * scale };
  });
  const softEdgePx = item.category === 'raster' ? (item.softEdgePx || 0) * scale : 0;
  const regions = [whole, ...pixelRegions].map(function compareRoi(region, index) {
    return compareRegion(reference, actual, region, thresholds, item.category, certified, sourceEdges,
      softEdgePx, index === 0);
  });
  // The certified band-outside contract only speaks for pixels outside the band. When it holds, the
  // global perceptual metrics are measured on that same population; otherwise the full frame stays
  // authoritative, so an uncertified or band-outside-violating case cannot be rescued by the band.
  const bandOutsideMetrics = certified && regions[0].pixelsInBand > 0 &&
    regions.every(function bandChecked(region) {
      return region.maxChannelDeltaOutsideBand <= thresholds.maxChannelDelta;
    }) ? bandOutsidePixelMetrics(reference, actual, regions[0].bandMask) : null;
  let passed = regions.every(function passedRegion(region) { return region.passed; }) &&
    (item.expectedEmpty || independent);
  if (regions[0].referenceNonempty === item.expectedEmpty || regions[0].browserNonempty === item.expectedEmpty) passed = false;
  const colorResults = item.colors.map(function compareExpectedColor(sample) {
    const x = Math.floor((sample.x + 0.5) * scale), y = Math.floor((sample.y + 0.5) * scale);
    if (x >= reference.width || y >= reference.height) throw new Error('expected color sample is outside canvas');
    const index = (y * reference.width + x) * 4;
    const expected = compositePixel(sample.rgba, 0);
    const a = compositePixel(reference.data, index), b = compositePixel(actual.data, index);
    let delta = 0;
    for (let channel = 0; channel < 4; channel++) delta = Math.max(delta, Math.abs(a[channel] - expected[channel]), Math.abs(b[channel] - expected[channel]));
    return { ...sample, reference: a, browser: b, maxChannelDelta: delta, passed: delta <= item.thresholds.maxChannelDelta };
  });
  const contourResults = expectedContours.map(function compareExpectedContour(sample, index) {
    const measured = regions[item.roi.length ? sample.roi + 1 : 0];
    const witness = geometry.witnesses[index];
    const areaDelta = sample.area === null ? null : Math.max(
      Math.abs(measured.referenceArea / (scale * scale) - sample.area),
      Math.abs(measured.browserArea / (scale * scale) - sample.area));
    return { ...sample, witness, areaDelta, passed: witness.passed &&
      (areaDelta === null || areaDelta <= measured.areaTolerance / (scale * scale)) };
  });
  const textResults = expectedTexts.map(function compareExpectedText(sample, index) {
    const witness = geometry.textWitnesses[index];
    return { ...sample, witness, passed: Boolean(witness && witness.passed) };
  });
  passed = passed && colorResults.every(function passedColor(value) { return value.passed; }) &&
    contourResults.every(function passedContour(value) { return value.passed; }) &&
    textResults.every(function passedText(value) { return value.passed; });
  return { passed, geometryBoundCertified: Boolean(certified),
    independentSourceComplete: independent,
    pixelPolicy: certified ? 'certified-edge-band' : 'strict-channel-delta',
    pixelMetricsScope: bandOutsideMetrics ? 'certified-band-outside' : 'full-frame',
    bandOutsideMetrics,
    failureReason: !item.expectedEmpty && !independent ?
      'nonempty cases require complete actual source frame correspondence' :
      (regions.some(function rejected(region) { return !region.passed; }) ?
        'source edge band or band-outside 1/255 channel contract failed' : null),
    regions, colors: colorResults, contours: contourResults, texts: textResults };
}

/**
 * Selects the metrics the gate judges: pixelDiff always stays on the full frame, while
 * meanRgbDelta/SSIM are replaced by the certified band-outside values only when compareImages
 * certified the source geometry and the band-outside channel contract held. The full-frame values
 * stay in the result for diagnosis.
 */
function effectivePixelMetrics(metrics, checks) {
  const band = checks && checks.bandOutsideMetrics;
  if (!band) return { ...metrics, scope: 'full-frame' };
  return { ...metrics, meanRgbDelta: band.meanRgbDelta, ssim: band.ssim,
    scope: 'certified-band-outside', pixelsOutsideBand: band.pixelsOutsideBand,
    fullFrame: { meanRgbDelta: metrics.meanRgbDelta, ssim: metrics.ssim } };
}

function gitRepoReport(directory, runGit) {
  const git = runGit || function defaultGit(args) {
    return execFileSync('git', ['-C', directory].concat(args), {
      encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] });
  };
  try {
    const top = String(git(['rev-parse', '--show-toplevel']) || '').trim();
    if (!top) return { sha: null, dirty: null };
    if (fs.realpathSync(directory) !== fs.realpathSync(top)) return { sha: null, dirty: null };
    const sha = String(git(['rev-parse', '--verify', 'HEAD^{commit}']) || '').trim();
    if (!/^[0-9a-f]{40,64}$/i.test(sha)) return { sha: null, dirty: null };
    const dirty = String(git(['status', '--porcelain']) || '').trim() !== '';
    return { sha, dirty };
  } catch (error) {
    return { sha: null, dirty: null };
  }
}

function unknownTgfxSourceMetadata(reason) {
  return { source: 'unknown', sha: null, dirty: null, archive: null, include: null,
    directory: null, runtimeWorkspace: false,
    provenance: reason || 'unknown; no explicit build source metadata was provided' };
}

async function tgfxSourceMetadata(environment, options = {}) {
  const env = environment || {};
  const fingerprintFile = options.fingerprint || fingerprint;
  const gitReport = options.gitReport || gitRepoReport;
  if (env.SVG_GATE_TGFX_SOURCE === 'prebuilt') {
    const libPath = env.SVG_GATE_TGFX_LIB, includePath = env.SVG_GATE_TGFX_INCLUDE;
    if (typeof libPath !== 'string' || !libPath || typeof includePath !== 'string' || !includePath) {
      return unknownTgfxSourceMetadata('unknown; prebuilt source metadata was incomplete');
    }
    try {
      const archive = await fingerprintFile(libPath);
      return { source: 'prebuilt', sha: null, dirty: null, archive, include: includePath,
        directory: null, runtimeWorkspace: false,
        provenance: 'external prebuilt archive fingerprint; not a signature or binary provenance proof' };
    } catch (error) {
      return unknownTgfxSourceMetadata('unknown; external prebuilt archive could not be fingerprinted');
    }
  }
  if (env.SVG_GATE_TGFX_SOURCE === 'source') {
    const directory = env.SVG_GATE_TGFX_DIR;
    if (typeof directory !== 'string' || !directory) {
      return unknownTgfxSourceMetadata('unknown; source workspace metadata was incomplete');
    }
    const identity = gitReport(directory);
    return { source: 'source',
      sha: identity && typeof identity.sha === 'string' ? identity.sha : null,
      dirty: identity && typeof identity.dirty === 'boolean' ? identity.dirty : null,
      archive: null, include: null, directory, runtimeWorkspace: true,
      provenance: 'runtime workspace metadata; not a signature or binary provenance proof' };
  }
  return unknownTgfxSourceMetadata();
}

async function runCase(args, item, time, browser, environment) {
  const suffix = time === null ? 'static' : `t${String(time).replace(/[^a-zA-Z0-9_-]/g, '_')}`;
  const stem = `${item.id}-${item.mode}-${item.rootSelection}-${suffix}`;
  const svgPath = path.join(args.outDir, `${stem}.svg`);
  const shotPath = path.join(args.outDir, `${stem}.browser.png`);
  const refPath = path.join(args.outDir, `${stem}.pagx.png`);
  const diffPath = path.join(args.outDir, `${stem}.diff.png`);
  const resultPath = path.join(args.outDir, `${stem}.result.json`);
  const witnessPath = path.join(args.outDir, `${stem}.source.json`);
  const commands = buildCommands(item, time, svgPath, refPath, witnessPath);
  runPagx(args, commands.exportArgs);
  // Witnesses pinned to specific sample times are only compared there; other samples still run the
  // full raster comparison and record that no direct witness was applied.
  const witnessActive = !item.witnessTimes || item.witnessTimes.some(function witnessTime(value) {
    return Math.abs(value - time) <= 1e-9;
  });
  const expectedContours = witnessActive ? item.contours : [];
  const expectedTexts = witnessActive ? item.texts : [];
  const page = await browser.newPage({ viewport: { width: 1400, height: 900 }, deviceScaleFactor: 1, colorScheme: 'light' });
  page.setDefaultTimeout(args.timeoutMs);
  let state;
  let source = null;
  let referenceMetadata = null;
  let effectiveUs = null;
  let svgCurrentTime = null;
  try {
    await page.route(/^https?:\/\//, rejectExternalResource);
    await page.addInitScript(freezeAtDocumentReady);
    await page.addInitScript({ content: 'globalThis.svgGateCertifyContour = ' + certifyArcContour.toString() + ';' });
    await page.addInitScript({ content: [distanceToSegment, segmentIndex, nearbySegments, distanceToContour,
      boundSegmentDistance, contourDistance, flattenContour, certifySegmentContours].map(function declare(fn) {
      return fn.toString();
    }).join(';\n') + ';globalThis.svgGateFlattenContour=flattenContour;' +
      'globalThis.svgGateCertifySegmentContours=certifySegmentContours;' });
    await page.goto(pathToFileURL(svgPath).href, { waitUntil: 'domcontentloaded', timeout: args.timeoutMs });
    // The reference frame must be rendered at the microsecond the browser actually holds after
    // setCurrentTime() truncates the requested sample, or the source witness and the SVG frame
    // describe different key-boundary neighbours.
    const seek = await page.evaluate(seekSvgTime, { time: time === null ? 0 : time });
    svgCurrentTime = seek.currentTime;
    effectiveUs = effectiveMicroseconds(time, svgCurrentTime);
    const effectiveTime = effectiveUs / 1e6;
    const referenceCommands = buildCommands(item, effectiveTime, svgPath, refPath, witnessPath);
    referenceMetadata = parseReferenceMetadata(runPagx(args, referenceCommands.renderArgs));
    source = validateSourceFrame(JSON.parse(fs.readFileSync(witnessPath, 'utf8')), item, effectiveTime);
    // Native text re-typesets the authored string, so the browser must load the witness font bytes;
    // Fidelity output that keeps a <text> run is pinned the same way and skips declared families.
    const fontFaces = sourceFontFaces(source);
    const timeMatches = time === null ? referenceMetadata.time === null :
      referenceMetadata.timeUs === effectiveUs;
    if (referenceMetadata.mode !== item.mode || referenceMetadata.rootSelection !== item.rootSelection ||
        !timeMatches || (item.rootSelection === 'named' && referenceMetadata.animationId !== item.animationId)) {
      throw new Error('SVG reference mode root selection or time does not match the exported case');
    }
    state = await page.evaluate(settleSvg,
      { timeoutMs: args.timeoutMs, scale: item.canvas.scale, fontFaces });
    if (state.currentTime !== svgCurrentTime) throw new Error('browser SVG clock advanced after seeking');
    const softRaster = item.category === 'raster' && item.softEdgePx > 0;
    const sourceEdges = [];
    for (const draw of source.draws) {
      if (!draw.inkPathData) continue;
      // Only a declared soft edge band may borrow a filtered draw's ink outline as the halo centre.
      if (softRaster ? !draw.dependentPaint : draw.dependentPaint) continue;
      for (const segment of flattenContour(draw.inkPathData, draw.matrix)) {
        sourceEdges.push({ ...segment, errorBound: segment.errorBound + draw.pathErrorBound });
        if (sourceEdges.length > 1048576) throw new Error('source ink-edge matrix exceeds its finite quota');
      }
    }
    const layouts = await page.evaluate(collectBrowserTextLayout);
    const glyphCandidates = await decodeBrowserGlyphs(state, layouts);
    state.geometry = await page.evaluate(inspectSourceDraws,
      { source, sourceEdges, glyphCandidates, maxEdgeDistance: item.thresholds.maxEdgeDistance,
        maxChannelDelta: item.thresholds.maxChannelDelta, nativeText: item.textMode === 'native' });
    const pinned = await page.evaluate(inspectSvgGeometry,
      { contours: expectedContours, texts: expectedTexts, maxEdgeDistance: item.thresholds.maxEdgeDistance,
        maxChannelDelta: item.thresholds.maxChannelDelta });
    state.geometry.witnesses = pinned.witnesses;
    state.geometry.textWitnesses = pinned.textWitnesses;
    state.geometry.textFamilies = pinned.textFamilies;
    if (item.textMode === 'native' && state.geometry.textFamilies.length) {
      const fixedFamilies = state.fonts.filter(function loadedFont(face) { return face.status === 'loaded'; })
        .map(function fontFamily(face) { return face.family.replace(/^["']|["']$/g, ''); });
      if (state.localFontSources || !state.fontSources.length || state.geometry.textFamilies.some(function missingFont(family) {
        return !fixedFamilies.includes(family);
      })) throw new Error('Native text has unpinned browser font resources; use embedded fixed fonts or Fidelity');
    }
    const box = state.box;
    if (!Number.isFinite(box.width) || !Number.isFinite(box.height) || box.width <= 0 || box.height <= 0 ||
        box.width > 16384 || box.height > 16384 || box.x !== 0 || box.y !== 0 || state.deviceScaleFactor !== 1) {
      throw new Error('SVG canvas bounds or device scale differ from the fixed environment');
    }
    if (state.canvasColorAttributes.colorSpace !== 'srgb') throw new Error('browser canvas is not sRGB');
    await page.screenshot({ path: shotPath, clip: { x: 0, y: 0, width: Math.ceil(box.width), height: Math.ceil(box.height) }, omitBackground: false });
  } finally {
    await page.close();
  }
  const { PNG } = require(path.join(snapshotRoot, 'node_modules/pngjs'));
  const reference = PNG.sync.read(fs.readFileSync(refPath));
  const actual = PNG.sync.read(fs.readFileSync(shotPath));
  const checks = compareImages(reference, actual, item, state.geometry,
    { contours: expectedContours, texts: expectedTexts });
  const raster = source.rasterEvidence;
  const rasterComplete = Boolean(raster && raster.complete === true &&
    path.resolve(raster.imageOutput) === refPath && raster.region.x === 0 && raster.region.y === 0 &&
    raster.region.width === source.canvas.width && raster.region.height === source.canvas.height);
  const sourceWitness = { origin: source.origin, sourceFile: witnessPath,
    checked: state.geometry.sourceDraws.length, passed: state.geometry.sourceComplete && rasterComplete,
    failed: state.geometry.errors, rasterComplete };
  const { pixelMetrics } = require(path.join(snapshotRoot, 'eval/compare.js'));
  const metrics = pixelMetrics(refPath, shotPath, diffPath);
  const globalMetrics = effectivePixelMetrics(metrics, checks);
  const globalPassed = globalMetrics.pixelDiffRatio <= item.thresholds.maxPixelDiff &&
    globalMetrics.meanRgbDelta <= item.thresholds.maxRgbDelta && globalMetrics.ssim >= item.thresholds.minSsim;
  const declaredFonts = [];
  for (const font of item.fonts) declaredFonts.push(await fingerprint(font));
  const resources = [];
  for (const resource of state.resources) resources.push(await resourceFingerprint(resource));
  const browserFontResources = [];
  for (const source of state.fontSources) browserFontResources.push(await resourceFingerprint(source));
  const fontRules = state.fontRules.map(function fontRuleHash(rule) { return { sha256: hashBytes(rule), bytes: Buffer.byteLength(rule) }; });
  const witnessSource = sourceWitness.passed ? 'source' : 'missing';
  const sourceFailure = !sourceWitness.passed;
  const result = { case: item, time, effectiveUs, svgCurrentTime, witnessSource, witnessActive, sourceWitness,
    svg: svgPath, browserScreenshot: shotPath, reference: refPath,
    diff: diffPath, commands: { exportArgs: commands.exportArgs,
      renderArgs: buildCommands(item, effectiveUs / 1e6, svgPath, refPath, witnessPath).renderArgs },
    environment: { ...environment, reference: referenceMetadata, declaredFonts,
      browserFonts: state.fonts, browserFontResources, embeddedFontRules: fontRules, resources, browserGpu: state.browserGpu,
      viewport: { width: 1400, height: 900 }, canvas: { ...item.canvas,
        logicalWidth: state.box.width / item.canvas.scale, logicalHeight: state.box.height / item.canvas.scale,
        pixelWidth: actual.width, pixelHeight: actual.height },
      sourceFrame: { path: witnessPath, origin: source.origin, timeUs: source.timeUs,
        clocks: source.clocks, canvas: source.canvas, resources: source.resources.map(function resourceEvidence(resource) {
          const bytes = resource.dataUri ? Buffer.from(resource.dataUri.slice(resource.dataUri.indexOf(',') + 1), 'base64') :
            Buffer.from(JSON.stringify(source.draws.filter(function fontGlyph(draw) { return draw.fontResourceId === resource.id; })));
          return { id: resource.id, kind: resource.kind, sha256: hashBytes(bytes), bytes: bytes.length };
        }) },
      canvasColorAttributes: state.canvasColorAttributes, deviceScaleFactor: state.deviceScaleFactor },
    box: state.box, metrics: globalMetrics, checks, globalPassed,
    failureReason: sourceFailure ? 'witness source correspondence failed' : null,
    passed: checks.passed && globalPassed && !sourceFailure };
  fs.writeFileSync(resultPath, JSON.stringify(result, null, 2));
  return result;
}

function sampleLabels(item, time) {
  if (!item.timeMatrix) return [];
  const entry = item.timeMatrix.entries.find(function sameTime(value) {
    return Math.abs(value.time - time) <= 1e-9;
  });
  return entry ? entry.labels : [];
}

/**
 * Human-readable report for CI artifacts: one row per (case, time) with the witness origin, the
 * time-matrix category and the measured pixel metrics, so a diff can be read without the JSON.
 */
function oneLine(value) {
  return String(value).replace(/\s+/g, ' ').trim().replace(/\|/g, '\\|');
}

function writeMarkdownReport(summary, outDir) {
  const lines = ['# SVG browser gate', '',
    `passed: ${summary.passed}`, ''];
  const sources = summary.witnessSources;
  lines.push(`witnessSources: source=${sources.source} missing=${sources.missing}`, '');
  lines.push('| case | time | svgTime | matrix labels | witnessSource | metric scope | pixelDiff | meanRgbDelta | ssim | passed | failure |');
  lines.push('|---|---|---|---|---|---|---|---|---|---|---|');
  for (const result of summary.results) {
    const svgTime = result.svgCurrentTime === undefined ? '' :
      `${result.svgCurrentTime} (${result.effectiveUs}us)`;
    if (result.error) {
      const detail = [result.error, result.status !== undefined ? `status: ${result.status}` : '',
        result.signal ? `signal: ${result.signal}` : '', result.stderr ? `stderr: ${result.stderr}` : '',
        result.stdout ? `stdout: ${result.stdout}` : ''].filter(Boolean).join(' ');
      lines.push(`| ${result.case.id} | ${result.time} | ${svgTime} | | | | | | | false | ${oneLine(detail)} |`);
      continue;
    }
    const metrics = result.metrics || {};
    const witnessFailures = result.sourceWitness && Array.isArray(result.sourceWitness.failed) ?
      result.sourceWitness.failed : [];
    const failure = [result.failureReason || result.checks.failureReason || '',
      witnessFailures.length ? `sourceWitness: ${witnessFailures.join('; ')}` : ''].filter(Boolean).join('; ');
    lines.push(`| ${result.case.id} | ${result.time} | ${svgTime} | ${sampleLabels(result.case, result.time).join(' ')} | ` +
      `${result.witnessSource} | ${metrics.scope || ''} | ${metrics.pixelDiffRatio} | ${metrics.meanRgbDelta} | ${metrics.ssim} | ` +
      `${result.passed} | ${oneLine(failure)} |`);
  }
  lines.push('', '## time matrices', '');
  for (const item of summary.cases) {
    if (!item.timeMatrix) {
      lines.push(`- ${item.id}: static (${item.times.length} sample)`);
      continue;
    }
    lines.push(`- ${item.id}: duration=${item.timeMatrix.duration}s frame=${item.timeMatrix.frame}s ` +
      `loops=${item.timeMatrix.loops.join(',')} samples=${item.timeMatrix.samples} ` +
      `labels=${item.timeMatrix.labels.join(',')}`);
  }
  fs.writeFileSync(path.join(outDir, 'report.md'), lines.join('\n') + '\n');
}

async function main() {
  const args = parseArgs(process.argv.slice(2));
  if (args.help) {
    console.log('svg_browser_gate: --cases metadata.json | --pagx file [--time seconds] [--root-selection default|named|all] [--animation-id id] [--times-from-animation] [--validate-cases]');
    return 0;
  }
  const cases = loadCases(args);
  if (args.validateCases) { console.log(JSON.stringify({ version: 1, cases }, null, 2)); return 0; }
  const locked = await lockedChromium();
  fs.mkdirSync(args.outDir, { recursive: true });
  const browser = await locked.chromium.launch({ headless: true, executablePath: locked.environment.executable.path,
    args: ['--force-color-profile=srgb'] });
  const results = [];
  let status = 0;
  let environment;
  try {
    const version = browser.version();
    if (version !== locked.expectedVersion) throw new Error('actual Chromium version does not match the locked browser manifest');
    const repoReport = gitRepoReport(repoRoot);
    const tgfxReport = await tgfxSourceMetadata(process.env);
    environment = { ...locked.environment, browserVersion: version, nodeVersion: process.version,
      platform: process.platform, architecture: process.arch,
      repoSha: repoReport.sha, repoDirty: repoReport.dirty,
      tgfxSha: tgfxReport.sha, tgfxDirty: tgfxReport.dirty,
      tgfxSource: tgfxReport.source, tgfxArchive: tgfxReport.archive,
      tgfxInclude: tgfxReport.include, tgfxWorkspaceDirectory: tgfxReport.directory,
      tgfxRuntimeWorkspace: tgfxReport.runtimeWorkspace,
      tgfxProvenance: tgfxReport.provenance,
      pagxExecutable: await fingerprint(args.pagxBin) };
    for (const item of cases) {
      try {
        prepareCaseTimeMatrix(args, item);
      } catch (error) {
        results.push({ case: item, time: null, witnessSource: 'missing', passed: false,
          error: error.message, stderr: error.stderr ? error.stderr.toString() : undefined,
          stdout: error.stdout ? error.stdout.toString() : undefined,
          status: error.status === undefined ? undefined : error.status, signal: error.signal });
        status = 2;
        continue;
      }
      for (const time of item.times) {
        try {
          const result = await runCase(args, item, time, browser, environment);
          results.push(result);
          if (!result.passed && status !== 2) status = 1;
        } catch (error) {
          results.push({ case: item, time, witnessSource: 'missing', witnessActive: false,
            sourceWitness: null, passed: false, error: error.message,
            stderr: error.stderr ? error.stderr.toString() : undefined,
            stdout: error.stdout ? error.stdout.toString() : undefined,
            status: error.status === undefined ? undefined : error.status, signal: error.signal });
          status = 2;
        }
      }
    }
  } finally {
    await browser.close();
  }
  const witnessSources = { source: 0, missing: 0 };
  let samples = 0;
  for (const result of results) {
    if (result.witnessSource === 'source') witnessSources.source++;
    else witnessSources.missing++;
    if (!result.error) samples++;
  }
  const matrixLabels = [];
  for (const item of cases) {
    if (!item.timeMatrix) continue;
    for (const label of item.timeMatrix.labels) if (!matrixLabels.includes(label)) matrixLabels.push(label);
  }
  const summary = { version: 1, passed: status === 0, witnessSources,
    timeMatrix: { cases: cases.filter(function derived(item) { return item.timeMatrix; }).length,
      samples, labels: matrixLabels }, environment, cases, results };
  fs.writeFileSync(path.join(args.outDir, 'results.json'), JSON.stringify(summary, null, 2));
  writeMarkdownReport(summary, args.outDir);
  console.log(JSON.stringify({ version: 1, passed: summary.passed, witnessSources,
    timeMatrix: summary.timeMatrix, results: results.map(function brief(result) {
      return { case: result.case.id, time: result.time,
        svgCurrentTime: result.svgCurrentTime, effectiveUs: result.effectiveUs,
        witnessSource: result.witnessSource,
        sourceWitnessFailed: result.sourceWitness && Array.isArray(result.sourceWitness.failed) &&
          result.sourceWitness.failed.length ? result.sourceWitness.failed : undefined,
        passed: result.passed, error: result.error, stderr: result.stderr, stdout: result.stdout,
        status: result.status, signal: result.signal || undefined,
        failureReason: result.failureReason || (result.checks ? result.checks.failureReason : null) };
    }) }, null, 2));
  return status;
}

module.exports = { parseArgs, normalizeCase, loadCases, buildCommands, parseReferenceMetadata,
  compareRegion, compareImages, effectivePixelMetrics, bandOutsidePixelMetrics,
  certifyArcContour, certifySegmentContours, flattenContour,
  contourDistance, contourSegments, animationMetadata, animationTimeMatrix, clockContentTime,
  validateSourceFrame, inspectSourceDraws, inspectSvgGeometry, effectiveMicroseconds,
  closeGlyphContours, writeMarkdownReport, gitRepoReport, tgfxSourceMetadata };
if (require.main === module) {
  main().then(function finished(status) { process.exitCode = status; }, function failed(error) {
    console.error('svg_browser_gate: ' + error.message);
    process.exitCode = 2;
  });
}
