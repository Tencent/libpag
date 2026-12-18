// Copyright (C) 2026 Tencent. All rights reserved.
// Licensed under the Apache License, Version 2.0.

import type { BrowserResponse, EngineName, Page } from './browser-engine';
import { CaptureBudget } from './capture-budget';

export interface StateResource {
  buffer: Buffer;
  contentType: string;
  type: string;
}

/** Observe before navigation. Each checkpoint gets immutable response bytes, including
 * authenticated assets and assets fetched only after an interaction. A later response to
 * the same URL replaces the earlier version; completion order cannot resurrect old bytes.
 */
export class StateResources {
  private entries = new Map<string, StateResource>();
  private versions = new Map<string, number>();
  private pending = new Set<Promise<void>>();
  private documents = new WeakMap<object, { epoch: number; version?: number }>();
  private issues = new Map<string, string>();
  private omittedIssues = false;
  private closed = false;
  epoch = 0;
  constructor(private engine: EngineName, private log?: (message: string) => void, private budget = new CaptureBudget()) {}

  get warnings(): string[] {
    const values = new Set(this.issues.values());
    if (this.omittedIssues) values.add('Additional resource warnings omitted');
    return [...values];
  }

  private warn(message: string, rawUrl: string): void {
    let location = '';
    try { const url = new URL(rawUrl); location = (url.origin + url.pathname).slice(0, 512); } catch { /* optional context */ }
    if (this.issues.size < 100 || this.issues.has(rawUrl)) this.issues.set(rawUrl, `${message} ${location}`.trim());
    else this.omittedIssues = true;
  }

  private nextVersion(url: string): number {
    const version = (this.versions.get(url) ?? 0) + 1;
    this.issues.delete(url);
    this.versions.set(url, version);
    this.entries.delete(url);
    return version;
  }

  async monitor(page: Page): Promise<void> {
    page.on('request', (request: any) => {
      if (this.closed) return;
      const url = request.url();
      const version = ['image', 'font', 'stylesheet'].includes(request.resourceType()) && !url.startsWith('data:')
        ? this.nextVersion(url) : undefined;
      this.documents.set(request, { epoch: this.epoch, version });
    });
    page.on('requestfailed', (request: any) => {
      const record = this.documents.get(request);
      if (!this.closed && record?.epoch === this.epoch && (!record.version || record.version === this.versions.get(request.url())) &&
          ['image', 'font', 'stylesheet', 'script'].includes(request.resourceType())) {
        if (record.version) this.nextVersion(request.url());
        this.warn(`Resource request failed (${request.resourceType()})`, request.url());
      }
    });
    await this.budget.monitor(page, this.engine, () => this.closed, () => {
      this.epoch++;
      this.entries.clear();
      this.pending.clear();
      this.versions.clear();
      this.issues.clear();
      this.omittedIssues = false;
    });
  }

  close(): void { this.closed = true; }

  onResponse = (response: BrowserResponse): void => {
    const request = response.request();
    const record = this.documents.get(request);
    const epoch = record?.epoch ?? this.epoch;
    if (this.closed || epoch !== this.epoch) return;
    const type = request.resourceType();
    if (!['image', 'font', 'stylesheet'].includes(type)) return;
    const url = request.url();
    if (url.startsWith('data:')) return;
    const version = record?.version ?? this.nextVersion(url);
    if (this.versions.get(url) !== version) return;
    if (!response.ok()) {
      this.warn(`Resource HTTP ${response.status?.() ?? 'error'} (${type})`, url);
      return;
    }
    let timer: ReturnType<typeof setTimeout> | undefined;
    const obsolete = () => this.closed || this.epoch !== epoch || this.versions.get(url) !== version;
    const read = Promise.race([this.budget.read(response, this.engine, obsolete), new Promise<never>((_, reject) => {
      timer = setTimeout(() => reject(new Error('response body timed out')), 10000);
    })]).then(buffer => {
      if (buffer.length && !obsolete()) this.entries.set(url, {
        buffer, type, contentType: response.headers()['content-type'] ||
          (type === 'stylesheet' ? 'text/css' : type === 'font' ? 'font/woff2' : 'application/octet-stream'),
      });
    }).catch(err => {
      if (!obsolete()) this.warn(`Resource capture failed (${type})`, url);
      this.log?.(`Resource capture failed (${type}): ${(err as Error).message}`);
    })
      .finally(() => { clearTimeout(timer); this.pending.delete(read); });
    this.pending.add(read);
  };

  async snapshot(timeoutMs: number): Promise<Map<string, StateResource>> {
    let timer: ReturnType<typeof setTimeout> | undefined;
    try {
      await Promise.race([(async () => {
        while (this.pending.size) await Promise.all(Array.from(this.pending));
      })(), new Promise<never>((_, reject) => {
        timer = setTimeout(() => reject(new Error('Checkpoint resources timed out')), timeoutMs);
      })]);
      this.budget.check();
      return new Map(this.entries);
    } finally { clearTimeout(timer); }
  }
}
