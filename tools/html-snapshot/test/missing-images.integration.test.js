'use strict';
const http = require('node:http');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const exec = require('node:util').promisify(require('node:child_process').execFile);
const { PNG } = require('pngjs');
const root = path.resolve(__dirname, '../../..');
const pagx = process.env.PAGX_TEST_BIN || path.join(root, 'cmake-build-debug/pagx');
const native = fs.existsSync(pagx) ? test : test.skip;

native.each(['puppeteer', 'playwright'])('%s retains failed image geometry and transparent masks without refetching', async engine => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'snapshot-missing-'));
  const hits = new Map();
  const server = http.createServer((req, res) => {
    if (req.url === '/') {
      res.setHeader('content-type', 'text/html');
      res.end('<!doctype html><style>body{margin:0;background:white;width:96px;height:80px}img,div{display:block}</style>' +
        '<img width="40" height="20" src="/missing.png"><div style="height:20px;background:red;mask-image:url(/mask.png)"></div>' +
        '<div style="height:20px;background:lime"></div>');
    } else {
      hits.set(req.url, (hits.get(req.url) || 0) + 1);
      res.writeHead(404); res.end();
    }
  });
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
  try {
    await exec(pagx, ['import', 'http://127.0.0.1:' + server.address().port + '/', '--output-dir', dir, '--output-name', 'missing',
      '--html-viewport-width', '96', '--html-viewport-height', '80', '--html-browser-engine', engine, '--html-wait-ms', '0', '--render'],
    { cwd: root, env: { ...process.env, HTML_SNAPSHOT_NO_AUTOSCROLL: '1' }, timeout: 45000 });
    expect(hits.get('/mask.png')).toBe(1);
    expect(hits.get('/missing.png')).toBe(1);
    const png = PNG.sync.read(fs.readFileSync(path.join(dir, 'missing.png')));
    const pixel = y => [...png.data.subarray((png.width * y + 10) * 4, (png.width * y + 10) * 4 + 4)];
    expect(pixel(30)).toEqual([255, 255, 255, 255]);
    expect(pixel(50)).toEqual([0, 255, 0, 255]);
  } finally {
    await new Promise(resolve => server.close(resolve));
    fs.rmSync(dir, { recursive: true, force: true });
  }
}, 60000);
