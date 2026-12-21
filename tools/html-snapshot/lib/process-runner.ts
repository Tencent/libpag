// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
import * as fs from 'node:fs';
import { spawn } from 'node:child_process';
import { trackCliResource, throwIfCancelled } from './cli-lifecycle';
import type { ConversionTask } from './conversion-task';

export interface ProcessOptions {
  stderrPath?: string;
  task?: ConversionTask;
  timeoutMs?: number;
  killGraceMs?: number;
  env?: NodeJS.ProcessEnv;
}

export interface ProcessResult {
  code: number | null;
  durationMs: number;
  stdout: string;
  stderr: string;
}

// Keep both the initial context and the final error. Decode after joining chunks so split
// UTF-8 sequences survive. Each stream holds at most two windows plus one pipe chunk.
class Diagnostics {
  private static readonly window = 256 * 1024;
  private head: Buffer[] = [];
  private first = 0;
  private tail: Buffer[] = [];
  private last = 0;
  private truncated = false;
  private fd?: number;

  constructor(path?: string) {
    if (path) {
      try { this.fd = fs.openSync(path, 'w'); } catch { /* optional log */ }
    }
  }

  append(chunk: Buffer | string) {
    const data = Buffer.isBuffer(chunk) ? chunk : Buffer.from(chunk);
    if (this.fd !== undefined) {
      try { fs.writeFileSync(this.fd, data); } catch { this.close(); }
    }
    const size = Math.min(data.length, Diagnostics.window - this.first);
    if (size) {
      this.head.push(data.subarray(0, size));
      this.first += size;
    }
    if (size === data.length) return;
    this.tail.push(data.subarray(size));
    this.last += data.length - size;
    if (this.last > Diagnostics.window) {
      this.truncated = true;
      while (this.last - this.tail[0].length >= Diagnostics.window) this.last -= this.tail.shift()!.length;
    }
  }

  close() {
    if (this.fd === undefined) return;
    try { fs.closeSync(this.fd); } catch { /* preserve process status */ }
    this.fd = undefined;
  }

  text() {
    if (!this.truncated) return Buffer.concat([...this.head, ...this.tail]).toString();
    const head = Buffer.concat(this.head).toString().replace(/\uFFFD$/, '');
    const tail = Buffer.concat(this.tail).subarray(-Diagnostics.window).toString().replace(/^\uFFFD+/, '');
    return head + '\n[output truncated]\n' + tail;
  }
}

export function runProcess(command: string, args: string[], options: ProcessOptions = {}): Promise<ProcessResult> {
  throwIfCancelled();
  const { task, killGraceMs = 5000 } = options;
  const useProcessGroup = process.platform !== 'win32';
  task?.checkpoint();
  const timeoutMs = task?.remaining(options.timeoutMs ?? Infinity) ?? options.timeoutMs ?? 180000;
  return new Promise((resolve, reject) => {
    const started = performance.now();
    let child: ReturnType<typeof spawn>;
    const stdout = new Diagnostics(), stderr = new Diagnostics(options.stderrPath);
    let timer: ReturnType<typeof setTimeout> | undefined;
    let killTimer: ReturnType<typeof setTimeout> | undefined;
    let stopped = false, exited = false;
    let releaseCli = () => {};
    let releaseExit!: () => void;
    const exit = new Promise<void>(done => { releaseExit = done; });
    task?.trackCleanup(exit);
    const result = (code: number | null): ProcessResult => ({ code, stdout: stdout.text(), stderr: stderr.text(),
      durationMs: Math.round(performance.now() - started) });
    const finish = () => {
      if (exited) return;
      exited = true;
      stderr.close();
      clearTimeout(timer);
      clearTimeout(killTimer);
      task?.signal.removeEventListener('abort', abort);
      releaseCli();
      releaseExit();
    };
    // A wrapper can exit while its descendants still hold the output pipes.
    // Signal only the group we created, including on escalation after the leader exits.
    const signal = (name: 'SIGTERM' | 'SIGKILL') => {
      if (useProcessGroup && child.pid && child.pid > 1) {
        try { process.kill(-child.pid, name); return; }
        catch (error) {
          if ((error as NodeJS.ErrnoException).code !== 'ESRCH') stderr.append(`\n${String(error)}`);
        }
      }
      try { child.kill(name); } catch (error) { stderr.append(`\n${String(error)}`); }
    };
    const stop = () => {
      if (stopped || exited) return;
      stopped = true;
      clearTimeout(timer);
      signal('SIGTERM');
      if (exited) return;
      killTimer = setTimeout(() => {
        signal('SIGKILL');
        if (task?.signal.aborted) reject(task.signal.reason);
        else resolve(result(null));
      }, killGraceMs);
    };
    const abort = () => stop();
    try {
      child = spawn(command, args, {
        stdio: ['ignore', 'pipe', 'pipe'], env: options.env ?? process.env, detached: useProcessGroup,
      });
    }
    catch (error) { stderr.append(`\n${String(error)}`); finish(); resolve(result(null)); return; }
    child.stdout?.on('data', (data: Buffer) => { stdout.append(data); });
    child.stderr?.on('data', (data: Buffer) => { stderr.append(data); });
    child.on('error', (error: Error) => {
      stderr.append(`\n${error.message}`);
      if (!child.pid) { finish(); resolve(result(null)); }
      else stop();
    });
    child.on('close', (code: number | null) => {
      finish();
      if (task?.signal.aborted) reject(task.signal.reason);
      else resolve(result(stopped ? null : code));
    });
    releaseCli = trackCliResource(stop);
    task?.signal.addEventListener('abort', abort, { once: true });
    timer = setTimeout(() => {
      stderr.append(`\n[pipeline] killed by timeout (${timeoutMs}ms)`);
      stop();
    }, timeoutMs);
    if (task?.signal.aborted) abort();
  });
}
