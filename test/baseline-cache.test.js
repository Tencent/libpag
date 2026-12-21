// Copyright (C) 2026 Tencent. All rights reserved.
const assert = require('node:assert/strict');
const { spawnSync } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');
const { ValidateCache } = require('./baseline-cache');

function Cache(version, md5) {
  return { version: JSON.stringify(version), md5: JSON.stringify(md5) };
}

function ValidateInvalid(cache) {
  return function validate() { ValidateCache(cache); };
}

function TempDirectory(t) {
  const root = path.join(__dirname, '.cache');
  fs.mkdirSync(root, { recursive: true });
  const directory = fs.mkdtempSync(path.join(root, 'baseline-validator-'));
  t.after(function cleanup() { fs.rmSync(directory, { recursive: true, force: true }); });
  return directory;
}

function WriteCache(directory, cache) {
  fs.writeFileSync(path.join(directory, 'version.json'), cache.version);
  fs.writeFileSync(path.join(directory, 'md5.json'), cache.md5);
}

function RunValidator(directory) {
  return spawnSync(process.execPath, [path.join(__dirname, 'baseline-cache.js'), directory],
    { encoding: 'utf8' });
}

test('native cache allows a digest subset across backends and nested keys', function () {
  const cache = Cache({ suite: { image: 'v1', otherBackend: 'v2', nested: { data: 'v3' } } },
    { suite: { image: 'a'.repeat(32), nested: { data: 'b'.repeat(32) } } });
  ValidateCache(cache);
});

test('native cache rejects orphan digests at every depth', function () {
  for (const md5 of [{ orphan: 'a'.repeat(32) }, { suite: { newImage: 'a'.repeat(32) } },
    { suite: { nested: { newData: 'a'.repeat(32) } } }]) {
    assert.throws(ValidateInvalid(Cache({ suite: { nested: { data: 'v1' } } }, md5)),
      /Incomplete baseline cache/);
  }
});

test('native cache rejects empty malformed and invalid metadata', function () {
  const valid = Cache({ suite: { image: 'v1' } }, { suite: { image: 'a'.repeat(32) } });
  for (const cache of [{ version: '{}', md5: '{}' }, { ...valid, md5: '{' },
    Cache({ suite: { image: '' } }, { suite: { image: 'a'.repeat(32) } }),
    Cache({ suite: { image: 'v1' } }, { suite: { image: 42 } }),
    Cache({ suite: { image: 'v1' } }, { suite: { image: 'invalid-md5' } }),
    Cache(['v1'], { suite: { image: 'a'.repeat(32) } })]) {
    assert.throws(ValidateInvalid(cache));
  }
});

test('native cache rejects invalid ledger siblings despite a registered digest', function () {
  const md5 = { suite: { image: 'a'.repeat(32) } };
  for (const value of ['', 42, null, false, ['v1']]) {
    const versions = { suite: { image: 'v1', nested: { invalid: value } } };
    assert.throws(ValidateInvalid(Cache(versions, md5)), /Invalid baseline object/);
  }
  for (const key of ['', '__proto__', 'constructor', 'prototype']) {
    const versions = { suite: { image: 'v1', [key]: 'v2' } };
    assert.throws(ValidateInvalid(Cache(versions, md5)), /Invalid baseline key/);
  }
});

test('native cache permits empty object branches without requiring their digests', function () {
  ValidateCache(Cache({ suite: { image: 'v1', unused: {} } },
    { suite: { image: 'a'.repeat(32) } }));
});

test('native CLI rejects a historical orphan cache and accepts its repaired subset', function (t) {
  const directory = TempDirectory(t);
  const versions = { suite: { image: 'v1', otherBackend: 'v2' } };
  WriteCache(directory, Cache(versions, { suite: { image: 'a'.repeat(32), orphan: 'b'.repeat(32) } }));
  const rejected = RunValidator(directory);
  assert.equal(rejected.status, 1);
  assert.match(rejected.stderr, /Incomplete baseline cache: suite\/orphan/);
  WriteCache(directory, Cache(versions, { suite: { image: 'a'.repeat(32) } }));
  assert.equal(RunValidator(directory).status, 0);
});

test('native CLI rejects missing files and extra arguments', function (t) {
  const directory = TempDirectory(t);
  assert.equal(RunValidator(directory).status, 1);
  const result = spawnSync(process.execPath, [path.join(__dirname, 'baseline-cache.js')],
    { encoding: 'utf8' });
  assert.equal(result.status, 1);
  assert.match(result.stderr, /Usage/);
});
