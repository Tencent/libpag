// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
import { inlineExternalImages } from './browser-snapshot';
import type { Page } from './browser-engine';
import { evaluateJson } from './browser-transfer';
import type { ConversionTask } from './conversion-task';
import { TRANSPARENT_PIXEL } from './common';

export async function inlinePageImages(page: Page, sources: unknown, task: ConversionTask,
    failed?: ReadonlyMap<string, number>, warn?: (message: string) => void): Promise<void> {
  const { maxResourceBytes, maxPixels, remainingPixels } = task.capture;
  try {
    const result = await evaluateJson(page, inlineExternalImages, ['capture', sources, { maxResourceBytes, maxPixels, remainingPixels,
      failed: Array.from(failed || []), transparent: TRANSPARENT_PIXEL }], task);
    if (result) {
      task.capture.chargePixels(result.pixels);
      for (const message of result.warnings) warn?.(message);
    }
  } catch (error) {
    if (String(error).includes('PAGX_RASTER_LIMIT')) task.capture.exceed('Image conversion exceeds the raster or encoded resource limit');
    throw error;
  }
}
