#!/usr/bin/env node
/** Fixed-environment SVG comparison with the exporter's own static or selected-animation oracle. */
'use strict';

const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const { pathToFileURL, fileURLToPath } = require('url');
const { execFileSync } = require('child_process');

const repoRoot = path.resolve(__dirname, '..');
const snapshotRoot = path.join(repoRoot, 'tools/html-snapshot');
const defaultFrameRate = 60;
const defaultMaxMatrixSamples = 96;
const defaultThresholds = {
  maxPixelDiff: 0.01,
  maxRgbDelta: 1,
  minSsim: 0.99,
  maxEdgeDistance: 0.25,
  maxChannelDelta: 1,
};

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

function thresholdValues(value) {
  checkKeys(value, Object.keys(defaultThresholds), 'thresholds');
  const result = { ...defaultThresholds, ...value };
  finiteNumber(result.maxPixelDiff, 'maxPixelDiff', 0, 1);
  finiteNumber(result.maxRgbDelta, 'maxRgbDelta', 0, 255);
  finiteNumber(result.minSsim, 'minSsim', 0, 1);
  finiteNumber(result.maxEdgeDistance, 'maxEdgeDistance', 0, 0.25);
  finiteNumber(result.maxChannelDelta, 'maxChannelDelta', 0, 1, true);
  return result;
}

function tagAttributes(source) {
  const attributes = {};
  const pattern = /([A-Za-z_:][-A-Za-z0-9_:.]*)\s*=\s*"([^"]*)"/g;
  let match;
  while ((match = pattern.exec(source)) !== null) attributes[match[1]] = match[2];
  return attributes;
}

/**
 * Reads the document's own Animation metadata: duration and key times are frames, and one frame
 * at the declared frameRate is the step used for the boundary neighbours of the time matrix.
 */
function animationMetadata(pagxPath) {
  const source = fs.readFileSync(pagxPath, 'utf8').replace(/<!--[\s\S]*?-->/g, '');
  const animations = [];
  const pattern = /<Animation\b([^>]*?)(?:\/>|>([\s\S]*?)<\/Animation>)/g;
  let match;
  while ((match = pattern.exec(source)) !== null) {
    const attributes = tagAttributes(match[1]);
    const frameRate = attributes.frameRate === undefined ? defaultFrameRate : Number(attributes.frameRate);
    const durationFrames = attributes.duration === undefined ? 0 : Number(attributes.duration);
    if (!Number.isFinite(frameRate) || frameRate <= 0 || !Number.isFinite(durationFrames) ||
        durationFrames <= 0) {
      continue;
    }
    const keyPattern = /<Key\b([^>]*?)\/?>/g;
    const keyFrames = [];
    let keyMatch;
    while ((keyMatch = keyPattern.exec(match[2] || '')) !== null) {
      const keyAttributes = tagAttributes(keyMatch[1]);
      const time = keyAttributes.time === undefined ? 0 : Number(keyAttributes.time);
      if (Number.isFinite(time) && time >= 0 && time <= durationFrames) keyFrames.push(time);
    }
    keyFrames.sort(function ascending(first, second) { return first - second; });
    animations.push({ id: attributes.id || '', durationFrames, frameRate,
      loop: enumValue(attributes.loop === undefined ? 'once' : attributes.loop,
        ['once', 'loop', 'pingPong'], 'Animation.loop'),
      keyTimesFrames: Array.from(new Set(keyFrames)), duration: durationFrames / frameRate });
  }
  if (!animations.length) {
    throw new Error(`no positive Animation metadata found in ${pagxPath}`);
  }
  return { animations };
}

/**
 * Builds the per-case sample matrix from animation metadata: the start, both sides of every
 * keyframe boundary one frame apart, interval midpoints, the duration end, the loop/pingPong seam
 * and the interior of the second period. No time is hardcoded per resource.
 */
function animationTimeMatrix(pagxPath, maxSamples = defaultMaxMatrixSamples) {
  const metadata = animationMetadata(pagxPath);
  const entries = new Map();
  function add(time, label) {
    if (!Number.isFinite(time) || time < 0) return;
    const key = time.toFixed(9);
    if (!entries.has(key)) entries.set(key, { time: Number(key), labels: [] });
    const labels = entries.get(key).labels;
    if (!labels.includes(label)) labels.push(label);
  }
  const frameRate = Math.max.apply(null, metadata.animations.map(function rate(value) {
    return value.frameRate;
  }));
  const frame = 1 / frameRate;
  const duration = Math.max.apply(null, metadata.animations.map(function total(value) {
    return value.duration;
  }));
  const repeats = metadata.animations.some(function repeating(value) { return value.loop !== 'once'; });
  const boundaries = new Set([0, duration]);
  for (const animation of metadata.animations) {
    for (const frames of animation.keyTimesFrames) boundaries.add(frames / animation.frameRate);
  }
  const sorted = Array.from(boundaries).filter(function inside(value) {
    return value >= 0 && value <= duration;
  }).sort(function ascending(first, second) { return first - second; });
  add(0, 'start');
  for (const boundary of sorted) {
    if (boundary > 0) {
      add(boundary, boundary === duration ? 'end' : 'key');
      add(Math.max(0, boundary - frame), 'key-left');
    }
    if (boundary < duration) add(boundary + frame, 'key-right');
  }
  for (let index = 1; index < sorted.length; index++) {
    add((sorted[index - 1] + sorted[index]) / 2, 'interval-mid');
  }
  add(duration, 'end');
  if (repeats) {
    add(Math.max(0, duration - frame), 'seam-left');
    add(duration + frame, 'seam-right');
    for (const boundary of sorted) {
      if (boundary > 0 && boundary < duration) {
        add(duration + boundary, 'second-cycle-key');
        add(duration * 2 - boundary, 'second-cycle-key');
      }
    }
    for (let index = 1; index < sorted.length; index++) {
      add(duration + (sorted[index - 1] + sorted[index]) / 2, 'second-cycle-mid');
    }
  }
  const times = Array.from(entries.values()).sort(function ascending(first, second) {
    return first.time - second.time;
  });
  if (times.length > maxSamples) {
    throw new Error(`animation time matrix for ${pagxPath} has ${times.length} samples, above ${maxSamples}`);
  }
  const labels = [];
  for (const entry of times) {
    for (const label of entry.labels) if (!labels.includes(label)) labels.push(label);
  }
  return { times, duration, frame, frameRate,
    loops: Array.from(new Set(metadata.animations.map(function mode(value) { return value.loop; }))),
    labels };
}

