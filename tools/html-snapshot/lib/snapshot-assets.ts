// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
import { createHash, randomUUID } from 'node:crypto';
import type { Page } from './browser-engine';
import type { ConversionTask } from './conversion-task';
import type { CaptureBudget } from './capture-budget';
import { evaluateJson } from './browser-transfer';
import { saveDownloadedImages } from './image-download';

export interface FrozenAssetTable {
  reference(value: string): string;
  checkPixels(width: number, height: number): void;
  values: string[];
  readonly pixels: number;
}

interface FreezeOptions { prefix: string; maxBytes: number; maxResourceBytes: number; maxPixels: number; remainingPixels: number }

// Serialized with the collector. All writes are to the local table. Freezing the
// pixels and recording their reference happen in the same browser evaluation.
function createAssetTable(options: FreezeOptions): FrozenAssetTable {
  const values: string[] = [];
  const references = new Map<string, string>();
  let bytes = 0;
  let pixels = 0;
  const limit = () => { throw new Error('PAGX_SNAPSHOT_ASSET_LIMIT'); };
  return {
    values,
    get pixels() { return pixels; },
    checkPixels(width, height) {
      const size = width * height;
      if (!Number.isSafeInteger(size) || size > options.maxPixels || size > options.remainingPixels - pixels) limit();
      pixels += size;
    },
    reference(value) {
      if (!/^data:[^,]*;base64,/i.test(value)) return value;
      const fragmentAt = value.indexOf('#');
      const source = fragmentAt < 0 ? value : value.slice(0, fragmentAt);
      let ref = references.get(source);
      if (!ref) {
        const payloadLength = source.length - source.indexOf(',') - 1;
        const size = Math.ceil(payloadLength * 3 / 4) - (source.endsWith('==') ? 2 : source.endsWith('=') ? 1 : 0);
        if (size > options.maxResourceBytes || bytes + size > options.maxBytes || values.length >= 4096) limit();
        bytes += size;
        ref = options.prefix + values.length;
        values.push(source);
        references.set(source, ref);
      }
      return ref + (fragmentAt < 0 ? '' : value.slice(fragmentAt));
    },
  };
}

interface Asset { buffer: Buffer; contentType: string; data?: string }

/** Immutable, conversion-local assets. Only this mirror can serve these URLs. */
export class SnapshotAssets {
  readonly origin = 'https://' + randomUUID() + '.invalid';
  private readonly items = new Map<string, Asset>();
  private bytes = 0;
  constructor(private budget: CaptureBudget) {}

