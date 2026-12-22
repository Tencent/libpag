// Copyright (C) 2026 Tencent. All rights reserved.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {createArdotExporter, exportArdotPAGX} from '../tools/pagx2html/ardot.mjs';
import {exportArdotPage} from '../tools/pagx2html/ardot-page.mjs';

const request = (nodeId, key = nodeId) => ({key, nodeId, format: 'png', scale: 1, space: 'bounds'});
const assetURL = file => file;
const success = nodeIds => ({exportedFiles: Object.fromEntries(nodeIds.map(id => [id, id + '.png']))});
const error = text => ({isError: true, content: [{type: 'text', text}]});

test('invalid, scoped and unconfirmed shared IDs never reach the gateway', async () => {
  const sent = [];
  const bridge = createArdotExporter({assetURL, callTool({arguments: {nodeIds}}) {
    sent.push(...nodeIds);
    return success(nodeIds);
  }});
  const ids = ['7:8__7:8;9:2', '1:4294967296', '07:8', '4294967295:4294967295',
    '7:8;', '1:1;1:0 ', 'node', '1:2__slot', '1:2\n'];
  const results = await bridge([...ids.map(id => request(id)),
    {...request('2:3'), instancePath: '1 2'}, {...request('2:4'), space: 'local'}, request('1:2;3:4')]);
  assert.deepEqual(sent, ['1:2;3:4']);
  for (const id of [...ids, '2:3', '2:4']) assert(results.get(id) instanceof Error);
});

test('node-specific gateway errors isolate only the named requests', async () => {
  const calls = [];
  const bridge = createArdotExporter({assetURL, callTool({arguments: {nodeIds}}) {
    calls.push(nodeIds);
    if (nodeIds.includes('1:2')) return error('Node 1:2 not found or has been removed');
    if (nodeIds.includes('1:3')) return error('Failed to export node 1:3: No image data returned');
    return success(nodeIds);
  }});
  const result = await bridge([request('1:1'), request('1:2'), request('1:3'), request('1:1', 'other')]);
  assert.deepEqual(calls, [['1:1', '1:2', '1:3'], ['1:1', '1:3'], ['1:1'], ['1:1']]);
  assert.equal(result.get('1:1'), '1:1.png');
  assert.equal(result.get('other'), '1:1.png');
  assert.match(result.get('1:2').message, /removed/);
  assert.match(result.get('1:3').message, /No image/);
});

test('gateway and polling failures never split a batch', async () => {
  for (const response of [error('Permission denied'), error('Node 1:3 not found or has been removed'),
    {content: [{type: 'text', text: 'status: pending\ntaskId: first'}]}]) {
    let calls = 0;
    const bridge = createArdotExporter({assetURL, maxPolls: 0, callTool() { ++calls; return response; }});
    const results = await bridge([request('1:1'), request('1:2')]);
    assert.equal(calls, 1);
    assert.equal(results.size, 2);
    for (const failure of results.values()) assert(failure instanceof Error);
  }
});

test('only the selected frame can start a handoff and stale exports stop before conversion', async () => {
  const options = {frameId: '7:8', fileUrl: 'https://test.ardot.tencent.com/file/123', assetURL};
  await assert.rejects(exportArdotPAGX({...options, callTool: () => success(['2:4'])}), /ambiguous/);
  let version = 1;
  const calls = [];
  await assert.rejects(exportArdotPage({...options, revision: () => version, openPage: assert.fail,
    callTool({arguments: args}) {
      calls.push(args);
      ++version;
      return {exportedFiles: {'7:8': 'frame.pagx'}};
    }}), /superseded/);
  assert.deepEqual(calls, [{format: 'pagx', fileUrl: options.fileUrl, nodeIds: ['7:8']}]);
});
