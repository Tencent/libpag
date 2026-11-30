'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { execFileSync } = require('node:child_process');
const { before, after, it, describe } = require('node:test');
const { launchBrowser, newPage } = require('../../dist/lib/browser-engine');

describe('standalone browser bundles', () => {
  const root = path.resolve(__dirname, '../..');
  let engine;
  before(async () => {
    execFileSync(process.execPath, [path.join(root, 'build-browser-bundle.js')]);
    engine = await launchBrowser();
  });
  after(async () => { if (engine) await engine.browser.close(); });
  for (const format of ['umd', 'esm']) {
    it(format + ' exports a self-contained snapshot without a Node resource store', async () => {
      const page = await newPage(engine);
      try {
        await page.setContent('<canvas width="10" height="10"></canvas><span>Standalone</span>');
        await page.evaluate(() => document.querySelector('canvas').getContext('2d').fillRect(0, 0, 10, 10));
        const file = path.join(root, 'dist/html-snapshot.' + format + '.js');
        if (format === 'umd') await page.addScriptTag({ path: file });
        else await page.evaluate(async code => {
          const url = URL.createObjectURL(new Blob([code], { type: 'text/javascript' }));
          try { window.HtmlSnapshot = (await import(url)).default; }
          finally { URL.revokeObjectURL(url); }
        }, fs.readFileSync(file, 'utf8'));
        const before = await page.content();
        const captured = await page.evaluate(() => window.HtmlSnapshot.collectCurrentState());
        assert.equal(await page.content(), before);
        assert.match(captured.html, /data:image\/png;base64,/);
        const result = await page.evaluate(async () => {
          const api = window.HtmlSnapshot;
          await api.inlineExternalImages();
          await api.inlineCanvases();
          return api.takeSnapshot();
        });
        assert.match(result.html, /Standalone/);
        assert.match(result.html, /data:image\/png;base64,/);
        assert.doesNotMatch(result.html, /\.invalid\//);
      } finally { await page.close(); }
    });
  }
});
