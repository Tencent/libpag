// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
import { responseBytes, type BrowserResponse, type EngineName, type Page } from './browser-engine';

export class CaptureLimitError extends Error {
  readonly status = 413;
}

function byteLimit(name: string, fallback: number): number {
  const value = Number(process.env[name] ?? fallback);
  if (!Number.isSafeInteger(value) || value <= 0) throw new Error(`Invalid ${name}`);
  return value;
}

/** Shared by source, mirror and all checkpoints belonging to a conversion. */
export class CaptureBudget {
  readonly maxBytes = byteLimit('HTML_SNAPSHOT_MAX_BYTES', 512 * 1024 * 1024);
  readonly maxResourceBytes = Math.min(this.maxBytes, byteLimit('HTML_SNAPSHOT_MAX_RESOURCE_BYTES', 64 * 1024 * 1024));
  readonly maxTotalPixels = byteLimit('HTML_SNAPSHOT_MAX_TOTAL_RASTER_PIXELS', 128 * 1024 * 1024);
  readonly maxPixels = Math.min(this.maxTotalPixels, byteLimit('HTML_SNAPSHOT_MAX_RASTER_PIXELS', 16 * 1024 * 1024));
  private usedPixels = 0;
  private received = 0;
  private decoded = 0;
  private active = 0;
  private waiting: (() => void)[] = [];
  private failure?: CaptureLimitError;

  constructor(private signal?: AbortSignal, private abort?: (error: CaptureLimitError) => void) {
    signal?.addEventListener('abort', () => this.wakeWaiting(), { once: true });
  }

  private wakeWaiting(): void {
    for (const wake of this.waiting.splice(0)) wake();
  }

  check(): void {
    this.signal?.throwIfAborted();
    if (this.failure) throw this.failure;
  }

  get remainingPixels(): number { return this.maxTotalPixels - this.usedPixels; }

  chargePixels(count: number): void {
    if (!Number.isSafeInteger(count) || count < 0 || count > this.remainingPixels) this.exceed('Capture exceeds the total raster pixel limit');
    this.usedPixels += count;
  }

  chargeBody(bytes: number, resourceSize = bytes): void {
    this.check();
    if (resourceSize > this.maxResourceBytes || bytes > this.maxBytes - this.decoded) this.exceed('Captured resource bytes exceed the limit');
    this.decoded += bytes;
  }

  exceed(message: string): never {
    this.failure ??= new CaptureLimitError(message);
    this.wakeWaiting();
    this.abort?.(this.failure);
    throw this.failure;
  }

  async monitor(page: Page, engine: EngineName, sealed: () => boolean, onDocument?: () => void): Promise<void> {
    // The page owns the CDP session. Closing its target detaches it even after a disconnect.
    const session = engine === 'playwright' ? await page.context().newCDPSession(page) : await page.createCDPSession();
    const requests = new Map<string, number>();
    if (onDocument) {
      session.on('Page.frameNavigated', ({ frame }: { frame: { parentId?: string } }) => {
        if (!frame.parentId) onDocument();
      });
      await session.send('Page.enable');
    }
    session.on('Network.responseReceived', (event: { requestId: string; type: string; response: { mimeType: string; url: string } }) => {
      if (!sealed() && !this.failure && !event.response.url.startsWith('data:') &&
          (/^(Image|Font|Stylesheet)$/.test(event.type) || /^(image|font)\//.test(event.response.mimeType))) {
        requests.set(event.requestId, 0);
      }
    });
    const finish = (event: { requestId: string }) => requests.delete(event.requestId);
    session.on('Network.loadingFinished', finish);
    session.on('Network.loadingFailed', finish);
    session.on('Network.dataReceived', (event: { requestId: string; dataLength: number }) => {
      const previous = requests.get(event.requestId);
      if (previous === undefined || this.failure || this.signal?.aborted || sealed()) return;
      const length = previous + event.dataLength;
      requests.set(event.requestId, length);
      this.received += event.dataLength;
      if (length > this.maxResourceBytes || this.received > this.maxBytes) {
        this.failure = new CaptureLimitError('Captured network resources exceed the byte limit');
        this.wakeWaiting();
        this.abort?.(this.failure);
      }
    });
    await session.send('Network.enable');
  }

  async read(response: BrowserResponse, engine: EngineName, sealed: () => boolean): Promise<Buffer> {
    this.check();
    if (Number(response.headers()['content-length']) > this.maxResourceBytes) this.exceed('Resource exceeds the byte limit');
    if (this.active >= 4) {
      if (this.waiting.length >= 1024) this.exceed('Too many pending resource bodies');
      await new Promise<void>(resolve => this.waiting.push(resolve));
      this.check();
    } else this.active++;
    try {
      this.check();
      if (sealed()) return Buffer.alloc(0);
      const bytes = await responseBytes(response, engine);
      this.check();
      if (sealed()) return Buffer.alloc(0);
      this.chargeBody(bytes.length);
      return bytes;
    } finally {
      const next = this.waiting.shift();
      if (next) next();
      else this.active--;
    }
  }
}
