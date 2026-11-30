/*
 * Runs the WebGPU Cypress lane one spec per browser process.
 *
 * Cypress 14.5.4 + Chrome on the SwiftShader WebGPU adapter occasionally fails while starting
 * the second spec in a run ("* is not a valid URL" from the runner), which takes down the whole
 * lane even though every spec passes on its own. A fresh Cypress process per spec keeps the
 * runner state isolated and avoids that crash.
 */

const { spawnSync } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');

const webRoot = path.resolve(__dirname, '..');
const specsRoot = path.join(webRoot, 'cypress', 'e2e');

function collectSpecs(directory, specs) {
  const entries = fs.readdirSync(directory, { withFileTypes: true });
  for (const entry of entries) {
    const fullPath = path.join(directory, entry.name);
    if (entry.isDirectory()) {
      collectSpecs(fullPath, specs);
    } else if (entry.isFile() && entry.name.endsWith('.spec.ts')) {
      specs.push(fullPath);
    }
  }
}

const specs = [];
collectSpecs(specsRoot, specs);
specs.sort();

if (specs.length === 0) {
  console.error('[cypress:webgpu] no specs found under cypress/e2e');
  process.exit(1);
}

const cypressBin = path.join(
  webRoot,
  'node_modules',
  '.bin',
  process.platform === 'win32' ? 'cypress.cmd' : 'cypress',
);

for (const spec of specs) {
  const relativeSpec = path.relative(webRoot, spec);
  console.log(`[cypress:webgpu] running ${relativeSpec}`);
  const result = spawnSync(
    cypressBin,
    ['run', '--browser', 'chrome', '--headless', '--env', 'BACKEND=webgpu', '--spec', spec],
    { cwd: webRoot, stdio: 'inherit', env: process.env },
  );
  if (result.error) {
    console.error(`[cypress:webgpu] failed to start Cypress: ${result.error.message}`);
    process.exit(1);
  }
  if (result.status !== 0) {
    console.error(`[cypress:webgpu] ${relativeSpec} failed with exit code ${result.status}`);
    process.exit(result.status === null ? 1 : result.status);
  }
}

console.log(`[cypress:webgpu] all ${specs.length} specs passed`);
