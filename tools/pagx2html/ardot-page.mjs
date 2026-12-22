// Copyright (C) 2026 Tencent. All rights reserved.
// Run in the trusted host. Only the converted markup and durable assets belong in the output.
import { createArdotExporter, exportArdotPAGX } from './ardot.mjs';
import { fillHandoff } from './handoff.mjs';

function pageSourceMap(page) {
  if (!page?.matches?.('.page')) throw TypeError('Expected one D2C page');
  const wrap = page.parentElement;
  let map = (wrap?.matches('.page-wrap') ? wrap : page).nextElementSibling;
  while (map?.matches('template[data-comp]')) map = map.nextElementSibling;
  if (!map?.matches('template[data-pagx-source-map]')) throw Error('Missing D2C source map');
  return map;
}

// Bind exactly one page. Source references restart at 1 in every exported document.
export function fillArdotPage(page, options) {
  const sourceMap = pageSourceMap(page);
  const exporter = createArdotExporter({ ...options, sourceMap });
  // Ardot recommends at most five raster exports per request.
  return fillHandoff(page, exporter, { batchSize: 5, ...options });
}

/**
 * Export a frame and its artwork using a single host session. openPage receives a
 * trusted artifact handle, converts it with pagx export --html-profile d2c and
 * returns the mounted .page. The host owns transport, conversion and persistence.
 */
export async function exportArdotPage(options) {
  const { openPage, revision, signal, callTool, assetURL } = options;
  if (typeof openPage !== 'function' || typeof callTool !== 'function' || typeof assetURL !== 'function')
    throw TypeError('Expected an Ardot page host');
  const version = () => typeof revision === 'function' ? revision() : revision;
  const snapshot = version();
  const check = () => {
    signal?.throwIfAborted();
    if (!Object.is(snapshot, version())) throw Error('Ardot export was superseded');
  };
  let toolMs = 0, assetMs = 0;
  const timed = (fn, record) => async (...args) => {
    check();
    const start = performance.now();
    try {
      const result = await fn(...args);
      check();
      return result;
    } finally {
      record(performance.now() - start);
    }
  };
  const start = performance.now();
  const session = { ...options, callTool: timed(callTool, ms => toolMs += ms),
    assetURL: timed(assetURL, ms => assetMs += ms) };
  const pagx = await exportArdotPAGX(session);
  const convertStart = performance.now();
  const page = await openPage(pagx);
  check();
  const convertMs = performance.now() - convertStart;
  const result = await fillArdotPage(page, session);
  check();
  return { ...result, page, pagx, convertMs, toolMs, assetMs, totalMs: performance.now() - start };
}
