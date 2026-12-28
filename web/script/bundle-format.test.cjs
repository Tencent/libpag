const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');
const vm = require('node:vm');

const libDir = path.resolve(__dirname, '..', process.env.PAG_LIB_DIR || 'lib');
const { TARGETS, resolveTarget } = require('./targets');

for (const target of TARGETS) {
  test(`the ${target.wasmDir} entry rewrite completes before Rollup can read it`, () => {
    let entry = "import createPAG from './wasm/libpag';\nexport { createPAG };\n";
    const source = fs.readFileSync(path.resolve(__dirname, 'update.pag.import.js'), 'utf8');
    const mockFs = {
      readFileSync() {
        return entry;
      },
      writeFileSync(filename, content) {
        entry = content;
      },
      readFile(filename, encoding, callback) {
        callback(null, entry);
      },
      writeFile() {
        entry = '';
      },
    };
    const context = {
      __dirname,
      process: { env: { ARCH: target.arch, BACKEND: target.backend } },
      console: { log() {} },
      require(name) {
        if (name === 'fs') return mockFs;
        if (name === 'path') return path;
        if (name === './targets') return { resolveTarget };
        throw new Error(`Unexpected import: ${name}`);
      },
    };
    new vm.Script(source).runInNewContext(context);
    assert.equal(entry, `import createPAG from './${target.wasmDir}/libpag';\nexport { createPAG };\n`);
  });
}

for (const filename of ['libpag.umd.js', 'libpag.min.js', 'libpag.cjs.js']) {
  test(`${filename} parses without ES-module syntax`, () => {
    const source = fs.readFileSync(path.join(libDir, filename), 'utf8');
    assert.doesNotThrow(() => new vm.Script(source, { filename }));
  });
}

for (const filename of ['libpag.umd.js', 'libpag.min.js']) {
  test(`${filename} captures its script URL before asynchronous initialization`, async () => {
    const scriptUrl = `https://example.test/lib/${filename}`;
    const requests = [];
    const sandbox = {
      URL,
      TextDecoder,
      TextEncoder,
      AbortController,
      WeakRef,
      FinalizationRegistry,
      WebAssembly,
      console: { log() {}, warn() {}, error() {} },
      navigator: { userAgent: 'bundle-format-test' },
      location: { href: 'https://example.test/cypress/index.html' },
      document: {
        currentScript: { src: scriptUrl, tagName: 'SCRIPT' },
        baseURI: 'https://example.test/cypress/index.html',
      },
      fetch(url) {
        requests.push(String(url));
        return Promise.reject(new Error('Fetch intercepted by the URL test'));
      },
    };
    sandbox.window = sandbox;
    sandbox.self = sandbox;
    const context = vm.createContext(sandbox);
    const source = fs.readFileSync(path.join(libDir, filename), 'utf8');
    new vm.Script(source, { filename }).runInContext(context);
    assert.equal(typeof context.libpag.PAGInit, 'function');
    context.document.currentScript = null;
    await assert.rejects(context.libpag.PAGInit(), /PAGInit fail/);
    assert.ok(requests.length > 0);
    assert.ok(requests.every((url) => url === 'https://example.test/lib/libpag.wasm'));
  });
}

for (const filename of ['libpag.umd.js', 'libpag.min.js']) {
  test(`${filename} rejects unsupported browsers before requesting wasm`, async () => {
    const requests = [];
    const sandbox = {
      URL,
      TextDecoder,
      TextEncoder,
      AbortController,
      WeakRef,
      FinalizationRegistry,
      WebAssembly: {
        validate() {
          return false;
        },
      },
      console: { log() {}, warn() {}, error() {} },
      navigator: { userAgent: 'bundle-format-test' },
      location: { href: 'https://example.test/cypress/index.html' },
      document: {
        currentScript: null,
        baseURI: 'https://example.test/cypress/index.html',
      },
      fetch(url) {
        requests.push(String(url));
        return Promise.reject(new Error('Unsupported browsers must not request wasm'));
      },
    };
    sandbox.window = sandbox;
    sandbox.self = sandbox;
    const context = vm.createContext(sandbox);
    const source = fs.readFileSync(path.join(libDir, filename), 'utf8');
    new vm.Script(source, { filename }).runInContext(context);
    await assert.rejects(context.libpag.PAGInit(), /iOS 15 \/ Safari 15/);
    assert.equal(requests.length, 0);
  });
}

