// Web-font download → on-disk SFNT (TTF/OTF) export.
//
// Unlike the icon-font pass (lib/icon-font.ts), which converts individual PUA
// glyphs to inline <svg> so the snapshot is self-contained, body/text web
// fonts (Google Fonts "Noto Sans SC", "Inter", self-hosted @font-face, …)
// cannot be inlined into the subset HTML: the HTML subset spec disallows
// `@font-face` and the importer drops it. The snapshot only records the
// computed `font-family` *name* on each text node, so at render time PAGX
// resolves the family via `tgfx::Typeface::MakeFromName` — which only finds
// fonts installed on the host. A page styled with a downloaded web font that
// isn't installed locally therefore renders with a wrong/fallback face.
//
// This module bridges that gap by saving the actual font *files* the browser
// already downloaded while rendering the page. The caller can then hand those
// files to `pagx render --font/--fallback` or `pagx embed --fallback` so
// the document renders (or embeds) with the correct typeface.
//
// Why capture the browser's downloads instead of parsing @font-face URLs:
//   - Chromium only fetches the @font-face `src` it actually uses, including
//     — crucially for CJK — only the unicode-range subset files the page's
//     text falls into. A Google-Fonts "Noto Sans SC" stylesheet declares 100+
//     subset @font-face blocks per weight; the browser pulls the handful that
//     cover the page. Re-deriving that set from CSS would mean downloading
//     everything.
//   - It sidesteps CORS on the font binaries (the browser already has the
//     bytes; we read them off the response).
//
// Pipeline:
//   1. snapshot-runner registers `makeFontCaptureListener` on `page` before
//      navigation; every `resourceType() === 'font'` response body is cached
//      by URL.
//   2. After the page settles, `saveDownloadedFonts` decompresses each WOFF2 /
//      WOFF payload to a plain SFNT (tgfx::Typeface::MakeFromPath only reads
//      SFNT containers), parses the family/sub-family from the font's `name`
//      table for a human-readable filename, de-dupes by content hash, and
//      writes the files into the requested directory.

import * as fs from 'fs';
import * as path from 'path';
import * as crypto from 'crypto';
import { errMessage } from './common';
import { writeFileAtomic } from './atomic-write';
import { makeCaptureListener, type CaptureLogger, type CaptureResponseListener } from './capture-listener';
import { loadFontCodec } from './font-codec';
import type { EngineName, Page } from './browser-engine';
import type { CaptureBudget } from './capture-budget';
import type { ConversionTask } from './conversion-task';
import { evaluateJson } from './browser-transfer';

const fsp = fs.promises;

// Hard cap on reading a single font response body. Mirrors the icon-font
// fetch timeout — a hung CDN must not stall the whole snapshot.
const FONT_BODY_READ_TIMEOUT_MS = 10_000;

export interface FontMeta {
  family: string;
  style: string;
  ext: 'ttf' | 'otf';
}

export interface SavedFont {
  url: string;
  urls?: string[];
  path: string;
  family: string;
  style: string;
}

// View a Node Buffer as a standalone ArrayBuffer slice for opentype.js
// (which only accepts ArrayBuffer, not Buffer). Slicing by byteOffset/length
// guards against Buffers that share an underlying pool with other data.
function toArrayBuffer(buffer: Buffer): ArrayBuffer {
  return buffer.buffer.slice(
    buffer.byteOffset,
    buffer.byteOffset + buffer.byteLength,
  ) as ArrayBuffer;
}

// Match the 4-byte container signatures we care about. WOFF2 = `wOF2`,
// WOFF = `wOFF`; everything else is assumed to already be a raw SFNT
// (`\0\1\0\0` TrueType, `OTTO` CFF, `true`/`ttcf`, …).
function isWoff2(buf: Buffer): boolean {
  return buf.length >= 4 && buf[0] === 0x77 && buf[1] === 0x4f && buf[2] === 0x46 && buf[3] === 0x32;
}
function isWoff(buf: Buffer): boolean {
  return buf.length >= 4 && buf[0] === 0x77 && buf[1] === 0x4f && buf[2] === 0x46 && buf[3] === 0x46;
}