function parseArgs(argv) {
  const args = {
    inputs: [], cases: null,
    pagxBin: path.join(repoRoot, 'cmake-build-debug/pagx'),
    outDir: path.join(repoRoot, 'test/out/svg-browser-gate'),
    defaults: { thresholds: {}, fonts: [] },
    timeoutMs: 30000, validateCases: false, help: false, emitWitnesses: null,
    witnessSource: 'self-seed', maxMatrixSamples: defaultMaxMatrixSamples,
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
      '--emit-witnesses', '--witness-source', '--max-matrix-samples'];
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
    else if (flag === '--emit-witnesses') args.emitWitnesses = path.resolve(value);
    else if (flag === '--witness-source') {
      args.witnessSource = enumValue(value, ['source', 'self-seed'], flag);
    } else if (flag === '--max-matrix-samples') {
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

/** Source-side ink signature recorded when a witness is seeded from the source raster. */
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
    'sourceEvidence', 'pixelPolicy', 'witnessLabels'], 'case');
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
  const witnessSource = enumValue(input.witnessSource === undefined ? 'self-seed' : input.witnessSource,
    ['source', 'self-seed'], 'witnessSource');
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
  let matrix = null;
  let times;
  if (mode === 'static') {
    times = [null];
  } else if (timesFromAnimation) {
    if (input.times !== undefined) {
      throw new Error('timesFromAnimation cannot be combined with explicit times');
    }
    matrix = animationTimeMatrix(pagx,
      input.maxMatrixSamples === undefined ? defaultMaxMatrixSamples : input.maxMatrixSamples);
    times = matrix.times.map(function matrixTime(entry) { return entry.time; });
  } else {
    times = input.times || [0];
  }
  if (!Array.isArray(times) || !times.length) throw new Error('animated times must be a nonempty array');
  if (mode === 'animated') {
    for (const time of times) finiteNumber(time, 'time', 0, Number.MAX_SAFE_INTEGER);
    if (new Set(times).size !== times.length) throw new Error('duplicate case times');
  }
  let witnessTimes = null;
  if (input.witnessTimes !== undefined && input.witnessLabels !== undefined) {
    throw new Error('use either witnessTimes or witnessLabels');
  }
  if (input.witnessLabels !== undefined) {
    if (!matrix) throw new Error('witnessLabels requires timesFromAnimation');
    const labels = stringList(input.witnessLabels, 'witnessLabels');
    witnessTimes = matrix.times.filter(function labelled(entry) {
      return entry.labels.some(function matches(label) { return labels.includes(label); });
    }).map(function entryTime(entry) { return entry.time; });
    if (!witnessTimes.length) throw new Error('witnessLabels matched no sampled time');
  } else if (input.witnessTimes !== undefined) {
    if (mode !== 'animated' || !Array.isArray(input.witnessTimes) || !input.witnessTimes.length) {
      throw new Error('witnessTimes requires a nonempty array on an animated case');
    }
    witnessTimes = input.witnessTimes.map(function validateWitnessTime(time) {
      const result = finiteNumber(time, 'witnessTimes', 0, Number.MAX_SAFE_INTEGER);
      if (!times.some(function sampled(value) { return Math.abs(value - result) <= 1e-9; })) {
        throw new Error('witnessTimes must be one of the sampled case times');
      }
      return result;
    });
    if (new Set(witnessTimes).size !== witnessTimes.length) throw new Error('duplicate witnessTimes');
  }
  const textMode = enumValue(input.textMode === undefined ? 'fidelity' : input.textMode, ['fidelity', 'native'], 'textMode');
  const category = enumValue(input.category === undefined ? 'geometry' : input.category, ['geometry', 'text', 'raster'], 'category');
  const pixelPolicy = enumValue(input.pixelPolicy === undefined ? 'strict' : input.pixelPolicy,
    ['strict', 'metrics'], 'pixelPolicy');
  const thresholds = thresholdValues({ ...(defaults.thresholds || {}), ...(value.thresholds || {}) });
  if (textMode === 'native' && thresholds.minSsim < 0.99) {
    throw new Error('Native text differences cannot be accepted with a low SSIM threshold');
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
    roi: regions, expectedEmpty: input.expectedEmpty || false, colors: colorSamples,
    contours: contourSamples, texts: textWitnesses, fonts, canvas: normalizedCanvas, thresholds,
    coverage: stringList(input.coverage || [], 'coverage'), timesFromAnimation,
    witnessTimes: witnessTimes ? witnessTimes.slice() : null, witnessSource, sourceEvidence,
    pixelPolicy,
    timeMatrix: matrix ? { duration: matrix.duration, frame: matrix.frame, frameRate: matrix.frameRate,
      loops: matrix.loops, labels: matrix.labels, samples: matrix.times.length,
      entries: matrix.times } : null };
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

