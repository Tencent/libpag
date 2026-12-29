// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
'use strict';

const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

let dir, file;
const previous = { 'html-cli': { ssimMean: 0.9, pdMean: 0.02, rgbMean: 3, cases: 10 } };
const header = 'name,ssim,pixelDiffRatio,meanRgbDelta,error\n';
function summarize(...args) {
  return spawnSync(process.execPath, [
    path.resolve(__dirname, '../eval/summary.js'), '--out', dir, '--baseline', file, 'html-ui', ...args,
  ], { encoding: 'utf8' });
}
function report(rows) {
  fs.writeFileSync(path.join(dir, 'html-ui', 'report.csv'), header + rows);
}
beforeEach(() => {
  dir = fs.mkdtempSync(path.join(os.tmpdir(), 'pagx-summary-'));
  file = path.join(dir, 'baseline.json');
  fs.mkdirSync(path.join(dir, 'html-ui'));
  fs.writeFileSync(file, JSON.stringify({ corpora: previous }));
});
afterEach(() => fs.rmSync(dir, { recursive: true, force: true }));

test('seeding a new corpus retains other means and gates subsequent runs', () => {
  report('one,0.9,0.02,3,\ntwo,1,0,1,\n');
  expect(summarize('--update-baseline').status).toBe(0);
  expect(JSON.parse(fs.readFileSync(file, 'utf8')).corpora).toEqual({
    ...previous, 'html-ui': { ssimMean: 0.95, pdMean: 0.01, rgbMean: 2, cases: 2 },
  });
  expect(summarize().status).toBe(0);
  report('one,0.2,0.02,3,\ntwo,1,0,1,\n');
  const regression = summarize();
  expect(regression.status).toBe(1);
  expect(regression.stdout).toContain('html-ui: FAIL');
});

test('a missing or failed case cannot replace a verified corpus mean', () => {
  report('one,0.9,0.02,3,\n');
  expect(summarize('--update-baseline', 'html-missing').status).toBe(1);
  report('one,0.9,0.02,3,\ntwo,,,,render failed\n');
  expect(summarize('--update-baseline').status).toBe(1);
  report('one,0.9,0.02,3,\ntwo,,0.01,2,\n');
  expect(summarize('--update-baseline').status).toBe(1);
  expect(JSON.parse(fs.readFileSync(file, 'utf8')).corpora).toEqual(previous);
});

test('a corrupt baseline is never replaced by a successful run', () => {
  report('one,1,0,0,\n');
  fs.writeFileSync(file, '{invalid');
  const result = summarize('--update-baseline');
  expect(result.status).toBe(1);
  expect(result.stderr).toContain('unreadable HTML evaluation baseline');
  expect(fs.readFileSync(file, 'utf8')).toBe('{invalid');
});

test('a complete run retains a custom tolerance on the updated corpus', () => {
  const tolerance = { ssim: 0.002, pd: 0.001, rgb: 0.3 };
  fs.writeFileSync(file, JSON.stringify({ corpora: { ...previous, 'html-ui': { tolerance } } }));
  report('one,1,0,0,\n');
  expect(summarize('--update-baseline').status).toBe(0);
  expect(JSON.parse(fs.readFileSync(file, 'utf8')).corpora['html-ui']).toEqual({
    cases: 1, ssimMean: 1, pdMean: 0, rgbMean: 0, tolerance,
  });
});

// Isolate the driver from npm, the browser and the checkout's real reports and baseline.
const driverTest = process.platform === 'win32' ? test.skip : test;
driverTest.each([
  ['1', '--only sample', 1, false], ['true', '--only sample', 1, false],
  ['1', '--only=sample', 1, false], ['false', '--only sample', 0, false],
  ['0', '', 0, false], ['', '', 0, false], ['invalid', '', 2, false],
  ['true', '', 0, true], ['1', '', 0, true],
])('driver update=%j args=%j guards the complete run', (flag, args, status, update) => {
  const write = (name, body) => {
    const target = path.join(dir, name);
    fs.mkdirSync(path.dirname(target), { recursive: true });
    fs.writeFileSync(target, '#!/usr/bin/env bash\n' + body + '\n', { mode: 0o755 });
  };
  const script = 'test/run_html_eval.sh';
  write(script, fs.readFileSync(path.resolve(__dirname, '../../..', script), 'utf8'));
  fs.mkdirSync(path.join(dir, 'resources/html/cases'), { recursive: true });
  write('bin/npm', 'touch "$ROOT_DIR/installed"');
  write('bin/node', 'printf "%s\\n" "$@" > "$ROOT_DIR/summary-args"');
  write('tools/html-snapshot/eval/run.sh', [
    'out="$ROOT_DIR/tools/html-snapshot/eval/out/html-cases"',
    'mkdir -p "$out"',
    'touch "$out"/{report.csv,report.md,index.html}',
  ].join('\n'));
  const result = spawnSync('bash', [script, 'cases'], { cwd: dir, encoding: 'utf8',
    env: { ...process.env, ROOT_DIR: dir, PATH: path.join(dir, 'bin') + ':' + process.env.PATH,
      PAGX_BIN: process.execPath, BROWSER_ENGINE: 'puppeteer', HTML_EVAL_UPDATE_BASELINE: flag, EVAL_EXTRA_ARGS: args } });
  expect(result.status).toBe(status);
  expect(fs.existsSync(path.join(dir, 'installed'))).toBe(status === 0);
  const summary = path.join(dir, 'summary-args');
  expect(fs.existsSync(summary)).toBe(status === 0);
  if (!status) expect(fs.readFileSync(summary, 'utf8').split('\n').includes('--update-baseline')).toBe(update);
});
