// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
'use strict';
const childProcess = require('node:child_process');
const { EventEmitter, once } = require('node:events');
const { ConversionTask } = require('../dist/lib/conversion-task');
const { runProcess } = require('../dist/lib/process-runner');

afterEach(() => { jest.restoreAllMocks(); jest.useRealTimers(); });

test('cancelled tasks never spawn a native process', async () => {
  const spawn = jest.spyOn(childProcess, 'spawn');
  const task = new ConversionTask();
  const reason = new Error('cancelled');
  task.abort(reason);
  try { expect(() => runProcess('/unused', [], { task })).toThrow(reason); }
  finally { await task.finish(); }
  expect(spawn).not.toHaveBeenCalled();
});

test('cancellation terminates a real child and waits for its actual exit', async () => {
  const original = childProcess.spawn;
  let ready, child;
  const started = new Promise(resolve => { ready = resolve; });
  jest.spyOn(childProcess, 'spawn').mockImplementation((...args) => {
    child = original(...args);
    child.stderr.on('data', () => ready());
    return child;
  });
  const task = new ConversionTask();
  const reason = new Error('request cancelled');
  try {
    const result = runProcess(process.execPath, ['-e', 'process.stderr.write("ready");setInterval(()=>{},1000)'], { task })
      .catch(error => error);
    await started;
    task.abort(reason);
    expect(await result).toBe(reason);
    expect(await task.finish()).toBe(true);
    expect(() => process.kill(child.pid, 0)).toThrow();
  } finally {
    if (child && child.exitCode === null && child.signalCode === null) child.kill('SIGKILL');
    await task.finish();
  }
});

(process.platform === 'win32' ? test.skip : test)('cancellation closes pipes inherited by a running grandchild', async () => {
  const spawn = jest.spyOn(childProcess, 'spawn');
  const task = new ConversionTask();
  const reason = new Error('request cancelled');
  // Cancel only after the shell has forked a process holding both pipes.
  const result = runProcess('/bin/sh', ['-c', 'sleep 3 & echo ready >&2; wait'], { task, killGraceMs: 100 })
    .catch(error => error);
  const child = spawn.mock.results[0].value;
  try {
    await once(child.stderr, 'data');
    task.abort(reason);
    expect(await result).toBe(reason);
    expect(await task.finish(1000)).toBe(true);
  } finally {
    await task.finish();
  }
});

test('a failed kill does not release files while the process may still use them', async () => {
  jest.useFakeTimers();
  const child = Object.assign(new EventEmitter(), {
    pid: 123, stdout: new EventEmitter(), stderr: new EventEmitter(),
    kill: jest.fn(() => { child.emit('error', new Error('EPERM')); return false; }),
  });
  jest.spyOn(childProcess, 'spawn').mockReturnValue(child);
  const kill = jest.spyOn(process, 'kill').mockImplementation(() => { throw new Error('EPERM'); });
  const task = new ConversionTask({ totalMs: 100, settleMs: 30 });
  const cleanup = jest.fn(async () => {});
  const result = runProcess('/fake', [], { task, killGraceMs: 10 }).catch(error => error);
  task.abort(new Error('cancelled'));
  task.deferCleanup(cleanup);
  await jest.advanceTimersByTimeAsync(10);
  if (process.platform !== 'win32') {
    expect(kill.mock.calls).toEqual([[-child.pid, 'SIGTERM'], [-child.pid, 'SIGKILL']]);
  }
  expect(child.kill.mock.calls).toEqual([['SIGTERM'], ['SIGKILL']]);
  expect(await result).toEqual(new Error('cancelled'));
  const finishing = task.finish(20);
  await jest.advanceTimersByTimeAsync(20);
  expect(await finishing).toBe(false);
  expect(cleanup).not.toHaveBeenCalled();
  child.emit('close', null);
  expect(await task.finish()).toBe(true);
  expect(cleanup).toHaveBeenCalledTimes(1);
  expect(jest.getTimerCount()).toBe(0);
});

test('large child diagnostics retain both ends and stream the complete log to disk', async () => {
  const fs = require('node:fs');
  const path = require('node:path');
  const dir = fs.mkdtempSync(path.join(require('node:os').tmpdir(), 'pagx-diagnostics-'));
  const stderrPath = path.join(dir, 'stderr');
  try {
    const result = await runProcess(process.execPath, ['-e',
      "for(const stream of [process.stdout,process.stderr])stream.write('start'+'文'.repeat(500000)+'end')"], { stderrPath });
    expect(result.code).toBe(0);
    for (const text of [result.stdout, result.stderr]) {
      expect(text).toMatch(/^start文+\n\[output truncated\]\n文+end$/);
      expect(Buffer.byteLength(text)).toBeLessThan(525000);
    }
    expect(fs.readFileSync(stderrPath, 'utf8')).toBe('start' + '文'.repeat(500000) + 'end');
  } finally { fs.rmSync(dir, { recursive: true }); }
});
