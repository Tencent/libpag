// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
import type { Page } from './browser-engine';
import type { ConversionTask } from './conversion-task';

// The protocol limit applies to encoded messages. Leave room for UTF-8 and JSON escaping.
const chunkLength = 128 * 1024;

/** Check the live document before requesting Chromium's indivisible DOMSnapshot response. */
export async function checkDocumentSize(page: Page, task: ConversionTask, chargeCanvases = false): Promise<void> {
  task.checkpoint();
  const issue = await page.evaluate(({ total, maxPixels }: { total: number; maxPixels: number }) => {
    if (document.getElementsByTagName('*').length > 50000) return 'Document exceeds the snapshot element limit';
    let pixels = 0;
    for (const canvas of document.querySelectorAll('canvas')) {
      if (canvas.width * canvas.height > maxPixels) return 'Canvas exceeds the raster pixel limit';
      pixels += canvas.width * canvas.height;
    }
    if (new Blob([document.documentElement.outerHTML]).size > total) return 'Document exceeds the snapshot byte limit';
    return pixels;
  }, { total: task.capture.maxBytes, maxPixels: task.capture.maxPixels });
  if (typeof issue === 'string') task.capture.exceed(issue);
  if (chargeCanvases && issue) task.capture.chargePixels(issue);
}

export interface RemoteCallable { evaluateHandle(fn: Function, argument: unknown): Promise<any> }

export async function evaluateJson<T, A = undefined>(page: Page, expression: RemoteCallable | ((argument: A) => T | Promise<T>),
    argument: A, task: ConversionTask, resultLimit = task.capture.maxBytes): Promise<T> {
  task.checkpoint();
  const maxBytes = task.capture.maxBytes;
  let input, parts, callable, serialized;
  try {
    let arg: any = { value: argument };
    if (argument !== undefined) {
      const json = JSON.stringify(argument);
      if (Buffer.byteLength(json) > maxBytes) task.capture.exceed('Snapshot argument exceeds the byte limit');
      if (json.length > chunkLength) {
        parts = await page.evaluateHandle(() => [] as string[]);
        for (let offset = 0; offset < json.length;) {
          task.checkpoint();
          let end = Math.min(json.length, offset + chunkLength);
          const last = json.charCodeAt(end - 1);
          if (end < json.length && last >= 0xd800 && last <= 0xdbff) end--;
          await parts.evaluate((items: string[], part: string) => { items.push(part); }, json.slice(offset, end));
          offset = end;
        }
        input = await parts.evaluateHandle((items: string[]) => ({ value: JSON.parse(items.join('')) }));
        arg = input;
      }
    }
    // Keep both arguments and results in objects. Chromium returns primitive string
    // handles by value even when the caller explicitly requests a remote handle.
    if (typeof expression === 'function') callable = await page.evaluateHandle('(' + expression.toString() + ')');
    serialized = await (callable ?? expression).evaluateHandle(async (fn: Function, box: { value: A }) =>
      ({ text: JSON.stringify(await fn(box.value)) }), arg);
    const length: number = await serialized.evaluate((value: { text?: string }) => value.text?.length ?? -1);
    if (length < 0) return undefined as T;
    if (length > resultLimit) task.capture.exceed('Snapshot result exceeds the byte limit');
    const chunks: string[] = [];
    let bytes = 0;
    for (let offset = 0; offset < length;) {
      task.checkpoint();
      const part: string = await serialized.evaluate(({ text }: { text: string }, range: { offset: number; size: number }) => {
        let end = Math.min(text.length, range.offset + range.size);
        const last = text.charCodeAt(end - 1);
        if (end < text.length && last >= 0xd800 && last <= 0xdbff) end--;
        return text.slice(range.offset, end);
      }, { offset, size: chunkLength });
      bytes += Buffer.byteLength(part);
      if (bytes > resultLimit) task.capture.exceed('Snapshot result exceeds the byte limit');
      chunks.push(part);
      offset += part.length;
    }
    task.checkpoint();
    return JSON.parse(chunks.join(''));
  } finally {
    await Promise.allSettled([serialized, callable, input, parts].filter(Boolean).map(handle => handle.dispose()));
  }
}