function buildCommands(item, time, svgPath, refPath) {
  const selection = [];
  if (item.mode === 'static') selection.push('--svg-no-animation');
  else if (item.rootSelection === 'named') selection.push('--svg-animation', item.animationId);
  else if (item.rootSelection === 'all') selection.push('--svg-all-animations');
  const exportArgs = ['export', '--input', item.pagx, '--format', 'svg', '--output', svgPath,
    '--svg-text-mode', item.textMode, ...selection];
  const renderArgs = ['render', item.pagx, '--svg-reference', '--output', refPath,
    '--background', item.canvas.background, '--scale', String(item.canvas.scale), ...selection];
  if (item.mode === 'animated') renderArgs.push('--time', String(time));
  for (const font of item.fonts) {
    exportArgs.push('--font', font);
    renderArgs.push('--font', font);
  }
  return { exportArgs, renderArgs };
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
  if (!Array.isArray(result.fonts)) throw new Error('reference must report a fonts supply fingerprint array');
  return result;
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

async function settleSvg(options) {
  const svg = document.querySelector('svg');
  if (!svg) throw new Error('export did not produce an SVG root');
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
  svg.setCurrentTime(options.time === null ? 0 : options.time);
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
        fontSources.push({ source: new URL(source, document.baseURI).href });
      }
    }
  }
  for (const style of document.querySelectorAll('style')) collectFontRules(style.sheet.cssRules);
  // The gate loads a standalone SVG document, so createElement would return a null-namespace
  // element without canvas APIs; create the probe canvases in the XHTML namespace instead.
  const colorCanvas = document.createElementNS('http://www.w3.org/1999/xhtml', 'canvas');
  const colorContext = colorCanvas.getContext('2d', { colorSpace: 'srgb' });
  const gl = document.createElementNS('http://www.w3.org/1999/xhtml', 'canvas').getContext('webgl');
  const debug = gl && gl.getExtension('WEBGL_debug_renderer_info');
  return { box: { x: rect.x, y: rect.y, width: rect.width, height: rect.height },
    resources, fonts, fontRules, fontSources, localFontSources,
    deviceScaleFactor: devicePixelRatio,
    canvasColorAttributes: colorContext.getContextAttributes(),
    browserGpu: gl ? { version: gl.getParameter(gl.VERSION),
      renderer: gl.getParameter(debug ? debug.UNMASKED_RENDERER_WEBGL : gl.RENDERER) } : null,
  };
}

