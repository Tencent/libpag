#!/usr/bin/env node
/**
 * html-snapshot
 *
 * Render an arbitrary HTML page (typically a React/Tailwind/lucide app that materialises
 * the DOM at runtime) in a headless browser and emit a flat, absolute-positioned snapshot
 * that conforms to spec/html_subset.md.
 *
 * This file is the Node-side CLI driver. CLI parsing lives in `lib/cli.js`; the pipeline
 * itself (open page → inline images/canvases/icons → evaluate `takeSnapshot`) is shared
 * with the HTTP service (`server.js`) via `lib/snapshot-runner.js`. The in-page snapshot
 * logic lives in `lib/browser-snapshot.js` and is shipped to Chromium via
 * `page.evaluate(...)`. See those files for details.
 *
 * Pipeline:
 *   1. Launch headless Chromium, navigate to the source file.
 *   2. Wait for the page to settle (networkidle + selector + a short delay).
 *   3. Inline every external <img> as a data: URI so the output is self-contained.
 *   4. Walk the rendered DOM (browser-side) and emit a flat HTML string.
 *   5. Write the resulting <!DOCTYPE html>…</html> string next to the input.
 *
 * The output is intended to be fed directly to `pagx import --format html`. The libpag
 * HTMLSubsetTransformer (src/pagx/html/HTMLSubsetTransformer.cpp) handles the final
 * cleanup (unit conversion, dropping any leftover unsupported properties, etc.).
 */

'use strict';

const fs = require('fs');
const { pathToFileURL } = require('url');

// Fail fast with a copy-pasteable `npm install` / `npm run build` hint if `dist/` (the
// compiled TypeScript this script loads below) hasn't been built yet. Must run before the
// `require('./dist/...')` calls, which would otherwise throw an opaque MODULE_NOT_FOUND.
require('./ensure-built').ensureBuilt();

const { parseArgs } = require('./dist/lib/cli');
const { LOG_PREFIX } = require('./dist/lib/common');
const { PAGX_CAMERA_SKIP_BLOCK_LEVEL_REASONS } = require('./dist/lib/browser-snapshot');
const { launchBrowser, formatLaunchHint } = require('./dist/lib/browser-engine');
const { writeFileAtomic } = require('./dist/lib/atomic-write');
const { ConversionTask } = require('./dist/lib/conversion-task');
const { portableCapture } = require('./dist/lib/website-snapshot');
const { runSnapshot } = require('./dist/lib/snapshot-runner');
const { parseScenario, selectCheckpoint, runScenario } = require('./dist/lib/interaction');

