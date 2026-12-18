// Shared page-loading flow used by snapshot.js and eval/baseline.js. Both
// callers need the same sequence (open a page, set a viewport, navigate to a
// URL, wait for networkidle, optionally wait for a #root child to appear,
// optionally wait an extra settle delay), so the steps live here in one place.
//
// The flow is engine-agnostic — it accepts either a raw puppeteer/playwright
// Browser handle (legacy callers) or the `{ browser, engine }` wrapper that
// `lib/browser-engine.ts`'s `launchBrowser` returns. The engine name is
// threaded through to the adapter's per-engine helpers so cookies, viewport,
// and waitUntil semantics match whichever browser was launched.

import {
  unwrap,
  newPage,
  closePage,
  emulateReducedMotion,
  mapWaitUntil,
  addCookies,
  addInitScript,
  waitForNetworkIdle,
  type Browser,
  type BrowserResponse,
  type CookieParam,
  type EngineName,
  type EngineWrapper,
  type Page,
} from './browser-engine';
import { MAX_CAPTURE_HEIGHT_PX } from './common';
import { CaptureLimitError } from './capture-budget';
import { ConversionTimeoutError, type ConversionTask } from './conversion-task';
import { RESOURCE_POLICY_INIT_SCRIPT } from './resource-policy';

// Default React-CDN apps mount under <div id="root">. If the page has such a
// root, wait until it has at least one child; otherwise resolve immediately.
// Defined as a string constant rather than a function — the body is
// serialised into the browser via `page.waitForFunction`, which accepts the
// expression source directly on both engines, so wrapping it in a Node-side
// function would just toString() back to the same value on every call.
const ROOT_HAS_CHILDREN_SCRIPT =
  'document.querySelector("#root") ? document.querySelector("#root").children.length > 0 : true';

// Browser-side helper shared by every lazy-scroll reset below. Assigning the root DOM
// scrollers directly is important: `window.scrollTo(0, 0)` alone may start an asynchronous
// smooth-scroll, or a page may replace it entirely. The trailing direct assignment wins over
// either case and leaves downstream `getBoundingClientRect()` measurements at the document
// origin. Kept as source text because page-loader is engine-agnostic and both adapters accept
// string expressions in `page.evaluate()`.
const ROOT_SCROLL_RESET_FN = `function pagxResetRootScroll() {
  var d = document.documentElement, b = document.body;
  if (d && d.style) d.style.setProperty('scroll-behavior', 'auto', 'important');
  if (b && b.style) b.style.setProperty('scroll-behavior', 'auto', 'important');
  var roots = [], add = function (el) {
    if (el && roots.indexOf(el) < 0) roots.push(el);
  };
  add(document.scrollingElement); add(d); add(b);
  var assign = function () {
    for (var i = 0; i < roots.length; i++) {
      try { roots[i].scrollLeft = 0; } catch (_) {}
      try { roots[i].scrollTop = 0; } catch (_) {}
    }
  };
  assign();
  try { window.scrollTo(0, 0); } catch (_) {}
  assign();
}`;

const ROOT_SCROLL_RESET_EXPR = `(() => {
  ${ROOT_SCROLL_RESET_FN}
  pagxResetRootScroll();
})()`;

