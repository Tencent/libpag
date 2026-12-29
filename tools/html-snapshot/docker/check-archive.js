// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
'use strict';
const assert = require('node:assert/strict');
const { execFileSync } = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { setTimeout: delay } = require('node:timers/promises');
const { DOMParser } = require('@xmldom/xmldom');
const { PNG } = require('pngjs');
const { readZip, writeZip } = require('../test/archive-helpers');

const docker = (...args) => execFileSync('docker', args, { encoding: 'utf8', timeout: 60000 }).trim();

async function verify(origin, dir) {
  for (let attempt = 0; attempt < 60; attempt++) {
    const health = await fetch(origin + '/health', { signal: AbortSignal.timeout(1000) }).catch(() => null);
    if (health?.ok) break;
    if (attempt === 59) throw new Error('Service did not start');
    await delay(500);
  }

  const pixel = [24, 87, 209, 255];
  const tile = new PNG({ width: 32, height: 32 });
  tile.data.fill(Buffer.from(pixel));
  const input = await writeZip(path.join(dir, 'in.zip'), {
    'index.html': '<!doctype html><body style="margin:0;width:96px;height:64px">' +
      '<img src="assets/tile.png" style="display:block;width:32px;height:32px"></body>',
    'assets/tile.png': PNG.sync.write(tile),
  });
  const response = await fetch(origin + '/snapshot-archive?render=true', {
    method: 'POST', headers: { 'Content-Type': 'application/zip' },
    body: fs.readFileSync(input), signal: AbortSignal.timeout(120000),
  });
  if (response.status !== 200) throw new Error('HTTP ' + response.status + ' ' + await response.text());
  const output = path.join(dir, 'out.zip');
  fs.writeFileSync(output, Buffer.from(await response.arrayBuffer()));
  const entries = await readZip(output);
  const manifest = JSON.parse(entries.get('import-manifest.json'));
  assert.equal(response.headers.get('x-snapshot-status'), 'complete', JSON.stringify(manifest));
  assert.equal(response.headers.get('x-snapshot-pages'), '1');
  assert.equal(manifest.status, 'complete');
  assert.equal(manifest.outputs.length, 1);
  const [page] = manifest.outputs;
  assert.equal(page.source, 'index.html');
  assert.equal(page.status, 'complete');
  const xml = new DOMParser({ onError: (level, message) => { throw new Error(level + ' ' + message); } })
    .parseFromString(entries.get(page.pagx).toString(), 'application/xml');
  assert.equal(xml.documentElement.tagName, 'pagx');
  assert.ok(xml.getElementsByTagName('Image').length > 0);
  const rendered = PNG.sync.read(entries.get(page.png));
  assert.deepEqual([rendered.width, rendered.height], [96, 64]);
  const at = (16 * rendered.width + 16) * 4;
  assert.deepEqual([...rendered.data.subarray(at, at + 4)], pixel);
  console.log('Verified a complete ZIP import, PAGX document and rendered local image.');
}

async function main() {
  const [image, binary, profile] = process.argv.slice(2);
  if (!image || !binary || !profile) throw new Error('Usage: node docker/check-archive.js IMAGE PAGX SECCOMP_JSON');
  const executable = fs.realpathSync(binary);
  fs.accessSync(executable, fs.constants.X_OK);
  const containerBinary = '/usr/local/bin/pagx';
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'html-archive-smoke-'));
  let id;
  try {
    id = docker('run', '--detach', '--shm-size=1g', '--publish', '127.0.0.1::8787',
      '--security-opt', 'seccomp=' + fs.realpathSync(profile),
      '--volume', `${executable}:${containerBinary}:ro`, image);
    assert.notEqual(docker('exec', id, 'id', '-u'), '0');
    // Check the mounted binary with the container's loader before submitting a ZIP.
    console.log(docker('exec', id, containerBinary, '--version'));
    const address = docker('port', id, '8787/tcp');
    assert.match(address, /^127\.0\.0\.1:\d+$/);
    await verify('http://' + address, dir);
  } catch (error) {
    if (id) execFileSync('docker', ['logs', id], { stdio: 'inherit' });
    throw error;
  } finally {
    if (id) docker('rm', '--force', id);
    fs.rmSync(dir, { recursive: true, force: true });
  }
}

main().catch(error => { console.error(error); process.exitCode = 1; });