// Decompress any web-font container into a plain SFNT buffer.
//   - WOFF2: decoded via the `wawoff2` WASM port of Google's reference
//     decoder, which yields the original SFNT bytes (best fidelity).
//   - WOFF:  opentype.js parses the zlib-compressed tables; we re-serialise
//     to SFNT with `font.toArrayBuffer()` so tgfx can load it.
//   - SFNT:  returned unchanged.
export async function toSfnt(buffer: Buffer): Promise<Buffer> {
  const { opentype: ot, wawoff2: w2 } = loadFontCodec();
  if (isWoff2(buffer)) {
    const decoded = await w2.decompress(buffer);
    return Buffer.isBuffer(decoded) ? decoded : Buffer.from(decoded);
  }
  if (isWoff(buffer)) {
    const font = ot.parse(toArrayBuffer(buffer));
    return Buffer.from(font.toArrayBuffer());
  }
  return buffer;
}

// opentype.js name records are `{ en: '…', … }` locale maps. Prefer English,
// then any available locale, then empty.
function pickName(record: unknown): string {
  if (!record || typeof record !== 'object') return '';
  const rec = record as Record<string, unknown>;
  if (typeof rec.en === 'string' && rec.en) return rec.en;
  for (const key of Object.keys(rec)) {
    const v = rec[key];
    if (typeof v === 'string' && v) return v;
  }
  return '';
}

// Read a name-table entry by key. opentype.js v2 nests records under platform
// tables (`names.windows.fontFamily`, `names.macintosh.fontFamily`, …); v1
// exposed them flat (`names.fontFamily`). Try the platform tables first, then
// the flat layout, so the lookup works across both major versions.
function nameFrom(names: Record<string, unknown> | null | undefined, key: string): string {
  if (!names || typeof names !== 'object') return '';
  for (const platform of ['windows', 'macintosh', 'unicode']) {
    const table = (names as Record<string, Record<string, unknown> | undefined>)[platform];
    if (table && (table as Record<string, unknown>)[key]) {
      const value = pickName((table as Record<string, unknown>)[key]);
      if (value) return value;
    }
  }
  if ((names as Record<string, unknown>)[key]) {
    const value = pickName((names as Record<string, unknown>)[key]);
    if (value) return value;
  }
  return '';
}

// Read the family + sub-family names and outline flavour from an SFNT buffer.
// Used purely to build a readable, collision-free filename — PAGX matches the
// font by the family name *inside* the file at load time, so a wrong filename
// here never affects rendering, only legibility on disk.
export function readFontMeta(sfnt: Buffer): FontMeta {
  const { opentype: ot } = loadFontCodec();
  let family = '';
  let style = '';
  let isCFF = false;
  try {
    const font = ot.parse(toArrayBuffer(sfnt));
    // eslint-disable-next-line @typescript-eslint/no-explicit-any
    const names = ((font as any).names || {}) as Record<string, unknown>;
    family = nameFrom(names, 'fontFamily') || nameFrom(names, 'preferredFamily');
    style = nameFrom(names, 'fontSubfamily') || nameFrom(names, 'preferredSubfamily');
    // eslint-disable-next-line @typescript-eslint/no-explicit-any
    isCFF = !!((font as any).tables && (font as any).tables.cff);
  } catch (_) {
    /* fall back to the signature sniff below */
  }
  // Reading names must not depend on parsing outlines/GSUB. Valid subset and
  // variable fonts can contain tables unsupported by opentype.js.
  const names = readSfntNames(sfnt);
  family = names.get(16) || names.get(1) || family;
  style = names.get(17) || names.get(2) || style;
  const sig = sfnt.length >= 4 ? sfnt.slice(0, 4).toString('binary') : '';
  const ext: 'ttf' | 'otf' = isCFF || sig === 'OTTO' ? 'otf' : 'ttf';
  return { family: family || 'font', style: style || 'Regular', ext };
}

