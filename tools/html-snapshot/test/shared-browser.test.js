'use strict';
const { EventEmitter } = require('node:events');
const { SharedBrowser } = require('../dist/lib/shared-browser');
const { launchBrowser, newPage } = require('../dist/lib/browser-engine');
const { ConversionTask } = require('../dist/lib/conversion-task');

function fakeBrowser() {
  const browser = Object.assign(new EventEmitter(), { connected: true,
    createBrowserContext: jest.fn(async () => ({ close: jest.fn() })),
    close: jest.fn(async () => { browser.connected = false; browser.emit('disconnected'); }),
  });
  return { engine: 'puppeteer', browser };
}

test('parallel callers share a replacement and a healthy context error propagates', async () => {
  const a = fakeBrowser(), b = fakeBrowser();
  const launch = jest.fn().mockResolvedValueOnce(a).mockResolvedValueOnce(b);
  const shared = new SharedBrowser(launch);
  const task = new ConversionTask();
  try {
    await shared.get();
    a.browser.createBrowserContext.mockImplementationOnce(async () => { await a.browser.close(); throw Error('closed'); });
    const scopes = await Promise.all([shared.context(task), shared.context(task)]);
    await Promise.all(scopes.map(scope => scope.close()));
    expect(launch).toHaveBeenCalledTimes(2);
    b.browser.createBrowserContext.mockRejectedValueOnce(Error('context configuration failed'));
    await expect(shared.context(task)).rejects.toThrow('context configuration failed');
    expect(launch).toHaveBeenCalledTimes(2);
  } finally { await task.finish(); await shared.close(); }
});

test('shutdown closes a late launch and prevents subsequent launches', async () => {
  const late = fakeBrowser();
  let finish;
  const shared = new SharedBrowser(() => new Promise(resolve => { finish = resolve; }));
  const starting = shared.get();
  const closed = shared.close();
  finish(late);
  await expect(starting).rejects.toThrow('closed');
  await closed;
  await expect(shared.get()).rejects.toThrow('closed');
  expect(late.browser.close).toHaveBeenCalledTimes(1);
});

test.each(['puppeteer', 'playwright'])('%s replaces a disconnected browser before opening a page', async engine => {
  const launch = jest.fn(() => launchBrowser({ engine }));
  const shared = new SharedBrowser(launch);
  const task = new ConversionTask();
  try {
    const old = await shared.get();
    const scope = await shared.context(task);
    await old.browser.close();
    const page = await newPage(scope.value);
    await page.setContent('<button onclick="this.textContent=Number(this.textContent)+1">0</button>');
    await page.click('button');
    expect(await page.evaluate(() => document.querySelector('button').textContent)).toBe('1');
    // Loss after an action terminates that page. A later input gets a new one.
    await (await shared.get()).browser.close();
    await expect(page.evaluate(() => document.body.textContent)).rejects.toThrow();
    expect(launch).toHaveBeenCalledTimes(2);
    await scope.close();
    const next = await shared.context(task);
    const fresh = await newPage(next.value);
    expect(await fresh.evaluate(() => document.body.textContent)).toBe('');
    expect(launch).toHaveBeenCalledTimes(3);
    await next.close();
  } finally { await task.finish(); await shared.close(); }
}, 45000);
