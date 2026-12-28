// Copyright (C) 2026 Tencent. All rights reserved.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');
const vm = require('node:vm');
const ts = require('typescript');

const sourcePath = path.resolve(__dirname, '../src/utils/wasm-compat.ts');
const compiledSource = ts.transpileModule(fs.readFileSync(sourcePath, 'utf8'), {
  compilerOptions: { target: ts.ScriptTarget.ES2020, module: ts.ModuleKind.CommonJS },
  fileName: sourcePath,
}).outputText;

function loadCompat(webAssembly) {
  const exports = {};
  const context = { exports, console: { error() {} }, WebAssembly: webAssembly };
  vm.runInNewContext(compiledSource, context);
  return exports;
}

test('accepts a module probe supported by the current WebAssembly engine', function () {
  let probe = null;
  const compat = loadCompat({
    validate(bytes) {
      probe = bytes;
      return true;
    },
  });
  assert.equal(compat.isWasmFeatureSupported(), true);
  assert.ok(probe);
  assert.equal(WebAssembly.validate(probe), true);
});

test('rejects WebAssembly engines missing the required post-MVP features', function () {
  const compat = loadCompat({
    validate() {
      return false;
    },
  });
  assert.equal(compat.isWasmFeatureSupported(), false);
});

test('rejects missing WebAssembly or a throwing validate call', function () {
  assert.equal(loadCompat(undefined).isWasmFeatureSupported(), false);
  assert.equal(
    loadCompat({
      validate() {
        throw new Error('Invalid module');
      },
    }).isWasmFeatureSupported(),
    false,
  );
});

test('defers to instantiation when WXWebAssembly does not expose validate', function () {
  assert.equal(loadCompat({}).isWasmFeatureSupported(), true);
});

test('maps wasm CompileError failures to the compatibility message', function () {
  const compat = loadCompat({});
  const aborted = new Error("Aborted(CompileError: WebAssembly.Module doesn't parse at byte 18018: invalid section)");
  const error = compat.createPAGInitError(aborted);
  assert.match(error.message, /iOS 15 \/ Safari 15/);
  assert.match(error.message, /invalid section/);
  assert.equal(compat.isWasmCompileError({ name: 'CompileError', message: 'bad module' }), true);
  assert.equal(compat.isWasmCompileError(new Error('network failed')), false);
});

test('keeps the generic PAGInit error for non-wasm failures', function () {
  const compat = loadCompat({});
  assert.equal(
    compat.createPAGInitError(new Error('network failed')).message,
    'PAGInit fail! Please check .wasm file path valid. network failed',
  );
  assert.equal(compat.createPAGInitError(null).message, 'PAGInit fail! Please check .wasm file path valid.');
});