// Many corpus pages defer below-the-fold content: cards, images, and whole
// sections mount lazily via `IntersectionObserver`, legacy `scroll` listeners,
// or native `<img loading="lazy">`. None of those fire while the page sits
// un-scrolled at the top, so a naive screenshot captures skeleton placeholders
// (or a body that collapsed to the initial viewport height) instead of the
// real page.
//
// `AUTO_SCROLL_SWEEP_SCRIPT` performs one top-to-bottom sweep in
// viewport-sized steps so every lazy trigger enters view at least once, and
// returns the document height afterwards. It runs entirely inside the page
// (engine-agnostic — both puppeteer and playwright accept an async function
// string via `page.evaluate`). `stepFraction < 1` overlaps successive
// viewports so an observer with a small negative `rootMargin` never slips
// between two steps.
//
// A single sweep isn't enough for infinite-scroll feeds (bilibili, weibo, …):
// reaching the bottom only *triggers* a data fetch, and the freshly-appended
// rows arrive over the network as skeletons whose fixed height keeps the
// document momentarily "stable". `settleLazyContent` therefore drives several
// sweeps from Node, waiting for `networkidle` between them, so each batch has
// landed before we decide the page has stopped growing. Everything is bounded
// (round count, document height, wall-clock budget) so a feed settles at a
// reasonable length instead of scrolling forever.
const AUTO_SCROLL_SWEEP_SCRIPT = `(async (cfg) => {
  // Use the *native* setTimeout (stashed by PAGX_VIRTUAL_CLOCK_INIT_SCRIPT
  // before it froze the page's timers for deterministic animation capture).
  // Falling through to the page's setTimeout would enqueue on the virtual
  // scheduler, which only fires when advanceTo() is called — so this real-time
  // settle sweep would never resolve and the snapshot would hang forever.
  const st = window.__pagxRealSetTimeout || setTimeout;
  const sleep = (ms) => new Promise((r) => st(r, ms));
  const docHeight = () => Math.max(
    document.body ? document.body.scrollHeight : 0,
    document.documentElement ? document.documentElement.scrollHeight : 0,
  );
  const viewportH = window.innerHeight || 900;
  const step = Math.max(1, Math.floor(viewportH * cfg.stepFraction));
  let stopped = false;
  const timer = st(() => { stopped = true; }, cfg.maxDurationMs);
  try {
  for (let pass = 0; pass < cfg.maxStepsPerSweep && !stopped; pass++) {
    window.__pagxScrollImages.refresh();
    const previous = window.scrollY || 0;
    const end = Math.max(0, Math.min(docHeight(), cfg.maxHeightPx) - viewportH);
    try { window.scrollTo(0, Math.min(previous + step, end)); } catch (_) { /* ignore */ }
    // Nudge legacy scroll-listener lazy loaders; IntersectionObserver fires on
    // its own once the element enters view, so this is only a belt-and-braces
    // signal for older libraries.
    try { window.dispatchEvent(new Event('scroll')); } catch (_) { /* ignore */ }
    await sleep(cfg.stepDelayMs);
    if (window.scrollY <= previous || window.scrollY + viewportH >= Math.min(docHeight(), cfg.maxHeightPx) - 1) break;
  }
  return { height: docHeight(), top: window.scrollY, atLimit: window.scrollY + viewportH >= cfg.maxHeightPx - 1 };
  } finally { (window.__pagxRealClearTimeout || clearTimeout)(timer); }
})`;

// IntersectionObserver includes clipping by ancestors. A transparent image still
// qualifies, and a replacement src must acquire its own observation.
function observeScrollImages() {
  const states = new WeakMap<HTMLImageElement, { source: string; known: boolean; seen: boolean }>();
  const source = (img: HTMLImageElement) => [img.currentSrc, img.getAttribute('src'), img.srcset, img.sizes].join('\u0000');
  const observer = new IntersectionObserver(entries => {
    for (const entry of entries) {
      const image = entry.target as HTMLImageElement;
      const state = states.get(image);
      if (state && state.source === source(image)) {
        state.known = true;
        state.seen ||= entry.isIntersecting;
      }
    }
  });
  const refresh = () => {
    for (const image of document.images) {
      if (image.complete || image.loading !== 'lazy') continue;
      const version = source(image);
      if (states.get(image)?.source === version) continue;
      states.set(image, { source: version, known: false, seen: false });
      observer.unobserve(image);
      observer.observe(image);
    }
  };
  (window as any).__pagxScrollImages = {
    refresh,
    pending(image: HTMLImageElement) {
      if (image.complete) return false;
      const state = states.get(image);
      return image.loading !== 'lazy' || !state?.known || state.seen;
    },
    close() { observer.disconnect(); delete (window as any).__pagxScrollImages; },
  };
  refresh();
}

// Wait (bounded) for any in-flight images to finish decoding so they actually
// paint, then return to the origin so downstream rect measurement / screenshot
// framing (which also resets scroll) starts clean, and flush layout.
const AUTO_SCROLL_FINALIZE_SCRIPT = `(async (cfg) => {
  ${ROOT_SCROLL_RESET_FN}
  // Native setTimeout (see AUTO_SCROLL_SWEEP_SCRIPT) — the virtual clock freezes
  // the page's own setTimeout, so the image-decode race below must use the real
  // timer or it would never time out.
  const st = window.__pagxRealSetTimeout || setTimeout;
  const sleep = (ms) => new Promise((r) => st(r, ms));
  let expired = cfg.imageWaitMs <= 0;
  const timer = st(() => { expired = true; }, cfg.imageWaitMs);
  try {
    while (!expired) {
      window.__pagxScrollImages.refresh();
      if (!Array.from(document.images).some(im => window.__pagxScrollImages.pending(im))) break;
      await sleep(Math.min(50, cfg.imageWaitMs));
    }
  } finally { (window.__pagxRealClearTimeout || clearTimeout)(timer); }
  pagxResetRootScroll();
  if (document.body) { void document.body.offsetHeight; }
  // A layout flush can engage scroll anchoring; pin the root once more immediately
  // before returning control to the snapshot/baseline caller.
  pagxResetRootScroll();
})`;

