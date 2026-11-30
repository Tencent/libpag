// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
'use strict';
const { StateResources } = require('../dist/lib/state-resources');

test('an unsuccessful replacement invalidates the URL only for subsequent checkpoints', async () => {
  const cache = new StateResources('puppeteer');
  const url = 'https://fixture.test/image';
  const response = (status, body) => ({ request: () => ({ resourceType: () => 'image', url: () => url }),
    ok: () => status === 200, status: () => status, headers: () => ({}), buffer: () => body });
  cache.onResponse(response(200, Promise.resolve(Buffer.from('original'))));
  const first = await cache.snapshot(1000);
  let finish;
  cache.onResponse(response(200, new Promise(resolve => { finish = resolve; })));
  cache.onResponse(response(404));
  finish(Buffer.from('late'));
  expect((await cache.snapshot(1000)).has(url)).toBe(false);
  expect(first.get(url).buffer.toString()).toBe('original');
});

test('a late body read cannot overwrite a newer response to the same URL', async () => {
  const cache = new StateResources('puppeteer');
  let finishOld;
  const response = body => ({request:()=>({resourceType:()=> 'image',url:()=> 'https://example.test/image'}),
    ok:()=>true,headers:()=>({'content-type':'image/png'}),buffer:()=>body});
  cache.onResponse(response(new Promise(resolve => { finishOld=resolve; })));
  cache.onResponse(response(Promise.resolve(Buffer.from('new'))));
  finishOld(Buffer.from('old'));
  const result = await cache.snapshot(1000);
  expect(result.get('https://example.test/image').buffer.toString()).toBe('new');
});
