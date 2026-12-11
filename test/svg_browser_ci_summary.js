#!/usr/bin/env node
/**
 * Collects every SVG browser gate result directory and prints the failing samples together with
 * their pixel metrics, so a CI log shows the actual diff instead of only a non-zero exit code.
 */
'use strict';

const fs = require('fs');
const path = require('path');

function usage() {
  console.log('svg_browser_ci_summary: --out <summary.md> <gate-output-dir>...');
}

function parseArgs(argv) {
  const args = { out: null, dirs: [] };
  for (let index = 0; index < argv.length; index++) {
    const value = argv[index];
    if (value === '--help') {
      usage();
      process.exit(0);
    } else if (value === '--out') {
      if (index + 1 >= argv.length) throw new Error('--out requires a path');
      args.out = path.resolve(argv[++index]);
    } else if (value.startsWith('-')) {
      throw new Error(`unknown option '${value}'`);
    } else {
      args.dirs.push(path.resolve(value));
    }
  }
  if (!args.dirs.length) throw new Error('at least one gate output directory is required');
  return args;
}

function readResults(directory) {
  const file = path.join(directory, 'results.json');
  if (!fs.existsSync(file)) return { directory, results: null };
  return { directory, results: JSON.parse(fs.readFileSync(file, 'utf8')) };
}

function failureLine(result) {
  const caseId = result.case && result.case.id ? result.case.id : 'unknown';
  if (result.error) return `- ${caseId} t=${result.time}: ${result.error}`;
  const metrics = result.metrics || {};
  const reason = result.failureReason ||
    (result.checks && result.checks.failureReason) ||
    (result.sourceWitness && !result.sourceWitness.passed ?
      `witness source correspondence failed: ${JSON.stringify(result.sourceWitness.failed)}` : '');
  const details = `pixelDiff=${metrics.pixelDiffRatio} meanRgbDelta=${metrics.meanRgbDelta} ` +
    `ssim=${metrics.ssim} witnessSource=${result.witnessSource}`;
  return `- ${caseId} t=${result.time}: ${details} ${reason} ` +
    `diff=${result.diff ? path.relative(process.cwd(), result.diff) : ''}`;
}

function main() {
  const args = parseArgs(process.argv.slice(2));
  const lines = ['# SVG browser gate summary', ''];
  let failed = 0;
  let samples = 0;
  for (const directory of args.dirs) {
    const loaded = readResults(directory);
    const name = path.relative(process.cwd(), directory) || directory;
    if (!loaded.results) {
      lines.push(`## ${name}: missing results.json`);
      console.log(`::error::missing ${path.join(directory, 'results.json')}`);
      failed++;
      continue;
    }
    const summary = loaded.results;
    const sources = summary.witnessSources || { source: 0, missing: 0 };
    const matrix = summary.timeMatrix || { samples: 0, labels: [] };
    const failures = (summary.results || []).filter(function rejected(result) {
      return !result.passed;
    });
    samples += (summary.results || []).length;
    failed += failures.length;
    if (summary.passed !== true && failures.length === 0) failed++;
    if (!Array.isArray(summary.results) || summary.results.length === 0) failed++;
    lines.push(`## ${name}: passed=${summary.passed} samples=${(summary.results || []).length} ` +
      `witnessSource(source=${sources.source}, missing=${sources.missing}) ` +
      `matrixSamples=${matrix.samples} labels=${matrix.labels.join(',')}`);
    for (const failure of failures) {
      lines.push(failureLine(failure));
      console.log(`::error::${failureLine(failure).slice(2)}`);
    }
    lines.push('');
  }
  lines.push(`total samples=${samples} failed=${failed}`);
  const markdown = lines.join('\n') + '\n';
  if (args.out) {
    fs.mkdirSync(path.dirname(args.out), { recursive: true });
    fs.writeFileSync(args.out, markdown);
  }
  console.log(markdown);
  return failed === 0 ? 0 : 1;
}

module.exports = { parseArgs, readResults, failureLine };
if (require.main === module) {
  try {
    process.exitCode = main();
  } catch (error) {
    console.error('svg_browser_ci_summary: ' + error.message);
    process.exitCode = 2;
  }
}