  put(buffer: Buffer, mime = 'application/octet-stream'): string {
    const mediaType = mime.split(';', 1)[0].trim().toLowerCase();
    const charset = /;\s*charset\s*=\s*["']?([\w.-]+)["']?\s*(?:;|$)/i.exec(mime)?.[1];
    const contentType = (/^[\w.+-]+\/[\w.+-]+$/.test(mediaType) ? mediaType : 'application/octet-stream') +
      (charset ? ';charset=' + charset.toLowerCase() : '');
    if (buffer.length > this.budget.maxResourceBytes) this.budget.exceed('Asset exceeds the resource byte limit');
    const digest = createHash('sha256').update(contentType).update('\0').update(buffer).digest('hex');
    const ref = this.origin + '/' + digest + (contentType.split(';')[0].toLowerCase() === 'image/svg+xml' ? '.svg' : '');
    if (!this.items.has(ref)) {
      if (this.bytes + buffer.length > this.budget.maxBytes || this.items.size >= 4096) this.budget.exceed('Frozen assets exceed the capture limit');
      this.bytes += buffer.length;
      this.items.set(ref, { buffer: Buffer.from(buffer), contentType });
    }
    return ref;
  }

  get(url: string): Asset | undefined { return this.items.get(url); }

  get encodedLimit(): number { return 4 * Math.ceil(this.budget.maxResourceBytes / 3) + 2048; }

  putData(uri: string): string {
    if (uri.length > this.encodedLimit) this.budget.exceed('Encoded asset exceeds the resource byte limit');
    const header = /^data:((?:[\w.+-]+\/[\w.+-]+)?(?:;[\w.-]+=[^,;]+)*);base64,/i.exec(uri);
    if (!header) throw new Error('Expected a base64 data URI');
    let payload = uri.slice(header[0].length);
    if (payload.includes('%')) {
      try { payload = decodeURIComponent(payload); }
      catch { throw new Error('Invalid percent encoding in data URI'); }
    }
    payload = payload.replace(/[\t\n\f\r ]/g, '');
    if (!/^[A-Za-z0-9+/]*={0,2}$/.test(payload) || payload.length % 4 === 1 ||
        (payload.endsWith('=') && payload.length % 4 !== 0)) throw new Error('Invalid base64 in data URI');
    const bytes = Math.floor(payload.length * 3 / 4) - (payload.endsWith('==') ? 2 : payload.endsWith('=') ? 1 : 0);
    if (bytes > this.budget.maxResourceBytes) this.budget.exceed('Asset exceeds the resource byte limit');
    return this.put(Buffer.from(payload, 'base64'), header[1]);
  }

  private pattern(): RegExp {
    return new RegExp(this.origin.replace(/\./g, '\\.') + '/[0-9a-f]{64}(?:\\.svg)?', 'g');
  }

  referenced(html: string): Map<string, Asset> {
    const selected = new Map<string, Asset>();
    for (const [ref] of html.matchAll(this.pattern())) {
      const value = this.get(ref);
      if (value) selected.set(ref, value);
    }
    return selected;
  }

  async exportHtml(html: string, imageDir?: string, warn?: (message: string) => void, inline = false): Promise<string> {
    const paths = new Map<string, string>();
    if (imageDir) {
      const images = new Map([...this.referenced(html)].filter(([, asset]) => asset.contentType.startsWith('image/')));
      for (const image of await saveDownloadedImages(images, imageDir, warn)) {
        if (!inline) paths.set(image.url, image.path.replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/'/g, '&#39;'));
      }
    }
    let bytes = Buffer.byteLength(html);
    if (bytes > this.budget.maxBytes) this.budget.exceed('Snapshot HTML exceeds the byte limit');
    return html.replace(this.pattern(), ref => {
      const path = paths.get(ref);
      if (path) {
        bytes += Buffer.byteLength(path) - ref.length;
        if (bytes > this.budget.maxBytes) this.budget.exceed('Snapshot HTML exceeds the byte limit');
        return path;
      }
      const asset = this.get(ref);
      if (!asset) throw new Error('Unknown frozen snapshot resource');
      const prefix = 'data:' + asset.contentType + ';base64,';
      bytes += Buffer.byteLength(prefix) + 4 * Math.ceil(asset.buffer.length / 3) - ref.length;
      if (bytes > this.budget.maxBytes) this.budget.exceed('Expanded snapshot HTML exceeds the byte limit');
      return asset.data ??= prefix + asset.buffer.toString('base64');
    });
  }

  async capture<T extends { html: string }, A>(page: Page, collect: (input: A, table: FrozenAssetTable) => T,
      input: A, task: ConversionTask): Promise<T> {
    const nonce = randomUUID();
    const prefix = this.origin + '/' + nonce + '/';
    // Only converter-owned functions are serialized here. Page input travels as a protocol argument.
    const callable = await page.evaluateHandle('(function freeze(request) { const table = (' + createAssetTable.toString() +
      ')(request.options); const value = (' + collect.toString() + ')(request.input, table); freeze.assets = table.values;' +
      ' return { value, count: table.values.length, pixels: table.pixels }; })');
    let reader;
    try {
      const packet = await evaluateJson<{ value: T; count: number; pixels: number }, unknown>(page, callable, {
        input, options: { prefix, maxBytes: this.budget.maxBytes, maxResourceBytes: this.budget.maxResourceBytes,
          maxPixels: this.budget.maxPixels, remainingPixels: this.budget.remainingPixels },
      }, task);
      this.budget.chargePixels(packet.pixels);
      if (packet.count) {
        // The HTML limit applies to its structure. Drain binary resources one at
        // a time so Base64 overhead across unrelated assets cannot exhaust it.
        reader = await callable.evaluateHandle((fn: { assets: string[] }) => (index: number) => {
          const uri = fn.assets[index];
          fn.assets[index] = '';
          return uri;
        });
        const refs: string[] = [];
        for (let index = 0; index < packet.count; index++) {
          refs.push(this.putData(await evaluateJson<string, number>(page, reader, index, task, this.encodedLimit)));
        }
        const pattern = new RegExp(this.origin.replace(/\./g, '\\.') + '/' + nonce + '/(\\d+)', 'g');
        packet.value.html = packet.value.html.replace(pattern, (ref, index) => refs[Number(index)] ?? ref);
      }
      return packet.value;
    } catch (error) {
      if (String(error).includes('PAGX_SNAPSHOT_ASSET_LIMIT')) this.budget.exceed('Generated resource exceeds the snapshot limit');
      throw error;
    } finally { await Promise.allSettled([reader, callable].filter(Boolean).map(handle => handle.dispose())); }
  }
}
