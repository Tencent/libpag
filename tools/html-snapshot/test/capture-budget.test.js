'use strict';
const { EventEmitter } = require('node:events');
const { CaptureBudget, CaptureLimitError } = require('../dist/lib/capture-budget');

const response = (body, headers = {}) => ({ headers: () => headers, body: jest.fn(body) });
const open = () => false;
let total, single;
beforeEach(() => {
  total = process.env.HTML_SNAPSHOT_MAX_BYTES;
  single = process.env.HTML_SNAPSHOT_MAX_RESOURCE_BYTES;
  process.env.HTML_SNAPSHOT_MAX_BYTES = '12';
  process.env.HTML_SNAPSHOT_MAX_RESOURCE_BYTES = '8';
});
afterEach(() => {
  for (const [key, value] of [['HTML_SNAPSHOT_MAX_BYTES', total], ['HTML_SNAPSHOT_MAX_RESOURCE_BYTES', single]]) {
    if (value === undefined) delete process.env[key]; else process.env[key] = value;
  }
});

test('checks declared sizes before reading and actual bytes across resources without a length', async () => {
  const large = response(() => Buffer.alloc(9), { 'content-length': '9' });
  await expect(new CaptureBudget().read(large, 'playwright', open)).rejects.toBeInstanceOf(CaptureLimitError);
  expect(large.body).not.toHaveBeenCalled();
  const budget = new CaptureBudget();
  await budget.read(response(() => Buffer.alloc(8)), 'playwright', open);
  await expect(budget.read(response(() => Buffer.alloc(5)), 'playwright', open)).rejects.toThrow(/bytes/);
});

test('bounds simultaneous body reads and releases queued work on cancellation', async () => {
  const controller = new AbortController();
  const budget = new CaptureBudget(controller.signal);
  let finish;
  const body = new Promise(resolve => { finish = resolve; });
  const blocked = response(() => body);
  const reads = Array.from({ length: 4 }, () => budget.read(blocked, 'playwright', open));
  const next = response(() => Buffer.alloc(1));
  const waiting = budget.read(next, 'playwright', open);
  expect(next.body).not.toHaveBeenCalled();
  controller.abort(new Error('cancelled'));
  await expect(waiting).rejects.toThrow('cancelled');
  expect(next.body).not.toHaveBeenCalled();
  finish(Buffer.alloc(1));
  expect((await Promise.allSettled(reads)).map(read => read.status)).toEqual(Array(4).fill('rejected'));
});

test('streaming limits abort the task before a response body completes', async () => {
  const abort = jest.fn();
  const budget = new CaptureBudget(undefined, abort);
  const session = Object.assign(new EventEmitter(), { send: jest.fn() });
  await budget.monitor({ createCDPSession: async () => session }, 'puppeteer', open);
  session.emit('Network.responseReceived', { requestId: 'img', type: 'Image', response: { url: 'https://example.test/img', mimeType: 'image/png' } });
  for (const size of [4, 4, 1]) session.emit('Network.dataReceived', { requestId: 'img', dataLength: size });
  expect(abort).toHaveBeenCalledWith(expect.any(CaptureLimitError));
  expect(() => budget.check()).toThrow(CaptureLimitError);
});