export function readSfntNames(sfnt: Buffer): Map<number, string> {
  const result = new Map<number, string>();
  if (sfnt.length < 12) return result;
  const count = sfnt.readUInt16BE(4);
  if (12 + count * 16 > sfnt.length) return result;
  for (let i = 0; i < count; i++) {
    const table = 12 + i * 16;
    if (sfnt.toString('ascii', table, table + 4) !== 'name') continue;
    const offset = sfnt.readUInt32BE(table + 8);
    const length = sfnt.readUInt32BE(table + 12);
    if (offset + length > sfnt.length || length < 6) return result;
    const data = sfnt.subarray(offset, offset + length);
    const records = data.readUInt16BE(2);
    const strings = data.readUInt16BE(4);
    if (6 + records * 12 > data.length) return result;
    const scores = new Map<number, number>();
    for (let j = 0; j < records; j++) {
      const p = 6 + j * 12;
      const platform = data.readUInt16BE(p);
      const language = data.readUInt16BE(p + 4);
      const id = data.readUInt16BE(p + 6);
      if (![1, 2, 16, 17].includes(id) || ![0, 1, 3].includes(platform)) continue;
      const size = data.readUInt16BE(p + 8), start = strings + data.readUInt16BE(p + 10);
      if (start + size > data.length || (platform !== 1 && size % 2)) continue;
      const score = (platform === 3 ? 20 : platform === 0 ? 10 : 0) +
        (language === 0x409 || language === 0 ? 5 : 0);
      if ((scores.get(id) ?? -1) >= score) continue;
      const bytes = Buffer.from(data.subarray(start, start + size));
      const value = platform === 1 ? bytes.toString('latin1') : bytes.swap16().toString('utf16le');
      if (value) { result.set(id, value); scores.set(id, score); }
    }
  }
  return result;
}

// Filesystem-safe slug. Collapses any run of disallowed characters to a
// single dash and trims leading/trailing dashes so CJK family names (which
// slug to empty) fall back to a stable default.
function sanitize(value: string): string {
  const slug = String(value).replace(/[^A-Za-z0-9._-]+/g, '-').replace(/^-+|-+$/g, '');
  return slug || 'font';
}

// Build a content-addressed `<Family>-<Style>-<hash>.<ext>` filename. The
// hash suffix (first 16 hex chars of the SFNT's SHA-1) makes the name a pure
// function of the bytes, which gives us two properties for free:
//   - De-duplication: the same face downloaded by multiple pages/cases — even
//     across separate snapshot runs sharing one font directory — always maps
//     to the same filename, so it is stored once instead of accumulating
//     `-1`, `-2`, … copies of identical bytes.
//   - Coverage: CJK/latin web fonts arrive as many unicode-range subsets that
//     share one family+style but differ in content; their distinct hashes keep
//     each subset as its own file, so the glyph coverage is preserved.
function contentFileName(meta: FontMeta, hash: string): string {
  const base = sanitize(`${meta.family}-${meta.style}`);
  return `${base}-${hash.slice(0, 16)}.${meta.ext}`;
}

// Build a `page.on('response')` listener that caches every successful font
// response body into `cache` as a `url -> Buffer` mapping. Mirrors
// snapshot-runner's image-capture listener: it never throws (a detached
// response just leaves the URL absent), and it reads the body eagerly because
// the response object may not survive past page teardown.
export function makeFontCaptureListener(
  engine: EngineName,
  cache: Map<string, Buffer>,
  log: CaptureLogger | null,
  budget?: CaptureBudget,
): CaptureResponseListener {
  const capture = makeCaptureListener<Buffer>({
    resourceType: 'font',
    budget,
    engine,
    cache,
    log,
    label: 'font',
    timeoutMs: FONT_BODY_READ_TIMEOUT_MS,
    timeoutMessage: 'timed out reading font body',
    skipEmptyBody: true,
  });
  return async (resp) => {
    const req = resp.request();
    const url = req.url();
    if (req.resourceType() === 'font' && url.startsWith('data:')) {
      try {
        cache.set(url, decodeDataFont(url));
      } catch (err) {
        if (log) log(`font capture skipped: ${errMessage(err)}`);
      }
      return;
    }
    await capture(resp);
  };
}

export function decodeDataFont(url: string): Buffer {
  const comma = url.indexOf(',');
  if (!url.startsWith('data:') || comma < 0) throw new Error('invalid font data URL');
  const header = url.slice(5, comma);
  const payload = url.slice(comma + 1);
  return /;base64(?:;|$)/i.test(header)
    ? Buffer.from(decodeURIComponent(payload), 'base64')
    : Buffer.from(payload.replace(/%([0-9a-f]{2})/gi,
      (_, hex) => String.fromCharCode(parseInt(hex, 16))), 'latin1');
}