// Many corpus pages mount a React app via `@babel/standalone` loaded from a CDN
// with `<script type="text/babel" data-presets="react">`. Recent Babel releases
// flipped `@babel/preset-react`'s default `runtime` from `classic` to
// `automatic`. Under the automatic runtime JSX compiles to
// `import { jsx } from "react/jsx-runtime"`, and Babel injects that output as a
// plain (non-module) <script>, so the browser throws "Cannot use import
// statement outside a module" — the app never mounts and the body collapses to
// zero height. We can't pin the CDN version, so force the classic runtime by
// wrapping the `react` preset before Babel's DOMContentLoaded transform runs.
// Registering the listener from an init script (document_start) guarantees it
// fires before Babel's own handler, and the patch is a no-op on pages that
// never define `window.Babel`.
const BABEL_CLASSIC_RUNTIME_SHIM = `(function () {
  function patch() {
    try {
      var B = window.Babel;
      var preset = B && B.availablePresets && B.availablePresets.react;
      if (typeof preset !== 'function' || preset.__classicRuntimePatched) return;
      var wrapped = function (api, opts) {
        opts = opts || {};
        if (opts.runtime === undefined) opts.runtime = 'classic';
        return preset(api, opts);
      };
      wrapped.__classicRuntimePatched = true;
      B.availablePresets.react = wrapped;
    } catch (e) { /* leave the page untouched if Babel's shape changed */ }
  }
  document.addEventListener('DOMContentLoaded', patch, true);
})();`;

// eslint-disable-next-line @typescript-eslint/no-explicit-any
export type ConsoleListener = (msg: any) => void;
export type PageErrorListener = (err: Error) => void;
export type ResponseListener = (resp: BrowserResponse) => void | Promise<void>;

export interface OpenAndSettlePageOptions {
  task?: ConversionTask;
  viewportWidth?: number;
  viewportHeight?: number;
  waitMs?: number;
  selector?: string;
  cookies?: CookieParam[];
  // [key, value] pairs.
  headers?: Array<[string, string]>;
  onConsole?: ConsoleListener | null;
  onPageError?: PageErrorListener | null;
  onResponse?: ResponseListener | null;
  beforeNavigate?: (page: Page) => Promise<void>;
  initScripts?: string[];
  // Prefer the page's static/reduced-motion presentation. Defaults to true:
  // PAGX is a static snapshot, so entrance-animation start states (commonly
  // opacity:0) would otherwise make content disappear from the export.
  reducedMotion?: boolean;
  // Walk the viewport from top to bottom before settling so lazy-loaded content
  // (IntersectionObserver / scroll listeners / native `loading="lazy"`) is
  // realised instead of captured as skeleton placeholders. Defaults to true;
  // set `HTML_SNAPSHOT_NO_AUTOSCROLL=1` (or pass `false`) to skip it.
  autoScroll?: boolean;
}

// Tuning for the lazy-content warm-up scroll. Bounded on every axis so an
// infinite-scroll feed settles at a reasonable length rather than growing
// unbounded. Shared by every caller of `openAndSettlePage` so the baseline and
// the subset always measure the same page state.
const AUTO_SCROLL_CONFIG = {
  // Fraction of the viewport to advance per step (<1 overlaps successive views).
  stepFraction: 0.8,
  // Pause after each in-page step for observers/listeners to react and requests
  // to fire before the next step.
  stepDelayMs: 120,
  // Steps in a single top-to-bottom sweep (a tall feed rendered in one round).
  maxStepsPerSweep: 80,
  // Sweeps to run: each triggers the next infinite-scroll batch; we stop early
  // once the document stops growing (see `settleLazyContent`).
  maxRounds: 12,
  // Per-round wait for the freshly-triggered data/image fetches to go quiet.
  networkIdleMs: 4000,
  // Hard caps guarding against infinite-scroll pages that never stop growing.
  // Stop sweeping once the page has grown past the height we can actually
  // capture: the baseline and subset both clamp the final canvas to
  // MAX_CAPTURE_HEIGHT_PX, so scrolling a feed taller than that only wastes the
  // time budget on content that will be cropped off-canvas anyway.
  maxHeightPx: MAX_CAPTURE_HEIGHT_PX,
  maxTotalMs: 25000,
  // Rounds of unchanged document height before we call the page settled.
  stableRounds: 2,
  // Bounded wait for in-flight image decode in the finalize step.
  imageWaitMs: 5000,
};