// Self-contained page function that derives a case metadata witness from the exported SVG. The
// values become the expected geometry for later gate runs; this only seeds them, it is not a pass.
function collectCaseWitnesses() {
  const svg = document.querySelector('svg');
  const rootInverse = svg.getScreenCTM().inverse();
  function paintVisible(element) {
    for (let current = element; current; current = current.parentElement) {
      if (['defs', 'mask', 'clippath', 'pattern', 'symbol'].includes(current.localName.toLowerCase())) return false;
      const style = getComputedStyle(current);
      if (style.display === 'none' || style.visibility === 'hidden' || Number(style.opacity) === 0) return false;
      if (current === svg) break;
    }
    return true;
  }
  function selectorFor(element) {
    const parts = [];
    for (let current = element; current && current !== svg; current = current.parentElement) {
      let part = current.localName;
      const parent = current.parentElement;
      if (parent) {
        const siblings = Array.from(parent.children).filter(function sameTag(child) {
          return child.localName === current.localName;
        });
        if (siblings.length > 1) part += ':nth-of-type(' + (siblings.indexOf(current) + 1) + ')';
      }
      parts.unshift(part);
    }
    return 'svg > ' + parts.join(' > ');
  }
  function matrixOf(element) {
    const matrix = rootInverse.multiply(element.getScreenCTM());
    return [matrix.a, matrix.b, matrix.c, matrix.d, matrix.e, matrix.f];
  }
  function transformedBounds(box, matrix) {
    const values = [matrix[0], matrix[1], matrix[2], matrix[3], matrix[4], matrix[5]];
    const points = [new DOMPoint(box.x, box.y), new DOMPoint(box.x + box.width, box.y),
      new DOMPoint(box.x, box.y + box.height), new DOMPoint(box.x + box.width, box.y + box.height)];
    let left = Infinity, top = Infinity, right = -Infinity, bottom = -Infinity;
    for (const point of points) {
      const mapped = point.matrixTransform(new DOMMatrix(values));
      left = Math.min(left, mapped.x); top = Math.min(top, mapped.y);
      right = Math.max(right, mapped.x); bottom = Math.max(bottom, mapped.y);
    }
    return { x: left, y: top, width: right - left, height: bottom - top };
  }
  function boundsOf(element) {
    return transformedBounds(element.getBBox(), matrixOf(element));
  }
  function paintRGBA(element, property) {
    const style = getComputedStyle(element);
    const value = property === 'stroke' ? style.stroke : style.fill;
    let color = value === 'currentcolor' ? style.color : value;
    if (color === 'none' || color.includes('url(')) return null;
    let colorAlpha = 1;
    const rgb = color.match(/^rgba?\((.*)\)$/i);
    if (rgb) {
      const parts = rgb[1].trim().split(/[\s,/]+/);
      if (parts.length === 4) colorAlpha = parseFloat(parts[3]) / (parts[3].endsWith('%') ? 100 : 1);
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
  function rectPathData(element) {
    const x = parseFloat(element.getAttribute('x') || '0');
    const y = parseFloat(element.getAttribute('y') || '0');
    const width = parseFloat(element.getAttribute('width') || '0');
    const height = parseFloat(element.getAttribute('height') || '0');
    const rx = Math.min(parseFloat(element.getAttribute('rx') || '0'), width / 2);
    const ry = Math.min(parseFloat(element.getAttribute('ry') || '0'), height / 2);
    if (rx <= 0 || ry <= 0) return `M${x} ${y}H${x + width}V${y + height}H${x}Z`;
    return `M${x + rx} ${y}H${x + width - rx}A${rx} ${ry} 0 0 1 ${x + width} ${y + ry}` +
      `V${y + height - ry}A${rx} ${ry} 0 0 1 ${x + width - rx} ${y + height}` +
      `H${x + rx}A${rx} ${ry} 0 0 1 ${x} ${y + height - ry}V${y + ry}` +
      `A${rx} ${ry} 0 0 1 ${x + rx} ${y}Z`;
  }
  function pathDataOf(element) {
    if (element.localName === 'path') {
      const computed = getComputedStyle(element).d;
      const match = computed && computed.match(/^path\((?:nonzero,\s*|evenodd,\s*)?(["'])(.*)\1\)$/);
      return match ? match[2] : element.getAttribute('d');
    }
    if (element.localName === 'rect') return rectPathData(element);
    const x = parseFloat(element.getAttribute('x') || element.getAttribute('cx') || '0');
    const y = parseFloat(element.getAttribute('y') || element.getAttribute('cy') || '0');
    if (element.localName === 'circle') {
      const r = parseFloat(element.getAttribute('r') || '0');
      const cx = parseFloat(element.getAttribute('cx') || '0');
      const cy = parseFloat(element.getAttribute('cy') || '0');
      return `M${cx - r} ${cy}A${r} ${r} 0 1 0 ${cx + r} ${cy}A${r} ${r} 0 1 0 ${cx - r} ${cy}Z`;
    }
    if (element.localName === 'ellipse') {
      const rx = parseFloat(element.getAttribute('rx') || '0');
      const ry = parseFloat(element.getAttribute('ry') || '0');
      const cx = parseFloat(element.getAttribute('cx') || '0');
      const cy = parseFloat(element.getAttribute('cy') || '0');
      return `M${cx - rx} ${cy}A${rx} ${ry} 0 1 0 ${cx + rx} ${cy}A${rx} ${ry} 0 1 0 ${cx - rx} ${cy}Z`;
    }
    if (element.localName === 'line') {
      return `M${x} ${y}L${element.getAttribute('x2') || '0'} ${element.getAttribute('y2') || '0'}`;
    }
    if (element.localName === 'polyline' || element.localName === 'polygon') {
      const points = (element.getAttribute('points') || '').trim().split(/[\s,]+/).filter(Boolean);
      if (points.length < 2) return null;
      let data = `M${points[0]} ${points[1]}`;
      for (let i = 2; i + 1 < points.length; i += 2) data += `L${points[i]} ${points[i + 1]}`;
      return element.localName === 'polygon' ? data + 'Z' : data;
    }
    return null;
  }
  const contours = [];
  for (const element of Array.from(svg.querySelectorAll('path,rect,circle,ellipse,line,polyline,polygon')).filter(paintVisible)) {
    const style = getComputedStyle(element);
    const fill = paintRGBA(element, 'fill');
    const stroke = paintRGBA(element, 'stroke');
    const strokeWidth = parseFloat(style.strokeWidth);
    const hasStroke = stroke !== null && Number.isFinite(strokeWidth) && strokeWidth > 0 &&
      Number(style.strokeOpacity) > 0;
    const dashArray = style.strokeDasharray && style.strokeDasharray !== 'none' ?
      style.strokeDasharray : null;
    contours.push({ selector: selectorFor(element), bounds: boundsOf(element),
      pathData: pathDataOf(element), matrix: matrixOf(element), positionTolerance: 0.0001,
      paintRGBA: fill, strokeRGBA: hasStroke ? stroke : null,
      strokeWidth: hasStroke ? strokeWidth : null, dashArray: hasStroke ? dashArray : null,
      fillRule: style.fillRule });
  }
  const texts = Array.from(svg.querySelectorAll('text')).filter(paintVisible).map(function textWitness(element) {
    const paintElement = element.querySelector('tspan') || element;
    const style = getComputedStyle(paintElement);
    return { selector: selectorFor(element), bounds: boundsOf(element), text: element.textContent.trim(),
      fontSize: parseFloat(style.fontSize),
      fontFamily: style.fontFamily.split(',')[0].trim().replace(/^["']|["']$/g, ''),
      positionTolerance: 0.25, paintRGBA: paintRGBA(paintElement, 'fill') };
  });
  return { contours, texts };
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

function scaledBoundsRegion(bounds, scale, image) {
  const x = Math.max(0, Math.floor(bounds.x * scale));
  const y = Math.max(0, Math.floor(bounds.y * scale));
  const right = Math.min(image.width, Math.ceil((bounds.x + bounds.width) * scale));
  const bottom = Math.min(image.height, Math.ceil((bounds.y + bounds.height) * scale));
  return { x, y, width: Math.max(0, right - x), height: Math.max(0, bottom - y) };
}

function inkPixels(image, region) {
  let pixels = 0;
  for (let y = region.y; y < region.y + region.height; y++) {
    for (let x = region.x; x < region.x + region.width; x++) {
      if (pixelDeviation(image.data, (y * image.width + x) * 4) > 0) pixels++;
    }
  }
  const area = region.width * region.height;
  return { pixels, area, coverage: area ? pixels / area : 0, nonempty: pixels > 0 };
}

/**
 * Corroborates every declared witness with the source-side reference raster instead of trusting the
 * exported SVG that seeded it. The source ink recorded at seeding time is also rechecked, so a
 * witness cannot drift to a different source region without failing the case.
 */
function correlateWitnessSource(reference, actual, item, contours, texts) {
  const scale = item.canvas.scale;
  const results = [];
  function compare(witness, kind) {
    const label = witness.selector || witness.text || kind;
    const region = scaledBoundsRegion(witness.bounds, scale, reference);
    if (!region.width || !region.height) {
      return { kind, selector: label, passed: false, reason: 'witness bounds are empty' };
    }
    const expected = inkPixels(reference, region);
    const browser = inkPixels(actual, region);
    const relative = kind === 'text' ? 0.45 : 0.25;
    const tolerance = Math.max(8, Math.ceil(relative * Math.max(expected.pixels, browser.pixels)));
    const delta = Math.abs(expected.pixels - browser.pixels);
    const recordedTolerance = Math.max(8,
      Math.ceil(relative * Math.max(witness.source ? witness.source.pixels : 0, expected.pixels)));
    const recordedDelta = witness.source ? Math.abs(witness.source.pixels - expected.pixels) : 0;
    const samePresence = expected.nonempty === browser.nonempty;
    return { kind, selector: label, region, referencePixels: expected.pixels,
      browserPixels: browser.pixels, referenceCoverage: expected.coverage,
      browserCoverage: browser.coverage, delta, tolerance, recordedDelta, recordedTolerance,
      recorded: Boolean(witness.source),
      passed: samePresence && delta <= tolerance && recordedDelta <= recordedTolerance };
  }
  for (const witness of contours) results.push(compare(witness, 'contour'));
  for (const witness of texts) results.push(compare(witness, 'text'));
  const failed = results.filter(function rejected(value) { return !value.passed; });
  return { checked: results.length, passed: failed.length === 0,
    failed: failed.map(function reason(value) {
      return { selector: value.selector, delta: value.delta, tolerance: value.tolerance,
        recordedDelta: value.recordedDelta, recordedTolerance: value.recordedTolerance };
    }), witnesses: results };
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
  for (const segment of segments) {
    for (let y = Math.floor(Math.min(segment.a.y, segment.b.y)); y <= Math.floor(Math.max(segment.a.y, segment.b.y)); y++) {
      for (let x = Math.floor(Math.min(segment.a.x, segment.b.x)); x <= Math.floor(Math.max(segment.a.x, segment.b.x)); x++) {
        const key = `${x},${y}`;
        if (!buckets.has(key)) buckets.set(key, []);
        buckets.get(key).push(segment);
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

/** Convex distance bounds cover entire contour segments, not only sampled endpoints. */
function boundSegmentDistance(a, b, index, tolerance, depth = 0) {
  const midpoint = { x: (a.x + b.x) / 2, y: (a.y + b.y) / 2 };
  let upper = Infinity;
  const radius = Math.ceil(tolerance) + 2;
  for (const segment of nearbySegments(midpoint, index, radius)) {
    upper = Math.min(upper, Math.max(distanceToSegment(a, segment), distanceToSegment(b, segment)));
  }
  if (upper <= tolerance) return upper;
  if (distanceToContour(midpoint, index, radius) > tolerance || depth === 16) return Infinity;
  return Math.max(boundSegmentDistance(a, midpoint, index, tolerance, depth + 1),
    boundSegmentDistance(midpoint, b, index, tolerance, depth + 1));
}

function contourDistance(first, second, tolerance) {
  if (!first.length || !second.length) return first.length === second.length ? 0 : Infinity;
  const firstIndex = segmentIndex(first), secondIndex = segmentIndex(second);
  let upper = 0;
  for (const segment of first) upper = Math.max(upper, boundSegmentDistance(segment.a, segment.b, secondIndex, tolerance));
  for (const segment of second) upper = Math.max(upper, boundSegmentDistance(segment.a, segment.b, firstIndex, tolerance));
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
                       edgeSlack = 0, strokeBand = []) {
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
  const contour = segmentIndex(firstContour);
  const strokeMask = new Set();
  for (const segment of strokeBand) {
    const radius = segment.radius;
    const minX = Math.max(region.x, Math.floor(Math.min(segment.a.x, segment.b.x) - radius));
    const maxX = Math.min(region.x + region.width - 1, Math.ceil(Math.max(segment.a.x, segment.b.x) + radius));
    const minY = Math.max(region.y, Math.floor(Math.min(segment.a.y, segment.b.y) - radius));
    const maxY = Math.min(region.y + region.height - 1, Math.ceil(Math.max(segment.a.y, segment.b.y) + radius));
    for (let gy = minY; gy <= maxY; gy++) {
      for (let gx = minX; gx <= maxX; gx++) {
        if (distanceToSegment({ x: gx + 0.5, y: gy + 0.5 }, segment) <= radius) {
          strokeMask.add((gy - region.y) * region.width + (gx - region.x));
        }
      }
    }
  }
  let maxChannelDeltaOutsideBand = 0;
  for (let index = 0; index < count; index++) {
    const point = { x: index % region.width + 0.5, y: Math.floor(index / region.width) + 0.5 };
    const inBand = strokeMask.has(index) || (allowEdgeBand && category !== 'raster' &&
      distanceToContour(point, contour, Math.ceil(thresholds.maxEdgeDistance + Math.SQRT1_2 + edgeSlack)) <=
        thresholds.maxEdgeDistance + Math.SQRT1_2 + edgeSlack);
    if (!inBand) {
      for (let channel = 0; channel < 4; channel++) {
        maxChannelDeltaOutsideBand = Math.max(maxChannelDeltaOutsideBand,
          Math.abs(first[index * 4 + channel] - second[index * 4 + channel]));
      }
    }
  }
  let perimeter = 0;
  for (const segment of firstContour) perimeter += Math.hypot(segment.a.x - segment.b.x, segment.a.y - segment.b.y);
  const areaDelta = Math.abs(firstArea - secondArea);
  const areaTolerance = perimeter * thresholds.maxEdgeDistance + Math.PI * thresholds.maxEdgeDistance ** 2;
  // Text coverage can be too thin to recover a closed reference contour; the text witness still
  // pins its bounds, fill and font, so fall back to the area certificate there.
  const contourBounded = Number.isFinite(edgeDistance) ? edgeDistance <= thresholds.maxEdgeDistance :
    category === 'text';
  const passed = maxChannelDeltaOutsideBand <= thresholds.maxChannelDelta &&
    (!allowEdgeBand || (contourBounded && areaDelta <= areaTolerance));
  return { region, passed, rasterEdgeDistance: Number.isFinite(edgeDistance) ? edgeDistance : null,
    rasterContourBounded: Number.isFinite(edgeDistance), allowEdgeBand,
    maxChannelDeltaOutsideBand, areaDelta, areaTolerance, referenceArea: firstArea, browserArea: secondArea,
    referenceBounds: contourBounds(firstContour, region), browserBounds: contourBounds(secondContour, region),
    referenceNonempty: firstNonempty, browserNonempty: secondNonempty };
}

function compareImages(reference, actual, item, geometry = { complete: false, witnesses: [] },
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
  const certified = geometry.complete && (geometry.geometryCount > 0 || geometry.textCount > 0) &&
    geometry.textWitnesses.every(function textCertificateValid(value) { return value.passed; }) &&
    geometry.witnesses.every(function certificateValid(value) {
      return value.passed && value.certificate && value.certificate.passed &&
        Number.isFinite(value.certificate.bound) && value.certificate.bound <= item.thresholds.maxEdgeDistance;
    });
  // Samples without pinned witnesses are judged by the declared whole-image thresholds instead of
  // the per-channel delta, which would reject sub-pixel edge movement at keyframe boundaries. A
  // sample that does carry witnesses always uses the certified witness path.
  const metricsPolicy = item.pixelPolicy === 'metrics' && expectedContours.length === 0 &&
    expectedTexts.length === 0;
  const thresholds = { ...item.thresholds, maxEdgeDistance: item.thresholds.maxEdgeDistance * scale };
  const whole = { x: 0, y: 0, width: reference.width, height: reference.height };
  const pixelRegions = item.roi.map(function scaledRegion(region) {
    const x = Math.floor(region.x * scale), y = Math.floor(region.y * scale);
    return { x, y, width: Math.ceil((region.x + region.width) * scale) - x,
      height: Math.ceil((region.y + region.height) * scale) - y, contourColor: region.contourColor };
  });
  const regions = [whole, ...pixelRegions].map(function compareRoi(region) {
    // Glyph antialiasing spreads one device pixel beyond the geometric contour, so text cases get
    // that rasterization slack on top of the certified 0.25px band.
    const edgeSlack = item.category === 'text' ? 2 * scale : 0;
    const strokeBand = [];
    for (const witness of geometry.witnesses) {
      if (!witness.passed || !witness.strokePath || witness.strokePath.length < 2) {
        continue;
      }
      const radius = (witness.strokeWidth || 0) * scale / 2 + item.thresholds.maxEdgeDistance * scale +
        Math.SQRT1_2 + edgeSlack;
      for (let i = 0; i + 1 < witness.strokePath.length; i++) {
        strokeBand.push({ a: witness.strokePath[i], b: witness.strokePath[i + 1], radius });
      }
    }
    return compareRegion(reference, actual, region, thresholds, item.category, certified,
      edgeSlack, strokeBand);
  });
  let passed = metricsPolicy || (regions.every(function passedRegion(region) { return region.passed; }) &&
    (item.category !== 'geometry' || item.expectedEmpty || certified));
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
    pixelPolicy: metricsPolicy ? 'metrics' :
      (certified ? 'certified-edge-band' : 'strict-channel-delta'),
    failureReason: !metricsPolicy && item.category === 'geometry' && !item.expectedEmpty && !certified ?
      'nonempty geometry cases require complete independent contour witnesses' : null,
    regions, colors: colorResults, contours: contourResults, texts: textResults };
}

function gitSha(directory) {
  return execFileSync('git', ['-C', directory, 'rev-parse', 'HEAD'], { encoding: 'utf8' }).trim();
}

function gitDirty(directory) {
  return execFileSync('git', ['-C', directory, 'status', '--porcelain'], { encoding: 'utf8' }).trim() !== '';
}

async function runCase(args, item, time, browser, environment) {
  const suffix = time === null ? 'static' : `t${String(time).replace(/[^a-zA-Z0-9_-]/g, '_')}`;
  const stem = `${item.id}-${item.mode}-${item.rootSelection}-${suffix}`;
  const svgPath = path.join(args.outDir, `${stem}.svg`);
  const shotPath = path.join(args.outDir, `${stem}.browser.png`);
  const refPath = path.join(args.outDir, `${stem}.pagx.png`);
  const diffPath = path.join(args.outDir, `${stem}.diff.png`);
  const resultPath = path.join(args.outDir, `${stem}.result.json`);
  const commands = buildCommands(item, time, svgPath, refPath);
  runPagx(args, commands.exportArgs);
  const referenceMetadata = parseReferenceMetadata(runPagx(args, commands.renderArgs));
  const timeMatches = time === null ? referenceMetadata.time === null :
    Math.fround(referenceMetadata.time) === Math.fround(time);
  if (referenceMetadata.mode !== item.mode || referenceMetadata.rootSelection !== item.rootSelection ||
      !timeMatches || (item.rootSelection === 'named' && referenceMetadata.animationId !== item.animationId)) {
    throw new Error('SVG reference mode root selection or time does not match the exported case');
  }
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
  try {
    await page.route(/^https?:\/\//, rejectExternalResource);
    await page.addInitScript(freezeAtDocumentReady);
    await page.addInitScript({ content: 'globalThis.svgGateCertifyContour = ' + certifyArcContour.toString() + ';' });
    await page.goto(pathToFileURL(svgPath).href, { waitUntil: 'domcontentloaded', timeout: args.timeoutMs });
    state = await page.evaluate(settleSvg,
      { time: referenceMetadata.time, timeoutMs: args.timeoutMs, scale: item.canvas.scale });
    state.geometry = await page.evaluate(inspectSvgGeometry,
      { contours: expectedContours, texts: expectedTexts, maxEdgeDistance: item.thresholds.maxEdgeDistance,
        maxChannelDelta: item.thresholds.maxChannelDelta });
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
  const sourceWitness = correlateWitnessSource(reference, actual, item, expectedContours, expectedTexts);
  const { pixelMetrics } = require(path.join(snapshotRoot, 'eval/compare.js'));
  const metrics = pixelMetrics(refPath, shotPath, diffPath);
  // D6 judges a certified case by the band-outside channel delta and the contour/text
  // certificate; whole-image means are edge-dominated and are only recorded.
  const globalPassed = checks.geometryBoundCertified ||
    (metrics.pixelDiffRatio <= item.thresholds.maxPixelDiff &&
     metrics.meanRgbDelta <= item.thresholds.maxRgbDelta &&
     metrics.ssim >= item.thresholds.minSsim);
  const declaredFonts = [];
  for (const font of item.fonts) declaredFonts.push(await fingerprint(font));
  const resources = [];
  for (const resource of state.resources) resources.push(await resourceFingerprint(resource));
  const browserFontResources = [];
  for (const source of state.fontSources) browserFontResources.push(await resourceFingerprint(source));
  const fontRules = state.fontRules.map(function fontRuleHash(rule) { return { sha256: hashBytes(rule), bytes: Buffer.byteLength(rule) }; });
  const witnessSource = item.witnessSource === 'source' && witnessActive && sourceWitness.checked > 0 &&
    sourceWitness.passed ? 'source' : 'self-seed';
  const sourceFailure = item.witnessSource === 'source' && witnessActive &&
    sourceWitness.checked > 0 && !sourceWitness.passed;
  const result = { case: item, time, witnessSource, witnessActive, sourceWitness,
    svg: svgPath, browserScreenshot: shotPath, reference: refPath,
    diff: diffPath, commands, environment: { ...environment, reference: referenceMetadata, declaredFonts,
      browserFonts: state.fonts, browserFontResources, embeddedFontRules: fontRules, resources, browserGpu: state.browserGpu,
      viewport: { width: 1400, height: 900 }, canvas: { ...item.canvas,
        logicalWidth: state.box.width / item.canvas.scale, logicalHeight: state.box.height / item.canvas.scale,
        pixelWidth: actual.width, pixelHeight: actual.height },
      canvasColorAttributes: state.canvasColorAttributes, deviceScaleFactor: state.deviceScaleFactor },
    box: state.box, metrics, checks, globalPassed,
    failureReason: sourceFailure ? 'witness source correspondence failed' : null,
    passed: checks.passed && globalPassed && !sourceFailure };
  fs.writeFileSync(resultPath, JSON.stringify(result, null, 2));
  return result;
}

/**
 * Seeds one case metadata file from the exported SVG. `--witness-source source` additionally renders
 * the source PAGX reference and stores each witness's source ink signature, so later runs verify the
 * correspondence instead of trusting the self-seeded geometry. Re-seed only after an intentional
 * output change: node test/svg_browser_gate.js --pagx <file> --emit-witnesses <case.json>
 * --witness-source source --time <seconds>
 */
async function emitCaseWitnesses(args, item) {
  const outDir = path.dirname(args.emitWitnesses);
  fs.mkdirSync(outDir, { recursive: true });
  fs.mkdirSync(args.outDir, { recursive: true });
  const time = item.mode === 'static' ? null : item.times[0];
  const svgPath = path.join(args.outDir, item.id + '.witness.svg');
  const refPath = path.join(args.outDir, item.id + '.witness.png');
  const commands = buildCommands(item, time, svgPath, refPath);
  runPagx(args, commands.exportArgs);
  runPagx(args, commands.renderArgs);
  const locked = await lockedChromium();
  const browser = await locked.chromium.launch({ headless: true,
    executablePath: locked.environment.executable.path, args: ['--force-color-profile=srgb'] });
  let witnesses;
  let sourceEvidence = null;
  try {
    const page = await browser.newPage({ viewport: { width: 1400, height: 900 },
      deviceScaleFactor: 1, colorScheme: 'light' });
    await page.addInitScript(freezeAtDocumentReady);
    await page.goto(pathToFileURL(svgPath).href, { waitUntil: 'domcontentloaded', timeout: args.timeoutMs });
    await page.evaluate(settleSvg, { time, timeoutMs: args.timeoutMs, scale: item.canvas.scale });
    witnesses = await page.evaluate(collectCaseWitnesses);
  } finally {
    await browser.close();
  }
  if (args.witnessSource === 'source') {
    // The source raster decides whether each SVG-derived candidate actually exists in the PAGX
    // render; candidates without source ink are rejected instead of being written as expectations.
    const { PNG } = require(path.join(snapshotRoot, 'node_modules/pngjs'));
    const reference = PNG.sync.read(fs.readFileSync(refPath));
    const signatures = [];
    function sign(witness, kind) {
      const region = scaledBoundsRegion(witness.bounds, item.canvas.scale, reference);
      const ink = region.width && region.height ? inkPixels(reference, region) : { pixels: 0, coverage: 0,
        nonempty: false };
      if (!ink.nonempty) {
        throw new Error(`source reference has no ink for ${kind} witness ${witness.selector || witness.text}`);
      }
      witness.source = { pixels: ink.pixels, coverage: ink.coverage };
      signatures.push({ kind, selector: witness.selector || witness.text, pixels: ink.pixels,
        coverage: ink.coverage });
    }
    for (const witness of witnesses.contours) sign(witness, 'contour');
    for (const witness of witnesses.texts) sign(witness, 'text');
    const referenceFingerprint = await fingerprint(refPath);
    sourceEvidence = { reference: { sha256: referenceFingerprint.sha256, bytes: referenceFingerprint.bytes },
      time, signatures };
  }
  const caseValue = { id: item.id, pagx: path.relative(outDir, item.pagx), mode: item.mode,
    times: item.mode === 'animated' ? item.times : undefined, rootSelection: item.rootSelection,
    animationId: item.animationId || undefined, textMode: item.textMode, category: item.category,
    expectedEmpty: false, witnessSource: args.witnessSource === 'source' ? 'source' : 'self-seed',
    witnessTimes: item.mode === 'animated' && item.times.length > 1 ? [time] : undefined,
    canvas: { background: item.canvas.background, scale: item.canvas.scale,
      colorSpace: item.canvas.colorSpace },
    sourceEvidence: sourceEvidence || undefined,
    contours: witnesses.contours, texts: witnesses.texts };
  fs.writeFileSync(args.emitWitnesses, JSON.stringify({ version: 1, cases: [caseValue] }, null, 2) + '\n');
  normalizeCase(caseValue, outDir, {}, true);
  console.log('wrote ' + args.emitWitnesses + ' (' + witnesses.contours.length + ' contours, ' +
    witnesses.texts.length + ' texts, witnessSource=' + caseValue.witnessSource + ')');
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
function writeMarkdownReport(summary, outDir) {
  const lines = ['# SVG browser gate', '',
    `passed: ${summary.passed}`, ''];
  const sources = summary.witnessSources;
  lines.push(`witnessSources: source=${sources.source} self-seed=${sources.selfSeed}`, '');
  lines.push('| case | time | matrix labels | witnessSource | pixelDiff | meanRgbDelta | ssim | passed | failure |');
  lines.push('|---|---|---|---|---|---|---|---|---|');
  for (const result of summary.results) {
    if (result.error) {
      lines.push(`| ${result.case.id} | ${result.time} | | | | | | false | ${result.error.replace(/\|/g, '\\|')} |`);
      continue;
    }
    const metrics = result.metrics || {};
    const failure = result.failureReason || result.checks.failureReason || '';
    lines.push(`| ${result.case.id} | ${result.time} | ${sampleLabels(result.case, result.time).join(' ')} | ` +
      `${result.witnessSource} | ${metrics.pixelDiffRatio} | ${metrics.meanRgbDelta} | ${metrics.ssim} | ` +
      `${result.passed} | ${failure.replace(/\|/g, '\\|')} |`);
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
    console.log('svg_browser_gate: --cases metadata.json | --pagx file [--time seconds] [--root-selection default|named|all] [--animation-id id] [--times-from-animation] [--witness-source source|self-seed] [--validate-cases]');
    return 0;
  }
  if (args.emitWitnesses) {
    const input = args.inputs.length ? args.inputs[0] :
      path.join(repoRoot, 'resources/layout/constraint_textbox.pagx');
    const stem = path.basename(input, path.extname(input)).replace(/[^a-zA-Z0-9_-]/g, '_');
    const value = { pagx: input, id: stem };
    if (args.defaults.times) value.times = args.defaults.times;
    const item = normalizeCase(value, process.cwd(),
      { ...args.defaults, category: args.defaults.category || 'text' }, false);
    await emitCaseWitnesses(args, item);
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
    environment = { ...locked.environment, browserVersion: version, nodeVersion: process.version,
      platform: process.platform, architecture: process.arch, repoSha: gitSha(repoRoot), repoDirty: gitDirty(repoRoot),
      tgfxSha: gitSha(path.join(repoRoot, 'third_party/tgfx')), tgfxDirty: gitDirty(path.join(repoRoot, 'third_party/tgfx')),
      pagxExecutable: await fingerprint(args.pagxBin) };
    for (const item of cases) {
      for (const time of item.times) {
        try {
          const result = await runCase(args, item, time, browser, environment);
          results.push(result);
          if (!result.passed && status !== 2) status = 1;
        } catch (error) {
          results.push({ case: item, time, witnessSource: 'self-seed', witnessActive: false,
            sourceWitness: null, passed: false, error: error.message,
            stderr: error.stderr ? error.stderr.toString() : undefined });
          status = 2;
        }
      }
    }
  } finally {
    await browser.close();
  }
  const witnessSources = { source: 0, selfSeed: 0 };
  let samples = 0;
  for (const result of results) {
    if (result.witnessSource === 'source') witnessSources.source++;
    else witnessSources.selfSeed++;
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
      return { case: result.case.id, time: result.time, witnessSource: result.witnessSource,
        passed: result.passed, error: result.error,
        failureReason: result.failureReason || (result.checks ? result.checks.failureReason : null) };
    }) }, null, 2));
  return status;
}

module.exports = { parseArgs, normalizeCase, loadCases, buildCommands, parseReferenceMetadata,
  compareRegion, compareImages, certifyArcContour, contourDistance, contourSegments,
  animationMetadata, animationTimeMatrix, correlateWitnessSource };
if (require.main === module) {
  main().then(function finished(status) { process.exitCode = status; }, function failed(error) {
    console.error('svg_browser_gate: ' + error.message);
    process.exitCode = 2;
  });
}
