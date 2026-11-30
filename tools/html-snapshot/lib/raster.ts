// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
import { inlineExternalImages } from './browser-snapshot';
import type { Page } from './browser-engine';
import { evaluateJson } from './browser-transfer';
import type { ConversionTask } from './conversion-task';

export async function inlinePageImages(page: Page, sources: unknown, task: ConversionTask): Promise<void> {
  const { maxResourceBytes, maxPixels, remainingPixels } = task.capture;
  try {
    const used = await evaluateJson(page, inlineExternalImages, ['capture', sources, { maxResourceBytes, maxPixels, remainingPixels }], task);
    if (used) task.capture.chargePixels(used);
  } catch (error) {
    if (String(error).includes('PAGX_RASTER_LIMIT')) task.capture.exceed('Image conversion exceeds the raster or encoded resource limit');
    throw error;
  }
}