// Realise lazy content by alternating an in-page top-to-bottom sweep with a
// Node-side `networkidle` wait, repeating until the document stops growing (or
// a bound trips). Non-fatal: a page that throws mid-scroll (or an engine that
// rejects the evaluate) falls through to whatever is already rendered.
async function settleLazyContent(page: Page, engine: EngineName, task?: ConversionTask, discoverOnly = false): Promise<void> {
  const cfg = AUTO_SCROLL_CONFIG;
  const startedAt = performance.now();
  let lastHeight = -1;
  let lastTop = -1;
  let stable = 0;
  try {
    // Neutralise `html { scroll-behavior: smooth }` for the duration of the
    // warm-up. Under smooth behaviour every `window.scrollTo(...)` below eases
    // to its target over several hundred ms instead of jumping, so the sweep's
    // 120ms-per-step cadence would outrun the animation (below-the-fold lazy
    // triggers never actually enter view) and the finalize `scrollTo(0, 0)`
    // would leave the page mid-animation away from the origin. Forcing
    // `auto !important` on <html>/<body> makes every scroll here synchronous.
    await page.evaluate(ROOT_SCROLL_RESET_EXPR);
    await page.evaluate(observeScrollImages);
    for (let round = 0; round < cfg.maxRounds; round++) {
      const localRemaining = cfg.maxTotalMs - (performance.now() - startedAt);
      if (localRemaining <= 0) break;
      const maxDurationMs = task?.settleRemaining(localRemaining) ?? localRemaining;
      if (!maxDurationMs) { task?.markPreparationTimeout('lazy-scroll'); break; }
      const position = await page.evaluate(
        `${AUTO_SCROLL_SWEEP_SCRIPT}(${JSON.stringify({ ...cfg, maxDurationMs })})`,
      );
      if (discoverOnly) break;
      // Let this round's freshly-triggered data/image fetches land before we
      // judge whether the page has stopped growing.
      if (task) await task.prepare('lazy-network', cfg.networkIdleMs, ms => waitForNetworkIdle(page, engine, ms));
      else await waitForNetworkIdle(page, engine, cfg.networkIdleMs);
      if (!position || position.atLimit) break;
      if (Math.abs(position.height - lastHeight) < 4 && position.top === lastTop) {
        stable += 1;
      } else {
        stable = 0;
        lastHeight = position.height;
        lastTop = position.top;
      }
      if (stable >= cfg.stableRounds) break;
    }
    const imageWaitMs = discoverOnly ? 0 : (task?.settleRemaining(cfg.imageWaitMs) ?? cfg.imageWaitMs);
    if (!discoverOnly && !imageWaitMs) task?.markPreparationTimeout('lazy-images');
    await page.evaluate(`${AUTO_SCROLL_FINALIZE_SCRIPT}(${JSON.stringify({ imageWaitMs })})`);
  } catch (error) {
    task?.checkpoint();
    if (error instanceof ConversionTimeoutError || error instanceof CaptureLimitError) throw error;
    // Best-effort: still try to return the page to the origin so later framing
    // isn't thrown off by a mid-scroll failure.
    try {
      await page.evaluate(ROOT_SCROLL_RESET_EXPR);
    } catch (_e) { /* ignore */ }
  } finally {
    if (!task?.signal.aborted) await page.evaluate('window.__pagxScrollImages?.close()').catch(() => {});
    task?.checkpoint();
  }
}

