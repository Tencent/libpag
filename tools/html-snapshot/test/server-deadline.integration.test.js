// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
'use strict';
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn } = require('node:child_process');

test('HTTP deadlines cancel native work, reject invalid output and isolate concurrent/disconnected requests', async () => {
  const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'pagx-http-deadline-'));
  const native = path.join(directory, 'native.js');
  fs.writeFileSync(native, `#!${process.execPath}
const fs = require('node:fs'), args = process.argv.slice(2);
const input = fs.readFileSync(args[args.indexOf('--input') + 1], 'utf8');
if (input.includes('bad-output')) fs.writeFileSync(args[args.indexOf('--output') + 1], '<html/>');
else setInterval(() => {}, 1000);
`);
  fs.chmodSync(native, 0o755);
  const child = spawn(process.execPath, ['-e',
    `require('./server').startServer({host:'127.0.0.1',port:0,browserEngine:'puppeteer',maxBodyBytes:1048576,pagxBin:${JSON.stringify(native)}})`],
  { cwd: path.resolve(__dirname, '..'), env: { ...process.env, HTML_SNAPSHOT_TIMEOUT_MS: '6000', HTML_SNAPSHOT_SETTLE_TIMEOUT_MS: '4000' } });
  let logs = '';
  const closed = new Promise(resolve => child.once('close', resolve));
  const started = new Promise((resolve, reject) => {
    const data = value => { logs += value; const match = logs.match(/listening on (http:\/\/[^\s]+)/); if (match) resolve(match[1]); };
    child.stdout.on('data', data); child.stderr.on('data', data);
    child.once('error', reject); child.once('exit', () => reject(new Error(logs)));
  });
  try {
    const origin = await started;
    const request = (format, text, options = {}, signal) => fetch(origin + '/snapshot', {
      method: 'POST', headers: { 'Content-Type': 'application/json', Accept: 'application/json' },
      body: JSON.stringify({ html: `<!doctype html><body><p>${text}</p></body>`, format,
        options: { waitMs: 0, inlineIconFonts: false, ...options } }), signal,
    });
    const waitForActiveRequests = async expected => {
      const signal = AbortSignal.timeout(5000);
      let active;
      while (!signal.aborted) {
        const health = await (await fetch(origin + '/health', { signal })).json();
        active = health.activeRequests;
        if (active === expected) return;
        await new Promise(resolve => setTimeout(resolve, 25));
      }
      throw new Error(`Expected ${expected} active requests, got ${active}\n${logs}`);
    };
    const [blocked, unaffected] = await Promise.all([request('pagx', 'stalled native'), request('html', 'another request')]);
    expect(blocked.status).toBe(408);
    expect((await blocked.json()).error).toMatch(/timed out during import/);
    expect(unaffected.status).toBe(200);
    const body = await unaffected.json();
    expect(body.html).toContain('another request');
    expect(['ready', 'partial']).toContain(body.readiness.status);
    expect(unaffected.headers.get('X-Snapshot-Readiness')).toBe(body.readiness.status);
    const malformed = await request('pagx', 'bad-output');
    expect(malformed.status).toBe(502);
    expect((await malformed.json()).error).toMatch(/invalid PAGX/);
    const tooLarge = await request('html', '<canvas width="8192" height="4096"></canvas>');
    expect(tooLarge.status).toBe(413);
    expect((await tooLarge.json()).error).toMatch(/pixel limit/);
    const controller = new AbortController();
    const cancelled = request('html', 'disconnect', { waitMs: 10000 }, controller.signal).catch(error => error);
    // Wait for acceptance before disconnecting. A client-side abort does not
    // imply that the server has already finished releasing the request.
    await waitForActiveRequests(1);
    controller.abort();
    expect((await cancelled).name).toBe('AbortError');
    const next = await request('html', 'still available');
    expect(next.status).toBe(200);
    expect((await next.json()).html).toContain('still available');
    await waitForActiveRequests(0);
  } finally {
    if (child.exitCode === null && child.signalCode === null) child.kill('SIGTERM');
    await closed;
    fs.rmSync(directory, { recursive: true, force: true });
  }
  expect(logs).toContain('Snapshot client disconnected');
  expect(logs).not.toMatch(/cleanup did not complete/);
}, 40000);