async function main(task) {
  const opts = parseArgs(process.argv);
  const scenario = opts.scenario ? parseScenario(JSON.parse(fs.readFileSync(opts.scenario, 'utf8'))) : null;
  const checkpoint = scenario ? selectCheckpoint(scenario, opts.checkpoint) : '';

  if (!opts.isUrl && !fs.existsSync(opts.input)) {
    console.error(`${LOG_PREFIX}input not found: ${opts.input}`);
    process.exit(1);
  }

  // The runner expects a fully-qualified URL. Local paths become file:// URLs
  // here so the runner stays scheme-agnostic.
  const targetUrl = opts.isUrl ? opts.input : pathToFileURL(opts.input).href;

  let engineHandle, ownedEngine;
  try {
    ownedEngine = await task.own(() => launchBrowser({ engine: opts.browserEngine }), handle => handle.browser.close());
    engineHandle = ownedEngine.value;
  } catch (err) {
    // Most launch failures are missing-browser errors after a sandboxed
    // `npm install` redirected the engine's download cache. Surface a one-line
    // hint so users can fix it without reading the full stack trace; the
    // original error still propagates so non-cache failures aren't masked.
    const hint = formatLaunchHint(err, opts.browserEngine);
    if (hint) {
      for (const line of hint) console.error(`${LOG_PREFIX}${line}`);
    }
    throw err;
  }

  try {
    const runOpts = {
      task,
      viewportWidth: opts.viewportWidth,
      viewportHeight: opts.viewportHeight,
      waitMs: opts.waitMs,
      selector: opts.selector,
      cookies: opts.cookies,
      headers: opts.headers,
      reducedMotion: opts.reducedMotion,
      inlineIconFonts: opts.inlineIconFonts,
      captureAnimations: opts.captureAnimations,
      scrollReveal: opts.scrollReveal,
      downloadFonts: opts.downloadFonts,
      fontDir: opts.fontDir,
      downloadImages: opts.downloadImages,
      imageDir: opts.imageDir,
      log: (msg) => console.error(`${LOG_PREFIX}${msg}`),
    };
    const result = scenario
      ? (await runScenario(engineHandle, targetUrl, scenario, { ...runOpts, checkpoint }))[0]
      : await runSnapshot(engineHandle, targetUrl, runOpts);
    if (opts.isUrl && (result.images?.length || result.fonts?.length)) {
      result.html = portableCapture(result, result.warnings ??= []);
    }
    for (const warning of result.warnings || []) console.error(`${LOG_PREFIX}${warning}`);

    task.checkpoint('publish');
    if (process.env.PAGX_TASK_REPORT_FILE) {
      fs.writeFileSync(process.env.PAGX_TASK_REPORT_FILE, JSON.stringify(task.readiness));
    }
    if (task.readiness.status === 'partial') {
      console.error(`${LOG_PREFIX}partial: prepare-timeout (${task.readiness.stages.join(', ')})`);
    }
    if (opts.outputToStdout) {
      // Stdout mode (triggered by `-o -`, used by pagx's html-snapshot
      // bridge for HTML import): the HTML is the sole stdout payload, and the
      // "wrote ..." progress line goes to stderr so the parent process can
      // read stdout as a pure HTML string without parsing.
      process.stdout.write(result.html);
      console.error(`${LOG_PREFIX}wrote stdout (${result.width}x${result.height})`);
    } else {
      await writeFileAtomic(opts.output, result.html, { reuseExisting: false, task });
      console.log(`${LOG_PREFIX}wrote ${opts.output} (${result.width}x${result.height})`);
    }

    // Report how many `perspective()` elements kept their function form instead of the exact camera
    // wrapper, so a page that silently fell back is visible in the eval report.
    //
    // `cameraSkips` mixes two units: per-element entries and per-`@keyframes`-block causes (the
    // block kept its own projection, which is *why* some elements fell back). Only the element
    // entries are affected elements, so the reported total excludes the block-level reasons while
    // the detail breakdown still lists them.
    const cameraSkips = result.cameraSkips || {};
    const skipReasons = Object.keys(cameraSkips);
    const skipTotal = skipReasons
      .filter((reason) => !PAGX_CAMERA_SKIP_BLOCK_LEVEL_REASONS.has(reason))
      .reduce((sum, reason) => sum + cameraSkips[reason], 0);
    if (skipReasons.length > 0) {
      const detail = Object.entries(cameraSkips)
        .map(([reason, count]) => `${reason}:${count}`)
        .join(' ');
      console.error(`${LOG_PREFIX}camera-skips: ${skipTotal} (${detail})`);
    }

    // Emit the per-page font manifest so a caller with a shared --font-dir can
    // feed only this page's fonts to pagx. Written unconditionally when
    // requested (even with zero fonts) so the caller can distinguish "no fonts"
    // from "snapshot never ran".
    if (opts.fontManifest) {
      const lines = (result.fonts || []).map((f) => f.path).filter(Boolean);
      fs.writeFileSync(opts.fontManifest, lines.length ? lines.join('\n') + '\n' : '', 'utf8');
    }
  } finally {
    await ownedEngine.close();
  }
}

const { withCliLifecycle } = require('./dist/lib/cli-lifecycle');
withCliLifecycle(async () => {
  const task = ConversionTask.fromEnvironment();
  try { return await task.run(() => main(task)); }
  catch (error) { task.abort(error); throw error; }
  finally { if (!(await task.finish())) console.error(`${LOG_PREFIX}conversion cleanup did not complete`); }
}).catch((err) => {
  console.error(err && err.stack ? err.stack : err);
  process.exitCode = err.exitCode || 1;
});