// Open a fresh page on `browserOrWrapper`, navigate to `url`, and apply the
// standard wait strategy. `url` must already be a fully-qualified URL —
// callers are responsible for prepending `file://` when the input is a local
// path. Returns the page; the caller is responsible for closing it.
//
// `browserOrWrapper` may be either:
//   - the `{ browser, engine }` wrapper returned by `launchBrowser`, or
//   - a raw puppeteer Browser (legacy callers — engine defaults to puppeteer).
export async function openAndSettlePage(
  browserOrWrapper: EngineWrapper | Browser,
  url: string,
  opts?: OpenAndSettlePageOptions,
): Promise<Page> {
  const {
    viewportWidth = 1400,
    viewportHeight = 900,
    waitMs = 800,
    selector = '',
    cookies = [],
    headers = [],
    onConsole = null,
    onPageError = null,
    onResponse = null,
    initScripts = [],
    reducedMotion = true,
    autoScroll = process.env.HTML_SNAPSHOT_NO_AUTOSCROLL !== '1',
  } = opts || {};

  const { engine } = unwrap(browserOrWrapper);
  const task = opts?.task;
  task?.checkpoint('prepare');
  const create = () => newPage(browserOrWrapper, {
    viewport: { width: viewportWidth, height: viewportHeight, deviceScaleFactor: 1 },
  });
  const owned = task ? await task.own(async () => {
    const page = await create();
    return { page, close: page.close.bind(page) };
  }, resource => closePage(resource.page, resource.close)) : undefined;
  const page = owned ? owned.value.page : await create();
  if (owned) page.close = owned.close;
  try {
    // Set the media preference before navigation so inline boot scripts and
    // `@media (prefers-reduced-motion: reduce)` rules see it on first paint.
    // Presentation/deck pages commonly use this branch to reveal every slide's
    // content instead of leaving inactive slides at their entrance opacity.
    await emulateReducedMotion(page, engine, reducedMotion);
    if (onConsole) page.on('console', onConsole);
    if (onPageError) page.on('pageerror', onPageError);
    // Register onResponse before any navigation so the listener captures the
    // very first request's bytes (favicon, document, …). Used by snapshot.js
    // to cache image responses for later in-page inlining without paying the
    // CORS round-trip a second time.
    if (onResponse) page.on('response', onResponse);
    if (opts?.beforeNavigate) await opts.beforeNavigate(page);
    // Init scripts must be registered before `page.goto` so the page's own
    // inline scripts see the helper bundles already on `window`. Each entry
    // is a self-contained source string (callers prepare it with
    // `windowAttachScript` from lib/browser-snapshot.ts / lib/icon-font.ts).
    // Always register the Babel classic-runtime shim first so it is in place
    // before any caller-supplied init scripts and before the page's own scripts.
    await addInitScript(page, engine, RESOURCE_POLICY_INIT_SCRIPT);
    await addInitScript(page, engine, BABEL_CLASSIC_RUNTIME_SHIM);
    for (const script of initScripts) {
      if (script) await addInitScript(page, engine, script);
    }

    if (headers.length > 0) {
      const headerMap: Record<string, string> = {};
      for (const [key, value] of headers) headerMap[key] = value;
      await page.setExtraHTTPHeaders(headerMap);
    }
    if (cookies.length > 0) {
      // Scope cookies to the navigation target so they travel on the very first
      // request. Both engines accept `{ name, value, url }` here.
      const scoped = cookies.map((c) => ({ ...c, url }));
      await addCookies(page, engine, scoped);
    }

    // Discover lazy resources while unrelated subresources are still loading.
    // A scenario owns the scroll position and waits for load before its first action.
    const waitUntil = mapWaitUntil(engine, autoScroll ? 'domcontentloaded' : 'load');
    try {
      if (task) {
        const ready = await task.prepare('navigation', 30000, async timeout => {
          await page.goto(url, { waitUntil, timeout });
          return true;
        });
        if (!ready) throw new Error('Navigation timeout');
      } else await page.goto(url, { waitUntil, timeout: 30000 });
    } catch (err) {
      // A navigation *timeout* should still not fail the whole render: the
      // document is usually parsed and painted well before every last subresource
      // resolves, so fall back to whatever is rendered as long as a body exists
      // and let the waitForRoot + waitMs steps below give async apps time to
      // mount. Anything that is not a timeout (a genuinely broken navigation) is
      // re-thrown.
      task?.checkpoint();
      const msg = err && (err as Error).message ? (err as Error).message : String(err);
      if (!/timeout/i.test(msg)) throw err;
      if (task?.settleExpired) task.markPreparationTimeout('navigation');
      if (typeof page.url === 'function' && /^(about:blank|chrome-error:)/.test(page.url())) throw err;
      let hasBody = await page.evaluate(() => !!document.body).catch(() => false);
      if (!hasBody) {
        // No `<body>` yet usually means a parser-blocking `<script src="cdn…">`
        // queued behind slow external stylesheets stalled the HTML parser before
        // it reached `<body>` (common under high concurrency when shared CDNs are
        // saturated). The document is still live — give the parser a bounded
        // extra window to finish rather than failing the whole render, then
        // re-check. Only if the body never materialises is this a genuine dead
        // navigation worth re-throwing.
        hasBody = await page
          .waitForSelector('body', { timeout: task?.remaining(15000) ?? 15000 })
          .then(() => true)
          .catch(() => false);
        if (!hasBody) throw err;
      }
    }

    if (autoScroll && await page.evaluate('document.readyState !== "complete"')) {
      await settleLazyContent(page, engine, task, true);
      const load = (timeout: number) => engine === 'playwright'
        ? page.waitForLoadState('load', { timeout }).then(() => true, () => false)
        : page.waitForFunction('document.readyState === "complete"', { timeout, polling: 100 }).then(
          async (handle: any) => { await handle.dispose(); return true; }, () => false);
      if (task) await task.prepare('document-load', 30000, load);
      else await load(30000);
    }

    // Best-effort settle: give the network a short, bounded chance to go quiet so
    // late `@font-face` fetches and SPA XHRs land before we screenshot. This is
    // non-fatal — `waitForNetworkIdle` resolves either way — so a chatty CDN only
    // costs the settle budget instead of failing navigation the way a
    // `networkidle`-gated `goto` would.
    if (task) await task.prepare('network-idle', 5000, ms => waitForNetworkIdle(page, engine, ms));
    else await waitForNetworkIdle(page, engine, 5000);

    // A quiet network does not guarantee Chromium has re-laid-out text with the
    // real webfaces yet: when the idle window opens mid-download, every subsequent
    // rect measurement runs on fallback metrics, whose narrower glyphs shift wrap
    // points (getflect.app's clamp()-scaled, NBSP-glued hero copy wraps "But
    // nowhere" onto line 1 under fallback metrics but onto line 2 once the
    // webfont lands — both fill the same ~708px line, so the divergence is
    // invisible until the snapshot's own fonts re-typeset the text).
    // `document.fonts.ready` resolves once all pending font loads finish — or
    // fail, which settles too — matching what a visitor's browser shows after
    // first paint. Bounded by a real-clock timeout (the virtual-clock init script
    // may have frozen the page's own setTimeout) so a stalled font request
    // degrades to the pre-fix behaviour instead of hanging the snapshot.
    try {
      const waitFonts = (ms: number) => page.evaluate(
        `Promise.race([document.fonts.ready.then(() => true), ` +
          `new Promise((r) => (window.__pagxRealSetTimeout || setTimeout)(() => r(false), ${ms}))])`,
      );
      if (task) await task.prepare('fonts-ready', 10000, waitFonts);
      else await waitFonts(10000);
    } catch (_) { /* best-effort: proceed with whatever fonts are loaded */ }

    if (selector) {
      await page.waitForSelector(selector, { timeout: task?.remaining(15000) ?? 15000 });
    } else {
      try {
        const waitRoot = (timeout: number) => page.waitForFunction(ROOT_HAS_CHILDREN_SCRIPT, { timeout })
          .then(() => true, () => false);
        if (task) await task.prepare('app-root', 10000, waitRoot);
        else await waitRoot(10000);
      } catch (_) { /* not fatal — pages without #root simply skip this wait */ }
    }

    if (waitMs > 0) {
      if (task) await task.wait(waitMs);
      else await new Promise((r) => setTimeout(r, waitMs));
    }

    // Realise lazy-loaded content by walking the viewport top-to-bottom. Done
    // after the initial settle (app mounted, first paint done) so observers are
    // registered, and before returning so the caller screenshots/measures the
    // fully-populated page. Runs for baseline, snapshot, and the flex counter
    // alike, keeping every measurement on the same page state.
    if (autoScroll) {
      await settleLazyContent(page, engine, task);
    }

    task?.checkpoint();
    return page;
  } catch (error) {
    await page.close().catch(() => {});
    task?.checkpoint();
    throw error;
  }
}
