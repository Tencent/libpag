'use strict';
const { launchBrowser, newPage } = require('../dist/lib/browser-engine');
const { ConversionTask } = require('../dist/lib/conversion-task');

test('frozen assets preserve versions, MIME and conversion isolation', async () => {
  const first = new ConversionTask();
  const other = new ConversionTask();
  try {
    const bytes = Buffer.from('red');
    const red = first.assets.put(bytes, 'image/png');
    bytes.write('new');
    const changed = first.assets.put(bytes, 'image/png');
    expect(changed).not.toBe(red);
    expect(first.assets.get(red).buffer.toString()).toBe('red');
    expect(first.assets.put(Buffer.from('red'), 'image/png')).toBe(red);
    expect(first.assets.put(Buffer.from('red'), 'image/webp')).not.toBe(red);
    expect(other.assets.get(red)).toBeUndefined();
    expect(await first.assets.exportHtml(red + ' ' + changed)).toBe('data:image/png;base64,cmVk data:image/png;base64,bmV3');
  } finally { await first.finish(); await other.finish(); }
});

test.each(['puppeteer', 'playwright'])('%s freezes repeated data before serializing HTML', async engine => {
  const browser = await launchBrowser({ engine });
  const task = new ConversionTask();
  try {
    const page = await newPage(browser);
    const captured = await task.assets.capture(page, (n, table) => {
      const uri = 'data:image/png;base64,' + 'QUJD'.repeat(16000);
      const tags = Array.from({ length: n }, () => '<img src="' + table.reference(uri) + '">');
      return { html: tags.join(''), transferredAssets: table.values.length };
    }, 96, task);
    expect(captured.transferredAssets).toBe(1);
    expect(captured.html.length).toBeLessThan(16000);
    expect(task.assets.referenced(captured.html).size).toBe(1);
    const standalone = await task.assets.exportHtml(captured.html);
    expect(standalone.match(/data:image\/png;base64,/g)).toHaveLength(96);
    expect(standalone).not.toContain(task.assets.origin);
  } finally { await task.finish(); await browser.browser.close(); }
}, 30000);

test('separate binary assets can fill the byte budget without paying for the combined Base64 envelope', async () => {
  const previous = process.env.HTML_SNAPSHOT_MAX_BYTES;
  process.env.HTML_SNAPSHOT_MAX_BYTES = '2048';
  const task = new ConversionTask();
  if (previous === undefined) delete process.env.HTML_SNAPSHOT_MAX_BYTES;
  else process.env.HTML_SNAPSHOT_MAX_BYTES = previous;
  const browser = await launchBrowser({ engine: 'puppeteer' });
  try {
    const page = await newPage(browser);
    const value = await task.assets.capture(page, (_, table) => ({
      html: ['QUJD', 'REVG'].map(fill => '<img src="' + table.reference('data:image/png;base64,' + fill.repeat(300)) + '">').join(''),
    }), null, task);
    expect(task.assets.referenced(value.html).size).toBe(2);
    await expect(task.assets.exportHtml(value.html)).rejects.toMatchObject({ status: 413 });
  } finally { await task.finish(); await browser.browser.close(); }
}, 30000);

test('asset ingestion validates the encoding before accepting base64 bytes', async () => {
  const task = new ConversionTask();
  try {
    for (const uri of ['data:image/png;base64', 'data:,test', 'data:;base64,%', 'data:;base64,!!!',
      'data:;base64,QQ=', 'data:;base64,A', 'data:;base64,=A==']) {
      expect(() => task.assets.putData(uri)).toThrow(/data URI/);
    }
    expect(task.assets.get(task.assets.putData('data:image/png;base64,QQ%3d%3d')).buffer.toString()).toBe('A');
  } finally { await task.finish(); }
});
