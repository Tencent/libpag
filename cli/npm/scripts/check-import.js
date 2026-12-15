#!/usr/bin/env node
// Copyright (C) 2026 Tencent. Licensed under the Apache License, Version 2.0.
'use strict';
const fs = require('fs');
const path = require('path');
const { spawnSync } = require('child_process');

function checkImportPackage(directory) {
  const pkg = JSON.parse(fs.readFileSync(path.join(directory, 'package.json')));
  for (const file of ['process.js', 'bin/pagx.js', 'html-snapshot/launch.js', 'html-snapshot/launch-import.js',
    'html-snapshot/runtime.js', 'html-snapshot/import.js', 'html-snapshot/dist/lib/import-request.js',
    'html-snapshot/snapshot.js', 'html-snapshot/ensure-built.js', 'html-snapshot/package.json',
    'html-snapshot/dist/lib/scenario-pipeline.js', 'html-snapshot/dist/lib/contact-sheet.js',
    'html-snapshot/dist/lib/archive-import.js', 'html-snapshot/dist/lib/website-server.js',
    'html-snapshot/dist/lib/zip-source.js', 'html-snapshot/dist/lib/website-proxy.js']) {
    if (!fs.statSync(path.join(directory, file), { throwIfNoEntry: false })?.isFile()) {
      throw new Error(`missing import artifact: ${file}; run npm run build:html-snapshot`);
    }
  }
  const runtime = path.join(directory, 'html-snapshot');
  const manifest = JSON.parse(fs.readFileSync(path.join(runtime, 'package.json')));
  for (const name of require('./import-dependencies')) {
    if (!manifest.dependencies?.[name]) throw new Error('missing import dependency: ' + name);
    require.resolve(name, { paths: [runtime] });
  }
  const env = { ...process.env, PAGX_HTML_SNAPSHOT_NO_AUTO_INSTALL: '1' };
  for (const key of ['PAGX_NODE_BIN', 'PAGX_IMPORT_BIN', 'PAGX_HTML_SNAPSHOT_BIN', 'PAGX_BIN']) delete env[key];
  const run = args => {
    const result = spawnSync(process.execPath, [path.join(directory, 'bin/pagx.js'), ...args], {
      cwd: directory, env, encoding: 'utf8', timeout: 15000,
    });
    if (result.error) throw result.error;
    if (result.status !== 0) throw new Error(`${args.join(' ')} failed: ${result.stderr.trim()}; rebuild and stage the host native CLI`);
    return result.stdout;
  };
  const version = run(['--version']).trim();
  if (version !== `pagx ${pkg.version}`) throw new Error(`native version ${version} does not match package ${pkg.version}`);
  const help = run(['import', '--help']);
  if (!help.includes('--html-scenario') || !help.includes('--html-checkpoint') || !help.includes('--preview') ||
      !help.includes('--html-root') || !help.includes('--html-allow-origin')) {
    throw new Error('native import is outdated: import help is incomplete');
  }
  if (run(['--help']).includes('  capture ')) throw new Error('native CLI still exposes capture');
}

if (require.main === module) {
  try {
    checkImportPackage(path.resolve(__dirname, '..'));
    process.stderr.write('check-import: bundled runtime and host native CLI are ready.\n');
  } catch (error) {
    process.stderr.write(`check-import: ${error.message}\n`);
    process.exitCode = 1;
  }
}
module.exports = { checkImportPackage };