// Self-contained browser function. Walk nested rules and imports too; font-face
// declarations inside supports/layer blocks are legal and commonly generated.
export function collectWebFontFaces(): Record<string, string>[] {
  const out: Record<string, string>[] = [];
  const seen = new Set<CSSStyleSheet>();
  const visit = (sheet: CSSStyleSheet) => {
    if (seen.has(sheet)) return;
    seen.add(sheet);
    const walk = (rules: CSSRuleList) => {
      for (const rule of Array.from(rules)) {
        if (rule instanceof CSSFontFaceRule) {
          const style = rule.style;
          const entry: Record<string, string> = {};
          for (const prop of ['font-family', 'font-style', 'font-weight', 'font-stretch',
            'font-feature-settings', 'font-variation-settings', 'unicode-range', 'src']) {
            entry[prop] = style.getPropertyValue(prop);
          }
          entry.base = sheet.href || document.baseURI;
          out.push(entry);
        } else if (rule instanceof CSSImportRule && rule.styleSheet) {
          visit(rule.styleSheet);
        } else if ('cssRules' in rule) {
          walk((rule as CSSGroupingRule).cssRules);
        }
      }
    };
    try { walk(sheet.cssRules); } catch (_) { /* Network capture still collects opaque sheets. */ }
  };
  for (const sheet of [...Array.from(document.styleSheets), ...document.adoptedStyleSheets]) visit(sheet);
  return out;
}

interface PreparedFont { sfnt: Buffer; hash: string; meta: FontMeta }

/** Owned by one scenario or batch. URL aliases and output paths stay local to each page. */
export class FontPreparation {
  private readonly pending = new Map<string, Promise<PreparedFont | null>>();
  private readonly prepared = new Map<string, PreparedFont>();
  private readonly writes = new Map<string, Promise<void>>();
  private retained = 0;
  constructor(private maxRetained = 64 * 1024 * 1024) {}

  prepare(raw: Buffer): Promise<PreparedFont | null> {
    const key = crypto.createHash('sha256').update(raw).digest('hex');
    const hit = this.prepared.get(key);
    if (hit) return Promise.resolve(hit);
    const pending = this.pending.get(key);
    if (pending) return pending;
    const decoding = toSfnt(raw).then(sfnt => {
      if (!sfnt?.length) return null;
      const result = { sfnt, hash: crypto.createHash('sha1').update(sfnt).digest('hex'), meta: readFontMeta(sfnt) };
      if (sfnt.length <= this.maxRetained) {
        while (this.retained + sfnt.length > this.maxRetained || this.prepared.size >= 4096) {
          const oldest = this.prepared.entries().next().value!;
          this.retained -= oldest[1].sfnt.length;
          this.prepared.delete(oldest[0]);
        }
        this.prepared.set(key, result);
        this.retained += sfnt.length;
      }
      return result;
    }).finally(() => this.pending.delete(key));
    this.pending.set(key, decoding);
    return decoding;
  }

  async write(file: string, bytes: Buffer): Promise<void> {
    if (fs.existsSync(file)) return;
    let pending = this.writes.get(file);
    if (!pending) {
      pending = writeFileAtomic(file, bytes).finally(() => this.writes.delete(file));
      this.writes.set(file, pending);
    }
    await pending;
  }
}

