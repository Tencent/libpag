'use strict';
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const exec = require('node:util').promisify(require('node:child_process').execFile);
const { DOMParser } = require('@xmldom/xmldom');
const { PNG } = require('pngjs');
const root = path.resolve(__dirname, '../../..');
const pagx = process.env.PAGX_TEST_BIN || path.join(root, 'cmake-build-debug/pagx');
const native = fs.existsSync(pagx) ? test : test.skip;

native.each(['puppeteer', 'playwright'])('%s converts one full-resolution AVIF for three crops within one image budget', async engine => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'snapshot-raster-'));
  try {
    // Generated 2700 × 4050 test image with blue, red and green horizontal bands.
    const source = 'data:image/avif;base64,' + fs.readFileSync(path.join(__dirname, 'fixtures/portrait-2700x4050.avif')).toString('base64');
    const input = path.join(dir, 'input.html');
    fs.writeFileSync(input, '<!doctype html><style>body{margin:0}img{display:block;width:96px;height:64px;object-fit:cover}</style>' +
      ['center', 'top', 'bottom'].map(position => '<img style="object-position:' + position + '" src="' + source + '">').join(''));
    const args = ['import', input, '--output-dir', dir, '--output-name', 'result', '--html-browser-engine', engine,
      '--html-viewport-width', '96', '--html-viewport-height', '192', '--html-wait-ms', '0', '--render'];
    const env = { ...process.env, HTML_SNAPSHOT_NO_AUTOSCROLL: '1', HTML_SNAPSHOT_MAX_TOTAL_RASTER_PIXELS: String(2700 * 4050) };
    await exec(pagx, args, { cwd: root, env, timeout: 45000 });
    const xml = fs.readFileSync(path.join(dir, 'result.pagx'), 'utf8');
    const doc = new DOMParser().parseFromString(xml, 'application/xml');
    expect(doc.getElementsByTagName('Image')).toHaveLength(1);
    const rendered = PNG.sync.read(fs.readFileSync(path.join(dir, 'result.png')));
    expect([rendered.width, rendered.height]).toEqual([96, 192]);
    for (const [y, channel] of [[32, 0], [96, 2], [160, 1]]) {
      const offset = (y * rendered.width + 48) * 4;
      expect(rendered.data[offset + channel]).toBeGreaterThan(240);
      expect(rendered.data[offset + (channel + 1) % 3]).toBeLessThan(15);
    }
    await expect(exec(pagx, args, { cwd: root, env: { ...env, HTML_SNAPSHOT_MAX_RASTER_PIXELS: '1000000' }, timeout: 45000 }))
      .rejects.toThrow(/raster|resource limit/i);
  } finally { fs.rmSync(dir, { recursive: true, force: true }); }
}, 90000);