for (const filename of ['libpag.umd.js', 'libpag.min.js']) {
  test(filename + ' reports invalid wasm content without blaming the browser', async function () {
    const requests = [];
    const sandbox = {
      URL,
      TextDecoder,
      TextEncoder,
      AbortController,
      WeakRef,
      FinalizationRegistry,
      WebAssembly,
      console: { log() {}, warn() {}, error() {} },
      navigator: { userAgent: 'bundle-format-test' },
      location: { href: 'https://example.test/cypress/index.html' },
      document: {
        currentScript: null,
        baseURI: 'https://example.test/cypress/index.html',
      },
      fetch(url) {
        requests.push(String(url));
        return Promise.resolve(new Response('<!doctype html>', { headers: { 'Content-Type': 'application/wasm' } }));
      },
    };
    sandbox.window = sandbox;
    sandbox.self = sandbox;
    const context = vm.createContext(sandbox);
    const source = fs.readFileSync(path.join(libDir, filename), 'utf8');
    new vm.Script(source, { filename }).runInContext(context);
    await assert.rejects(context.libpag.PAGInit(), function (error) {
      assert.match(error.message, /check \.wasm file path and content/);
      assert.match(error.message, /magic word/);
      assert.doesNotMatch(error.message, /The current browser is not supported/);
      return true;
    });
    assert.ok(requests.length > 0);
  });
}

for (const backend of ['webgl', 'webgpu']) {
  test(`the ${backend} Cypress page loads the UMD bundle as a classic script`, () => {
    const filename = backend === 'webgpu' ? 'index-webgpu.html' : 'index.html';
    const directory = backend === 'webgpu' ? 'lib-webgpu' : 'lib';
    const page = fs.readFileSync(path.resolve(__dirname, '../cypress', filename), 'utf8');
    const script = page.match(/<script\b([^>]*\bsrc=["']([^"']*libpag\.umd\.js)["'][^>]*)>/i);
    assert.ok(script, `Cypress must load the ${backend} UMD bundle`);
    assert.equal(script[2], `../${directory}/libpag.umd.js`);
    assert.doesNotMatch(script[1], /\btype\s*=\s*["']module["']/i);
  });
}
for (const scenario of [
  'load error',
  'missing SDK',
  'missing entry point',
  'sync error',
  'init rejection',
  'init success',
]) {
  test('the compatibility documentation handles ' + scenario, async function () {
    const documentSource = fs.readFileSync(path.resolve(__dirname, '../doc/compatibility.md'), 'utf8');
    const example = documentSource.match(/\x60{3}js\n([\s\S]*?)\x60{3}/);
    assert.ok(example);
    const fallback = { style: { display: 'none' } };
    const warnings = [];
    let script;
    let initCalls = 0;
    const window = {
      console: {
        warn(error) {
          warnings.push(error);
        },
      },
    };
    if (!['load error', 'missing SDK'].includes(scenario)) {
      window.libpag =
        scenario === 'missing entry point'
          ? {}
          : {
              PAGInit() {
                initCalls++;
                if (scenario === 'sync error') throw new Error('Synchronous initialization failure');
                if (scenario === 'init rejection') return Promise.reject(new Error('Initialization failure'));
                return Promise.resolve({});
              },
            };
    }
    const document = {
      createElement(tag) {
        assert.equal(tag, 'script');
        return {};
      },
      getElementById(id) {
        assert.equal(id, 'pag-fallback');
        return fallback;
      },
      head: {
        appendChild(node) {
          script = node;
        },
      },
    };
    new vm.Script(example[1]).runInNewContext({ window, document });
    assert.equal(script.src, './lib/libpag.umd.js');
    if (scenario === 'load error') script.onerror(new Error('SDK download failed'));
    else script.onload();
    await new Promise(setImmediate);
    assert.equal(initCalls, ['sync error', 'init rejection', 'init success'].includes(scenario) ? 1 : 0);
    assert.equal(warnings.length, scenario === 'init success' ? 0 : 1);
    assert.equal(fallback.style.display, scenario === 'init success' ? 'none' : 'block');
  });
}