export async function preparePageFonts(page: Page, captured: ReadonlyMap<string, Buffer>, directory: string,
    task: ConversionTask, preparation?: FontPreparation, log?: CaptureLogger,
    frozen?: ReadonlyMap<string, { url: string; buffer: Buffer }>): Promise<SavedFont[]> {
  const faces = await evaluateJson(page, collectWebFontFaces, undefined, task);
  const bytes = new Map(captured);
  const sources: { url: string; face: Record<string, string> }[] = [];
  for (const face of faces) {
    for (const match of face.src.matchAll(/url\(\s*(?:"([^"]*)"|'([^']*)'|([^)]*?))\s*\)/gi)) {
      try {
        const source = new URL(match[1] || match[2] || match[3], face.base).href;
        const asset = frozen?.get(source);
        const url = asset?.url ?? source;
        if (asset) bytes.set(url, asset.buffer);
        else if (url.startsWith('data:') && !bytes.has(url)) bytes.set(url, decodeDataFont(url));
        sources.push({ url, face });
      } catch (error) { log?.(`invalid font source: ${errMessage(error)}`); }
    }
  }
  let fonts: SavedFont[];
  for (const raw of bytes.values()) {
    if (raw.length > task.capture.maxResourceBytes ||
        (raw.length >= 20 && (isWoff(raw) || isWoff2(raw)) && raw.readUInt32BE(16) > task.capture.maxResourceBytes)) {
      task.capture.exceed('Font exceeds the resource byte limit');
    }
  }
  try { fonts = await saveDownloadedFonts(bytes, directory, log, preparation); }
  catch (error) { log?.(`font download failed: ${errMessage(error)}`); return []; }
  task.checkpoint();
  const byUrl = new Map<string, SavedFont>();
  for (const font of fonts) for (const url of font.urls ?? [font.url]) byUrl.set(url, font);
  const aliases = sources.flatMap(({ face, url }) => {
    const font = byUrl.get(url);
    return font ? [{ from: face['font-family'].replace(/^["']|["']$/g, ''), to: font.family,
      weight: face['font-weight'], style: face['font-style'], stretch: face['font-stretch'] }] : [];
  });
  await evaluateJson(page, (value: unknown) => {
    (window as unknown as Record<string, unknown>).__pagxFontAliases = value;
  }, aliases, task);
  return fonts;
}

// Convert the captured `url -> Buffer` map into on-disk SFNT files under
// `outDir`. Returns `[{ url, path, family, style }]` for the unique faces
// captured. De-dupes by the decompressed SFNT's content hash so the same face
// served from multiple URLs (or already-cached re-requests) is recorded once,
// and uses a content-addressed filename so an identical face already on disk —
// e.g. written by an earlier case sharing this directory — is reused rather
// than re-written. Per-font failures are logged and skipped — a single
// undecodable payload must not lose the rest.
export async function saveDownloadedFonts(
  fontBytesByUrl: Map<string, Buffer> | null | undefined,
  outDir: string,
  logger?: CaptureLogger,
  preparation = new FontPreparation(),
): Promise<SavedFont[]> {
  const log: CaptureLogger = typeof logger === 'function' ? logger : () => {};
  const entries = fontBytesByUrl ? Array.from(fontBytesByUrl.entries()) : [];
  if (entries.length === 0) return [];

  await fsp.mkdir(outDir, { recursive: true });

  // Decode requests share the codec's serialized WASM queue; file writes below
  // can still run concurrently. A bad font must not poison the batch.
  type Decoded = { url: string; sfnt: Buffer; hash: string; meta: ReturnType<typeof readFontMeta> };
  const decoded = await Promise.all(entries.map(async ([url, raw]): Promise<Decoded | null> => {
    try {
      const prepared = await preparation.prepare(raw);
      return prepared && { url, ...prepared };
    } catch (err) {
      log(`failed to save font ${url}: ${errMessage(err)}`);
      return null;
    }
  }));

  // Dedupe by content hash sequentially so the order in which fonts win the
  // unique slot is deterministic (mirrors the previous loop's behaviour).
  type Pending = { url: string; urls: string[]; sfnt: Buffer; filePath: string; meta: ReturnType<typeof readFontMeta> };
  const seenHashes = new Map<string, Pending>();
  const pending: Pending[] = [];
  for (const item of decoded) {
    if (!item) continue;
    const existing = seenHashes.get(item.hash);
    if (existing) { existing.urls.push(item.url); continue; }
    const fileName = contentFileName(item.meta, item.hash);
    const filePath = path.join(outDir, fileName);
    const entry = { url: item.url, urls: [item.url], sfnt: item.sfnt, filePath, meta: item.meta };
    pending.push(entry);
    seenHashes.set(item.hash, entry);
  }

  // Content-addressed name ⇒ an existing file with this name already holds
  // the same bytes, so skip the rewrite (and the duplicate download cost on
  // disk). Otherwise stage + atomically rename so parallel cases never
  // observe a partial file.
  const results = await Promise.all(pending.map(async ({ url, urls, sfnt, filePath, meta }) => {
    try {
      await preparation.write(filePath, sfnt);
      return { url, urls, path: filePath, family: meta.family, style: meta.style } as SavedFont;
    } catch (err) {
      log(`failed to save font ${url}: ${errMessage(err)}`);
      return null;
    }
  }));
  return results.filter((r): r is SavedFont => r !== null);
}
