'use strict';
const { launchBrowser, newPage } = require('../dist/lib/browser-engine');
const { ConversionTask } = require('../dist/lib/conversion-task');
const { CaptureLimitError } = require('../dist/lib/capture-budget');
const { evaluateJson } = require('../dist/lib/browser-transfer');

test.each(['playwright', 'puppeteer'])('%s round-trips chunk boundaries and remains usable after a limit', async engine => {
  const browser = await launchBrowser({ engine });
  const task = new ConversionTask();
  try {
    const page = await newPage(browser);
    const source = 'x'.repeat(128 * 1024 - 2) + '🎨\n文'.repeat(100000);
    expect(await evaluateJson(page, value => [value, value.length], source, task)).toEqual([source, source.length]);
    const previous = process.env.HTML_SNAPSHOT_MAX_BYTES;
    let small;
    try {
      process.env.HTML_SNAPSHOT_MAX_BYTES = '1024';
      small = new ConversionTask();
      await expect(evaluateJson(page, () => '文'.repeat(400), undefined, small)).rejects.toBeInstanceOf(CaptureLimitError);
    } finally {
      if (previous === undefined) delete process.env.HTML_SNAPSHOT_MAX_BYTES;
      else process.env.HTML_SNAPSHOT_MAX_BYTES = previous;
      if (small) await small.finish();
    }
    expect(await evaluateJson(page, () => 42, undefined, task)).toBe(42);
  } finally { await task.finish(); await browser.browser.close(); }
}, 30000);
