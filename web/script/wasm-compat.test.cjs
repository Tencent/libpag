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

test('keeps ambiguous wasm compile failures separate from confirmed incompatibility', function () {
  const compat = loadCompat({});
  const aborted = new Error("Aborted(CompileError: WebAssembly.Module doesn't parse at byte 18018: invalid section)");
  const error = compat.createPAGInitError(aborted);
  assert.match(error.message, /check \.wasm file path and content/);
  assert.match(error.message, /If the file is valid/);
  assert.match(error.message, /iOS 15 \/ Safari 15/);
  assert.match(error.message, /invalid section/);
  assert.doesNotMatch(error.message, /The current browser is not supported/);
  assert.equal(compat.isWasmCompileError({ name: 'CompileError', message: 'bad module' }), true);
  assert.equal(compat.isWasmCompileError(new Error('network failed')), false);
});

for (const fixture of [
  {
    name: 'HTML returned by a wrong wasm path',
    bytes: new TextEncoder().encode('<!doctype html>'),
    detail: /magic word/,
  },
  { name: 'a truncated wasm section', bytes: new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 1]), detail: /section/ },
  { name: 'an invalid wasm version', bytes: new Uint8Array([0, 97, 115, 109, 2, 0, 0, 0]), detail: /version/ },
]) {
  test('does not blame a supported browser for ' + fixture.name, async function () {
    const compat = loadCompat(WebAssembly);
    assert.equal(compat.isWasmFeatureSupported(), true);
    let compileError;
    await assert.rejects(WebAssembly.compile(fixture.bytes), function (error) {
      compileError = error;
      return error instanceof WebAssembly.CompileError;
    });
    assert.match(compileError.message, fixture.detail);
    for (const cause of [compileError, new Error('Aborted(' + compileError + ')'), String(compileError)]) {
      const error = compat.createPAGInitError(cause);
      assert.match(error.message, /check \.wasm file path and content/);
      assert.doesNotMatch(error.message, /The current browser is not supported/);
      assert.ok(error.message.endsWith(cause.message || cause));
    }
  });
}

test('keeps the generic PAGInit error for non-wasm failures', function () {
  const compat = loadCompat({});
  assert.equal(
    compat.createPAGInitError(new Error('network failed')).message,
    'PAGInit fail! Please check .wasm file path valid. network failed',
  );
  assert.equal(compat.createPAGInitError(null).message, 'PAGInit fail! Please check .wasm file path valid.');
});
