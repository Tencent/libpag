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
