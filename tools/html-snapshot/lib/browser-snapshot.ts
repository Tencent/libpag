// Browser-side payload for html-snapshot.
//
// All helpers used by the snapshot pass live as Node-level functions in this
// file; they are concatenated (via `Function.prototype.toString`) into a single
// IIFE string that runs inside the headless browser. The Node side never
// invokes the helpers itself — they reference browser globals such as
// `document`, `getComputedStyle`, `Range`, `Node`, and `getBoundingClientRect`.
//
// The IIFE layout is:
//   1. Helper function declarations (hoisted to the top of the IIFE).
//   2. Constants that depend on the helpers (Sets, Maps, the STYLE_SCHEMA
//      table, the KIND_DISPATCH table). Embedded as raw JS source because
//      Sets/Maps/Objects-with-arrow-functions aren't trivially serialisable.
//   3. `return snapshotMain();` — the entry point.
//
// `inlineExternalImages` stays as a regular self-contained function passed to
// `page.evaluate`; it does not need the helpers above.
//
// TypeScript caveats for this file:
//   - Functions whose `.toString()` source is concatenated and shipped to the
//     browser MUST remain top-level `function` declarations. Do not rewrite
//     them as arrow functions or class methods — the IIFE wrapper depends on
//     hoisting + on the textual form re-parsing as a stand-alone declaration.
//   - The compile target is ES2022 (commonjs module), so async/await and
//     generators are preserved verbatim — no helper insertion (`__awaiter`,
//     `__generator`) pollutes the serialised source.
//   - `@ts-nocheck` disables type-checking for this file. Most of the body is
//     DOM-mutation code that operates on dynamic structural shapes; introducing
//     full types would require interface declarations for every internal
//     mini-record this walker passes around (style maps, layout boxes, the
//     STYLE_SCHEMA / KIND_DISPATCH tables, etc.). The existing JS is heavily
//     reviewed and tested; running it through tsc strict mode would force
//     hundreds of `any` casts without buying any callable type safety, since
//     the only consumers are puppeteer's `page.evaluate` (untyped) and the
//     thin Node-side `inlineCanvases`/`inlineExternalImages` wrappers.
//     Public re-exports below are typed via the explicit `module.exports`
//     equivalent at the bottom of the file.

// @ts-nocheck

import * as fontFacePass from './font-face-pass';
const {
  collectCarryOverFontFaces, cssQuotedString, fontFaceRuleCss,
  normalizeFontFaceStyle, normalizeFontFaceWeight,
} = fontFacePass;

import { DROP_TAG_NAMES_JSON } from './dom-tags';
import { PAINT_PLAN_HELPERS_SRC, PAINT_PLAN_CONSTANTS_SRC } from './paint-plan';
// Imported under a distinct name because the value is only embedded as a
// literal into PAYLOAD_CONSTANTS_SRC below (Node side). The browser-scope
// `MAX_CAPTURE_HEIGHT_PX` that `snapshotMain` references is the const defined
// there — keeping the names apart stops tsc from rewriting `snapshotMain`'s
// reference to `common_1.MAX_CAPTURE_HEIGHT_PX`, which would be undefined once
// the function is stringified into the browser payload (same pattern as
// DROP_TAG_NAMES_JSON → the browser-scope DROP_TAGS Set).
import { MAX_CAPTURE_HEIGHT_PX as MAX_CAPTURE_HEIGHT_PX_NODE } from './common';

// Marker a renderer stamps on the box that must carry the author `name` when the element's
// own outer box is not the first emitted tag (see `applyLayerName`). Declared as a plain
// module-level `const` (not an import) so tsc leaves the bare identifier untouched when it
// stringifies the helper functions into the browser payload; the same value is re-declared in
// PAYLOAD_CONSTANTS_SRC via interpolation so the shipped helpers resolve it in-page, while the
// Node-side helpers (and their unit tests) resolve it here.
const NAME_ANCHOR_ATTR = 'data-pagx-name-anchor';

// Internal bridge to the HTML importer for a measured width that must remain available while
// the subset transformer recovers flex geometry, but must not become an authored PAGX width.
// See `isIntrinsicInlineContentWidth` and HTMLStyleCascade::computeBoxAttributes.
const INTRINSIC_WIDTH_ATTR = 'data-pagx-intrinsic-width';

// Only enabled while converting an inert, computed-style copy. Its viewport,
// root layout, scroll offsets and sampled animation values must stay intact.
let SNAPSHOT_CURRENT_STATE = false;
let SNAPSHOT_REFERENCE = value => value;

// Whitespace-collapse pattern that spares NBSP (U+00A0). Source pages run English-typography
// pre-passes that glue short function words to their neighbours with NBSP (e.g. getflect.app's
// `applyEnglishTypography` rewrites "to perform" / "But nowhere" into "to\u00a0perform" /
// "But\u00a0nowhere"), which is exactly the line-break-unit semantics the author designed.
// JS `\s` matches U+00A0, so a plain `/\s+/g` collapse would silently demote every NBSP to a
// breakable ASCII space — nowrap protects the first paint, but any PAGX-side re-typeset
// (text edit, box resize) would then break inside those glued pairs. `[^\S\u00a0]` matches
// whitespace except NBSP (\S is the negated whitespace class, so its complement minus NBSP is
// exactly the collapsible set). The PAGX importer already treats NBSP as a real glyph
// (see BOUNDARY_SPACE) and LineBreaker maps it to the GL (glue) class, so a preserved NBSP
// keeps its no-break meaning downstream. Note that every call site pairs the collapse with a
// `.trim()`, which strips a leading/trailing NBSP as well, so only NBSPs inside the text are
// preserved. Re-declared in PAYLOAD_CONSTANTS_SRC for the
// browser payload (same pattern as BOUNDARY_SPACE).
const COLLAPSIBLE_WS = /[^\S\u00a0]+/g;

/* eslint-disable no-undef, no-inner-declarations */

// ===== Style-value normalisers =====

// Preserve the full CSS font stack but rewrite embedded double quotes as
// single quotes so the value embeds safely inside the surrounding
// style="…" attribute. CSS parses single- and double-quoted family names
// equivalently, and the PAGX HTML importer (`ParseFontFamilyTokens`)
// splits on top-level commas and strips either quote style, so a stack
// like `"PingFang SC", -apple-system, sans-serif` round-trips: the
// importer's first concrete family lands on `Text::fontFamily` and the
// remaining concrete entries are registered as document-level fallbacks.
function normalizeFontFamily(value: string): string {
  if (!value) return '';
  return value.replace(/"/g, "'");
}

// Nearest ancestor (or document root) `lang` value; empty when none is declared. Never
// guessed from the content.
function collectLanguage(el) {
  try {
    const holder = el && typeof el.closest === 'function' ? el.closest('[lang]') : null;
    if (holder) {
      const lang = holder.getAttribute('lang');
      if (lang && String(lang).trim()) return String(lang).trim();
    }
    if (typeof document !== 'undefined' && document.documentElement) {
      const rootLang = document.documentElement.getAttribute('lang');
      if (rootLang && String(rootLang).trim()) return String(rootLang).trim();
    }
    return '';
  } catch (err) {
    return '';
  }
}

// Escapes text for a single-quoted XML attribute.
function escapeSingleQuotedAttr(value) {
  return String(value)
    .replace(/&/g, '&amp;')
    .replace(/'/g, '&apos;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;');
}

function buildLanguageAttribute(el) {
  const lang = collectLanguage(el);
  return lang ? ` lang='${escapeSingleQuotedAttr(lang)}'` : '';
}

// PAGX only models `overflow: hidden`. `clip`, `auto`, and `scroll` all map to
// hidden (closest visual approximation — no scrollbars / no painting outside).
function normalizeOverflow(value) {
  if (!value) return '';
  if (value === 'clip' || value === 'auto' || value === 'scroll') return 'hidden';
  return value;
}

// Chromium reports `border-radius` in its long-form (`T R B L`). The subset only
// accepts a single value, and authoring the long form (especially `0px 0px 0px
// 0px`) pollutes the diff. Collapse `T R B L` → single value when all four
// lengths agree, and drop entirely when they all collapse to zero. Mixed values
// are passed through verbatim and left to the importer to handle.
function normalizeBorderRadius(value) {
  if (!value) return '';
  const tokens = value.split(/\s+/).filter(Boolean);
  if (tokens.length === 0) return '';
  if (tokens.every((t) => t === tokens[0])) {
    if (tokens[0] === '0' || tokens[0] === '0px') return '';
    return tokens[0];
  }
  return value;
}

// Normalize every URL independently, preserving gradient/none layers and their list indices.
// Single-quoted CSS strings embed safely in the snapshot's double-quoted HTML style attributes.
function normalizeBackgroundImage(value) {
  if (!value || value.trim() === 'none') return '';
  const hasGradient = /(?:^|\s|,)(?:repeating-)?(?:linear|radial|conic)-gradient\(/i.test(value);
  let found = false;
  const normalized = value.replace(/url\(\s*(?:"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|[^)]*)\s*\)/gi, token => {
    found = true;
    let url = token.slice(token.indexOf('(') + 1, -1).trim();
    if (url[0] === '"' || url[0] === "'") url = url.slice(1, -1);
    else if (/[\s'"]/.test(url)) return 'none';
    url = url.replace(/\\(['"\\])/g, '$1');
    if (/^file:/i.test(url)) {
      try {
        const u = new URL(url);
        url = decodeURIComponent(u.pathname);
        if (/^\/[A-Za-z]:/.test(url)) url = url.slice(1);
      } catch (_) { return 'none'; }
    }
    const escaped = SNAPSHOT_REFERENCE(url).replace(/\\/g, '\\\\').replace(/"/g, "'").replace(/'/g, "\\'");
    return `url('${escaped}')`;
  });
  return found || hasGradient ? normalized : '';
}

// `background-clip: text` routes a gradient `background-image` to descendant
// text fills in the importer (the text glyphs are filled with the gradient
// instead of the element painting a rectangular gradient). Layered box clips
// (`padding-box` / `content-box` / `border-box`, comma-separated per
// background layer) are kept verbatim: a layer clipped tighter than the
// border box is how CSS paints gradient borders (transparent border + a
// border-box layer showing through a padding-box layer's inset), and the
// importer rebuilds each layer with its own inset geometry. A list where
// every layer is the default `border-box` still collapses to '' so the
// STYLE_SCHEMA defaults filter drops the property. Chromium computed style
// already coalesces `-webkit-background-clip` into the unprefixed
// `background-clip`, so a single schema entry suffices.
//
// Keyword validation is deliberately left to the importer's
// `TransformBackgroundClip`, which drops a value the subset cannot express
// (an unknown keyword, or `text` mixed into a per-layer list) with a
// diagnostic naming the offending value. Snapshot-side validation could only
// drop silently, and would have to duplicate that table: this function's job
// is to normalize the forms PAGX *can* express, not to re-check them.
function normalizeBackgroundClip(value) {
  if (!value) return '';
  const v = value.trim().toLowerCase();
  if (v === 'text') return 'text';
  const layers = v.split(',').map((s) => s.trim()).filter(Boolean);
  if (layers.length === 0) return '';
  if (layers.every((l) => l === 'border-box')) return '';
  return layers.join(', ');
}

// PAGX's mask-image supports the same value forms as background-image: a
// gradient function, an SVG `data:image/svg+xml,...` URI (rebuilt into a
// contour/alpha mask layer), or a raster `url(...)` (PNG/JPEG/WebP) turned into
// an image-backed alpha/luminance mask layer. All three share background-image's
// URL handling, so reuse it verbatim: a local `file://` mask url is rewritten to
// the plain absolute path the importer + tgfx load directly (an un-normalized
// `file://` url reaches `ImageCodec::MakeFrom` as-is and fails to decode, which
// silently drops the mask), while `data:` / `http(s)` urls pass through untouched.
function normalizeMaskImage(value) {
  return normalizeBackgroundImage(value);
}

// PAGX rebuilds `clip-path` into a contour mask layer, either from a `url(#id)`
// reference to a <clipPath> def (Chromium reports it verbatim as `url("#id")`) or
// from a CSS basic shape — `polygon()`, `path()`, `circle()`, `ellipse()`,
// `inset()` — which the importer synthesises into equivalent SVG geometry in the
// masked box's local space. Both forms are kept; other values (`none`, `shape()`,
// unknown functions) collapse to '' so STYLE_SCHEMA's `defaults` filter drops the
// property entirely.
function normalizeClipPath(value) {
  if (!value) return '';
  const trimmed = value.trim();
  return /^(url|polygon|path|circle|ellipse|inset)\(/i.test(trimmed) ? trimmed : '';
}

// Format a number for SVG geometry: round to sub-pixel precision and drop a
// trailing `.0` so `10` stays `10` (not `10px` — SVG coordinates are unitless
// user units) and `12.5` stays `12.5`.
function pagxClipNum(n) {
  if (!isFinite(n)) return '0';
  const r = Math.round(n * 1000) / 1000;
  return String(r);
}

// Split `str` on top-level occurrences of `sep` (a single char), ignoring any
// separators nested inside parentheses (so `calc(100% - 10px)` and function
// arguments survive intact). Used to break a `polygon()` vertex list on commas
// and an argument on whitespace.
function pagxClipSplitTop(str, sep) {
  const out = [];
  let depth = 0;
  let cur = '';
  for (let i = 0; i < str.length; i++) {
    const c = str[i];
    if (c === '(') depth++;
    else if (c === ')') depth = Math.max(0, depth - 1);
    if (depth === 0 && (sep === ' ' ? /\s/.test(c) : c === sep)) {
      if (cur.trim() !== '') out.push(cur.trim());
      cur = '';
      continue;
    }
    cur += c;
  }
  if (cur.trim() !== '') out.push(cur.trim());
  return out;
}

// Evaluate a CSS <length-percentage> (optionally wrapped in `calc()`, possibly
// nested, with `+ - * /`) to pixels. `%` resolves against `basis`; unitless and
// `px` values pass through. Unknown units / functions (min/max/clamp/var) yield
// 0 for the offending term rather than throwing, so a partially-understood value
// degrades instead of dropping the whole clip. This is a small recursive-descent
// evaluator (expr → term → factor) matching CSS calc precedence.
function pagxEvalLengthPx(token, basis) {
  const s = String(token == null ? '' : token).trim();
  if (s === '') return 0;
  let i = 0;
  function skip() { while (i < s.length && /\s/.test(s[i])) i++; }
  function parseFactor() {
    skip();
    if (s[i] === '(') {
      i++;
      const v = parseExpr();
      skip();
      if (s[i] === ')') i++;
      return v;
    }
    if (s.slice(i, i + 5).toLowerCase() === 'calc(') {
      i += 5;
      const v = parseExpr();
      skip();
      if (s[i] === ')') i++;
      return v;
    }
    const m = /^([+-]?(?:\d+\.?\d*|\.\d+))(px|%)?/i.exec(s.slice(i));
    if (!m) { i = s.length; return 0; }
    i += m[0].length;
    let val = parseFloat(m[1]);
    if (m[2] === '%') val = basis * val / 100;
    return val;
  }
  function parseTerm() {
    let v = parseFactor();
    skip();
    while (s[i] === '*' || s[i] === '/') {
      const op = s[i++];
      const r = parseFactor();
      v = op === '*' ? v * r : (r !== 0 ? v / r : 0);
      skip();
    }
    return v;
  }
  function parseExpr() {
    let v = parseTerm();
    skip();
    while (s[i] === '+' || s[i] === '-') {
      const op = s[i++];
      const r = parseTerm();
      v = op === '+' ? v + r : v - r;
      skip();
    }
    return v;
  }
  return parseExpr();
}

// Parse a `clip-path` value into `{ shape, args, box }` where `shape` is one of
// inset/circle/ellipse/polygon/path, `args` is the raw text inside the shape
// function, and `box` is the resolved <geometry-box> keyword (defaults to
// `border-box`, CSS's default reference box for HTML). Returns null for `none`,
// `url(...)` (handled by the normalizer), and unrecognised values.
function pagxParseClipShape(raw) {
  const s = String(raw == null ? '' : raw).trim();
  if (s === '' || s.toLowerCase() === 'none') return null;
  if (/^url\(/i.test(s)) return null;
  const m = /(inset|circle|ellipse|polygon|path)\s*\(/i.exec(s);
  if (!m) return null;
  const start = m.index + m[0].length;
  let depth = 1;
  let j = start;
  for (; j < s.length; j++) {
    if (s[j] === '(') depth++;
    else if (s[j] === ')') { depth--; if (depth === 0) break; }
  }
  const args = s.slice(start, j);
  const outside = (s.slice(0, m.index) + ' ' + s.slice(j + 1)).toLowerCase();
  const boxKeywords = [
    'border-box', 'padding-box', 'content-box', 'margin-box',
    'fill-box', 'stroke-box', 'view-box',
  ];
  let box = 'border-box';
  for (const kw of boxKeywords) {
    if (new RegExp('(^|\\s)' + kw + '(\\s|$)').test(outside)) { box = kw; break; }
  }
  return { shape: m[1].toLowerCase(), args, box };
}

// Resolve the clip-path reference box to a pixel rect `{ x, y, w, h }` in the
// element's own border-box coordinate space (origin at the border-box top-left,
// matching the `width`/`height` the snapshot emits and the `viewBox` the C++
// importer frames the mask in). `fill-box` / `stroke-box` / `view-box` (SVG-only)
// fall back to border-box for HTML boxes.
function pagxClipRefRect(box, width, height, computed) {
  const bt = borderWidthOf(computed, 'top');
  const br = borderWidthOf(computed, 'right');
  const bb = borderWidthOf(computed, 'bottom');
  const bl = borderWidthOf(computed, 'left');
  if (box === 'padding-box') {
    return { x: bl, y: bt, w: width - bl - br, h: height - bt - bb };
  }
  if (box === 'content-box') {
    const p = readPadding(computed);
    return {
      x: bl + p.left, y: bt + p.top,
      w: width - bl - br - p.left - p.right,
      h: height - bt - bb - p.top - p.bottom,
    };
  }
  if (box === 'margin-box') {
    const mgn = readMargin(computed);
    return {
      x: -mgn.left, y: -mgn.top,
      w: width + mgn.left + mgn.right,
      h: height + mgn.top + mgn.bottom,
    };
  }
  return { x: 0, y: 0, w: width, h: height };
}

// Resolve an `at <position>` list (CSS <position>, 1-2 tokens handled) into an
// absolute center point inside `rect`. Keywords map to edges/center; percentages
// resolve against the rect axis; lengths are px offsets from the top-left.
function pagxClipPosition(tokens, rect) {
  function axis(tok, base, origin, isX) {
    const t = String(tok || '').toLowerCase();
    if (t === 'center' || t === '') return origin + base / 2;
    if (isX && t === 'left') return origin;
    if (isX && t === 'right') return origin + base;
    if (!isX && t === 'top') return origin;
    if (!isX && t === 'bottom') return origin + base;
    return origin + pagxEvalLengthPx(tok, base);
  }
  let xTok = 'center';
  let yTok = 'center';
  if (tokens.length === 1) {
    const t = tokens[0].toLowerCase();
    if (t === 'top' || t === 'bottom') { yTok = t; } else { xTok = tokens[0]; }
  } else if (tokens.length >= 2) {
    // Vertical keyword may lead (e.g. `top right`); otherwise first token is X.
    const a = tokens[0].toLowerCase();
    const b = tokens[1].toLowerCase();
    if (a === 'top' || a === 'bottom' || b === 'left' || b === 'right') {
      yTok = tokens[0]; xTok = tokens[1];
    } else {
      xTok = tokens[0]; yTok = tokens[1];
    }
  }
  return {
    cx: axis(xTok, rect.w, rect.x, true),
    cy: axis(yTok, rect.h, rect.y, false),
  };
}

// Resolve a circle/ellipse shape radius token against a per-axis basis, honouring
// the `closest-side` / `farthest-side` keywords (measured from the center `c`
// within `[origin, origin+base]`). `null` basisDiagonal signals the ellipse
// per-axis case; circle passes the diagonal basis for `%`.
function pagxClipRadius(tok, base, origin, c, basisForPercent) {
  const t = String(tok || '').toLowerCase().trim();
  if (t === '' || t === 'closest-side') return Math.max(0, Math.min(c - origin, origin + base - c));
  if (t === 'farthest-side') return Math.max(c - origin, origin + base - c);
  return pagxEvalLengthPx(tok, basisForPercent == null ? base : basisForPercent);
}

// Convert a parsed clip-path shape to the INNER markup of a `<clipPath>` (the
// child shape element(s)), with all coordinates resolved into `rect`'s pixel
// space. Returns '' for shapes that cannot be represented. The C++ importer
// serializes exactly these children into a white-filled `<svg>` and reads their
// coverage as a contour mask, so no fill/stroke needs to be set here.
function pagxClipShapeToInner(parsed, rect) {
  const shape = parsed.shape;
  const args = parsed.args;
  if (shape === 'polygon') {
    let segs = pagxClipSplitTop(args, ',');
    if (segs.length && /^(nonzero|evenodd)$/i.test(segs[0])) {
      const rule = segs.shift().toLowerCase();
      const pts = segs.map((seg) => {
        const xy = pagxClipSplitTop(seg, ' ');
        return pagxClipNum(rect.x + pagxEvalLengthPx(xy[0], rect.w)) + ',' +
               pagxClipNum(rect.y + pagxEvalLengthPx(xy[1], rect.h));
      });
      if (pts.length < 3) return '';
      return '<polygon points="' + pts.join(' ') + '" clip-rule="' + rule +
             '" fill-rule="' + rule + '"/>';
    }
    const pts = segs.map((seg) => {
      const xy = pagxClipSplitTop(seg, ' ');
      return pagxClipNum(rect.x + pagxEvalLengthPx(xy[0], rect.w)) + ',' +
             pagxClipNum(rect.y + pagxEvalLengthPx(xy[1], rect.h));
    });
    if (pts.length < 3) return '';
    return '<polygon points="' + pts.join(' ') + '"/>';
  }
  if (shape === 'inset') {
    const tokens = pagxClipSplitTop(args, ' ');
    const insets = [];
    let radius = null;
    for (let k = 0; k < tokens.length; k++) {
      if (tokens[k].toLowerCase() === 'round') {
        // Remaining tokens are border-radius; take the first horizontal radius
        // (optionally before a `/`) as a uniform rx/ry approximation.
        const rest = tokens.slice(k + 1).join(' ');
        const firstH = pagxClipSplitTop(rest.split('/')[0], ' ')[0];
        if (firstH != null) radius = firstH;
        break;
      }
      insets.push(tokens[k]);
    }
    let t; let r; let b; let l;
    if (insets.length === 1) { t = b = insets[0]; r = l = insets[0]; }
    else if (insets.length === 2) { t = b = insets[0]; r = l = insets[1]; }
    else if (insets.length === 3) { t = insets[0]; r = l = insets[1]; b = insets[2]; }
    else if (insets.length >= 4) { t = insets[0]; r = insets[1]; b = insets[2]; l = insets[3]; }
    else { t = r = b = l = '0'; }
    const top = pagxEvalLengthPx(t, rect.h);
    const right = pagxEvalLengthPx(r, rect.w);
    const bottom = pagxEvalLengthPx(b, rect.h);
    const left = pagxEvalLengthPx(l, rect.w);
    const w = Math.max(0, rect.w - left - right);
    const h = Math.max(0, rect.h - top - bottom);
    if (w <= 0 || h <= 0) return '';
    let attrs = 'x="' + pagxClipNum(rect.x + left) + '" y="' + pagxClipNum(rect.y + top) +
                '" width="' + pagxClipNum(w) + '" height="' + pagxClipNum(h) + '"';
    if (radius != null) {
      const rad = pagxEvalLengthPx(radius, Math.min(rect.w, rect.h));
      if (rad > 0) attrs += ' rx="' + pagxClipNum(rad) + '" ry="' + pagxClipNum(rad) + '"';
    }
    return '<rect ' + attrs + '/>';
  }
  if (shape === 'circle' || shape === 'ellipse') {
    const parts = pagxClipSplitTop(args, ' ');
    const atIdx = parts.findIndex((p) => p.toLowerCase() === 'at');
    const radiusTokens = atIdx >= 0 ? parts.slice(0, atIdx) : parts.slice();
    const posTokens = atIdx >= 0 ? parts.slice(atIdx + 1) : [];
    const center = pagxClipPosition(posTokens, rect);
    if (shape === 'circle') {
      const diag = Math.sqrt(rect.w * rect.w + rect.h * rect.h) / Math.SQRT2;
      const rTok = radiusTokens.length ? radiusTokens[0] : 'closest-side';
      // For `closest-side`/`farthest-side` on a circle, use the min/max over all
      // four side distances (not a single axis).
      let r;
      const lc = String(rTok).toLowerCase();
      if (lc === 'closest-side' || lc === '') {
        r = Math.min(center.cx - rect.x, rect.x + rect.w - center.cx,
                     center.cy - rect.y, rect.y + rect.h - center.cy);
      } else if (lc === 'farthest-side') {
        r = Math.max(center.cx - rect.x, rect.x + rect.w - center.cx,
                     center.cy - rect.y, rect.y + rect.h - center.cy);
      } else {
        r = pagxEvalLengthPx(rTok, diag);
      }
      r = Math.max(0, r);
      if (r <= 0) return '';
      return '<circle cx="' + pagxClipNum(center.cx) + '" cy="' + pagxClipNum(center.cy) +
             '" r="' + pagxClipNum(r) + '"/>';
    }
    const rxTok = radiusTokens.length >= 1 ? radiusTokens[0] : 'closest-side';
    const ryTok = radiusTokens.length >= 2 ? radiusTokens[1] : rxTok;
    const rx = Math.max(0, pagxClipRadius(rxTok, rect.w, rect.x, center.cx, rect.w));
    const ry = Math.max(0, pagxClipRadius(ryTok, rect.h, rect.y, center.cy, rect.h));
    if (rx <= 0 || ry <= 0) return '';
    return '<ellipse cx="' + pagxClipNum(center.cx) + '" cy="' + pagxClipNum(center.cy) +
           '" rx="' + pagxClipNum(rx) + '" ry="' + pagxClipNum(ry) + '"/>';
  }
  if (shape === 'path') {
    // path( [<fill-rule>,]? "<path data>" ). The data is in the reference box's
    // pixel space, so only a translate onto the box origin is needed.
    let rule = '';
    let data = args.trim();
    const ruleMatch = /^(nonzero|evenodd)\s*,/i.exec(data);
    if (ruleMatch) {
      rule = ruleMatch[1].toLowerCase();
      data = data.slice(ruleMatch[0].length).trim();
    }
    const q = /^(['"])([\s\S]*)\1$/.exec(data);
    if (!q) return '';
    const d = q[2];
    const ruleAttr = rule ? ' clip-rule="' + rule + '" fill-rule="' + rule + '"' : '';
    const inner = '<path d="' + d.replace(/"/g, "'") + '"' + ruleAttr + '/>';
    if (rect.x !== 0 || rect.y !== 0) {
      return '<g transform="translate(' + pagxClipNum(rect.x) + ',' + pagxClipNum(rect.y) +
             ')">' + inner + '</g>';
    }
    return inner;
  }
  return '';
}

// Convert a geometric `clip-path` value into the INNER markup of a `<clipPath>`
// def, resolved into the element's border-box pixel space. Returns '' for `none`,
// `url(...)`, and shapes that cannot be represented. Pure (no DOM side effects)
// so it is unit-testable with a mock `computed`; the registration + id lives in
// `appendGeometricClipPath`.
function pagxClipPathInnerMarkup(raw, width, height, computed) {
  const parsed = pagxParseClipShape(raw);
  if (!parsed) return '';
  const rect = pagxClipRefRect(parsed.box, width, height, computed);
  if (!(rect.w > 0) || !(rect.h > 0)) return '';
  return pagxClipShapeToInner(parsed, rect);
}

// Emit a geometric `clip-path` (inset/circle/ellipse/polygon/path) as a rewritten
// `clip-path: url(#pagxClipN)` declaration, registering the synthesized
// `<clipPath clipPathUnits="userSpaceOnUse">` in `window.__pagxClipDefs` for
// `snapshotMain` to flush into a single hidden `<svg>` in the output body. The
// importer's `collectSharedDefs` then indexes it and rebuilds a contour mask —
// the same path a hand-authored `url(#id)` clip-path already takes. `url(...)`
// values are handled by the STYLE_SCHEMA copy (via `normalizeClipPath`) and are
// left untouched here; identical geometry is de-duplicated across elements.
function appendGeometricClipPath(parts, computed, width, height) {
  const raw = (computed.getPropertyValue('clip-path') || '').trim();
  if (!raw || /^url\(/i.test(raw)) return;
  const inner = pagxClipPathInnerMarkup(raw, width, height, computed);
  if (!inner) return;
  if (typeof window === 'undefined') return;
  if (!window.__pagxClipDefs) window.__pagxClipDefs = [];
  if (!window.__pagxClipDefMap) window.__pagxClipDefMap = {};
  let id = window.__pagxClipDefMap[inner];
  if (!id) {
    id = 'pagxClip' + window.__pagxClipDefs.length;
    window.__pagxClipDefMap[inner] = id;
    window.__pagxClipDefs.push(
      '<clipPath id="' + id + '" clipPathUnits="userSpaceOnUse">' + inner + '</clipPath>',
    );
  }
  parts.push('clip-path: url(#' + id + ')');
}

// PAGX models only `WritingMode::Horizontal` and `WritingMode::Vertical`.
// CSS `vertical-rl` / `vertical-lr` map to Vertical (kept verbatim so the
// importer can tell them apart); `sideways-rl/lr` (which would also rotate
// the glyphs themselves) are degraded to the default `horizontal-tb`
// because libpag has no upright/sideways distinction. Any other value
// (including the default `horizontal-tb`) collapses to '' so STYLE_SCHEMA's
// `defaults` filter drops the property entirely.
function normalizeWritingMode(value) {
  if (!value) return '';
  const v = String(value).trim().toLowerCase();
  if (v === 'vertical-rl' || v === 'vertical-lr') return v;
  return '';
}

// ===== Pure number / string utilities =====

// Preserve sub-pixel precision (one decimal). Authors regularly use
// half-pixel values like Tailwind's `inset-[1.5px]`; combined with an
// integer parent border the child's measured offset becomes 2.5px, which
// a plain `Math.round` would snap to 3px and introduce a visible 0.5px
// shift on every such element. One decimal place is enough to round-trip
// the common 0.5/1.5/2.5 cases while still snapping cleanly when the
// browser reports a noisy measurement like 19.99998.
function roundPx(n) {
  if (!isFinite(n)) return 0;
  return Math.round(n * 10) / 10;
}

function px(n) {
  if (!isFinite(n)) return '0px';
  return `${roundPx(n)}px`;
}

// Box size the style under construction pins on `axis` (`width` / `height`), read back from the
// declarations already written: that value is the box the reopened subset will have. Returns null
// when the axis is not pinned (a content-sized flex item / glyph-sized text leaf), where the output
// box is unknown and must not be guessed from the measurement.
function pinnedAxisSize(parts, axis) {
  const prefix = axis + ': ';
  for (const part of parts) {
    if (part.indexOf(prefix) === 0) {
      const value = parseFloat(part.slice(prefix.length));
      return isFinite(value) ? value : null;
    }
  }
  return null;
}

// Format a numeric `flex-grow` for the subset HTML's `flex: <N>` shorthand.
// Integers stay integer-shaped (`flex: 1`) so the imported PAGX renders the
// canonical form; non-integers keep up to three decimals to round-trip the
// rare `flex: 0.5` / `flex: 2.5` values without leaking float noise (e.g.
// `1.0000001`) into the snapshot.
function formatFlexGrow(n) {
  if (!isFinite(n) || n <= 0) return '0';
  if (Number.isInteger(n)) return String(n);
  return n.toFixed(3).replace(/\.?0+$/, '');
}

// Whether a flex item can be represented by PAGX's `flex: <grow>` model on
// `mainAxis`. PAGX has no max-size constraint, so a capped grow item must keep
// the used pixel size Chromium measured instead of consuming all remaining
// space.
function canForwardFlexGrow(computed, mainAxis) {
  const grow = readNum(computed, 'flex-grow');
  if (!(grow > 0) || (mainAxis !== 'row' && mainAxis !== 'column')) return false;
  const maxProp = mainAxis === 'column' ? 'max-height' : 'max-width';
  const maxValue = (computed.getPropertyValue(maxProp) || '').trim().toLowerCase();
  return maxValue === '' || maxValue === 'none';
}

function escapeHtml(s) {
  return s
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;');
}

// Join non-empty CSS declarations with `; ` so callers don't have to guard
// against empty fragments (e.g. when the box style is empty under a flex
// parent).
function joinStyles(...parts) {
  return parts.filter(Boolean).join('; ');
}

// Append `white-space: nowrap` to a text style unless it already declares
// white-space. Used in every spot where a single-line text span sits inside a
// flex item or rides on a wrapper whose width was measured by Chromium —
// prevents PAGX's text engine from re-wrapping at a sub-pixel divergence.
// Applies to vertical writing-mode spans too: `emitVerticalTextSpans` now
// splits a run into one span PER COLUMN exactly as the horizontal path splits
// per line, so forcing `nowrap` (which routes through the importer's
// `hasNoWrap` branch to disable wordWrap) is precisely what stops PAGX from
// re-breaking a Chromium-measured single column into two when its vertical
// glyph metrics diverge.
function withNowrap(style) {
  if (!style) return 'white-space: nowrap';
  return /white-space:/.test(style) ? style : `${style}; white-space: nowrap`;
}

// Collapse 4 px sides into the shortest CSS shorthand.
function paddingShorthand(t, r, b, l) {
  const a = Math.max(0, roundPx(t));
  const rr = Math.max(0, roundPx(r));
  const bb = Math.max(0, roundPx(b));
  const ll = Math.max(0, roundPx(l));
  if (a === rr && rr === bb && bb === ll) return `${a}px`;
  if (a === bb && ll === rr) return `${a}px ${rr}px`;
  if (ll === rr) return `${a}px ${rr}px ${bb}px`;
  return `${a}px ${rr}px ${bb}px ${ll}px`;
}

function nonZero(rect) {
  return rect.width > 0 && rect.height > 0;
}

// ===== Computed-style readers =====

// Centralised visibility check. CSS `display: contents` is intentionally NOT
// considered hidden here — it generates no box of its own but its children
// still render, and the snapshot walker handles the pass-through separately.
//
// `opacity: 0` and `visibility: hidden` are treated as hidden EXCEPT when the
// element is animated by the capture pass (animation-capture.ts marks such
// elements with a `pagxAnim*` `animation-name`). An element legitimately reads
// opacity=0 / visibility=hidden at the animation's starting phase; dropping it
// here would erase the very subject of the animation (e.g. a
// `0% { opacity: 0 } 100% { opacity: 1 }` fade-in dot), taking its keyframes
// with it. This is the common shape of JS-driven entrances — GSAP's
// `autoAlpha: 0`, for instance, sets BOTH `opacity: 0` and `visibility: hidden`
// on every element waiting to fly in, so the capture-reset frame (timeline at
// t=0) reports the not-yet-entered text as `visibility: hidden`.
function isVisible(computed, el) {
  if (computed.display === 'none') return false;
  if (computed.visibility === 'hidden' && !hasPagxAnimation(computed) &&
      !hasHiddenAnimatedAncestor(el)) return false;
  if (parseFloat(computed.opacity) === 0 && !hasPagxAnimation(computed)) return false;
  return true;
}

// True when `el`'s computed `visibility: hidden` is inherited from an ancestor
// that carries a pagxAnimation (a captured reveal), rather than being the
// element's own resting state. `visibility` is an *inherited* property, so an
// element whose base state is `visibility: hidden` — but which a class toggle
// later reveals, and whose reveal the capture pass baked into a `pagxAnim*`
// animation on that element (e.g. a skill panel that fades in from
// `opacity:0; visibility:hidden`) — propagates `hidden` to every descendant.
// The animated ancestor itself survives `isVisible` via `hasPagxAnimation`, and
// browser-snapshot never emits `visibility` at all, so at playback the whole
// subtree is visible. Without this, the ancestor's non-animated descendants
// (e.g. the panel's `display:grid` icon container and every perk inside it)
// read `visibility: hidden` at snapshot time and would be dropped — silently
// erasing the entire subtree even though its leaves were captured with their
// own reveal animations. Walk up until the first ancestor whose own visibility
// is not hidden: if any hidden ancestor along that contiguous chain is
// pagx-animated, the element's hidden is an inherited reveal state, so keep it.
function hasHiddenAnimatedAncestor(el) {
  if (!el || !el.parentElement) return false;
  let p = el.parentElement;
  while (p && p !== document.body) {
    const cs = getComputedStyle(p);
    // The contiguous inherited-hidden chain ends here — anything above set its
    // own visibility, so `el`'s hidden did not originate from an animated
    // reveal ancestor.
    if (cs.visibility !== 'hidden') return false;
    if (hasPagxAnimation(cs)) return true;
    p = p.parentElement;
  }
  return false;
}

// True when the element carries a canonical `pagxAnim*` animation injected by
// animation-capture.ts. The capture pass owns the keyframes, so any zero-valued
// channel on the element (opacity, transform out-of-frame) is part of the
// animation's starting phase rather than a static-hidden state.
function hasPagxAnimation(computed) {
  const name = (computed.getPropertyValue('animation-name') || '').split(',')[0].trim();
  return !!name && name !== 'none' && name.indexOf('pagxAnim') === 0;
}

// Read a single CSSOM declaration as a number, defaulting to 0 when the
// property is unset / empty / NaN. `getComputedStyle` always returns a
// string (`''` for missing entries) and `parseFloat('')` is NaN, so the
// `|| 0` is load-bearing wherever the result feeds arithmetic. Centralised
// so the dozen `parseFloat(computed.getPropertyValue(...)) || 0` sites
// across this file stop carrying their own copy.
function readNum(computed, prop) {
  return parseFloat(computed.getPropertyValue(prop)) || 0;
}

// True when a flex-item text leaf carries its own `pagxAnim*` reveal whose
// starting phase hides the glyph (base `opacity` < 1) — the per-character
// decode/typewriter shape where each char fades in on its own keyframes.
// Such a leaf must NOT take renderTextLeaf's bare pure-inline `<span>` flex
// path: that path forwards only text-scope declarations and drops the
// box-scope `opacity`, so the importer folds the reveal into a static colour
// alpha and freezes the glyph fully visible from t=0 (loose value text in a
// `<div class="spec"><b>CLASS</b>/ ROGUE BLADE</div>` flex row popped in
// immediately while the `<b>` label, emitted as an absolute char box,
// correctly stayed hidden until typed). When this fires, renderTextLeaf emits
// a sized flex-item box that keeps the opacity reveal on the outer Layer.
function flexCharCarriesReveal(computed) {
  return hasPagxAnimation(computed) && readNum(computed, 'opacity') < 1;
}

// Read a 4-sided CSS box (`padding-*`, `margin-*`, `border-*-width`, …) into
// a `{ top, right, bottom, left }` object. Tolerates missing / non-numeric
// values by coercing to 0 — `getComputedStyle` always returns a string but
// `parseFloat('')` is NaN, so the `|| 0` is load-bearing for the callers'
// arithmetic.
function readBox(computed, prefix, suffix) {
  const sfx = suffix ? `-${suffix}` : '';
  return {
    top:    readNum(computed, `${prefix}-top${sfx}`),
    right:  readNum(computed, `${prefix}-right${sfx}`),
    bottom: readNum(computed, `${prefix}-bottom${sfx}`),
    left:   readNum(computed, `${prefix}-left${sfx}`),
  };
}

function readPadding(computed) {
  return readBox(computed, 'padding');
}

function readMargin(computed) {
  return readBox(computed, 'margin');
}

function borderWidthOf(computed, side) {
  return readNum(computed, `border-${side}-width`);
}

// Read all three relevant declarations for one border side in a single helper
// so callers that need more than width (uniformity check, overlay paint,
// triangle hack detection) avoid sprinkling `getPropertyValue('border-${side}-
// width|style|color')` three times each. `widthRaw` is preserved as a string
// alongside the parsed `width` so `isUniformBorder` can string-compare the raw
// values (avoiding `'1px'` vs `'1.0px'` floating-point hazards) without
// re-reading the property.
function readBorderSide(computed, side) {
  const widthRaw = computed.getPropertyValue(`border-${side}-width`);
  return {
    widthRaw,
    width: parseFloat(widthRaw) || 0,
    style: computed.getPropertyValue(`border-${side}-style`),
    color: computed.getPropertyValue(`border-${side}-color`),
  };
}

// Resolve the origin used for measuring an element's children's `left`/`top`.
// CSS positions `position: absolute` descendants relative to the containing
// block's PADDING BOX, not its border box; `getBoundingClientRect()` reports
// the border box, so we shift inward by the parent's top/left border widths
// before passing the rect down to children. Without this shift, an
// absolutely-positioned child of a bordered ancestor lands one border-width
// too deep when the snapshot is reopened in a browser or fed to pagx
// (e.g. Tailwind's `border` + `inset-[1.5px]` battery icon: the inner fill
// bar should sit 1.5px from the inner padding edge, but emitting the raw
// border-box-relative offset (2.5px) drifts it by the 1px border).
function paddingBoxOrigin(rect, computed) {
  const bt = borderWidthOf(computed, 'top');
  const bl = borderWidthOf(computed, 'left');
  if (bt === 0 && bl === 0) return rect;
  return {
    left: rect.left + bl,
    top: rect.top + bt,
    right: rect.right,
    bottom: rect.bottom,
    width: rect.width,
    height: rect.height,
  };
}

// True iff all four borders have the same non-zero width, the same supported
// style (`solid`, `dashed`, or `dotted`), and the same color — i.e. cases the
// subset's single `border` shorthand can losslessly express. Compares the raw
// width string (not the parsed value) so 0.5px vs 0.5000001px noise from
// computed-style serialisation never sneaks past the equality check.
function isUniformBorder(computed) {
  const top = readBorderSide(computed, 'top');
  if (top.style !== 'solid' && top.style !== 'dashed' && top.style !== 'dotted') return false;
  if (top.width <= 0) return false;
  for (const side of SIDES) {
    if (side === 'top') continue;
    const s = readBorderSide(computed, side);
    if (s.widthRaw !== top.widthRaw) return false;
    if (s.style !== top.style) return false;
    if (s.color !== top.color) return false;
  }
  return true;
}

function hasAnyBorder(computed) {
  for (const side of SIDES) {
    if (borderWidthOf(computed, side) > 0) return true;
  }
  return false;
}

// Resolve a positioned element's z-index for paint-order sorting. Computed
// value `auto` means the author omitted z-index; CSS treats that as 0 for
// stacking purposes within the same stacking context. We DO NOT model real
// stacking contexts here — the subset flattens every box to `position:
// absolute`, so a single z-index dimension along the DOM is enough to
// capture the common "foreground decoration" pattern (a phone notch with
// `z-index: 50` painted over the gradient header, a sticky tab bar painted
// over the content beneath, …).
function resolveZIndex(value) {
  const raw = (value || '').trim();
  if (!raw || raw === 'auto') return 0;
  const v = parseInt(raw, 10);
  return isFinite(v) ? v : 0;
}

// Replay CSS paint order (CSS 2.1 Appendix E): negative-z stackable
// children paint behind the in-flow content, the flow content itself
// next, and zero/positive-z stackable children on top — each band in
// z-index order, with DOM order as tie-break. A child is "stackable"
// when its z-index participates in stacking — that is, when it is
// `position` != static (CSS2 rule) OR when it is a flex / grid item
// (CSS Flexbox & Grid both honour `z-index` on items regardless of
// `position`). Without the flex/grid carve-out a `position: static`
// flex item authored with a high z-index (e.g. the slide-13
// `.center-node { z-index: 20 }` sitting above its `.satellite-card`
// siblings at `z-index: 10`) would always sort to the back, painting
// underneath siblings the browser draws on top. The negative band is
// what keeps a `z-index: -1` backdrop — the usual "photo behind the
// card's text" pattern — underneath its siblings instead of covering
// them.
function paintBand(entry) {
  if (!entry.stackable) return 1;
  return entry.zIndex < 0 ? 0 : 2;
}

function paintOrder(a, b) {
  const bandDelta = paintBand(a) - paintBand(b);
  if (bandDelta !== 0) return bandDelta;
  if (a.stackable && a.zIndex !== b.zIndex) return a.zIndex - b.zIndex;
  return a.domIndex - b.domIndex;
}

// ===== DOM-node helpers =====

function gatherDirectText(el) {
  let s = '';
  for (const n of el.childNodes) {
    if (n.nodeType === Node.TEXT_NODE) s += n.nodeValue;
  }
  return s.replace(COLLAPSIBLE_WS, ' ').trim();
}

function elementHasChildren(el) {
  for (const c of el.children) {
    if (c.nodeType === Node.ELEMENT_NODE) return true;
  }
  return false;
}

// Single-pass `childNodes` scan that produces `{hasElementChild, directText}`.
// `render()` reaches a chain of branches (rect-degenerate guard, text-leaf
// dispatch, pseudo-text dispatch, inline-text-leaf candidate) that each
// independently consults `elementHasChildren` and/or `gatherDirectText`.
// Doing it one node at a time forces 3–4 separate `childNodes` walks per
// element on the common box path; this helper folds them into one. Callers
// that need only one of the two values still use the dedicated helpers
// above so they don't allocate the unused half.
function scanChildNodes(el) {
  let hasElementChild = false;
  let directText = '';
  for (const n of el.childNodes) {
    if (n.nodeType === Node.ELEMENT_NODE) {
      hasElementChild = true;
    } else if (n.nodeType === Node.TEXT_NODE) {
      directText += n.nodeValue;
    }
  }
  return { hasElementChild, directText: directText.replace(COLLAPSIBLE_WS, ' ').trim() };
}

function firstTextNodeChild(el) {
  for (const n of el.childNodes) {
    if (n.nodeType === Node.TEXT_NODE) return n;
  }
  return null;
}

// Resolve the text content of `el`'s ::before / ::after pseudo-element. Used
// to surface icon-font glyphs (Phosphor, Font Awesome, Material Icons, ...)
// whose visible character is composed by the stylesheet via
// `content: "\e123"`. Without this hook the host element renders as an
// empty box in the snapshot because the glyph lives in a pseudo node that
// has no DOM presence.
//
// Returns '' when the pseudo has no content (the CSS defaults `none` /
// `normal`) or when the value can't be expressed as a plain string —
// `url(...)`, `attr(...)`, `counter(...)` and the quote keywords are not
// supported because we have no clean way to render them inside a `<span>`.
// Chromium's getComputedStyle returns the value with escapes already
// resolved into actual characters and string tokens wrapped in double
// quotes, so the parser only needs to extract quoted runs.
function pseudoText(el, pseudo) {
  const cs = getComputedStyle(el, pseudo);
  const raw = (cs.getPropertyValue('content') || '').trim();
  if (!raw || raw === 'none' || raw === 'normal') return '';
  let out = '';
  const re = /"((?:[^"\\]|\\.)*)"|'((?:[^'\\]|\\.)*)'/g;
  let m;
  while ((m = re.exec(raw)) !== null) {
    out += (m[1] !== undefined ? m[1] : m[2]);
  }
  return out;
}

// True when `el` has a non-empty ::before and/or ::after pseudo content.
// The cheap fast path for the common case of a non-decorative element
// (zero pseudo content) skips two extra getComputedStyle calls per node.
function hasPseudoContent(el) {
  return !!(pseudoText(el, '::before') || pseudoText(el, '::after'));
}

// Resolve the <img>'s source for the snapshot output. We prefer the inlined
// data URI produced by the pre-snapshot `inlineExternalImages` pass: PAGX's
// renderer only knows how to load local files and `data:` URIs, so leaving an
// `http(s)://` src would render as an empty box. Local/relative paths and
// `data:` URIs already work out of the box and are kept verbatim.
function imgSrc(el) {
  const inlined = el.getAttribute('data-snapshot-src');
  if (inlined) return inlined;
  if ((el.getAttribute('srcset') || '').trim() || el.parentElement?.tagName === 'PICTURE') {
    return el.currentSrc || el.getAttribute('src') || '';
  }
  return el.getAttribute('src') || '';
}

// Chromium treats an <img> with an empty / missing source and non-empty `alt`
// as rendered fallback text rather than as an ordinary replaced element. In
// that state even authored CSS sizes are ignored: `width:100%;height:100%`
// and `width:80px;height:60px` both collapse to the glyph bounds of the alt
// string. That glyph-sized rect then gets frozen by the snapshot and survives
// all the way into PAGX, so resolving the placeholder image later cannot make
// it reclaim its authored box.
//
// Temporarily neutralise the alt string for source-less images and let the
// browser resolve the real CSS box. Keep the neutralisation only when it
// produces a non-degenerate two-dimensional box; an actually-unsized image
// should retain Chromium's fallback-text layout instead of disappearing. A
// shallow clone is inserted with an empty alt before its first layout. This
// is important: dynamically clearing alt on the already-failed element can
// make Chromium asynchronously switch from fallback text to its 16x16 broken-
// image icon, re-collapsing the authored box after the first layout flush. A
// fresh source-less clone starts directly in the ordinary replaced-element
// sizing path. All authored attributes (including empty src/srcset, class,
// style, name and data-*) remain intact; only alt is temporarily empty. The
// original node is stored as an expando (rather than a data-* attribute) so it
// can be put back after capture. Multiple passes let a later placeholder
// expand a containing block that an earlier percentage-sized placeholder
// depends on.
//
// `root` is injectable for the Node unit tests. In the browser it is omitted
// and the live document is used. The function is deliberately self-contained
// because snapshot-runner passes it directly to page.evaluate().
function normalizeEmptyImagePlaceholders(root) {
  const scope = root || document;
  if (!scope || typeof scope.querySelectorAll !== 'function') return 0;
  const images = Array.from(scope.querySelectorAll('img'));
  const stateKey = '__pagxSnapshotImagePlaceholderState';
  let normalized = 0;

  // A newly-normalised image can expand a containing block used by an image
  // visited earlier in the same pass. Retry at most N additional times for N
  // images; the first no-change pass exits immediately in the common case.
  for (let pass = 0; pass <= images.length; pass++) {
    let changed = false;
    for (let index = 0; index < images.length; index++) {
      const img = images[index];
      if (!img || typeof img.getAttribute !== 'function' ||
          typeof img.setAttribute !== 'function' ||
          typeof img.getBoundingClientRect !== 'function') {
        continue;
      }
      if (Object.prototype.hasOwnProperty.call(img, stateKey)) continue;

      // A non-empty src/srcset is a real image request (loaded, loading, or
      // broken), not a source-less placeholder. Its live rendered box remains
      // the snapshot source of truth.
      const rawSrc = (img.getAttribute('src') || '').trim();
      const rawSrcset = (img.getAttribute('srcset') || '').trim();
      if (rawSrc || rawSrcset) continue;

      const alt = img.getAttribute('alt');
      if (!alt) continue;

      const parent = img.parentNode;
      if (!parent || typeof parent.replaceChild !== 'function' ||
          typeof img.cloneNode !== 'function') {
        continue;
      }
      const probe = img.cloneNode(false);
      probe[stateKey] = { alt, originalElement: img };
      probe.setAttribute('alt', '');
      parent.replaceChild(probe, img);
      const rect = probe.getBoundingClientRect();
      if (rect && rect.width > 0 && rect.height > 0) {
        images[index] = probe;
        normalized++;
        changed = true;
        continue;
      }

      // No authored two-axis box emerged. Restore the fallback text and allow
      // a later pass to retry in case another placeholder expands its parent.
      parent.replaceChild(img, probe);
      delete probe[stateKey];
    }
    if (!changed) break;
  }
  return normalized;
}

// Return every temporarily-neutralised alt string after the snapshot has
// copied it into the output. This matters for the standalone browser bundle,
// whose caller keeps using the live page after takeSnapshot() returns.
function restoreEmptyImagePlaceholders(root) {
  const scope = root || document;
  if (!scope || typeof scope.querySelectorAll !== 'function') return 0;
  const stateKey = '__pagxSnapshotImagePlaceholderState';
  let restored = 0;
  for (const img of Array.from(scope.querySelectorAll('img'))) {
    if (!img || !Object.prototype.hasOwnProperty.call(img, stateKey)) continue;
    const state = img[stateKey];
    const parent = img.parentNode;
    if (state.originalElement && parent && typeof parent.replaceChild === 'function') {
      parent.replaceChild(state.originalElement, img);
    } else {
      img.setAttribute('alt', state.alt);
    }
    delete img[stateKey];
    restored++;
  }
  return restored;
}

// Snapshot output must retain the author's accessibility/fallback text even
// while the live element's alt is neutralised for box measurement.
function imgAlt(el) {
  const stateKey = '__pagxSnapshotImagePlaceholderState';
  if (el && Object.prototype.hasOwnProperty.call(el, stateKey)) {
    return el[stateKey].alt || '';
  }
  return (el && el.getAttribute('alt')) || '';
}

// Synthesize text content for form elements (placeholder / value / button
// label). For checkboxes / radios / file pickers / colour swatches / date
// pickers there is no meaningful text to surface; their `value` attribute is
// metadata (`"on"`, hidden file path, ISO date) that would only confuse
// downstream rendering. Their visual surface is captured separately.
function syntheticText(el) {
  const tag = el.tagName.toLowerCase();
  if (tag === 'textarea') {
    return el.value || el.getAttribute('placeholder') || '';
  }
  if (tag === 'input') {
    const type = (el.getAttribute('type') || 'text').toLowerCase();
    if (NON_TEXT_INPUT_TYPES.has(type)) return '';
    if (type === 'password' && el.value) return '•'.repeat(Array.from(el.value).length);
    return el.value || el.getAttribute('placeholder') || '';
  }
  if (tag === 'select') {
    const opt = el.options && el.options[el.selectedIndex];
    return opt ? (opt.text || opt.label || opt.value || '').trim() : '';
  }
  return '';
}

function needsNativeControlPaint(el, computed) {
  const tag = el.tagName.toLowerCase();
  if (tag === 'fieldset' || tag === 'progress' || tag === 'meter') return true;
  const appearance = computed.getPropertyValue('appearance');
  if (tag === 'select') return appearance !== 'none';
  if (tag !== 'input') return false;
  const type = el.type;
  if (type === 'radio' || type === 'checkbox') return appearance !== 'none';
  return ['range', 'color', 'date', 'datetime-local', 'month', 'time', 'week',
    'file', 'image', 'number', 'search'].includes(type);
}

function renderControlPaint(el, parentRect, rect, left, top, computed, opts) {
  const paint = window.__pagxControlPaints && window.__pagxControlPaints.get(el);
  if (!paint) {
    PAINT_CAPTURE.warnings.push(`html-snapshot: native paint unavailable for <${el.tagName.toLowerCase()}>; preserved its layout box`);
    if (syntheticText(el)) return renderTextInput(el, parentRect, rect, left, top, computed, opts);
    return renderContainer(el, parentRect, rect, left, top, computed, opts);
  }
  // The captured surface is the element's own decoration. It may extend outside
  // the border box (e.g. a focus outline); an image background would clip it and
  // would antialias already-rounded pixels against the border radius twice.
  const overrides = {
    'background-color': 'transparent',
    'background-image': 'none',
  };
  for (const side of ['top', 'right', 'bottom', 'left']) {
    overrides[`border-${side}-width`] = '0px';
    overrides[`border-${side}-style`] = 'none';
  }
  const surfaceStyle = textFragmentStyle(computed, overrides);
  const style = buildStyle(left, top, rect.width, rect.height, surfaceStyle, { box: true, ...opts });
  const image = markPaintSurface(`<img src="${escapeHtml(SNAPSHOT_REFERENCE(paint.src))}" alt="" style="position: absolute; ` +
    `left: ${px(paint.x)}; top: ${px(paint.y)}; width: ${px(paint.width)}; height: ${px(paint.height)}"/>`);
  // The original fieldset still lays out its rendered legend. Only its own
  // decoration is captured; all descendants retain editable/vector content.
  const children = el.tagName.toLowerCase() === 'fieldset'
    ? renderChildrenInto(el, rect, computed) : '';
  return `<div style="${style}">${image}${children}</div>`;
}

// Apply CSS `text-transform` to a text fragment. The PAGX importer downstream
// has no `text-transform` model, and the `Range.getClientRects()` measurements
// upstream were already taken against the *rendered* (transformed) glyphs —
// so emitting the original mixed-case `nodeValue` would render with the
// pre-transform glyphs at widths that no longer match the measured rects
// (e.g. `<div class="uppercase">Complete Deconstruction</div>` would emit
// the literal mixed-case characters even though Chromium painted them as
// `COMPLETE DECONSTRUCTION`). Pre-transforming the text here keeps the
// emitted span's literal characters in agreement with the box widths.
//
// `capitalize` matches Chromium's whitespace-bounded word starts via a
// simple regex; punctuation-bounded words (e.g. "hello-world" → "Hello-world"
// vs. Chromium's "Hello-World") may diverge for non-Latin punctuation but
// match Chromium for the common ASCII whitespace cases. `full-width` and
// `full-size-kana` are CJK glyph remappings without a clean JS implementation
// and are passed through unchanged.
function applyTextTransform(text, computed) {
  if (!text) return text;
  const tt = String(computed.getPropertyValue('text-transform') || '').trim().toLowerCase();
  if (!tt || tt === 'none') return text;
  if (tt === 'uppercase') return text.toUpperCase();
  if (tt === 'lowercase') return text.toLowerCase();
  if (tt === 'capitalize') {
    return text.replace(/(^|\s)(\S)/g, (_, prefix, ch) => prefix + ch.toUpperCase());
  }
  return text;
}

// Decide whether to keep an element. Returns null to drop it.
function classify(el, computed) {
  const tag = el.tagName.toLowerCase();
  if (DROP_TAGS.has(tag)) return null;
  if (!isVisible(computed, el)) return null;
  if (tag === 'input' && el.type === 'hidden') return null;
  if (needsNativeControlPaint(el, computed)) return 'control';
  if (tag === 'svg') return 'svg';
  if (tag === 'img') return 'img';
  if (tag === 'canvas') {
    // Canvas is supported only when `inlineCanvases` (the pre-snapshot pass)
    // managed to extract a data URI from the live bitmap. WebGL contexts
    // without `preserveDrawingBuffer: true`, tainted 2D canvases (with a
    // cross-origin `drawImage` source), and zero-sized canvases all fall
    // through to null and the element is dropped — same outcome as before
    // canvas support landed.
    return el.getAttribute('data-snapshot-canvas-src') ? 'canvas' : null;
  }
  if (tag === 'input' || tag === 'textarea' || tag === 'select') {
    if (syntheticText(el)) return 'text';
    // No visible text content (e.g. Material's floating-label
    // `placeholder=" "` trick that pairs with `:placeholder-shown`, or a
    // value-less input that paints only its border-bottom underline). Keep
    // the box when the author painted any box visuals so the underline /
    // background / shadow survives the snapshot.
    // An empty control still occupies a layout slot (notably disabled radio
    // buttons in a flex label). Never collapse the following label into it.
    return 'box';
  }
  return 'box';
}

// ===== Style emission =====

// Reports whether `value` (a computed `perspective-origin`) resolves to the centre of the box, i.e.
// to what an omitted declaration — the CSS initial `50% 50%` — would produce. Chromium reports the
// property in px (`100px 50px` for the centre of a 200×100 box), so the schema's string compare
// against `50% 50%` never fires and every emitted box would carry the declaration. `boxWidth` /
// `boxHeight` must be the size of the box the subset will have — the `width` / `height` the style
// writes (the canvas for `<body>`), *not* the measured border box, because the emitted px value is
// read back against the output box. `px()` rounds the measurement to one decimal, so a measured
// 100.0625 box is emitted as `100.1px`: judging the centre against the measurement would delete an
// origin that is 0.0188px off the output box's centre.
function perspectiveOriginAtBoxCentre(value, boxWidth, boxHeight) {
  // Only a value that resolves to the centre *exactly* is the CSS initial `50% 50%`, and the
  // reference box above is already the output box, so `epsilon` only absorbs float noise (the
  // computed px and the emitted one-decimal size both come from the same layout). A real sub-pixel
  // offset such as `100.25px` is a vanishing point: dropping it magnifies the error near the
  // projection plane.
  const epsilon = 1e-3;
  if (!(boxWidth > 0) || !(boxHeight > 0)) return false;
  const tokens = String(value || '').trim().split(/\s+/);
  if (tokens.length !== 2) return false;
  const axisPx = (token, axis) => {
    if (token === 'center') return axis / 2;
    if (token === 'left' || token === 'top') return 0;
    if (token === 'right' || token === 'bottom') return axis;
    const amount = parseFloat(token);
    if (!isFinite(amount)) return NaN;
    return token.endsWith('%') ? (amount / 100) * axis : amount;
  };
  const x = axisPx(tokens[0], boxWidth);
  const y = axisPx(tokens[1], boxHeight);
  if (!isFinite(x) || !isFinite(y)) return false;
  return Math.abs(x - boxWidth / 2) <= epsilon && Math.abs(y - boxHeight / 2) <= epsilon;
}

// Append a single schema-driven CSS declaration to `parts` if its computed
// value isn't a default and survives normalisation. `ctx.textColor` (when
// provided) is consulted by entries flagged `skipIfEqualsTextColor`.
// `ctx.textColorOverride` lets callers substitute the rendered `color`
// value (e.g. an `<input>` whose visible text is the placeholder, painted
// with `::placeholder { color: ... }`) without doing post-hoc string
// surgery on the joined style — see renderTextInput.
function appendStyleProp(parts, computed, entry, ctx) {
  let raw = computed.getPropertyValue(entry.prop).trim();
  if (entry.prop === 'font-family') raw = snapshotFontFamily(raw, computed);
  if (entry.prop === 'color' && ctx && ctx.textColorOverride) {
    raw = ctx.textColorOverride;
  }
  const v = entry.normalize ? entry.normalize(raw) : raw;
  if (!v) return;
  if (entry.defaults && entry.defaults.includes(v)) return;
  // Score a centre-pointed camera as the default: Chromium resolves `perspective-origin` to px, so
  // the `50% 50%` entry above never matches its computed value (see perspectiveOriginAtBoxCentre).
  if (entry.defaultsToBoxCentre && ctx &&
      perspectiveOriginAtBoxCentre(v, ctx.boxWidth, ctx.boxHeight)) return;
  if (entry.skipIfEqualsTextColor && ctx && v === ctx.textColor) return;
  const outProp = entry.outProp || entry.prop;
  // Rewrite embedded double quotes as single quotes so the value embeds safely
  // inside the surrounding style="…" attribute. CSS treats single- and double-
  // quoted strings (and url("…") / url('…')) equivalently, so a value like
  // `filter: url("#blur")` round-trips while no longer prematurely closing the
  // attribute and breaking the XML parse on import.
  parts.push(`${outProp}: ${v.replace(/"/g, "'")}`);
}

// CSS matching for static faces and declared descriptor ranges. Keep this ordering in sync
// with CompareCSSFontStyles; both implementations consume font-matching-cases.json in tests.
function fontMatchRange(value, width) {
  const widths = { 'ultra-condensed': 50, 'extra-condensed': 62.5, condensed: 75,
    'semi-condensed': 87.5, normal: 100, 'semi-expanded': 112.5, expanded: 125,
    'extra-expanded': 150, 'ultra-expanded': 200 };
  const numbers = String(value || 'normal').trim().split(/\s+/).map(token => {
    if (width && widths[token] !== undefined) return widths[token];
    if (!width && token === 'normal') return 400;
    if (!width && token === 'bold') return 700;
    const number = Number(width ? token.replace(/%$/, '') : token);
    return Number.isFinite(number) && number > 0 ? number : width ? 100 : 400;
  });
  return [numbers[0], numbers[1] ?? numbers[0]];
}

function fontMatchCompare(request, a, b) {
  const desiredWeight = fontMatchRange(request.weight, false)[0];
  const desiredWidth = fontMatchRange(request.stretch, true)[0];
  const slant = value => /^oblique(?:\s|$)/.test(value || '') ? 'oblique' :
    value === 'italic' ? 'italic' : 'normal';
  const desiredSlant = slant(request.style);
  const rank = face => {
    const [loWidth, hiWidth] = fontMatchRange(face.stretch, true);
    const width = Math.max(loWidth, Math.min(hiWidth, desiredWidth));
    const widthRank = desiredWidth <= 100
      ? width <= desiredWidth ? [0, desiredWidth - width] : [1, width - desiredWidth]
      : width >= desiredWidth ? [0, width - desiredWidth] : [1, desiredWidth - width];
    const actualSlant = slant(face.style);
    const slantRank = actualSlant === desiredSlant ? 0 : desiredSlant === 'normal'
      ? actualSlant === 'oblique' ? 1 : 2 : actualSlant === 'normal' ? 2 : 1;
    const [loWeight, hiWeight] = fontMatchRange(face.weight, false);
    const weight = Math.max(loWeight, Math.min(hiWeight, desiredWeight));
    let weightRank;
    if (desiredWeight < 400) weightRank = weight <= desiredWeight
      ? [0, desiredWeight - weight] : [1, weight - desiredWeight];
    else if (desiredWeight > 500) weightRank = weight >= desiredWeight
      ? [0, weight - desiredWeight] : [1, desiredWeight - weight];
    else if (weight >= desiredWeight && weight <= 500) weightRank = [0, weight - desiredWeight];
    else weightRank = weight < desiredWeight ? [1, desiredWeight - weight] : [2, weight - desiredWeight];
    return [...widthRank, slantRank, ...weightRank];
  };
  const first = rank(a), second = rank(b);
  for (let i = 0; i < first.length; i++) if (first[i] !== second[i]) return first[i] - second[i];
  return 0;
}

function snapshotFontFamily(value, computed) {
  const aliases = window.__pagxFontAliases || [];
  if (!aliases.length) return value;
  const weight = parseFloat(computed.getPropertyValue('font-weight')) || 400;
  const request = { weight: String(weight), style: computed.getPropertyValue('font-style') || 'normal',
    stretch: computed.getPropertyValue('font-stretch') || '100%' };
  return (value.match(/"[^"]*"|'[^']*'|[^,]+/g) || []).map((part) => {
    const family = part.trim().replace(/^["']|["']$/g, '');
    const matches = aliases.filter((a) => a.from.toLowerCase() === family.toLowerCase());
    matches.sort((a, b) => fontMatchCompare(request, a, b));
    // Keep the CSS name first: it owns the @font-face descriptors and the catalog identity.
    // The file's internal name is only a fallback when no carried face can be loaded.
    if (!matches.length || matches[0].to.toLowerCase() === family.toLowerCase()) return part.trim();
    return part.trim() + `, '${matches[0].to.replace(/'/g, "\\'")}'`;
  }).join(', ');
}

// Forward a uniform `border` shorthand, preserving the actual line style
// (solid/dashed/dotted) so the importer can reproduce dash patterns. Asymmetric
// borders are emitted as overlay rectangles by borderOverlayHTML(); see that
// comment for the trade-off.
function appendBorder(parts, computed) {
  if (!isUniformBorder(computed)) return;
  const top = readBorderSide(computed, 'top');
  if (top.width <= 0) return;
  parts.push(`border: ${px(top.width)} ${top.style} ${top.color.trim()}`);
}

// Pass `box-shadow` through verbatim if non-none.
function appendBoxShadow(parts, computed) {
  const shadow = computed.getPropertyValue('box-shadow').trim();
  if (shadow && shadow !== 'none') parts.push(`box-shadow: ${shadow}`);
}

// Emit the `animation-*` longhands for an element animated by the capture pass
// (animation-capture.ts). Only `pagxAnim*` names are forwarded: those are the
// canonical animations whose `@keyframes` the capture pass injected into the
// `<style id="__pagx_anim_keyframes">` block (which snapshotMain copies into
// the output <style>). Any other animation-name refers to a `@keyframes` that
// only existed in the page's original stylesheet — which the snapshot rebuilds
// from scratch and therefore does not carry — so emitting it would dangle.
// The longhands are read straight from computed style; the importer folds them
// back together (spec/html_subset.md §13).
function appendAnimation(parts, computed) {
  const name = (computed.getPropertyValue('animation-name') || '').split(',')[0].trim();
  if (!name || name === 'none' || name.indexOf('pagxAnim') !== 0) return;
  parts.push(`animation-name: ${name}`);
  const longhands = [
    'animation-duration',
    'animation-timing-function',
    'animation-iteration-count',
    'animation-direction',
    'animation-delay',
    // Forward `animation-fill-mode` so the importer can hold the 0%-keyframe
    // state during the delay (and the 100% state after the active window when
    // `forwards`/`both`) instead of falling back to the inline base style.
    // The capture pass writes `backwards` into the canonical shorthand so this
    // longhand resolves to a non-default value; without it, every finite
    // animation would visually collapse onto its post-active state at t=0.
    'animation-fill-mode',
  ];
  for (const prop of longhands) {
    const v = (computed.getPropertyValue(prop) || '').trim();
    if (v) parts.push(`${prop}: ${v}`);
  }
  // Forward `transform-origin` for animated elements. The importer pivots an
  // animated `transform` channel around this origin (`T(o)·M·T(-o)`), and the
  // captured keyframe matrices are the origin-independent CSS values, so the
  // origin must survive into the subset. The generic transform emission above
  // only writes `transform-origin` alongside a non-`none` static `transform`
  // (readBoxTransform returns null for `none`); an element whose *keyframes*
  // drive the transform has its static transform pinned to `none` by the
  // capture pass, which would otherwise drop the origin and force the importer
  // to fall back to the box centre — visibly shifting any scaled / rotated
  // keyframe whose CSS origin is off-centre. Skipped when a transform-origin
  // was already emitted (static-transform path) to avoid a duplicate property.
  const hasOrigin = parts.some((p) => p.indexOf('transform-origin:') === 0);
  if (!hasOrigin) {
    const origin = (computed.getPropertyValue('transform-origin') || '').trim();
    if (origin) parts.push(`transform-origin: ${origin}`);
  }
}

// Coalesce the two `-webkit-text-stroke` longhands Chromium's computed style
// exposes (`-webkit-text-stroke-width` / `-webkit-text-stroke-color`) into the
// single shorthand the HTML exporter emits and the importer parses. The
// shorthand round-trips into a PAGX text `<Stroke>` (the inverse of
// HTMLWriter::ResolveTextStrokeCss). Returns '' for a zero / missing width
// (the CSS default, which paints nothing) so unstroked text stays compact.
// `text-stroke-color` defaults to the resolved `color`; it is forwarded
// verbatim so the importer reproduces the authored stroke tint rather than
// re-deriving it from the fill.
function resolveTextStroke(computed) {
  const widthRaw = computed.getPropertyValue('-webkit-text-stroke-width').trim();
  const width = parseFloat(widthRaw);
  if (!(width > 0)) return '';
  let color = computed.getPropertyValue('-webkit-text-stroke-color').trim();
  if (!color) color = computed.getPropertyValue('color').trim();
  return `${widthRaw} ${color}`;
}

function appendTextStroke(parts, computed) {
  const value = resolveTextStroke(computed);
  if (value) parts.push(`-webkit-text-stroke: ${value}`);
}

// Translate CSS `text-shadow` (a text glow like `0 0 12px rgba(...)`) into an
// equivalent `filter: drop-shadow(...)` chain so it survives into PAGX. The
// importer has no `text-shadow` property, but it lowers `filter: drop-shadow()`
// onto a DropShadowFilter (HTMLLayerBuilder / HTMLAnimationBuilder). For an
// element that paints no box, `filter: drop-shadow` glows only the rendered
// glyphs — visually identical to `text-shadow`. The caller (buildStyle) gates
// this on `!hasBoxVisualsForInline(computed)` so a solid panel is never haloed,
// and only invokes it inside the `opts.text` branch (elements that render text
// directly), which avoids double-glowing when the inherited `text-shadow`
// re-appears on both a container and its text leaves.
//
// Computed `text-shadow` is `<color> <offX> <offY> [<blur>]` per shadow, comma
// separated (no `inset`, no spread). Each maps to `drop-shadow(offX offY blur
// color)`; a missing blur defaults to `0px`. The chain is merged into any
// `filter` already emitted (a second inline `filter:` would clobber the first).
function appendTextShadow(parts, computed) {
  const raw = computed.getPropertyValue('text-shadow').trim();
  if (!raw || raw === 'none') return;
  // Top-level comma split that keeps `rgb(...)` / `hsl(...)` colour commas
  // intact (they nest inside parens).
  const items = [];
  let depth = 0;
  let seg = '';
  for (let i = 0; i < raw.length; i++) {
    const ch = raw[i];
    if (ch === '(') depth++;
    else if (ch === ')') depth = Math.max(0, depth - 1);
    if (ch === ',' && depth === 0) {
      items.push(seg);
      seg = '';
    } else {
      seg += ch;
    }
  }
  if (seg) items.push(seg);
  const chain = [];
  for (const item of items) {
    const spec = item.trim();
    if (!spec) continue;
    // Whitespace tokeniser that keeps function args (`rgb(...)`) intact.
    const tokens = [];
    let d = 0;
    let cur = '';
    for (let i = 0; i < spec.length; i++) {
      const c = spec[i];
      if (c === '(') d++;
      else if (c === ')') d = Math.max(0, d - 1);
      if (d === 0 && /\s/.test(c)) {
        if (cur) {
          tokens.push(cur);
          cur = '';
        }
      } else {
        cur += c;
      }
    }
    if (cur) tokens.push(cur);
    const lengths = [];
    const colors = [];
    for (const t of tokens) {
      if (/^-?[\d.]+(px)?$/.test(t)) lengths.push(t);
      else colors.push(t);
    }
    if (lengths.length < 2) continue; // need at least offX / offY
    const offX = lengths[0];
    const offY = lengths[1];
    const blur = lengths.length >= 3 ? lengths[2] : '0px';
    const color = colors.length ? colors.join(' ') : 'rgb(0, 0, 0)';
    chain.push(`drop-shadow(${offX} ${offY} ${blur} ${color})`);
  }
  if (!chain.length) return;
  const glow = chain.join(' ');
  const idx = parts.findIndex((p) => p.indexOf('filter:') === 0);
  if (idx >= 0) parts[idx] = `${parts[idx]} ${glow}`;
  else parts.push(`filter: ${glow}`);
}

// Preserve the complete per-layer layout for generated and URL images alike. Keeping the
// comma-separated lists intact also preserves entries paired with `none` background layers.
function appendBackgroundImageFitting(parts, computed) {
  const bgImage = computed.getPropertyValue('background-image').trim();
  if (!bgImage || bgImage === 'none') return;
  const size = computed.getPropertyValue('background-size').trim();
  if (size && size !== 'auto') parts.push(`background-size: ${size}`);
  // Preserve repeat lists verbatim; list indices stay paired with background-image.
  const repeat = computed.getPropertyValue('background-repeat').trim();
  if (repeat) parts.push(`background-repeat: ${repeat}`);
  const position = computed.getPropertyValue('background-position').trim();
  if (position && position !== '0% 0%') parts.push(`background-position: ${position}`);
  const origin = computed.getPropertyValue('background-origin').trim();
  if (origin && origin !== 'padding-box') parts.push(`background-origin: ${origin}`);
}

// Forward the `mask-mode` / `mask-size` / `mask-position` / `mask-repeat`
// descriptors when the element carries a `mask-image`. The importer needs them
// to rebuild the PAGX mask layer at the right type, scale and offset (the inverse
// of HTMLWriter::writeMaskCSS, which always pins size/repeat and shifts position
// by the masked layer's render origin). On an unmasked box these descriptors are
// pure noise, so gate the whole group on a non-`none` `mask-image`. Each value is
// forwarded verbatim (no default suppression) because the exporter only emits them
// when they matter, and the importer treats a missing descriptor as the CSS default.
function appendMaskFitting(parts, computed) {
  const maskImage = computed.getPropertyValue('mask-image').trim();
  if (!maskImage || maskImage === 'none') return;
  const mode = computed.getPropertyValue('mask-mode').trim();
  if (mode && mode !== 'match-source') parts.push(`mask-mode: ${mode}`);
  const size = computed.getPropertyValue('mask-size').trim();
  if (size && size !== 'auto') parts.push(`mask-size: ${size}`);
  const position = computed.getPropertyValue('mask-position').trim();
  if (position && position !== '0% 0%' && position !== '0px 0px') {
    parts.push(`mask-position: ${position}`);
  }
  const repeat = computed.getPropertyValue('mask-repeat').trim();
  if (repeat && repeat !== 'repeat') parts.push(`mask-repeat: ${repeat}`);
}

// Build the style string for a kept element. `opts.box` includes background/
// border/shadow/etc.; `opts.text` includes color/font-*; `opts.positioned`
// toggles the absolute-positioning header (off for inline text children that
// ride on their parent's box). `opts.flexItem` swaps the absolute header for
// plain `width/height` so the element can participate in a parent flex flow
// without being taken out of it (PAGX's flex engine ignores items with
// `position: absolute` by spec; mixing them with flex siblings collapses the
// parent back to absolute on import).
//
// Flex items also receive `position: relative`. Their subtree contains
// `position: absolute` descendants (every non-flex-item kept element is
// emitted as absolute), and without a positioned ancestor those descendants
// would escape the flex item entirely when the snapshot is opened in a real
// browser — they would anchor to whichever positioned ancestor lives higher
// up the tree, collapsing every card's content into a single overlapping
// cluster. The PAGX importer treats `position: relative` as a no-op (PAGX has
// no containing-block concept; all children anchor to their direct parent),
// so the declaration is dropped during import and the flex layout is
// preserved.
//
// Flex items finally get `flex-shrink: 0`. Without it the browser applies the
// CSS default of `flex-shrink: 1`, which compresses every item proportionally
// whenever the flex container's natural content height exceeds its declared
// size (think a feed of post cards rendered into a 792-px phone screen with
// `overflow: hidden`: live content scrolls, but the snapshot is a flat
// capture, so the container is over-full by construction). The shrink would
// crush each item's measured height while leaving the `top: …px` offsets of
// its `position: absolute` descendants untouched — those descendants then
// leak outside the wrapper and disappear behind later siblings (the
// post's like row, topic banner, poll widget, etc. all vanish). PAGX's flex
// engine never shrinks, so the snapshot looked right under `pagx render` but
// diverged from Chromium; pinning the item size makes both engines agree.
// PAGX's importer warns about `flex-shrink` as outside the subset and drops
// it (HTMLStyleResolver.cpp), which is the desired no-op since PAGX already
// honours the explicit `height`.
function buildStyle(left, top, width, height, computed, opts) {
  const parts = [];
  if (opts.flexItem) {
    parts.push(`position: relative`);
    // `flex-grow` on the source flex item means CSS distributes the parent
    // container's leftover main-axis space into this item. Forward it as the
    // PAGX subset's `flex: <grow>` shorthand so the importer maps it onto
    // `Layer.flex` (HTMLLayerBuilder::applySizeAndPosition). When grow is
    // active, also drop the explicit main-axis dimension: PAGX ignores
    // `flex` whenever an explicit width/height is set on the same axis
    // (Layer.h doc), so emitting `width: Npx` alongside `flex: 1` would
    // pin the item to its measured size and silently negate the grow.
    // The cross-axis size still goes through verbatim. The parent's main
    // axis is forwarded via `opts.flexMainAxis` from `renderFlexContainer`;
    // a missing axis (e.g. flex item created outside the dedicated
    // container path) falls back to the conservative previous behaviour
    // — emit both dimensions and let `flex-shrink: 0` plus the measured
    // size pin the layout.
    //
    // A main-axis `max-width` / `max-height` on the item (e.g. Tailwind's
    // `max-w-xl` on a `flex-1` search-bar wrapper) caps how far the browser
    // lets the grow stretch the item — leftover main-axis space stays with
    // the parent and downstream siblings sit next to the capped item. PAGX's
    // HTML subset drops `max-width` / `max-height`
    // (HTMLSubsetPropertyTable.cpp), so forwarding bare `flex: <grow>`
    // would let PAGX hand the item the full leftover space and displace the
    // downstream siblings (the xiaohongshu_react header was the canonical
    // case: the `+发布` cluster jumped from x≈730 to x≈1177 because the
    // `flex-1 max-w-xl` search wrapper grew to 1010px instead of 576px).
    // When such a cap exists on the main axis, fall through to the pinned-
    // size branch so the measured layout survives.
    const mainAxis = opts.flexMainAxis;
    const grow = readNum(computed, 'flex-grow');
    const growActive = canForwardFlexGrow(computed, mainAxis) && !opts.flexMainSizePinned;
    if (growActive) {
      if (mainAxis === 'row') {
        parts.push(`height: ${px(height)}`);
      } else {
        parts.push(`width: ${px(width)}`);
      }
      parts.push(`flex: ${formatFlexGrow(grow)}`);
    } else if (opts.flexContentSized) {
      // A block / padded text-leaf flex item whose box size is purely glyph-
      // derived (the browser measured it, the author never declared a width —
      // see the `contentSized` gate in `renderTextLeaf`). Omit both axes so
      // PAGX's own text layout sizes the box (plus any padding) instead of
      // freezing Chromium's measured px, which pins the box to Chromium's font
      // metrics and clips / gaps the text once a different face is
      // substituted. `flex-shrink: 0` keeps the flex parent from compressing
      // it below that natural content size — the same intent as the pinned
      // branch below, without pinning the dimensions.
      parts.push(`flex-shrink: 0`);
    } else {
      parts.push(`width: ${px(width)}`);
      parts.push(`height: ${px(height)}`);
      parts.push(`flex-shrink: 0`);
    }
    // CSS `margin` on a flex item shifts where its outer box sits inside the flex
    // container's main + cross axes (e.g. `mt-[8px]` on a 6×6 dot to align it with
    // text baseline). The PAGX HTML subset honours margin via padding-wrapper /
    // edge-fold (`HTMLParserContext::wrapWithMargin`), so forwarding the resolved
    // margin onto the subset HTML preserves the visual offset both in the live
    // browser preview and in `pagx render`. Suppress when every side is zero so
    // the common case stays as a clean `position/width/height/flex-shrink` row.
    const flexMargin = readMargin(computed);
    if (flexMargin.top || flexMargin.right || flexMargin.bottom || flexMargin.left) {
      parts.push(
        `margin: ${paddingShorthand(flexMargin.top, flexMargin.right,
                                    flexMargin.bottom, flexMargin.left)}`,
      );
    }
  } else if (opts.positioned !== false) {
    parts.push(`position: absolute`);
    parts.push(`left: ${roundPx(left)}px`);
    parts.push(`top: ${roundPx(top)}px`);
    parts.push(`width: ${px(width)}`);
    parts.push(`height: ${px(height)}`);
  }

  if (opts.box) {
    // The camera's reference box is the box the subset will have, i.e. the `width` / `height` just
    // written above, not the measured border box: the emitted px origin is resolved against the
    // output box. A box whose size this style does not pin (content-sized flex item, glyph-sized text
    // leaf) has no known output box, so the judgement is skipped and the authored origin is kept
    // rather than guessed from the measurement.
    const boxCtx = {
      boxWidth: pinnedAxisSize(parts, 'width'),
      boxHeight: pinnedAxisSize(parts, 'height'),
    };
    for (const entry of STYLE_SCHEMA_BOX) {
      appendStyleProp(parts, computed, entry, boxCtx);
    }
    // Geometric clip-path (inset/circle/ellipse/polygon/path) is not a plain
    // property copy — it needs the element's box size to resolve %/calc, so it
    // is synthesized into a `<clipPath>` def and rewritten to `url(#id)` here.
    // (The STYLE_SCHEMA loop above already forwarded any `url(...)` clip-path.)
    appendGeometricClipPath(parts, computed, width, height);
    // Border / shadow are emitted between the box-scope and text-scope blocks
    // so the resulting declaration order matches the historical hand-written
    // layout. See appendBorder / appendBoxShadow for the per-helper
    // rationale.
    appendBorder(parts, computed);
    appendBoxShadow(parts, computed);
    appendBackgroundImageFitting(parts, computed);
    appendMaskFitting(parts, computed);
  }

  const binding = TEXT_COLOR_OWNERS.get(opts.textElement);
  const animatedColor = TEXT_COLOR_ANIMATIONS.size > 0 &&
    animationNamesFor(computed).some(name => TEXT_COLOR_ANIMATIONS.has(name));
  if (opts.text) {
    const textColor = computed.getPropertyValue('color').trim();
    const ctx = { textColor, textColorOverride: opts.textColorOverride };
    for (const entry of STYLE_SCHEMA_TEXT) {
      if (entry.prop === 'color' && TEXT_COLOR_ANIMATIONS.size) {
        // Only elide a synthetic line or a proven descendant of the emitted source.
        // A fragment or placeholder with its own color keeps its independent paint.
        if (binding?.owner && (opts.suppressAnimation || binding.owner !== opts.textElement) &&
            !ctx.textColorOverride && textColor === binding.color) continue;
        appendStyleProp(parts, computed, { ...entry, defaults: null }, ctx);
        continue;
      }
      appendStyleProp(parts, computed, entry, ctx);
    }
    appendTextStroke(parts, computed);
    // Text glow: forward `text-shadow` as a `filter: drop-shadow(...)` chain so
    // the glow survives import (the importer lowers a drop-shadow filter onto a
    // DropShadowFilter but has no `text-shadow`). `filter` glows the element's
    // whole painted content, so only skip when THIS style call also paints a
    // box (`opts.box` with a background/border/shadow) — a whole-element glow
    // would then halo the box. A text-only span (`opts.box` false, the common
    // case: a text leaf inside a separately-painted wrapper) always glows just
    // its glyphs, matching CSS text-shadow, even when the inherited `computed`
    // carries the wrapper's background.
    if (!(opts.box && hasBoxVisualsForInline(computed))) {
      appendTextShadow(parts, computed);
    }
  } else if (opts.colorOnly) {
    // Icon wrappers (host of an inline <svg>) only need `color` so that any
    // currentColor stroke/fill picks up the right tint, plus `font-family` so a
    // `<text>` inside the inline SVG inherits the document's face. The SVG is
    // serialized standalone and re-imported without the HTML cascade, so the
    // family must ride along on the wrapper for the importer to see it.
    appendStyleProp(parts, computed, STYLE_SCHEMA_BY_PROP.get('color'));
    appendStyleProp(parts, computed, STYLE_SCHEMA_BY_PROP.get('font-family'));
  } else if ((animatedColor || binding?.owner === null) && !opts.suppressAnimation) {
    appendStyleProp(parts, computed, { ...STYLE_SCHEMA_BY_PROP.get('color'), defaults: null });
  }

  // Forward the host's resolved CSS `transform` (and `transform-origin`) when
  // the element-level wrapper in `render()` detected a non-identity transform
  // on this element. The wrapper measured this element's geometry under
  // `withStrippedTransform`, so the `left/top/width/height` above describe
  // the unrotated layout box; the browser then re-applies the same transform
  // when the snapshot is reopened, and the PAGX importer's `matrix(...)`
  // branch (`HTMLSubsetPropertyTable.cpp` / `HTMLStyleResolver.cpp`) writes
  // the six floats straight onto `Layer.matrix` so `pagx render` reproduces
  // the rotation/skew/scale as well. Origin defaults to `50% 50%` (CSS
  // default and the importer's only supported origin).
  if (opts.transform && opts.transform.transform) {
    parts.push(`transform: ${opts.transform.transform}`);
    if (opts.transform.transformOrigin) {
      parts.push(`transform-origin: ${opts.transform.transformOrigin}`);
    }
  }

  // Forward a canonical `pagxAnim*` animation (set by animation-capture.ts) so
  // the importer can map it onto a PAGX animation. `suppressAnimation` is set by
  // the synthesized per-line `<span>`s: their wrapper already carries the same
  // declaration, and emitting it twice makes the importer animate both the host
  // Layer and the text Layer, doubling every rotation / translation.
  if (!opts.suppressAnimation) {
    appendAnimation(parts, computed);
  }

  return parts.join('; ');
}

// Read the four per-corner border-radius values from computed style. CSS uses
// `Hpx` or `Hpx Vpx` (horizontal / vertical radii); we collapse to a single
// scalar by taking the horizontal component, which is enough for the uniform-
// radius fast path below (it bails the moment the four corners disagree).
function readCornerRadii(computed) {
  function radius(prop) {
    const raw = (computed.getPropertyValue(prop) || '').trim();
    if (!raw) return 0;
    return parseFloat(raw.split(/\s+/)[0]) || 0;
  }
  return {
    tl: radius('border-top-left-radius'),
    tr: radius('border-top-right-radius'),
    br: radius('border-bottom-right-radius'),
    bl: radius('border-bottom-left-radius'),
  };
}

// SVG-based renderer for the "uniform-width borders + uniform radius + per-side
// colours" pattern, as used by pure-CSS ring spinners:
//
//   .spinner {
//     width: 16px; height: 16px;
//     border: 2px solid rgba(255,255,255,0.4);
//     border-top-color: #fff;
//     border-radius: 50%;
//   }
//
// The plain rectangular-overlay fallback in `borderOverlayHTML` paints four
// straight strips and silently drops the host's `border-radius` (overlays use
// `position: absolute` and the host is not `overflow: hidden`), which collapses
// the ring into a square frame. CSS instead splits each corner along the
// diagonal between the outer and inner corner; for uniform width that diagonal
// is the 45° bisector. We reproduce this with one stroked <path> per side that
// covers (corner-arc-half) + (straight edge) + (next-corner-arc-half),
// stroke-width = border width, mid-line radius = r - w/2 (so the stroke's outer
// edge lands on the host's `border-radius` and its inner edge on the matching
// inner radius).
//
// Returns null when the pattern doesn't apply: per-side widths differ, radii
// disagree across corners, the radius is too small to host a ring (r ≤ w/2,
// where the inner corner collapses), or any side uses a non-solid style — in
// which case the caller falls back to rectangular overlays.
function roundedUniformBorderSvg(computed, width, height) {
  const top = readBorderSide(computed, 'top');
  const right = readBorderSide(computed, 'right');
  const bottom = readBorderSide(computed, 'bottom');
  const left = readBorderSide(computed, 'left');
  const w = top.width;
  if (w <= 0) return null;
  if (right.width !== w || bottom.width !== w || left.width !== w) return null;
  if (top.style !== 'solid' || right.style !== 'solid' ||
      bottom.style !== 'solid' || left.style !== 'solid') return null;
  const radii = readCornerRadii(computed);
  if (radii.tl <= 0) return null;
  if (radii.tr !== radii.tl || radii.br !== radii.tl || radii.bl !== radii.tl) return null;
  const r = radii.tl;
  if (r <= w / 2) return null;
  // Clamp the radius the same way CSS does when the corners would otherwise
  // overlap (r > min(W, H) / 2). Without the clamp a `border-radius: 50%` host
  // whose computed top-left-radius was reported per-corner (Chromium can do
  // this for non-square boxes) would draw a path larger than the box.
  const maxR = Math.min(width, height) / 2;
  const rOuter = Math.min(r, maxR);
  if (rOuter <= w / 2) return null;
  const rMid = rOuter - w / 2;
  const W = width;
  const H = height;
  const centers = {
    tl: [rOuter, rOuter],
    tr: [W - rOuter, rOuter],
    br: [W - rOuter, H - rOuter],
    bl: [rOuter, H - rOuter],
  };
  function pt(center, angleDeg) {
    const a = angleDeg * Math.PI / 180;
    return [center[0] + rMid * Math.cos(a), center[1] + rMid * Math.sin(a)];
  }
  function fmt(p) {
    return `${roundPx(p[0])} ${roundPx(p[1])}`;
  }
  // Eight corner-cut points (two per corner) plus eight tangent points where
  // each arc meets the straight edge segment. SVG y-axis points down, so 270°
  // is up, 0° is right, 90° is down, 180° is left.
  const tl225 = pt(centers.tl, 225);
  const tl270 = pt(centers.tl, 270);
  const tr270 = pt(centers.tr, 270);
  const tr315 = pt(centers.tr, 315);
  const tr0   = pt(centers.tr, 0);
  const br0   = pt(centers.br, 0);
  const br45  = pt(centers.br, 45);
  const br90  = pt(centers.br, 90);
  const bl90  = pt(centers.bl, 90);
  const bl135 = pt(centers.bl, 135);
  const bl180 = pt(centers.bl, 180);
  const tl180 = pt(centers.tl, 180);
  const arc = `${roundPx(rMid)} ${roundPx(rMid)} 0 0 1`;
  const segments = [
    { color: top.color,    d: `M ${fmt(tl225)} A ${arc} ${fmt(tl270)} L ${fmt(tr270)} A ${arc} ${fmt(tr315)}` },
    { color: right.color,  d: `M ${fmt(tr315)} A ${arc} ${fmt(tr0)}   L ${fmt(br0)}  A ${arc} ${fmt(br45)}`  },
    { color: bottom.color, d: `M ${fmt(br45)}  A ${arc} ${fmt(br90)}  L ${fmt(bl90)} A ${arc} ${fmt(bl135)}` },
    { color: left.color,   d: `M ${fmt(bl135)} A ${arc} ${fmt(bl180)} L ${fmt(tl180)} A ${arc} ${fmt(tl225)}` },
  ];
  const paths = segments
    .filter((s) => colorAlpha(s.color) > 0)
    .map((s) => `<path d="${s.d}" fill="none" stroke="${s.color.trim()}" ` +
      `stroke-width="${px(w)}" stroke-linecap="butt"/>`)
    .join('');
  if (!paths) return '';
  return `<svg xmlns="http://www.w3.org/2000/svg" style="position: absolute; ` +
    `left: 0px; top: 0px; width: ${px(W)}; height: ${px(H)}; pointer-events: none" ` +
    `width="${px(W)}" height="${px(H)}" viewBox="0 0 ${roundPx(W)} ${roundPx(H)}">${paths}</svg>`;
}

// Emit one inline <svg> for a single dashed / dotted border side so the
// importer reproduces the dash pattern. A plain background-color <div> (used
// for solid sides) would flatten a dashed/dotted divider into a solid strip.
// The line is stroked down the centre of the side's overlay rectangle with a
// dash pattern matching the importer's uniform-border proportions (dashed:
// dash 2×width, gap 1×width; dotted: zero-length dashes with a round cap so
// each becomes a dot of diameter width, spaced 1×width apart).
function dashedBorderSideSvg(side, width, height, b) {
  const t = b.width;
  const half = t / 2;
  let d;
  if (side === 'top') {
    d = `M 0 ${roundPx(half)} L ${roundPx(width)} ${roundPx(half)}`;
  } else if (side === 'bottom') {
    d = `M 0 ${roundPx(height - half)} L ${roundPx(width)} ${roundPx(height - half)}`;
  } else if (side === 'left') {
    d = `M ${roundPx(half)} 0 L ${roundPx(half)} ${roundPx(height)}`;
  } else {
    d = `M ${roundPx(width - half)} 0 L ${roundPx(width - half)} ${roundPx(height)}`;
  }
  const dotted = b.style === 'dotted';
  const cap = dotted ? 'round' : 'butt';
  const dash = dotted ? `0 ${roundPx(2 * t)}` : `${roundPx(2 * t)} ${roundPx(t)}`;
  return `<svg xmlns="http://www.w3.org/2000/svg" style="position: absolute; ` +
    `left: 0px; top: 0px; width: ${px(width)}; height: ${px(height)}; pointer-events: none" ` +
    `width="${px(width)}" height="${px(height)}" viewBox="0 0 ${roundPx(width)} ${roundPx(height)}">` +
    `<path d="${d}" fill="none" stroke="${b.color.trim()}" stroke-width="${px(t)}" ` +
    `stroke-linecap="${cap}" stroke-dasharray="${dash}"/></svg>`;
}

// Returns an array of HTML strings — one absolutely-positioned <div> per
// non-zero border side — to overlay onto the host box. Used when the element
// has an asymmetric border (e.g. `border-bottom: 1px solid #e5e7eb` on a list
// row).
//
// When the host has uniform border widths + uniform border-radius + only
// asymmetric *colours* (the canonical CSS ring-spinner pattern), the overlay
// rectangles can't honour the radius (they're absolutely positioned and the
// host has no `overflow: hidden`), so the radius would be silently dropped and
// the spinner would render as a square frame. `roundedUniformBorderSvg`
// short-circuits that case with one stroked <path> per side; the overlay
// rectangle path stays for genuinely asymmetric-width borders (list-row
// dividers, single-side underlines, etc.) where the radius rarely matters.
function borderOverlayHTML(computed, width, height) {
  if (isUniformBorder(computed)) return [];
  const ringSvg = roundedUniformBorderSvg(computed, width, height);
  if (ringSvg !== null) return ringSvg ? [ringSvg] : [];
  const out = [];
  for (const side of SIDES) {
    const b = readBorderSide(computed, side);
    if (b.width <= 0) continue;
    if (b.style === 'none' || b.style === 'hidden') continue;
    if (colorAlpha(b.color) <= 0) continue;
    // `dashed` / `dotted` sides are stroked as an inline <svg> line so the dash
    // pattern survives; a solid background-color <div> would flatten them into a
    // continuous strip. Other styles (`double`, `groove`, …) fall back to solid.
    if (b.style === 'dashed' || b.style === 'dotted') {
      out.push(dashedBorderSideSvg(side, width, height, b));
      continue;
    }
    const r = SIDE_OVERLAY[side](width, height, b.width);
    out.push(`<div style="position: absolute; left: ${px(r.left)}; top: ${px(r.top)}; ` +
      `width: ${px(r.w)}; height: ${px(r.h)}; background-color: ${b.color.trim()}"></div>`);
  }
  return out;
}

// Resolve the alpha channel of a computed colour string. `transparent` and
// `rgba(..., 0)` both round-trip to alpha 0; opaque keywords / `rgb(...)`
// resolve to 1. Used to tell whether a border / background colour actually
// paints anything.
function colorAlpha(colorStr) {
  if (!colorStr) return 0;
  const s = colorStr.trim().toLowerCase();
  if (s === 'transparent' || s === 'none') return 0;
  const m = s.match(/^rgba?\(([^)]+)\)$/);
  if (!m) return 1;
  const parts = m[1].split(',').map((p) => p.trim());
  if (parts.length < 4) return 1;
  const a = parseFloat(parts[3]);
  return Number.isFinite(a) ? a : 1;
}

// Parse the computed `transform-origin` (e.g. "100px 140px" or "50% 50%")
// against an element box of size (w, h). Returns the origin in element-box
// coordinates. Modern browsers always resolve transform-origin to absolute
// pixels in the computed style, but we still accept percentages defensively.
function transformOriginXY(computed, w, h) {
  const raw = (computed.transformOrigin || '').trim();
  if (!raw) return [w / 2, h / 2];
  const parts = raw.split(/\s+/);
  function resolve(token, total) {
    if (!token) return total / 2;
    if (token.endsWith('%')) return total * (parseFloat(token) || 0) / 100;
    return parseFloat(token) || 0;
  }
  return [resolve(parts[0], w), resolve(parts[1], h)];
}

// Build a DOMMatrix from a computed `transform` string. `none` (the default)
// returns the identity matrix.
function transformMatrix(computed) {
  const t = (computed.transform || '').trim();
  if (!t || t === 'none') return new DOMMatrix();
  return new DOMMatrix(t);
}

// Read the inline `transform` and `transform-origin` declarations off an
// element. Returns `null` when no inline transform is set; otherwise returns
// the original CSS function strings (e.g. `rotate(10deg)`, `skewX(-5deg)`)
// preserved verbatim. Used by the text-leaf path: a single-function inline
// `transform` is forwarded to the inner `<span>` so PAGX's importer maps it
// onto the TextBox's own skew/rotation/scale fields. Computed style would
// always serialise to `matrix(...)`, which the TextBox path historically
// could not parse — that path therefore relies on the source function
// strings still being present in `el.style`.
function readInlineTransform(el) {
  if (!el || !el.style) return null;
  const t = (el.style.transform || '').trim();
  if (!t || t === 'none') return null;
  const o = (el.style.transformOrigin || '').trim();
  return { transform: t, transformOrigin: o };
}

// Read the resolved `transform` off an element from its computed style.
// Returns `null` when the resolved value is identity (the property
// effectively no-ops). Otherwise returns the computed CSS string — almost
// always a `matrix(a, b, c, d, tx, ty)` token — paired with the computed
// `transform-origin` (resolved to absolute pixels by Chromium).
//
// Why computed style instead of `el.style.transform`? Modern stylesheets and
// utility frameworks (Tailwind's `rotate-45`, `scale-110`, …) deliver
// `transform` through CSS class rules; the inline `style` slot is then
// empty, but `getComputedStyle(el).transform` still surfaces the resolved
// matrix. The downstream renderer needs the matrix to bake the rotation /
// skew / scale into the wrapper, and the PAGX importer's `matrix(...)`
// branch (HTMLSubsetPropertyTable.cpp / HTMLStyleResolver.cpp) writes the
// six floats straight into `Layer.matrix` regardless of the source CSS
// function used — so we never need to recover the original function form.
function readBoxTransform(computed) {
  if (!computed) return null;
  const t = (computed.transform || '').trim();
  if (!t || t === 'none') return null;
  if (t === 'matrix(1, 0, 0, 1, 0, 0)') return null;
  const o = (computed.transformOrigin || '').trim();
  return { transform: t, transformOrigin: o };
}

// ===== Perspective cameras =====
//
// CSS `transform: perspective(d) ...` puts the camera *inside* the function list, so
// `transform-origin` conjugates the projection and PAGX (which keeps the projection outside
// `anchor`, like AE / Lottie) cannot reproduce it. The subset therefore rewrites that form into the
// equivalent `perspective` *property* on a wrapper element: CSS then projects the child's result
// instead of conjugating it with the child's origin, and PAGX models it exactly (origin and distance
// are kept together and the independent camera wrapper layer expresses the parent projection).
//
// The rewrite is exact because
//   T(o) * P * T(-o) * [T(o) * L * T(-o)]  ==  T(o) * P * L * T(-o)
// when the wrapper's `perspective-origin` is the child's `transform-origin` (o).

function parseMatrix3DValues(transform) {
  const m = /^matrix3d\(([^)]*)\)$/i.exec((transform || '').trim());
  if (!m) return null;
  const parts = m[1].split(',').map((x) => parseFloat(x.trim()));
  if (parts.length !== 16 || parts.some((v) => !isFinite(v))) return null;
  return parts;
}

function invert3x3(matrix) {
  const [a, b, c] = matrix[0];
  const [d0, e, f] = matrix[1];
  const [g, h, i] = matrix[2];
  const det = a * (e * i - f * h) - b * (d0 * i - f * g) + c * (d0 * h - e * g);
  if (!isFinite(det) || Math.abs(det) < 1e-12) return null;
  const s = 1 / det;
  return [
    [(e * i - f * h) * s, (c * h - b * i) * s, (b * f - c * e) * s],
    [(f * g - d0 * i) * s, (a * i - c * g) * s, (c * d0 - a * f) * s],
    [(d0 * h - e * g) * s, (b * g - a * h) * s, (a * e - b * d0) * s],
  ];
}

// Whether the matrix carries a camera at all, i.e. a non-zero projection row. Lets a caller tell "no
// projection, nothing to split" (leave the value alone, no diagnostic) from "a projection the wrapper
// cannot reproduce" (keep it and report the decline).
function hasProjectionRow(transform) {
  const values = parseMatrix3DValues(transform);
  if (!values) return false;
  return Math.abs(values[3]) > 1e-9 || Math.abs(values[7]) > 1e-9 || Math.abs(values[11]) > 1e-9;
}

// Splits `matrix3d` into the projection distance and the affine remainder. Returns null when there is
// nothing to split or when the pair cannot reproduce the pose: a `perspective` wrapper supplies only
// a `perspective(d)` camera, so a projection row shifted in `qx`/`qy` (above the serialisation noise
// floor documented at the gate below) or a `w`-scaling `m44` has no wrapper form and the authored
// matrix has to stay on the element.
function splitProjectiveTransform(transform) {
  const values = parseMatrix3DValues(transform);
  if (!values) return null;
  const row3 = [values[3], values[7], values[11]];
  if (row3.every((v) => Math.abs(v) < 1e-9)) return null;
  const linear = [
    [values[0], values[4], values[8]],
    [values[1], values[5], values[9]],
    [values[2], values[6], values[10]],
  ];
  const inverse = invert3x3(linear);
  if (!inverse) return null;
  // `pose = P * L` with `P` differing from the identity only in row 3, so the projection
  // coefficients are row3(pose) premultiplied by L^-1.
  const projection = [0, 1, 2].map(
    (column) =>
      row3[0] * inverse[0][column] + row3[1] * inverse[1][column] + row3[2] * inverse[2][column],
  );
  // `qx` / `qy` shift the vanishing point inside the projected plane. `perspective` cannot express
  // that, so splitting would strip the term and only put `qz` back on the wrapper. The gate is a
  // noise floor, not an exact-zero test: a `matrix3d` arrives serialised with six decimals and
  // `row3·L^-1` propagates that rounding into `qx`/`qy`, so a plain `perspective(600px) rotateY(30deg)`
  // pose already measures ~2.5e-8; requiring exact zeros would decline every real camera. Below 1e-6
  // the term is indistinguishable from that serialisation error and dropping it moves the projected
  // scale by `|qx·x| < 1e-3` over a 1000px extent (under a tenth of a percent); above it the shift
  // is authored, so the matrix stays as written.
  if (Math.abs(projection[0]) > 1e-6 || Math.abs(projection[1]) > 1e-6) return null;
  const distance = projection[2] < -1e-9 ? -1 / projection[2] : 0;
  if (!(distance > 0)) return null;
  // The distance is recovered from a float matrix, so keep it to sub-pixel precision (600 not
  // 600.0008485) to keep the emitted subset readable and stable across runs.
  const roundedDistance = Math.round(distance * 1000) / 1000;
  const affine = values.slice();
  for (let column = 0; column < 4; column++) {
    affine[column * 4 + 3] =
      values[column * 4 + 3] -
      (projection[0] * values[column * 4] +
        projection[1] * values[column * 4 + 1] +
        projection[2] * values[column * 4 + 2]);
  }
  // The remainder has to be a plain affine: `m44 != 1` scales the homogeneous `w`, which the wrapper
  // does not restore, and neither the `matrix(...)` collapse nor the importer can carry it. Keep the
  // authored matrix instead of silently dropping the scale.
  if (Math.abs(affine[15] - 1) > 1e-6) return null;
  const flat =
    Math.abs(affine[2]) < 1e-6 && Math.abs(affine[6]) < 1e-6 && Math.abs(affine[10] - 1) < 1e-6 &&
    Math.abs(affine[14]) < 1e-6 && Math.abs(affine[8]) < 1e-6 && Math.abs(affine[9]) < 1e-6 &&
    Math.abs(affine[3]) < 1e-6 && Math.abs(affine[7]) < 1e-6 && Math.abs(affine[11]) < 1e-6;
  const text = flat
    ? 'matrix(' +
      [affine[0], affine[1], affine[4], affine[5], affine[12], affine[13]]
        .map((v) => String(Math.round(v * 1e6) / 1e6))
        .join(', ') +
      ')'
    : 'matrix3d(' +
      affine.map((v) => String(Math.round(v * 1e6) / 1e6)).join(', ') +
      ')';
  return { distance: roundedDistance, affine: text };
}

// Moves the element's box onto a wrapper that declares the camera and shrinks the element itself to
// fill it. Returns null when the emitted html is not a plain absolutely-positioned <div>, so the
// caller can fall back to the old behaviour instead of corrupting the layout.
function liftBoxOntoCameraWrapper(html, distance, origin) {
  // Any attribute the element already carries (the author `name`, see applyLayerName) stays on the
  // element's own box; only the box geometry moves out onto the camera layer.
  const match = /^<div((?:\s+[A-Za-z_:][-\w:.]*="[^"]*")*)\s+style="([^"]*)"/.exec(html);
  if (!match) return null;
  const sourceMarker = / data-pagx-paint-source="[^"]*"/.exec(match[1]);
  const wrapperAttributes = sourceMarker ? sourceMarker[0] : '';
  const leadingAttributes = match[1].replace(wrapperAttributes, '');
  const style = match[2];
  const box = {};
  for (const key of ['left', 'top', 'width', 'height']) {
    const found = new RegExp('(?:^|;\\s*)' + key + ':\\s*([^;]+)').exec(style);
    if (!found) return null;
    const value = found[1].trim();
    // A percentage / auto size has no absolute reference box, so the camera layer could not be sized
    // and the element's own percentage-derived properties (`border-radius: 50%`, `background-size`)
    // would lose their reference anyway. Keep the function form instead.
    if ((key === 'width' || key === 'height') && !/^-?\d+(\.\d+)?px$/.test(value)) return null;
    box[key] = value;
  }
  // Only the offset moves onto the camera layer: the element box keeps its own absolute width and
  // height. Rewriting them to `100%` would turn `box.widthPx` into NaN downstream and make
  // percentage-derived properties resolve against the canvas or drop out.
  let inner = style;
  for (const key of ['left', 'top']) {
    inner = inner.replace(new RegExp('(^|;\\s*)' + key + ':\\s*[^;]+'), '$1' + key + ': 0px');
  }
  const wrapperStyle = [
    'position: absolute',
    'left: ' + box.left,
    'top: ' + box.top,
    'width: ' + box.width,
    'height: ' + box.height,
    'perspective: ' + distance + 'px',
    'perspective-origin: ' + origin,
  ].join('; ');
  // `html.slice(...)` starts at the original opening tag's closing quote and already ends with the
  // element's own `</div>`, so only the wrapper's closing tag is appended.
  return '<div' + wrapperAttributes + ' style="' + wrapperStyle + '"><div' + leadingAttributes + ' style="' + inner + '"' +
         html.slice(match[0].length) + '</div>';
}

// Lazy global registry shared by the perspective bookkeeping below. These helpers are stringified
// into the page payload, where module state does not exist, so each registry lives on `globalThis`
// and is created on first use; `key` is its `globalThis` property name.
function cameraRegistry(key) {
  const scope = typeof globalThis === 'undefined' ? null : globalThis;
  if (!scope) return {};
  if (!scope[key]) scope[key] = {};
  return scope[key];
}

// Why the snapshot kept the function form of a `perspective()` transform instead of rewriting it
// into a camera wrapper. Counted per reason and surfaced in the eval report, so "this page has 12
// perspective elements, 5 of them fell back" is visible instead of silent.
function recordCameraSkip(reason) {
  const skips = cameraRegistry('__pagxCameraSkips');
  skips[reason] = (skips[reason] || 0) + 1;
}

// Reasons `rewritePerspectiveKeyframes` records once per `@keyframes` block, not once per element.
// The skip registry mixes both units, so the eval report keeps these out of the affected-element
// total and lists them only in the detail breakdown; every key recorded per element stays counted.
const PAGX_CAMERA_SKIP_BLOCK_LEVEL_REASONS = new Set([
  'keyframes-mixed',
  'keyframes-not-separable',
]);

function pagxCameraSkips() {
  return cameraRegistry('__pagxCameraSkips');
}

// Distance of the camera a captured animation carries, keyed by animation name.
function pagxAnimCameras() {
  return cameraRegistry('__pagxAnimCameras');
}

// Animation names whose keyframes still carry their own `perspective()` because the stops disagreed
// on the distance. An element playing one of them must not also get a camera wrapper: the pose would
// be projected twice.
function pagxAnimProjectedNames() {
  return cameraRegistry('__pagxAnimProjected');
}

// Animation names whose keyframes were also emitted un-stripped (suffix `__pagxCam`), for elements
// whose camera wrapper is declined at render time.
function pagxAnimCameraClones() {
  return cameraRegistry('__pagxAnimCameraClones');
}

// Rewrites every `matrix3d` keyframe that carries its own projection into its affine part and
// records the camera distance per animation name, so the elements using it can emit a camera
// wrapper. A block whose stops disagree on the distance keeps the old (projected) form.
function rewritePerspectiveKeyframes(cssText) {
  const cameras = pagxAnimCameras();
  for (const name of Object.keys(cameras)) {
    delete cameras[name];
  }
  const clones = pagxAnimCameraClones();
  for (const name of Object.keys(clones)) {
    delete clones[name];
  }
  const projected = pagxAnimProjectedNames();
  for (const name of Object.keys(projected)) {
    delete projected[name];
  }
  if (!cssText) return cssText;
  let out = '';
  let index = 0;
  for (;;) {
    const at = cssText.indexOf('@keyframes', index);
    if (at < 0) {
      out += cssText.slice(index);
      break;
    }
    const open = cssText.indexOf('{', at);
    if (open < 0) {
      out += cssText.slice(index);
      break;
    }
    let depth = 0;
    let close = open;
    for (; close < cssText.length; close++) {
      if (cssText[close] === '{') depth++;
      else if (cssText[close] === '}' && --depth === 0) break;
    }
    const nameMatch = /@keyframes\s+([^\s{]+)/.exec(cssText.slice(at, open));
    const name = nameMatch ? nameMatch[1] : '';
    const block = cssText.slice(open + 1, close);
    // Every stop must carry the same camera, otherwise a single wrapper would retime the ones that
    // do not; counting the transform declarations catches stops that carry no projection at all.
    const transformCount = (block.match(/transform\s*:/g) || []).length;
    let projectedCount = 0;
    let unsplittable = false;
    let distance = 0;
    let consistent = true;
    const rewritten = block.replace(/matrix3d\([^)]*\)/g, (value) => {
      const split = splitProjectiveTransform(value);
      // A stop that carries no projection at all is caught by the `projectedCount !== transformCount`
      // check below, which does not depend on locating the declaration text. A stop that does carry a
      // camera but cannot be factored exactly (skewed projection row, `m44 != 1`, singular linear part)
      // must not be partially stripped: the whole block stays as authored.
      if (!split) {
        if (hasProjectionRow(value)) unsplittable = true;
        return value;
      }
      projectedCount++;
      if (distance === 0) {
        distance = split.distance;
      } else if (Math.abs(distance - split.distance) > 1e-2) {
        consistent = false;
      }
      return split.affine;
    });
    if (projectedCount !== transformCount) {
      consistent = false;
    }
    if (distance > 0 && consistent && !unsplittable) {
      out += cssText.slice(index, open + 1) + rewritten + '}';
      if (name) {
        cameras[name] = distance;
        // An element whose camera cannot be emitted keeps the function form, so it needs a copy of
        // the block that still carries the projection.
        clones[name] = true;
        out += '@keyframes ' + name + '__pagxCam ' + cssText.slice(open, close + 1);
      }
    } else {
      if (unsplittable) {
        // Block-level reason: recorded once per `@keyframes` block. The block keeps every authored
        // projection, and `projected` marks the name so an element playing it declines the wrapper
        // (and is counted under 'element-keyframes-mixed') instead of being projected twice.
        recordCameraSkip('keyframes-not-separable');
        if (name) projected[name] = true;
      } else if (distance > 0) {
        // Block-level reason: recorded once per `@keyframes` block, not once per element using it.
        // Elements declined because of this block are counted separately ('element-keyframes-mixed').
        recordCameraSkip('keyframes-mixed');
        if (name) projected[name] = true;
      }
      out += cssText.slice(index, close + 1);
    }
    index = close + 1;
  }
  return out;
}

// Run `fn` with the element's transform temporarily set to identity, then
// restore the original declarations. Used by the text path to obtain
// pre-transform `getBoundingClientRect()` / `Range.getClientRects()`
// measurements so the geometry handed to PAGX matches the unrotated layout
// the TextBox node will reproduce after applying its own skew/rotation/scale.
function withStrippedTransform(el, fn) {
  if (!el || !el.style) return fn();
  const savedT = el.style.transform;
  const savedO = el.style.transformOrigin;
  // An identity transform keeps the original containing block for absolute/fixed children.
  // `none` would make those children jump to a different ancestor during measurement.
  el.style.transform = 'matrix(1, 0, 0, 1, 0, 0)';
  if (savedO) el.style.transformOrigin = '';
  try {
    return fn();
  } finally {
    el.style.transform = savedT;
    if (savedO) el.style.transformOrigin = savedO;
  }
}

// Detect the classic "0×0 element + asymmetric borders to paint a triangle"
// pattern. The CSS rules look like:
//   width: 0; height: 0;
//   border-left: 100px solid transparent;
//   border-right: 100px solid transparent;
//   border-bottom: 280px solid #3a5afd;
// The element box is degenerate, but the four border regions form four
// triangles meeting at the (BL, BT) corner; the visible border-colour sides
// paint the visible parts of the shape. We can't represent this with a single
// `border` shorthand or an axis-aligned overlay rectangle, so we render the
// element as an inline <svg> with one <polygon> per visible side.
function isCssBorderTrianglePattern(el, computed) {
  if (elementHasChildren(el)) return false;
  if (gatherDirectText(el)) return false;
  // The element's *content* area must be empty for the four border regions to
  // collapse into the four-triangles-meet-at-(BL,BT) configuration that the
  // CSS triangle hack relies on. `clientWidth`/`clientHeight` report the
  // padding-box size (content + padding, no border), so they are zero exactly
  // when the box has no content area regardless of `box-sizing`. Reading
  // `width` from computed style is unreliable here: under `box-sizing:
  // border-box` (Tailwind's preflight default) Chromium clamps `width: 0` up
  // to `border-left + border-right`, so the computed width on a triangle host
  // is its full border span (e.g. 200px), not 0.
  if (el.clientWidth !== 0 || el.clientHeight !== 0) return false;
  // Defence in depth: if the author added padding the four triangles would
  // get pushed apart and the shape would no longer be a clean triangle.
  const pad = readPadding(computed);
  if (pad.top !== 0 || pad.right !== 0 || pad.bottom !== 0 || pad.left !== 0) return false;
  let visibleSides = 0;
  for (const side of SIDES) {
    const b = readBorderSide(computed, side);
    if (b.width <= 0) continue;
    if (b.style !== 'solid') return false;
    if (colorAlpha(b.color) > 0) visibleSides++;
  }
  if (visibleSides === 0) return false;
  if (colorAlpha(computed.getPropertyValue('background-color')) > 0) return false;
  const bgImage = (computed.getPropertyValue('background-image') || '').trim();
  if (bgImage && bgImage !== 'none') return false;
  return true;
}

// Render a CSS-triangle element as an absolutely-positioned wrapper containing
// an inline <svg>. The svg's viewBox matches the host's paint-box rect (which
// is the transform-aware bounding rect that `getBoundingClientRect()` reports).
// Each visible border side becomes one <polygon> with three vertices in the
// unrotated element coordinates, then run through the element's own CSS
// `transform` so the rotation / skew / scale gets baked into the polygon
// points. We do this baking here because PAGX's HTML subset has no model for
// CSS `transform`; without baking, the snapshot would lose the rotation and
// the triangle would land axis-aligned inside an oversized paint-box wrapper.
function renderBorderTriangle(el, parentRect, rect, left, top, computed, opts) {
  const BL = borderWidthOf(computed, 'left');
  const BR = borderWidthOf(computed, 'right');
  const BT = borderWidthOf(computed, 'top');
  const BB = borderWidthOf(computed, 'bottom');
  const unrotW = BL + BR;
  const unrotH = BT + BB;
  const paintW = rect.width;
  const paintH = rect.height;
  const m = transformMatrix(computed);
  const [ox, oy] = transformOriginXY(computed, unrotW, unrotH);

  // Project the four corners of the unrotated element box through the
  // transform to find the paint-box's top-left in pre-transform world units.
  // The wrapper is sized to the paint box, so subtracting (minX, minY) lands
  // every transformed point inside the wrapper's local (0,0)-(paintW, paintH).
  const corners = [[0, 0], [unrotW, 0], [unrotW, unrotH], [0, unrotH]];
  let minX = Infinity;
  let minY = Infinity;
  for (const [cx, cy] of corners) {
    const p = m.transformPoint(new DOMPoint(cx - ox, cy - oy));
    const qx = p.x + ox;
    const qy = p.y + oy;
    if (qx < minX) minX = qx;
    if (qy < minY) minY = qy;
  }
  function mapPoint(ux, uy) {
    const p = m.transformPoint(new DOMPoint(ux - ox, uy - oy));
    return [p.x + ox - minX, p.y + oy - minY];
  }
  const triangles = {
    top:    [[0, 0],      [unrotW, 0],      [BL, BT]],
    right:  [[unrotW, 0], [unrotW, unrotH], [BL, BT]],
    bottom: [[0, unrotH], [unrotW, unrotH], [BL, BT]],
    left:   [[0, 0],      [BL, BT],         [0, unrotH]],
  };
  const polys = [];
  for (const side of SIDES) {
    const b = readBorderSide(computed, side);
    if (b.width <= 0) continue;
    const color = b.color.trim();
    if (colorAlpha(color) <= 0) continue;
    const pts = triangles[side]
      .map(([x, y]) => mapPoint(x, y))
      .map(([x, y]) => `${roundPx(x)},${roundPx(y)}`)
      .join(' ');
    polys.push(`<polygon points="${pts}" fill="${color}"/>`);
  }
  const wrapperStyle = buildStyle(left, top, paintW, paintH, computed, {
    box: true, ...opts,
  });
  const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="${px(paintW)}" `
    + `height="${px(paintH)}" viewBox="0 0 ${roundPx(paintW)} ${roundPx(paintH)}">`
    + polys.join('') + `</svg>`;
  return `<div style="${wrapperStyle}">${svg}</div>`;
}

// Style of the inner <img> element. Under absolute mode it pins itself to the
// wrapper's (0,0) and inherits the wrapper's size; under flex mode the
// wrapper is no longer absolutely positioned, so the image fills the wrapper
// via flow sizing instead.
//
// `objectFit` is the computed CSS `object-fit` keyword from the source
// element (`'fill' | 'contain' | 'cover' | 'none' | 'scale-down'`). It is
// forwarded verbatim so the PAGX subset importer can map it onto the
// ImagePattern's ScaleMode. Default (`fill` / empty) is omitted; without this
// pass-through the importer would always default to ScaleMode::Stretch and
// thumbnails authored with `object-fit: cover` (CMS hero images, avatar
// crops, …) would render with the wrong aspect ratio against the live
// browser baseline.
function imageInnerStyle(rect, flexItem, objectFit, forceExplicitSize) {
  // Under flex mode the wrapper is not absolutely positioned, so a raster image
  // fills the wrapper via flow sizing (`width/height: 100%`). A *vector* source
  // (`.svg`) is different: `pagx resolve` inlines the SVG as vector paths and
  // must scale them to a concrete target read off this layer's width/height. A
  // percentage size is NaN at resolve time (layout has not run), so the SVG
  // falls back to its own intrinsic size (e.g. a potrace `width="477pt"` = 636
  // px) and overflows the flex-sized box, rendering as a clipped corner. Emit
  // the browser-measured pixel size so resolve gets a real target — this is
  // also more faithful, since it is exactly the size the page painted the icon.
  const base = (flexItem && !forceExplicitSize)
    ? `width: 100%; height: 100%`
    : `position: absolute; left: 0px; top: 0px; ` +
      `width: ${px(rect.width)}; height: ${px(rect.height)}`;
  if (objectFit && objectFit !== 'fill') {
    return `${base}; object-fit: ${objectFit}`;
  }
  return base;
}

// The image paints in the content box. Its absolute containing block is the wrapper's
// padding box, so border offsets are subtracted from size, but not added to left/top.
function replacedImageStyle(rect, computed, opts, svg) {
  const pad = readPadding(computed);
  const bl = borderWidthOf(computed, 'left'), br = borderWidthOf(computed, 'right');
  const bt = borderWidthOf(computed, 'top'), bb = borderWidthOf(computed, 'bottom');
  const fit = computed.objectFit || computed.getPropertyValue('object-fit') || '';
  const pos = computed.objectPosition || computed.getPropertyValue('object-position') || '';
  let style;
  if (bl + br + bt + bb + pad.left + pad.right + pad.top + pad.bottom === 0) {
    style = imageInnerStyle(rect, opts.flexItem, fit, svg);
  } else {
    const w = Math.max(0, rect.width - bl - br - pad.left - pad.right);
    const h = Math.max(0, rect.height - bt - bb - pad.top - pad.bottom);
    style = `position: absolute; left: ${px(pad.left)}; top: ${px(pad.top)}; ` +
      `width: ${px(w)}; height: ${px(h)}; object-fit: ${fit || 'fill'}`;
    const corners = ['top-left', 'top-right', 'bottom-right', 'bottom-left'];
    const rx = [], ry = [];
    const length = (token, base) => (parseFloat(token) || 0) * (token.endsWith('%') ? base / 100 : 1);
    for (const corner of corners) {
      const tokens = (computed.getPropertyValue(`border-${corner}-radius`) || '0').split(/\s+/);
      rx.push(length(tokens[0], rect.width));
      ry.push(length(tokens[1] || tokens[0], rect.height));
    }
    let scale = 1;
    for (const [size, sum] of [[rect.width, rx[0] + rx[1]], [rect.width, rx[2] + rx[3]],
      [rect.height, ry[0] + ry[3]], [rect.height, ry[1] + ry[2]]]) {
      if (sum > 0) scale = Math.min(scale, size / sum);
    }
    const dx = [bl + pad.left, br + pad.right, br + pad.right, bl + pad.left];
    const dy = [bt + pad.top, bt + pad.top, bb + pad.bottom, bb + pad.bottom];
    for (let i = 0; i < 4; i++) {
      rx[i] = Math.max(0, rx[i] * scale - dx[i]);
      ry[i] = Math.max(0, ry[i] * scale - dy[i]);
      if (!rx[i] || !ry[i]) rx[i] = ry[i] = 0;
    }
    if (rx.some(r => r > 0)) style += `; border-radius: ${rx.map(px).join(' ')} / ${ry.map(px).join(' ')}`;
  }
  if (pos && pos !== '50% 50%') style += `; object-position: ${pos}`;
  return style;
}

// True when an <img> source is an SVG (by extension or `data:` MIME). SVG
// sources are inlined as resolvable vector paths downstream, so their host
// layer needs an explicit pixel size (see imageInnerStyle); raster sources do
// not. Query strings / fragments after the extension are tolerated.
function isSvgSource(src) {
  const s = (src || '').trim().toLowerCase();
  if (!s) return false;
  if (s.indexOf('data:image/svg+xml') === 0) return true;
  return /\.svg(?:[?#]|$)/.test(s);
}

// Walk an SVG subtree and freeze the CSS-resolved paint state onto each
// cloned element so the snapshot renders identically without the page's
// original stylesheet:
//
//   1. Literal `currentColor` attributes use their CSS-resolved paint value.
//      `context-fill` / `context-stroke` are left as-is (no colour to freeze).
//   2. Every presentation attribute in `SVG_PRESENTATION_ATTRS` (defined
//      below as a function-local constant so it ships into the browser
//      payload via `fn.toString()`) whose resolved value differs from what
//      the cloned ancestor chain already provides gets written as an
//      attribute on the clone. Author-emitted attributes (preserved by
//      `cloneNode(true)`) are kept as-is — we only add what would otherwise
//      be lost when the page's stylesheet is dropped.
//
// The clone is detached from the document, so `getComputedStyle` can't
// resolve it directly; we walk the *original* subtree (where the cascade is
// live) and the clone in lockstep, threading the resolved color and the
// resolved presentation map down the recursion.
function freezeSvg(svgEl, rect) {
  // SVG presentation attributes that real-world pages routinely set via CSS
  // rules (e.g. `.icon path { stroke: #fff; stroke-width: 2; }`) rather
  // than as element attributes in markup. The subset HTML throws away the
  // page's stylesheets, so any such CSS-driven paint disappears unless we
  // freeze the resolved value onto the cloned element here. The list
  // covers the paint / stroke / fill / opacity / vector-effect family —
  // the attributes that actually affect what the SVG paints. Layout-only
  // properties (width, height, x, y, transform) are left to the SVG's own
  // attributes.
  const SVG_PRESENTATION_ATTRS = [
    'fill', 'fill-opacity', 'fill-rule',
    'stroke', 'stroke-opacity', 'stroke-width',
    'stroke-linecap', 'stroke-linejoin', 'stroke-miterlimit',
    'stroke-dasharray', 'stroke-dashoffset',
    'opacity', 'visibility', 'clip-rule', 'vector-effect',
    'font-stretch',
  ];
  // SVG-spec defaults for the attributes above. Used as the inheritance
  // root so the top-level <svg>'s computed values only get serialised when
  // they differ from the spec default. A missing entry is treated as "" so
  // any non-empty resolved value is emitted.
  const SVG_PRESENTATION_DEFAULTS = {
    'fill': 'rgb(0, 0, 0)',
    'fill-opacity': '1',
    'fill-rule': 'nonzero',
    'stroke': 'none',
    'stroke-opacity': '1',
    'stroke-width': '1px',
    'stroke-linecap': 'butt',
    'stroke-linejoin': 'miter',
    'stroke-miterlimit': '4',
    'stroke-dasharray': 'none',
    'stroke-dashoffset': '0px',
    'opacity': '1',
    'visibility': 'visible',
    'clip-rule': 'nonzero',
    'vector-effect': 'none',
  };
  const readPresentation = (cs) => {
    const out = {};
    for (let i = 0; i < SVG_PRESENTATION_ATTRS.length; i++) {
      const name = SVG_PRESENTATION_ATTRS[i];
      out[name] = (cs.getPropertyValue(name) || '').trim();
    }
    return out;
  };
  const clone = svgEl.cloneNode(true);
  // Drop the SVG's own positioning: `renderSvg` wraps the frozen markup in a
  // flex-centring `<div>` that already carries the SVG's measured `(left, top)`
  // against its parent. An author-emitted `style="position:absolute;top:..;left:.."`
  // on the `<svg>` (as the PAGX HTMLExporter writes for absolutely-placed icons)
  // would then offset the shape a second time relative to that wrapper, landing it
  // at roughly double its intended position. Stripping these here mirrors how the
  // inner `<img>` anchors to its wrapper's origin (see `imageInnerStyle`).
  if (clone.nodeType === 1 && clone.style) {
    clone.style.removeProperty('position');
    clone.style.removeProperty('top');
    clone.style.removeProperty('left');
    clone.style.removeProperty('right');
    clone.style.removeProperty('bottom');
    // `margin` is the same class of offset: getBoundingClientRect already
    // reports the position margin pushed the SVG to, so a retained margin would
    // shift it a second time inside the centring wrapper. Strip the shorthand
    // and each longhand (the SVG may carry either spelling).
    clone.style.removeProperty('margin');
    clone.style.removeProperty('margin-top');
    clone.style.removeProperty('margin-right');
    clone.style.removeProperty('margin-bottom');
    clone.style.removeProperty('margin-left');
    // `opacity` is a wrapper-owned box property too: `renderSvg`'s flex-centring
    // `<div>` already carries the SVG's computed `opacity` (it is in STYLE_SCHEMA's
    // `box` scope). Leaving the same opacity on the `<svg>` would composite it twice
    // — wrapper × svg — washing the shape out (0.7 × 0.7 ≈ 0.49). Strip the root's own
    // opacity here; the walk below also skips freezing it back as an attribute. Only the
    // root is affected — CSS `opacity` does not inherit, so descendants keep theirs.
    clone.style.removeProperty('opacity');
    // `animation` is wrapper-owned for the same reason: `renderSvg`'s wrapper `<div>`
    // already carries the SVG's `pagxAnim*` animation and its `transform-origin`
    // (buildStyle → appendAnimation), and that is the box the importer pivots the
    // animated transform around. Leaving the identical `animation` on the root `<svg>`
    // makes the runtime play it a SECOND time on the inner layer — doubling every
    // scale/translate/opacity/filter step (e.g. a glitch glyph's `scale(2)` becomes
    // ~4× and floods the frame as a solid block, with the drop-shadow copies smeared
    // into offset colour bars). Strip the root's own animation so the transform lives
    // on exactly one element. Descendant shape animations (buildForInlineSvgShape)
    // target inner nodes, not the root, so they are untouched.
    clone.style.removeProperty('animation');
    clone.style.removeProperty('animation-name');
    clone.style.removeProperty('animation-duration');
    clone.style.removeProperty('animation-timing-function');
    clone.style.removeProperty('animation-iteration-count');
    clone.style.removeProperty('animation-direction');
    clone.style.removeProperty('animation-delay');
    clone.style.removeProperty('animation-fill-mode');
  }
  // A directly-authored `opacity` attribute on the root <svg> is the same wrapper-owned
  // value in attribute form; drop it so the walk's freeze pass treats the root as having
  // no opacity to carry.
  if (clone.nodeType === 1 && clone.removeAttribute) {
    clone.removeAttribute('opacity');
  }
  // Inline SVGs in real pages usually rely on CSS classes (e.g. Tailwind `w-4
  // h-4`) to set their on-screen size and leave the `<svg>` element itself
  // without `width`/`height` attributes. PAGX's import pipeline does not
  // interpret those classes, so the resulting SVG would fall back to its
  // viewBox extents (typically 24×24) and get clipped by its parent wrapper.
  // Pin the dimensions here from the browser's measured rect so the importer
  // scales the viewBox into the visible box.
  if (rect && Number.isFinite(rect.width) && Number.isFinite(rect.height)) {
    clone.setAttribute('width', String(Math.round(rect.width * 1000) / 1000));
    clone.setAttribute('height', String(Math.round(rect.height * 1000) / 1000));
    // Authored CSS sizing outranks the geometry attributes. Freeze both to the same used
    // viewport so percentage/auto/class sizing cannot change when the SVG is detached.
    clone.style.setProperty('width', `${Math.round(rect.width * 1000) / 1000}px`);
    clone.style.setProperty('height', `${Math.round(rect.height * 1000) / 1000}px`);
  }
  const fallback = (getComputedStyle(svgEl).color || 'rgb(0, 0, 0)').trim();
  const walk = (orig, dst, inheritedColor, inheritedAttrs, isRoot) => {
    // SVG elements inherit `color` from their CSS parent. We only re-query
    // getComputedStyle if the node is actually an element (text nodes inside
    // <text> don't carry style on their own).
    let here = inheritedColor;
    let resolvedAttrs = inheritedAttrs;
    if (orig && orig.nodeType === 1) {
      const cs = getComputedStyle(orig);
      if (cs && cs.color) here = cs.color.trim() || here;
      resolvedAttrs = readPresentation(cs);
    }
    if (dst && dst.nodeType === 1 && dst.getAttribute) {
      const stroke = dst.getAttribute('stroke');
      const fill = dst.getAttribute('fill');
      // A stylesheet rule such as `.spark svg path { fill: #ffd76a }` outranks
      // the element's own `fill="currentColor"` attribute, so use the resolved
      // paint value and fall back to the resolved `color` only when it is empty.
      // `context-fill` / `context-stroke` are deliberately left untouched: their
      // resolved value stays the literal keyword (there is no colour to read),
      // and the browser paints nothing without a context element, so freezing
      // the element's `color` here would invent a paint the page never had.
      if (stroke === 'currentColor') {
        dst.setAttribute('stroke', resolvedAttrs['stroke'] || here);
      }
      if (fill === 'currentColor') {
        dst.setAttribute('fill', resolvedAttrs['fill'] || here);
      }
      // Inline `style="stroke: currentColor"` is uncommon but legal.
      if (dst.style) {
        // Current-state collection already resolved the cascade and removed
        // author stylesheets. Its inline !important markers only protect the
        // inert mirror's layout; the native SVG parser treats them as part of
        // paint values (e.g. "none !important" becomes a black fill). Remove
        // those priorities from the detached export, never the source page.
        if (SNAPSHOT_CURRENT_STATE) {
          for (const name of Array.from(dst.style)) {
            if (dst.style.getPropertyPriority(name)) {
              dst.style.setProperty(name, dst.style.getPropertyValue(name));
            }
          }
        }
        if (dst.style.stroke === 'currentColor') dst.style.stroke = here;
        if (dst.style.fill === 'currentColor') dst.style.fill = here;
        if (dst.style.color === 'currentColor') dst.style.color = here;
      }
      // Freeze any CSS-resolved presentation attribute that the cloned
      // ancestor chain doesn't already supply. This is what carries
      // `<style>.cls path { stroke: ... }` rules into the snapshot.
      for (let i = 0; i < SVG_PRESENTATION_ATTRS.length; i++) {
        const name = SVG_PRESENTATION_ATTRS[i];
        // The root <svg>'s own `opacity` is hoisted onto the wrapper `<div>` (see the
        // strip above), so never freeze it back onto the root. Descendants still freeze
        // their opacity normally — it composites under the wrapper exactly once.
        if (isRoot && name === 'opacity') continue;
        if (dst.hasAttribute(name)) continue;
        const value = resolvedAttrs[name];
        if (!value) continue;
        const inherited = inheritedAttrs[name] || SVG_PRESENTATION_DEFAULTS[name] || '';
        if (value === inherited) continue;
        dst.setAttribute(name, value);
      }
    }
    const origKids = (orig && orig.children) || [];
    const dstKids = (dst && dst.children) || [];
    const n = Math.min(origKids.length, dstKids.length);
    for (let i = 0; i < n; i++) walk(origKids[i], dstKids[i], here, resolvedAttrs, false);
  };
  walk(svgEl, clone, fallback, SVG_PRESENTATION_DEFAULTS, true);
  // outerHTML serialises U+00A0 as the named entity &nbsp;, which the importer's
  // XML parser rejects (XML predefines only &amp; &lt; &gt; &quot; &apos;).
  // Rewrite it to the numeric character reference so the frozen SVG stays valid
  // XML; every other entity the HTML serialiser emits is already XML-legal.
  return clone.outerHTML.replace(/&nbsp;/g, '&#160;');
}

// ===== Multi-line text emission =====

function textFragmentStyle(computed, overrides) {
  return new Proxy(computed, {
    get(target, key) {
      if (key === 'getPropertyValue') {
        return (name) => Object.prototype.hasOwnProperty.call(overrides, name)
          ? overrides[name] : target.getPropertyValue(name);
      }
      const value = target[key];
      return typeof value === 'function' ? value.bind(target) : value;
    },
  });
}

// Resolve layout text offsets back to source UTF-16 offsets. Do not assume that
// layoutText is the DOM text: first-letter removes a prefix, whitespace may be
// collapsed, and text-transform may change the string length (e.g. ß -> SS).
function mapLayoutText(source, layoutText, computed) {
  const mode = computed.getPropertyValue('text-transform').trim();
  const transformed = [];
  const starts = [];
  const ends = [];
  let offset = 0;
  for (const ch of source) {
    const value = mode === 'uppercase' ? ch.toUpperCase()
      : mode === 'lowercase' ? ch.toLowerCase() : ch;
    for (let j = 0; j < value.length; j++) {
      transformed.push(value[j]);
      starts.push(offset);
      ends.push(offset + ch.length);
    }
    offset += ch.length;
  }
  const candidates = [{ text: transformed.join(''), starts, ends }];
  const collapsed = { text: '', starts: [], ends: [] };
  for (let i = 0; i < transformed.length; i++) {
    const ch = transformed[i];
    if (/[ \t\r\n\f]/.test(ch)) {
      if (collapsed.text.endsWith(' ')) collapsed.ends[collapsed.ends.length - 1] = ends[i];
      else {
        collapsed.text += ' ';
        collapsed.starts.push(starts[i]);
        collapsed.ends.push(ends[i]);
      }
    } else {
      collapsed.text += ch;
      collapsed.starts.push(starts[i]);
      collapsed.ends.push(ends[i]);
    }
  }
  candidates.push(collapsed);
  for (const c of candidates) {
    if (!c.text.endsWith(layoutText)) continue;
    const index = c.text.length - layoutText.length;
    return { starts: c.starts.slice(index), ends: c.ends.slice(index),
      prefixEnd: layoutText ? c.starts[index] : source.length };
  }
  return null;
}

function initialLayoutForText(textNode) {
  const layouts = window.__pagxInitialLayouts;
  if (!layouts) return null;
  for (let host = textNode.parentElement; host; host = host.parentElement) {
    const runs = layouts.get(host);
    if (runs) return runs;
  }
  return null;
}

function textLayoutWarning(textNode, reason) {
  const host = textNode.parentElement;
  const message = `html-snapshot: text: <${host.tagName.toLowerCase()}>` +
    (host.id ? `#${host.id}` : '') + ': ' + reason;
  if (!PAINT_CAPTURE.warnings.includes(message)) PAINT_CAPTURE.warnings.push(message);
}

function measuredTextFragments(textNode, computed, axis) {
  const fragments = snapshotTextFragments(textNode, computed);
  if (fragments) return fragments;
  if (initialLayoutForText(textNode)) {
    textLayoutWarning(textNode, 'first-letter source mapping unavailable; using DOM geometry');
  } else if (!window.__pagxTextLayouts) {
    // The standalone bundle cannot read pseudo source ranges. Report an
    // authored first-letter style when it affects the first visible text node.
    for (let host = textNode.parentElement; host; host = host.parentElement) {
      const base = getComputedStyle(host), pseudo = getComputedStyle(host, '::first-letter');
      const differs = ['font-size', 'font-family', 'color', 'float'].some((prop) =>
        base.getPropertyValue(prop) !== pseudo.getPropertyValue(prop));
      if (!differs) continue;
      const walker = document.createTreeWalker(host, NodeFilter.SHOW_TEXT);
      let first;
      while ((first = walker.nextNode()) && !(first.nodeValue || '').trim()) {}
      if (first === textNode) {
        textLayoutWarning(textNode, 'first-letter style requires installed layout metadata');
        break;
      }
    }
  }
  return splitTextNodeIntoLines(textNode, computed.getPropertyValue('white-space'), axis);
}

function snapshotTextFragments(textNode, computed) {
  const entry = window.__pagxTextLayouts && window.__pagxTextLayouts.get(textNode);
  if (!entry || entry.source !== textNode.nodeValue || entry.runs.length > 1) return null;
  const source = textNode.nodeValue || '';
  // Keep the soft-hyphen visibility resolver on the DOM path until the protocol
  // provider also supplies the inserted hyphen's character mapping.
  if (source.includes('\u00ad')) return null;
  const normal = entry.runs[0];
  const mapping = normal ? mapLayoutText(source, normal.text, computed)
    : { starts: [], ends: [], prefixEnd: source.length };
  if (!mapping) return null;
  const out = [];
  const range = document.createRange();
  const add = (start, end, text, style, initial) => {
    if (start >= end || !text) return;
    range.setStart(textNode, start);
    range.setEnd(textNode, end);
    const rect = range.getBoundingClientRect();
    if (rect.width <= 0 || rect.height <= 0) return;
    out.push({ start, end, text, rect, computed: style, initial });
  };
  if (mapping.prefixEnd > 0) {
    const prefix = source.slice(0, mapping.prefixEnd);
    // Collapsed leading whitespace isn't a first-letter fragment.
    if (prefix.trim()) {
      const initials = initialLayoutForText(textNode);
      const initial = initials && initials.find((run) =>
        applyTextTransform(prefix, textFragmentStyle(computed, run.style)) === run.text);
      if (!initial) return null;
      add(0, mapping.prefixEnd, initial.text,
        textFragmentStyle(computed, initial.style), true);
      if (window.__pagxInitialRunsUsed) window.__pagxInitialRunsUsed.add(initial);
    }
  }
  if (normal) {
    // Chromium's text-box offsets are inconsistent for length-changing
    // transforms: starts can be source offsets while lengths are transformed
    // lengths (e.g. ß -> SS). Reject that coordinate space and measure source
    // fragments instead; never duplicate or truncate text based on those boxes.
    const suffix = source.slice(mapping.prefixEnd);
    const simpleOffsets = suffix.length === normal.text.length &&
      normal.boxes.every((box, i) => i === 0 ||
        box.start >= normal.boxes[i - 1].start + normal.boxes[i - 1].length);
    if (!simpleOffsets) {
      const style = textFragmentStyle(computed, normal.style);
      const wm = computed.getPropertyValue('writing-mode');
      const axis = wm === 'vertical-lr' ? 'x-lr' : wm === 'vertical-rl' ? 'x-rl' : 'y';
      for (const line of splitTextNodeIntoLines(textNode,
        computed.getPropertyValue('white-space'), axis)) {
        if (line.end <= mapping.prefixEnd) continue;
        // A first-letter and normal text have different measured block extents.
        // If they cannot be separated safely, use the explicit DOM fallback.
        if (line.start < mapping.prefixEnd && source.slice(line.start, mapping.prefixEnd).trim()) {
          return null;
        }
        out.push({ ...line, text: applyTextTransform(line.text, style), computed: style,
          initial: false });
      }
      return out;
    }
    for (const box of normal.boxes) {
      if (box.length <= 0 || box.start + box.length > mapping.ends.length) return null;
      add(mapping.starts[box.start], mapping.ends[box.start + box.length - 1],
        normal.text.slice(box.start, box.start + box.length),
        textFragmentStyle(computed, normal.style), false);
    }
  }
  return out;
}

// Join connected glyph-run rectangles with the same block-axis edges. A tall
// initial and adjacent lines with tight leading may overlap substantially but
// must remain distinct. Source order need not be monotonic on either axis.
function mergeRectsOnSameLine(rects, blockAxis) {
  if (rects.length <= 1) return rects.slice();
  // blockLo/blockHi read the wrap-axis interval; inlineLo/inlineHi the
  // cross-axis interval that gets unioned.
  const blockLo = (r) => (blockAxis === 'y' ? r.top : r.left);
  const blockHi = (r) => (blockAxis === 'y' ? r.top + r.height : r.left + r.width);
  const inlineLo = (r) => (blockAxis === 'y' ? r.left : r.top);
  const inlineHi = (r) => (blockAxis === 'y' ? r.left + r.width : r.top + r.height);
  const out = [];
  let curBlockLo = blockLo(rects[0]);
  let curBlockHi = blockHi(rects[0]);
  let curInlineLo = inlineLo(rects[0]);
  let curInlineHi = inlineHi(rects[0]);
  const flush = () => {
    if (blockAxis === 'y') {
      out.push({
        left: curInlineLo, top: curBlockLo,
        width: curInlineHi - curInlineLo, height: curBlockHi - curBlockLo,
      });
    } else {
      out.push({
        left: curBlockLo, top: curInlineLo,
        width: curBlockHi - curBlockLo, height: curInlineHi - curInlineLo,
      });
    }
  };
  for (let i = 1; i < rects.length; i++) {
    const r = rects[i];
    // Overlap is insufficient: a drop cap or tight leading can overlap several
    // distinct lines. Require matching block edges AND connected inline ranges.
    // The latter also prevents one-line multicolumn fragments from being joined.
    const overlaps = Math.abs(blockLo(r) - curBlockLo) < 0.5 &&
      Math.abs(blockHi(r) - curBlockHi) < 0.5 &&
      inlineLo(r) <= curInlineHi + 0.5 && inlineHi(r) >= curInlineLo - 0.5;
    if (overlaps) {
      curBlockLo = Math.min(curBlockLo, blockLo(r));
      curBlockHi = Math.max(curBlockHi, blockHi(r));
      curInlineLo = Math.min(curInlineLo, inlineLo(r));
      curInlineHi = Math.max(curInlineHi, inlineHi(r));
    } else {
      flush();
      curBlockLo = blockLo(r);
      curBlockHi = blockHi(r);
      curInlineLo = inlineLo(r);
      curInlineHi = inlineHi(r);
    }
  }
  flush();
  return out;
}

// DOM-only fallback: match source graphemes to measured line/column rectangles.
// `axis` is 'y' for horizontal lines, 'x-rl' / 'x-lr' for vertical columns.
// The single-fragment case is constant-time; fragmented text takes O(n) Range
// measurements. The protocol provider supplies boundaries for the common path.
function splitTextNodeIntoLines(textNode, whiteSpace, axis) {
  const blockAxis = axis || 'y';
  const text = textNode.nodeValue || '';
  if (!text.trim()) return [];
  const preserve = typeof whiteSpace === 'string' && whiteSpace.startsWith('pre');
  // A preserve-mode slice can be bounded by the forced break characters that
  // visually terminate the line above/below it: a trailing run on the line it
  // ends, and (only for the whole text's leading blank lines, which collapse to
  // a single rect) a leading run. Strip both runs of `\r` / `\n` so the emitted
  // (nowrap) span carries no stray hard break; leading/internal spaces — i.e.
  // indentation — stay intact. The line's vertical offset is already encoded in
  // its rect, so dropping the break characters never loses positioning.
  // Collapsing modes fold whitespace as before, except NBSP which carries the
  // source page's no-break glue semantics (see COLLAPSIBLE_WS). The `.trim()`
  // below still drops a leading/trailing NBSP, so only NBSPs inside the text
  // survive.
  const cleanLine = (s) => {
    const stripped = s.replace(/^[\r\n]+/, '').replace(/[\r\n]+$/, '');
    return preserve ? stripped : stripped.replace(COLLAPSIBLE_WS, ' ').trim();
  };
  const range = document.createRange();
  range.selectNodeContents(textNode);
  // Chromium emits a spurious zero-width client rect at a forced `\n` break that
  // shares the SAME visual line (and `top`) as the preceding text. The
  // bisection below treats every rect as a distinct line, so that
  // zero-width rect would split one line's text at an arbitrary character offset
  // (e.g. `Hello\nWorld` → `H` + `ello`). Drop zero-area rects up front: they
  // paint nothing, and a genuinely empty line is discarded later anyway because
  // its sliced text is whitespace-only.
  const rawRects = Array.from(range.getClientRects()).filter(
    (r) => r.width > 0 && r.height > 0,
  );
  // Soft hyphens (U+00AD) are zero-width and invisible EXCEPT where Chromium
  // breaks the line at one, which paints a visible hyphen. A soft hyphen's OWN
  // bounding rect is the ground truth for that decision: width > 0 exactly at a
  // rendered break, 0 everywhere else — independent of how the rects below get
  // grouped into lines. Pre-measure every soft hyphen so each emitted slice can
  // swap a rendered one for '-' and drop the invisible rest, matching the text
  // the browser actually painted. Guarded so the common (no soft hyphen) path
  // pays nothing.
  let softHyphenVisible = null;
  if (text.indexOf('­') !== -1) {
    softHyphenVisible = new Map();
    for (let idx = text.indexOf('­'); idx !== -1; idx = text.indexOf('­', idx + 1)) {
      range.setStart(textNode, idx);
      range.setEnd(textNode, idx + 1);
      const r = range.getBoundingClientRect();
      softHyphenVisible.set(idx, blockAxis === 'y' ? r.width > 0 : r.height > 0);
    }
  }
  // Resolve the [start, end) slice's soft hyphens against the measured map,
  // THEN run the whitespace cleanup. A visible (break) soft hyphen becomes a
  // literal hyphen; every other soft hyphen is dropped. Returns the final
  // line/column text.
  const sliceText = (start, end) => {
    const raw = text.slice(start, end);
    if (!softHyphenVisible) return cleanLine(raw);
    let resolved = '';
    for (let j = 0; j < raw.length; j++) {
      if (raw.charCodeAt(j) === 0x00ad) {
        resolved += softHyphenVisible.get(start + j) ? '-' : '';
      } else {
        resolved += raw[j];
      }
    }
    return cleanLine(resolved);
  };
  // Merge adjacent same-line runs, including a separately painted soft hyphen.
  const lineRects = mergeRectsOnSameLine(rawRects, blockAxis);
  if (lineRects.length === 0) {
    range.detach && range.detach();
    return [];
  }
  if (lineRects.length === 1) {
    const out = [{
      text: sliceText(0, text.length),
      rect: lineRects[0],
      start: 0, end: text.length,
    }];
    range.detach && range.detach();
    return out.filter((b) => b.text);
  }

  // A DOM-only fallback cannot assume Y/X is monotonic in source order: columns
  // reset it, and bidi runs can reverse the inline axis. Match grapheme ranges
  // to their actual fragment rectangles instead. Protocol-backed captures avoid
  // this O(n) measurement by supplying exact layout text-box boundaries.
  const segments = typeof Intl.Segmenter === 'function'
    ? Array.from(new Intl.Segmenter(undefined, { granularity: 'grapheme' }).segment(text))
    : Array.from(text).map((segment) => ({ segment }));
  const out = [];
  let offset = 0;
  let active = null;
  for (const { segment } of segments) {
    const start = offset;
    offset += segment.length;
    range.setStart(textNode, start);
    range.setEnd(textNode, offset);
    const r = range.getBoundingClientRect();
    if (r.width <= 0 || r.height <= 0) {
      if (active) active.end = offset;
      continue;
    }
    const blockStart = blockAxis === 'y' ? r.top : r.left;
    const blockSize = blockAxis === 'y' ? r.height : r.width;
    const mid = blockAxis === 'y' ? r.left + r.width / 2 : r.top + r.height / 2;
    const index = lineRects.findIndex((box) => {
      const lo = blockAxis === 'y' ? box.left : box.top;
      const size = blockAxis === 'y' ? box.width : box.height;
      return Math.abs((blockAxis === 'y' ? box.top : box.left) - blockStart) < 0.5 &&
        Math.abs((blockAxis === 'y' ? box.height : box.width) - blockSize) < 0.5 &&
        mid >= lo - 0.5 && mid <= lo + size + 0.5;
    });
    // A font fallback run can have a different block extent. Preserve that
    // measured rectangle as its own fragment instead of attaching it to a
    // neighboring line merely because they overlap.
    if (!active || index < 0 || active.index !== index) {
      active = { start, end: offset, index, rect: index < 0 ? r : lineRects[index] };
      out.push(active);
    } else {
      active.end = offset;
    }
  }
  return out.map((item) => ({ ...item, text: sliceText(item.start, item.end) }))
    .filter((item) => item.text);
}

// True when `node` is an element that shares its line box with adjacent text —
// i.e. any inline-level display (`inline`, `inline-block`, `inline-flex`, …).
// A block-level sibling starts a new line, so the whitespace at the seam
// collapses to nothing; an inline-level one keeps it as a single visible space.
function isInlineLevelSibling(node) {
  if (!node || node.nodeType !== Node.ELEMENT_NODE) return false;
  const cs = getComputedStyle(node);
  if (!isVisible(cs)) return false;
  return String(cs.display || '').startsWith('inline');
}

// CSS keeps the whitespace at the seam between a text run and an adjacent
// INLINE-LEVEL sibling as one collapsed space — it is only dropped at the
// start/end of a line or against a block boundary. The container path emits
// each direct text node as its own absolutely-positioned span, so `cleanLine`
// (which `.trim()`s every line) would erase that seam space, gluing the run
// against its sibling (`人与自然 · <span>关键知识点</span>` → `人与自然 ·关键知识点`,
// or a `<mark>…</mark> 构成…` body run losing the gap after the highlight).
// Report whether a leading / trailing space must be re-materialised so the
// caller can inject it back. Skipped in `pre*` modes, where `cleanLine` already
// keeps the source spaces verbatim.
function boundarySpacePreservation(textNode, computed) {
  const ws = String(computed.getPropertyValue('white-space') || '').trim().toLowerCase();
  if (ws.startsWith('pre')) return { leading: false, trailing: false };
  const raw = textNode.nodeValue || '';
  return {
    leading: /^\s/.test(raw) && isInlineLevelSibling(textNode.previousSibling),
    trailing: /\s$/.test(raw) && isInlineLevelSibling(textNode.nextSibling),
  };
}

// The seam space is emitted as U+00A0 (NBSP) rather than an ASCII space so it
// survives every downstream whitespace fold: this file's own `cleanLine`/`trim`
// and the C++ importer's fragment collapsing + leading/trailing trim (both of
// which only treat ASCII space/tab/newline as whitespace). It therefore rides
// through shrink-to-fit and flex inference as a real glyph, reproducing the gap.
const BOUNDARY_SPACE = '\u00a0';

// Emit one absolutely-positioned, nowrap <span> per line of `textNode`,
// positioned relative to `parentRect`. Chromium's `Range.getClientRects()`
// reports glyph INK bounds, not line-box bounds — and the two diverge in
// both directions:
//
//   - Latin block text: ink is SHORTER than `line-height` (`getClientRects`
//     gives a 19px rect for `font-size:16; line-height:24`). Expand the
//     span to the full line-height and re-centre it around the original
//     glyph mid-line. Without this, PAGX's text engine — whose
//     baseline/leading model differs from Chromium's by sub-pixel amounts —
//     renders the final line a hair below the span's declared bottom,
//     clipping descenders inside a `line-clamp` wrapper whose height was
//     pinned to exactly N × line-height.
//
//   - CJK italic / synthetic-italic text: ink is TALLER than `line-height`
//     because the font's ascent + descent exceeds the chosen leading
//     (`font-size:72; line-height:82.8` measures as a 104px rect, with the
//     ink extending ~11px above and ~10px below the line-box). Using
//     `rect.top` as the span's top would shift the rendered line-box up by
//     the same ~11px because both Chromium and PAGX anchor the line-box at
//     the span's top edge — making the rendered text bottom drift far
//     enough above the original to misalign every following sibling (e.g.
//     a `mt-24` divider that suddenly sits further from the visible text
//     than the source CSS asked for). Clamp the span back to line-box
//     geometry: width is unchanged (skewed glyphs still need the wider
//     bounding box), but height collapses to line-height and the top
//     shifts down by half the overflow so the line-box centre stays where
//     Chromium painted it. The ink that escapes the wrapper is fine in
//     practice — siblings position themselves against the line-box edge in
//     the source CSS, so matching the line-box position is exactly what
//     preserves the inter-element spacing.
//
// The per-line stride (top-to-top) is line-height in both branches, so
// consecutive spans tile cleanly without overlap.
function emitTextSpans(textNode, parentRect, computed, opts) {
  const languageAttr = buildLanguageAttribute(textNode.parentElement);
  const preserve = boundarySpacePreservation(textNode, computed);
  const wm = String(computed.getPropertyValue('writing-mode') || '').trim().toLowerCase();
  if (wm === 'vertical-rl' || wm === 'vertical-lr') {
    return emitVerticalTextSpans(textNode, parentRect, computed, wm, preserve);
  }
  const ws = computed.getPropertyValue('white-space');
  const lines = measuredTextFragments(textNode, computed, 'y');
  const out = [];
  for (let i = 0; i < lines.length; i++) {
    const line = lines[i];
    const lineComputed = line.computed || computed;
    const lineHeightPx = readNum(lineComputed, 'line-height');
    let lt = line.rect.top;
    let lh = line.rect.height;
    if (lineHeightPx > lh + 0.1) {
      const delta = (lineHeightPx - lh) / 2;
      lt -= delta;
      lh = lineHeightPx;
    } else if (lineHeightPx > 0 && lh > lineHeightPx + 0.1) {
      const delta = (lh - lineHeightPx) / 2;
      lt += delta;
      lh = lineHeightPx;
    }
    const tl = line.rect.left - parentRect.left;
    const tt = lt - parentRect.top;
    const base = buildStyle(tl, tt, line.rect.width, lh, lineComputed, {
      box: false, text: true, suppressAnimation: true, textElement: textNode.parentElement,
    });
    // Force nowrap on every line span so PAGX's text engine never re-breaks.
    let transformed = line.computed ? line.text : applyTextTransform(line.text, lineComputed);
    // Re-materialise the seam whitespace the browser rendered against an
    // inline sibling: leading on the first line, trailing on the last.
    if (line.computed) {
      // Protocol ranges already include rendered seam whitespace. Preserve it
      // through the importer's trimming without adding it for a second time.
      transformed = transformed.replace(/^ +| +$/g, (spaces) => BOUNDARY_SPACE.repeat(spaces.length));
    } else {
      if (i === 0 && preserve.leading) transformed = BOUNDARY_SPACE + transformed;
      if (i === lines.length - 1 && preserve.trailing) transformed += BOUNDARY_SPACE;
    }
    const intrinsicMode = !SNAPSHOT_CURRENT_STATE && opts && opts.intrinsicWidth;
    const intrinsicWidth = intrinsicMode
      ? ` ${INTRINSIC_WIDTH_ATTR}="${intrinsicMode === true ? 'true' : escapeHtml(String(intrinsicMode))}"`
      : '';
    out.push(`<span${intrinsicWidth}${languageAttr} style="${withNowrap(base)}">${escapeHtml(transformed)}</span>`);
  }
  return out;
}

// Emit one absolutely-positioned, nowrap <span> per COLUMN of a vertical
// writing-mode (`vertical-rl` / `vertical-lr`) text node — the column-axis
// mirror of `emitTextSpans`'s line loop. The earlier implementation handed the
// whole fragment to PAGX as one un-split column-shaped span and let
// `TextLayout::layoutColumns` re-break it by column height; but PAGX's vertical
// glyph metrics (rotated Latin advances, `line-height: normal` interpretation)
// diverge from Chromium's by sub-pixel amounts, so a column Chromium fit in one
// pass would spill its last glyph into an extra column under PAGX, shifting the
// whole run sideways. Splitting here — exactly as the horizontal path splits by
// line — pins every column to Chromium's break decisions and forces `nowrap` so
// PAGX never re-breaks, isolating the metric divergence entirely.
//
// `line-height` in a vertical writing mode sets each column's WIDTH (the inline
// cross-size). `getClientRects()` reports the column's ink width, which can be
// narrower; expand each column to the line-height width and re-centre it around
// the measured mid-X so consecutive columns tile on the line-height stride —
// the direct analogue of the horizontal line-height re-centring above.
function emitVerticalTextSpans(textNode, parentRect, computed, wm, preserve) {
  const seam = preserve || { leading: false, trailing: false };
  const axis = wm === 'vertical-lr' ? 'x-lr' : 'x-rl';
  const ws = computed.getPropertyValue('white-space');
  const columns = measuredTextFragments(textNode, computed, axis);
  const languageAttr = buildLanguageAttribute(textNode.parentElement);
  const out = [];
  for (let i = 0; i < columns.length; i++) {
    const col = columns[i];
    const colComputed = col.computed || computed;
    const lineHeightPx = readNum(colComputed, 'line-height');
    let cl = col.rect.left;
    let cw = col.rect.width;
    if (lineHeightPx > cw + 0.1) {
      const delta = (lineHeightPx - cw) / 2;
      cl -= delta;
      cw = lineHeightPx;
    } else if (lineHeightPx > 0 && cw > lineHeightPx + 0.1) {
      const delta = (cw - lineHeightPx) / 2;
      cl += delta;
      cw = lineHeightPx;
    }
    const tl = cl - parentRect.left;
    const tt = col.rect.top - parentRect.top;
    const base = buildStyle(tl, tt, cw, col.rect.height, colComputed, {
      suppressAnimation: true, textElement: textNode.parentElement,
      box: false, text: true,
    });
    let transformed = col.computed ? col.text : applyTextTransform(col.text, colComputed);
    if (col.computed) {
      transformed = transformed.replace(/^ +| +$/g, (spaces) => BOUNDARY_SPACE.repeat(spaces.length));
    } else {
      if (i === 0 && seam.leading) transformed = BOUNDARY_SPACE + transformed;
      if (i === columns.length - 1 && seam.trailing) transformed += BOUNDARY_SPACE;
    }
    out.push(`<span${languageAttr} style="${withNowrap(base)}">${escapeHtml(transformed)}</span>`);
  }
  return out;
}

// ===== Flex container detection =====

// Derives the subset-allowed gap value for a flex container along its main
// axis. CSS 'gap' is a 2-axis property; for `flex-direction: row` we want the
// column-gap (between siblings horizontally), for `column` we want the
// row-gap. Values that can't be parsed back into px are returned as ''.
function flexMainGapPx(computed, direction) {
  const colRaw = computed.getPropertyValue('column-gap');
  const rowRaw = computed.getPropertyValue('row-gap');
  const main = direction === 'column' ? rowRaw : colRaw;
  const v = parseFloat(main);
  if (!isFinite(v) || v <= 0) return '';
  return `${roundPx(v)}px`;
}

// Reads the live flex configuration of `el` and serialises it to a
// subset-shaped CSS string. Only the properties documented in
// spec/html_subset.md §4.1 are emitted — anything outside the allowed value
// set is silently dropped so the importer doesn't have to log warnings for
// normal-default values like `align-items: normal`.
function collectFlexProps(computed, hasMultipleVisibleItems) {
  const direction = computed.getPropertyValue('flex-direction').trim() || 'row';
  const dirOut = direction === 'column' || direction === 'column-reverse' ? 'column' : 'row';

  const align = computed.getPropertyValue('align-items').trim();
  const justify = computed.getPropertyValue('justify-content').trim();

  const pad = readPadding(computed);

  const parts = [];
  parts.push('display: flex');
  parts.push(`flex-direction: ${dirOut}`);
  // A vertical writing mode rotates the flex main axis 90° (CSS resolves
  // `flex-direction` against the inline/block axes, which swap under
  // `vertical-rl/lr`). `writing-mode` is a `scope: text` property, so the
  // generic box walker never emits it onto a flex container — but the PAGX
  // importer needs it on the container to fold that rotation into its
  // geometric LayoutMode (HTMLStyleCascade::parseBoxLayout). Emit it here when
  // the container itself is vertical so `justify-content` lands on the axis the
  // browser used (otherwise a `flex-direction: column` + `vertical-rl` centred
  // column renders flush against an edge instead of centred).
  const wm = normalizeWritingMode(computed.getPropertyValue('writing-mode'));
  if (wm === 'vertical-rl' || wm === 'vertical-lr') {
    parts.push(`writing-mode: ${wm}`);
  }
  if (hasMultipleVisibleItems) {
    const gap = flexMainGapPx(computed, dirOut);
    if (gap) parts.push(`gap: ${gap}`);
  }
  if (pad.top > 0 || pad.right > 0 || pad.bottom > 0 || pad.left > 0) {
    parts.push(`padding: ${paddingShorthand(pad.top, pad.right, pad.bottom, pad.left)}`);
  }
  const alignNorm = ALIGN_ITEMS_ALIAS.get(align) || align;
  if (alignNorm && ALIGN_ITEMS_OK.has(alignNorm) && alignNorm !== 'stretch') {
    // `stretch` is the subset's flex default; emitting it adds noise without
    // changing behaviour (and lets the importer's flex-hint validator focus
    // on declarations that actually shift layout).
    parts.push(`align-items: ${alignNorm}`);
  }
  const justifyNorm = JUSTIFY_CONTENT_ALIAS.get(justify) || justify;
  if (justifyNorm && JUSTIFY_CONTENT_OK.has(justifyNorm) && justifyNorm !== 'flex-start') {
    // Same rationale: `flex-start` is the subset default.
    parts.push(`justify-content: ${justifyNorm}`);
  }
  return parts.join('; ');
}

// Returns true when `el` is a pure-text leaf (no element children, has direct
// text) whose rendered text spans more than one line. Such a leaf cannot be
// emitted as a clean flex item: under absolute positioning it would emit one
// <span> per line, but inside a flex item those abs spans can't anchor to the
// wrapper (the subset has no `position: relative`), so they would escape the
// wrapper. The cleaner alternative — collapsing all lines into a single
// <span> — lets PAGX rewrap on its own metrics, which diverges visibly from
// Chromium's wrap point. Bailing at the *parent* flex level keeps the
// subtree's visual layout intact while only sacrificing flex on this one
// container.
function isMultiLineTextLeafItem(el) {
  let textNode = null;
  for (const c of el.childNodes) {
    if (c.nodeType === Node.ELEMENT_NODE) return false;
    if (c.nodeType === Node.TEXT_NODE && c.nodeValue && c.nodeValue.trim()) {
      if (!textNode) textNode = c;
    }
  }
  if (!textNode) return false;
  const ws = getComputedStyle(el).whiteSpace || '';
  const range = document.createRange();
  range.selectNodeContents(textNode);
  const rects = range.getClientRects();
  range.detach && range.detach();
  if (rects.length <= 1) return false;
  // 'pre*' whitespace modes preserve line breaks regardless of container
  // width so multi-line is intentional, not a wrap; still bail since we
  // can't emit multiple inline lines without abs spans.
  return ws !== '' || rects.length > 1;
}

// Returns the visible children of `el` that would render as flex items, or
// null when the element cannot safely be emitted as a flex container under
// the PAGX subset. Each returned entry is either
//   { kind: 'element', node: HTMLElement, computed: CSSStyleDeclaration }
//     — normal flex item (computed cached so render() can reuse it), or
//   { kind: 'text', node: TextNode, rect: DOMRect }
//     — an anonymous flex item that wraps a bare text-node child (the CSS
//     spec wraps these in an anonymous box; PAGX has no concept of anonymous
//     boxes, so we emit an explicit <span> flex item for the text and use
//     its measured rect for sizing).
// Bail (return null) when:
//   - a visible child is `position: absolute|fixed|sticky` (subset bans
//     abs+flex mixing — the importer downgrades flex to absolute on the
//     parent),
//   - a bare text-node child wraps onto multiple lines (we can't express
//     "this single flex item is multi-line text" with one <span>),
//   - a visible child is `display: contents` (its grandchildren would need
//     to be flattened into the flex flow; deferred to a future iteration),
//   - a visible child is a multi-line pure-text leaf (see comment above).
// An empty result is also rejected (no point declaring flex on a leaf).
function flexItemChildren(el) {
  const out = [];
  for (const c of el.childNodes) {
    if (c.nodeType === Node.TEXT_NODE) {
      if (!c.nodeValue || !c.nodeValue.trim()) continue;
      // Bail unless the text fits on a single line: a multi-line anonymous
      // flex item would need a sized wrapper plus per-line spans, which
      // pushes us back into the absolute world (PAGX flex items can't
      // host absolutely-positioned line spans).
      const range = document.createRange();
      range.selectNodeContents(c);
      const rects = range.getClientRects();
      range.detach && range.detach();
      if (rects.length !== 1) return null;
      const r = rects[0];
      if (r.width <= 0 || r.height <= 0) continue;
      out.push({ kind: 'text', node: c, rect: r });
      continue;
    }
    if (c.nodeType !== Node.ELEMENT_NODE) continue;
    const tag = c.tagName.toLowerCase();
    if (DROP_TAGS.has(tag)) continue;
    const cs = getComputedStyle(c);
    if (!isVisible(cs, c)) continue;
    if (cs.display === 'contents') return null;
    const pos = cs.position;
    if (pos === 'absolute' || pos === 'fixed' || pos === 'sticky') return null;
    if (isMultiLineTextLeafItem(c)) return null;
    // Stash the computed style and rect alongside the node so render() and
    // isFlexLayoutFaithful() can reuse them instead of asking the engine
    // again. The rect is captured in the same layout-pristine state as the
    // text-kind branch above, so callers see consistent measurements
    // regardless of which kind they're processing.
    out.push({ kind: 'element', node: c, computed: cs, rect: c.getBoundingClientRect() });
  }
  return out.length ? out : null;
}

// Verify that re-stacking `children` with the declared `gap` along the main
// axis would land them where the browser actually painted them. If not, the
// live layout depends on something we drop on import — typically per-child
// `margin` (subset has no margin model), `flex` shorthand growing/shrinking,
// or a residual offset from a positioned ancestor — and emitting flex would
// shift the children visibly. Bailing here keeps the absolute positioning
// (which preserves the exact pixels) at the cost of one fewer flex container.
//
// Tolerance is tight (1.5px) to catch real margin/shrink mismatches but
// loose enough to absorb sub-pixel rounding from `getBoundingClientRect`.
function isFlexLayoutFaithful(children, computed) {
  if (children.length < 2) return true;
  const direction = computed.getPropertyValue('flex-direction').trim() || 'row';
  const isRow = !direction.startsWith('column');
  const justify = computed.getPropertyValue('justify-content').trim();
  // space-between / space-around / space-evenly distribute leftover space
  // between items, so the per-pair gap is whatever the engine computes — not
  // the declared `gap`. Trust those layouts on faith: the visible cluster
  // structure is what flex preserves.
  if (justify === 'space-between' || justify === 'space-around' || justify === 'space-evenly') {
    return true;
  }
  const gapRaw = isRow
    ? computed.getPropertyValue('column-gap')
    : computed.getPropertyValue('row-gap');
  const declaredGap = parseFloat(gapRaw) || 0;
  // Both kinds carry a cached rect (text from getClientRects, element from
  // getBoundingClientRect inside flexItemChildren). Reusing the cache avoids
  // a second forced layout flush per element child — for a typical 8-item
  // flex row that's 8 saved sync-layout traversals.
  const TOLERANCE = 1.5;
  for (let i = 0; i + 1 < children.length; i++) {
    const a = children[i].rect;
    const b = children[i + 1].rect;
    const measuredGap = isRow ? (b.left - a.right) : (b.top - a.bottom);
    if (Math.abs(measuredGap - declaredGap) > TOLERANCE) return false;
  }
  return true;
}

// PAGX models a grown flex item as a pure zero-basis share of the remaining
// main-axis space. CSS flex layout is richer: padding and borders impose a
// non-zero floor even with `flex-basis: 0%`, min-size / intrinsic constraints
// can freeze an item, a non-zero flex-basis participates in the free-space
// calculation, and grow sums below one intentionally leave space unused.
// Forwarding only the numeric grow in any of those cases changes the sizes of
// the whole row (or column).
//
// Compare Chromium's measured margin-box sizes with the sizes PAGX would
// assign after the snapshot's other emitted declarations are applied. If any
// grow item differs materially, all forwardable grow siblings are pinned to
// their measured main-axis sizes. Pinning the group is important: making one
// former grow item fixed changes the remaining space seen by every sibling.
function shouldPinFlexGrowItems(containerRect, computed, children, mainAxis) {
  if (!containerRect || !children || children.length === 0) return false;
  const isRow = mainAxis === 'row';
  if (!isRow && mainAxis !== 'column') return false;

  const pad = readPadding(computed);
  const borderStart = borderWidthOf(computed, isRow ? 'left' : 'top');
  const borderEnd = borderWidthOf(computed, isRow ? 'right' : 'bottom');
  const paddingMain = isRow ? pad.left + pad.right : pad.top + pad.bottom;
  const rectMain = isRow ? containerRect.width : containerRect.height;
  const availableMain = Math.max(0, rectMain - paddingMain - borderStart - borderEnd);
  const gapRaw = isRow
    ? computed.getPropertyValue('column-gap')
    : computed.getPropertyValue('row-gap');
  const gap = Math.max(0, parseFloat(gapRaw) || 0);
  const totalGap = gap * Math.max(0, children.length - 1);

  const growItems = [];
  let fixedMain = 0;
  let totalGrow = 0;
  for (const child of children) {
    const rect = child && child.rect;
    if (!rect) continue;
    const childMain = isRow ? rect.width : rect.height;
    let marginMain = 0;
    if (child.kind === 'element' && child.computed) {
      const margin = readMargin(child.computed);
      marginMain = isRow ? margin.left + margin.right : margin.top + margin.bottom;
    }
    const measuredOuterMain = childMain + marginMain;
    if (child.kind === 'element' && child.computed &&
        canForwardFlexGrow(child.computed, mainAxis)) {
      const grow = readNum(child.computed, 'flex-grow');
      growItems.push({ grow, measuredOuterMain });
      totalGrow += grow;
    } else {
      fixedMain += measuredOuterMain;
    }
  }
  if (growItems.length === 0 || !(totalGrow > 0)) return false;

  const flexSpace = availableMain - fixedMain - totalGap;
  if (!(flexSpace > 0)) return growItems.some((item) => item.measuredOuterMain > 1.5);

  // Layer::layoutChildren rounds each allocated flex size to integral pixels
  // with carry. Comparing against the unrounded share with 1.5 px tolerance
  // accepts that harmless rounding while still catching real basis/clamp
  // differences (typically tens or hundreds of pixels).
  const TOLERANCE = 1.5;
  for (const item of growItems) {
    const pagxMain = flexSpace * item.grow / totalGrow;
    if (Math.abs(item.measuredOuterMain - pagxMain) > TOLERANCE) return true;
  }
  return false;
}

// The single cross-axis alignment a flex container will serialise to — the
// value collectFlexProps() would emit (or the subset default `stretch` when
// the source keyword is `stretch` / `baseline` / any value outside the
// subset). PAGX's container layout has no per-child `align-self`, so this one
// keyword is all that survives; `isFlexCrossAxisFaithful` checks it actually
// reproduces every child's painted cross-axis position.
function effectiveFlexAlignItems(computed) {
  const align = computed.getPropertyValue('align-items').trim();
  const alignNorm = ALIGN_ITEMS_ALIAS.get(align) || align;
  if (alignNorm && ALIGN_ITEMS_OK.has(alignNorm) && alignNorm !== 'stretch') {
    return alignNorm;
  }
  return 'stretch';
}

// Cross-axis margins of a flex item on the container's cross axis. Element
// items forward their margins verbatim via buildStyle(); anonymous text items
// carry none, so the faithfulness check must add these back before comparing
// the child's painted cross-axis position to the alignment prediction.
function flexItemCrossMargins(child, isRow) {
  if (child.kind !== 'element') return { low: 0, high: 0 };
  const m = readMargin(child.computed);
  return isRow ? { low: m.top, high: m.bottom } : { low: m.left, high: m.right };
}

// Verify that re-aligning `children` with the container's single serialised
// `align-items` (see effectiveFlexAlignItems) would land them on the cross
// axis where the browser actually painted them. PAGX has no per-child
// `align-self`, so a container whose children were individually shifted with
// `align-self` (or aligned by text baseline, etc.) cannot be reproduced as a
// flat flex container — emitting one would collapse every child onto the same
// cross-axis edge. Bailing here keeps the exact painted pixels via absolute
// positioning at the cost of one fewer flex container.
//
// Tolerance matches isFlexLayoutFaithful (1.5px) so sub-pixel rounding from
// getBoundingClientRect is absorbed while a real align-self shift is caught.
function isFlexCrossAxisFaithful(el, computed, children) {
  const direction = computed.getPropertyValue('flex-direction').trim() || 'row';
  const isRow = !direction.startsWith('column');
  const rect = el.getBoundingClientRect();
  const pad = readPadding(computed);
  let contentLow;
  let contentHigh;
  if (isRow) {
    contentLow = rect.top + borderWidthOf(computed, 'top') + pad.top;
    contentHigh = rect.bottom - borderWidthOf(computed, 'bottom') - pad.bottom;
  } else {
    contentLow = rect.left + borderWidthOf(computed, 'left') + pad.left;
    contentHigh = rect.right - borderWidthOf(computed, 'right') - pad.right;
  }
  const effective = effectiveFlexAlignItems(computed);
  const TOLERANCE = 1.5;
  for (const child of children) {
    const r = child.rect;
    if (!r) continue;
    const lo = isRow ? r.top : r.left;
    const hi = isRow ? r.bottom : r.right;
    const m = flexItemCrossMargins(child, isRow);
    let delta;
    if (effective === 'flex-end') {
      delta = hi - (contentHigh - m.high);
    } else if (effective === 'center') {
      delta = (lo + hi) / 2 - (contentLow + m.low + contentHigh - m.high) / 2;
    } else {
      // flex-start and stretch both anchor the child to the cross-start edge
      // (stretch additionally grows children without an explicit cross size,
      // which keeps the start edge unchanged).
      delta = lo - (contentLow + m.low);
    }
    if (Math.abs(delta) > TOLERANCE) return false;
  }
  return true;
}

// Returns a curated list of flex children when `el`'s computed style declares
// a subset-friendly flex configuration AND its border/wrapping/child shape
// don't require absolute positioning. `null` means "render as absolute".
function classifyFlexContainer(el, computed) {
  // Keep layout and painting separate when positioned/context descendants must participate
  // outside an item. The paint compiler can retain ordinary flex subtrees intact.
  if (paintNeedsSeparateChildren(el)) return null;
  const display = computed.display;
  if (display !== 'flex' && display !== 'inline-flex') return null;
  const wrap = computed.getPropertyValue('flex-wrap').trim();
  if (wrap && wrap !== 'nowrap') return null;
  const rect = el.getBoundingClientRect();
  if (!nonZero(rect)) return null;
  // Asymmetric borders are baked into per-side overlay rectangles by
  // borderOverlayHTML(). Those rectangles use `position: absolute` and would
  // not anchor correctly inside a non-positioned flex parent, so bail.
  if (!isUniformBorder(computed) && hasAnyBorder(computed)) return null;
  const children = flexItemChildren(el);
  if (!children) return null;
  if (!isFlexLayoutFaithful(children, computed)) return null;
  // Per-child `align-self` (or baseline alignment) can't be expressed with the
  // single `align-items` PAGX supports; keep such containers absolute so the
  // painted cross-axis positions survive.
  if (!isFlexCrossAxisFaithful(el, computed, children)) return null;
  return children;
}

// ===== Render functions =====

// SVG icon: emit a wrapper carrying only `color` (so currentColor strokes/
// fills resolve correctly) plus the frozen SVG markup.
//
// The wrapper has explicit width/height pinned to the SVG's measured rect
// and `overflow: hidden`. Without further styling the inner <svg> renders as
// an inline replaced element on a line box whose height is the inherited
// `line-height` (e.g. 21px for `text-[14px]` ancestors). When line-height
// exceeds the wrapper height (typical for 12px status-bar glyphs in a 14px
// text context) the SVG anchors to the line's baseline rather than the
// wrapper rect, which shifts it down and clips the bottom (visible as the
// signal/wifi/battery icons sliding off the 9:41 baseline). Promote the
// wrapper to a centring flex box so the SVG sits at the rect's centre
// regardless of the inherited inline metrics; when the SVG's measured rect
// matches the wrapper rect (the common case) this is a no-op visually, and
// when the SVG is letterboxed inside its wrapper (e.g. an icon shrunk by a
// `max-w-*` ancestor) the centring matches the original layout better than
// the default top-left baseline placement.
function renderSvg(el, parentRect, rect, left, top, computed, opts) {
  const wrapper = buildStyle(left, top, rect.width, rect.height, computed, {
    box: true, colorOnly: true, ...opts,
  });
  const innerLayout = 'display: flex; align-items: center; justify-content: center';
  const composed = joinStyles(wrapper, innerLayout);
  return `<div style="${composed}">${freezeSvg(el, rect)}</div>`;
}

// Element tagged by the `inline-icon-fonts` pre-pass (lib/icon-font.js):
// the live page's `::before` icon-font glyph has been replaced with an
// inline `<svg>` carrying the glyph's vector path. The SVG XML is held in
// `window.__pagxIconSvgs` keyed by the host's `data-snapshot-icon-svg-id`
// (stored separately so the actual XML — quotes, angle brackets, future
// metadata — never round-trips through an HTML attribute value); here we
// wrap it in the usual `colorOnly` flex centring box (so the host's
// inherited `color` flows through `currentColor` fills) and pin its width
// / height to a `font-size` square inside the host's measured rect.
//
// Why `font-size`-sized SVG instead of `rect`-sized? Icon webfonts paint
// each glyph as a `font-size × font-size` em-square box, so an icon set
// via `text-[32px]` always renders the glyph at 32×32. The host's actual
// bounding rect can be larger than that — e.g. `<i class="block">` makes
// the host span its parent's full width (330 px in a Tailwind column), or
// a `line-height: 1.5` inflates the height — and stretching the SVG to
// the rect would distort the icon (a flat 330×32 pen-nib instead of a
// 32×32 one positioned at the left edge). Using the font-size square
// preserves the original glyph aspect ratio; the surrounding wrapper
// still matches the host's rect so siblings positioned alongside the
// icon stay correctly anchored.
//
// Anchoring inside the wrapper mirrors the legacy pseudo-text path: the
// host's `text-align` (typically `left` for an `<i>` block) drives
// `justify-content` so an icon in a left-aligned column lands flush with
// its column edge, while a `text-align: center` host (toolbar buttons,
// centred grid icons) keeps the icon centred. `align-items: center`
// vertically centres the glyph in any line-height-induced extra space.
//
// `<i>` / `<span>` icon-font hosts often have explicit `font-size` /
// `line-height` declarations meant to size the glyph. STYLE_SCHEMA's
// `colorOnly` filter already drops `font-size` / `line-height` from the
// wrapper output (they belong to the `text` scope, which we don't enable
// here), so the SVG's pinned pixel dimensions are the sole source of
// truth for the on-screen icon size.
function renderInlineIconSvg(el, parentRect, rect, left, top, computed, opts) {
  const id = el.getAttribute('data-snapshot-icon-svg-id') || '';
  const dict = (typeof window !== 'undefined' && window.__pagxIconSvgs) || null;
  const raw = (id && dict) ? (dict[id] || '') : '';
  if (!raw) return '';
  // The icon's natural rendered size: a `font-size × font-size` square.
  // Clamp to the wrapper's rect so that hosts with sub-font-size boxes
  // (rare: an icon clipped by a parent's `overflow: hidden` plus an
  // explicit `width`/`height` smaller than `font-size`) still fit
  // visibly inside the wrapper. `parseFloat` of the computed `font-size`
  // returns the resolved pixel value regardless of the source unit.
  const fontSize = readNum(computed, 'font-size');
  let iconW = rect.width;
  let iconH = rect.height;
  if (fontSize > 0) {
    iconW = Math.min(rect.width, fontSize);
    iconH = Math.min(rect.height, fontSize);
  }
  // Map host `text-align` to flex `justify-content` so the icon sits
  // where the original glyph rendered. `start`/`left` collapse to
  // `flex-start` (default), `end`/`right` to `flex-end`, `center` to
  // `center`. Other values (`justify`) fall back to flex-start because
  // they have no analogue for a single child.
  let justify = 'flex-start';
  const textAlign = (computed.getPropertyValue('text-align') || 'left').trim().toLowerCase();
  if (textAlign === 'center') justify = 'center';
  else if (textAlign === 'right' || textAlign === 'end') justify = 'flex-end';
  const wrapperStyle = buildStyle(left, top, rect.width, rect.height, computed, {
    box: true, colorOnly: true, ...opts,
  });
  const innerLayout = `display: flex; align-items: center; justify-content: ${justify}`;
  const composed = joinStyles(wrapperStyle, innerLayout);
  // Pin width / height onto the inner <svg>. The pre-pass emits a
  // viewBox-only SVG so the size is decided here against the live
  // measurement; strip any author-emitted dimensions before re-injecting
  // ours so the values stay coherent.
  const w = roundPx(iconW);
  const h = roundPx(iconH);
  const sized = raw.replace(/^<svg([^>]*)>/i, (_, attrs) => {
    const stripped = attrs
      .replace(/\s+width="[^"]*"/i, '')
      .replace(/\s+height="[^"]*"/i, '');
    return `<svg${stripped} width="${w}" height="${h}">`;
  });
  return `<div style="${composed}">${sized}</div>`;
}

// Common wrapper used by every "replaced element" branch (`<img>`,
// `<canvas>`, form-input synthetics): outer `<div>` carrying the box
// style + asymmetric border overlays, inner replaced content, and an
// optional extra style block (e.g. flex-centring rules) joined onto the
// outer wrapper. Centralised so the three callers stay in lockstep on
// border/overlay rendering — adding shadow/outline support, for instance,
// only needs touching this helper.
function renderBoxedReplaced(rect, left, top, computed, opts, inner, extraBoxStyle) {
  const boxStyle = buildStyle(left, top, rect.width, rect.height, computed, {
    box: true, ...opts,
  });
  const overlays = borderOverlayHTML(computed, rect.width, rect.height).join('');
  const composed = extraBoxStyle ? joinStyles(boxStyle, extraBoxStyle) : boxStyle;
  return `<div style="${composed}">${inner}${overlays}</div>`;
}

// Forward an element's author `data-*` attributes onto the emitted markup so the
// PAGX importer can surface them as layer customData (its `applyLayerName`
// copies every `data-*` attribute into the layer's `customData`). Returns a string
// like ` data-id="hero" data-role="cover"` (leading space, ready to splice into a
// tag) or an empty string. The snapshot pipeline's own bookkeeping attributes
// (`data-snapshot-*` for inlined image sources / icon-svg ids / materialised-pseudo
// markers, `data-pagx-*` for importer diagnostics) are internal plumbing and must
// not leak into the output as user data.
function forwardDataAttrs(el) {
  if (!el || typeof el.getAttributeNames !== 'function') return '';
  let out = '';
  for (const name of el.getAttributeNames()) {
    if (name.indexOf('data-') !== 0) continue;
    if (name.indexOf('data-snapshot-') === 0 || name.indexOf('data-pagx-') === 0) continue;
    out += ` ${name}="${escapeHtml(el.getAttribute(name) || '')}"`;
  }
  return out;
}

// <img>: wrapper + nested <img> sized to fill it. Asymmetric borders are
// baked into overlay rectangles painted on top.
function renderImg(el, parentRect, rect, left, top, computed, opts) {
  const source = imgSrc(el);
  const src = SNAPSHOT_REFERENCE(source);
  const alt = escapeHtml(imgAlt(el));
  const svg = isSvgSource(source);
  const imgStyle = replacedImageStyle(rect, computed, opts, svg);
  const dataAttrs = forwardDataAttrs(el);
  const natural = el.naturalWidth > 0 && el.naturalHeight > 0
    ? ` data-pagx-image-width="${el.naturalWidth}" data-pagx-image-height="${el.naturalHeight}"` : '';
  const pixels = Number(el.getAttribute('data-snapshot-image-pixel-width'));
  // A single width candidate preserves density in the browser preview as well as in PAGX.
  // An x candidate would implicitly add src as 1x and select the wrong image at DPR 1.
  const density = natural && pixels > 0 && pixels !== el.naturalWidth
    ? ` srcset="${escapeHtml(src.replace(/\s/g, c => encodeURIComponent(c)))} ${pixels}w" sizes="${el.naturalWidth}px"` : '';
  const inner = `<img src="${escapeHtml(src)}" alt="${alt}"${dataAttrs}${natural}${density} style="${imgStyle}"/>`;
  return renderBoxedReplaced(rect, left, top, computed, opts, inner);
}

// <canvas>: PAGX has no canvas / scripted-graphics primitive, but the live
// bitmap that the page already painted is a perfectly good static texture.
// `inlineCanvases` (the pre-snapshot pass) walks every <canvas> and stashes
// `canvas.toDataURL('image/png')` on the element as `data-snapshot-canvas-
// src`; here we emit it as an <img> with the same outer wrapper / overlay
// geometry as a real <img>. Charts produced by ECharts, Chart.js, D3 +
// Canvas, etc. round-trip through this path without their JS runtime ever
// touching PAGX's renderer.
function renderCanvas(el, parentRect, rect, left, top, computed, opts) {
  const src = SNAPSHOT_REFERENCE(el.getAttribute('data-snapshot-canvas-src') || '');
  const imgStyle = replacedImageStyle(rect, computed, opts, false);
  const inner = `<img src="${escapeHtml(src)}" alt="" data-pagx-image-width="${el.width}" ` +
    `data-pagx-image-height="${el.height}" style="${imgStyle}"/>`;
  return renderBoxedReplaced(rect, left, top, computed, opts, inner);
}

// <input> / <textarea> / <select>: outer box for bg/border/radius + inner
// span sitting inside the padding box. `<input>` paints its background
// across the full element rect, but the actual text sits inside the padding
// box; emitting them as one rect would smear text over absolute siblings
// (e.g. the search icon at `left: 16px` inside the same wrapper).
//
// UA layout supplies the painted text, font and line bounds, including
// placeholders, masking and scrolling. Preserve its line breaks as individual
// spans and clip them to the control's content area. Browser-only callers
// without a provider get a diagnosed CSS fallback: single-line values are
// centered, whereas textarea content starts at its top padding.
function renderTextInput(el, parentRect, rect, left, top, computed, opts) {
  const layout = window.__pagxControlTexts && window.__pagxControlTexts.get(el);
  if (layout) {
    const pad = readPadding(computed);
    const bl = borderWidthOf(computed, 'left'), bt = borderWidthOf(computed, 'top');
    const width = Math.max(0, rect.width - bl - borderWidthOf(computed, 'right') - pad.left - pad.right);
    const height = Math.max(0, rect.height - bt - borderWidthOf(computed, 'bottom') - pad.top - pad.bottom);
    const spans = layout.fragments.map(fragment => {
      const cs = textFragmentStyle(computed, {
        ...fragment.style, 'white-space': 'pre', 'text-transform': 'none',
      });
      let y = fragment.y - bt - pad.top;
      let h = fragment.height;
      const lineHeight = readNum(cs, 'line-height');
      if (lineHeight > 0) { y -= (lineHeight - h) / 2; h = lineHeight; }
      const style = buildStyle(fragment.x - bl - pad.left, y, fragment.width, h, cs, {
        text: true, box: false, textElement: el, suppressAnimation: true,
      });
      const text = fragment.text.replace(/^ +| +$| {2,}/g, spaces => BOUNDARY_SPACE.repeat(spaces.length));
      return `<span style="${style}">${escapeHtml(text)}</span>`;
    }).join('');
    const clip = `position: absolute; left: ${px(pad.left)}; top: ${px(pad.top)}; ` +
      `width: ${px(width)}; height: ${px(height)}; overflow: hidden`;
    return renderBoxedReplaced(rect, left, top, computed, opts, `<div style="${clip}">${spans}</div>`);
  }
  const text = syntheticText(el);
  const pad = readPadding(computed);
  const placeholderColor = (!el.value && el.getAttribute('placeholder'))
    ? getComputedStyle(el, '::placeholder').getPropertyValue('color').trim()
    : '';
  const padShort = paddingShorthand(pad.top, pad.right, pad.bottom, pad.left);
  const textStyle = buildStyle(0, 0, 0, 0, computed, {
    box: false, text: true, positioned: false,
    textElement: el, suppressAnimation: true, textColorOverride: placeholderColor || undefined,
  });
  const multiline = el.tagName.toLowerCase() === 'textarea';
  PAINT_CAPTURE.warnings.push('html-snapshot: control text layout unavailable; using CSS text fallback');
  const finalTextStyle = multiline
    ? joinStyles(textStyle, 'white-space: pre-wrap; width: 100%; height: 100%; overflow: hidden')
    : withNowrap(textStyle);
  const innerLayout = (multiline ? 'display: block' : 'display: flex; align-items: center') +
    '; overflow: hidden' + (padShort === '0px' ? '' : `; padding: ${padShort}`);
  const inner = `<span${buildLanguageAttribute(el)} style="${finalTextStyle}">${escapeHtml(applyTextTransform(text, computed))}</span>`;
  return renderBoxedReplaced(rect, left, top, computed, opts, inner, innerLayout);
}

// True when an element child of a flex container can be safely rendered as a
// bare <span> flex item rather than wrapped in a sized <div>. Bare emission
// lets PAGX measure the text's natural width with its own font metrics, so a
// font-fallback-driven width divergence between Chromium (which produced the
// snapshot's measured wrapper rect) and PAGX (which renders the result)
// cannot bleed past the wrapper edge into the gap with the next flex
// sibling — the bug the wrapped form had on tight-fitting price labels like
// "¥4799" inside a 16 px bold Times row, where the Chromium-measured 40 px
// wrapper had no headroom for PAGX's wider rendering and the strikethrough
// ¥5299 sibling visibly overlapped.
//
// Eligibility is conservative: only inline-by-default tags (their CSS box
// has no independent size, so PAGX recovering content-driven sizing matches
// what the source HTML asked for) with no box visuals, padding,
// border-radius, text-clipped background, or inline transform. Anything
// else keeps the wrapped form so the authored layout semantics (button
// padding, inline-flex cluster shape, rounded badge, …) survive the trip
// to PAGX intact.
//
// `computed.display` cannot be consulted directly: CSS Flexbox blockifies
// every flex item, so a `<span>` flex item reports `display: block` even
// though the source CSS leaves it inline. Falling back to the tag list
// captures the same intent (no author-defined size) without false negatives.
// An inline-style `display: block` / `flex` / `grid` override on the host
// is rejected via `el.style.display` so an author who deliberately turned
// the span into a sized box keeps the wrapper.
//
// Author-defined sizing also disqualifies the bare emission. CSS normally
// ignores `width`/`min-width`/`max-width`/`flex-basis` on inline boxes, but
// flex blockifies the item so those declarations *do* take effect on a span
// flex item — and `getComputedStyle(...).width` on a flex item returns the
// resolved used value (e.g. `70px`), not the specified `auto`, so we can't
// detect author intent from the property string alone. Instead we compare
// the element's host rect against the text content's natural rect: when the
// host is materially wider than its glyphs, the extra space came from a
// declared `width` / `min-width` / `flex-basis` and bare emission would
// collapse the column. The classic case is a fixed-width gutter label like
// `.demo-row .label { width: 70px }` next to `.demo-row .controls`: the
// label visually occupies 70 px in Chromium, but stripping the width to a
// bare <span> collapses it to its content width (~18 px for "iOS"), which
// drags every following sibling 50 px to the left.
function isPureInlineTextLeaf(el, computed) {
  if (!el || !el.tagName) return false;
  if (!INLINE_BY_DEFAULT_TAGS.has(el.tagName.toLowerCase())) return false;
  const inlineDisplay = (el.style && el.style.display ? el.style.display : '').trim().toLowerCase();
  if (inlineDisplay && inlineDisplay !== 'inline') return false;
  if (hasBoxVisualsForInline(computed)) return false;
  const pad = readPadding(computed);
  if (pad.top || pad.right || pad.bottom || pad.left) return false;
  const br = (computed.getPropertyValue('border-radius') || '').trim();
  if (br && br !== '0px' && br !== '0px 0px 0px 0px' && br !== '0') return false;
  const bgClip = (computed.getPropertyValue('background-clip') || '').trim().toLowerCase();
  if (bgClip === 'text') return false;
  if (readInlineTransform(el)) return false;
  if (hasAuthorDefinedFlexSize(el)) return false;
  return true;
}

// True when the element's host rect is materially larger than the glyph rect
// of its text content — meaning a `width` / `min-width` / `flex-basis`
// declaration is reserving extra space that the bare-content rendering would
// not reproduce.
//
// Why measure rather than read `getComputedStyle(...).width`: when the
// element is a flex item, Chromium blockifies the box and `width` resolves
// to the used value (e.g. `70px`) regardless of whether the author wrote
// `auto`, `70px`, or `min-content`. Comparing the bounding rect against the
// inner text rect cuts through the blockification and tells us whether the
// author actually expanded the column.
//
// Cross-axis dimensions (height) are intentionally ignored — line-box height
// always matches `font-size`/`line-height` for single-line text, so a
// height comparison would be noise. Only the main-axis (width) divergence
// indicates an author-reserved gutter.
function hasAuthorDefinedFlexSize(el) {
  if (!el || !el.getBoundingClientRect) return false;
  const hostRect = el.getBoundingClientRect();
  if (!hostRect || hostRect.width <= 0) return false;
  const textNode = firstTextNodeChild(el);
  if (!textNode) return false;
  const range = document.createRange();
  range.selectNodeContents(textNode);
  const textRect = range.getBoundingClientRect();
  if (range.detach) range.detach();
  if (!textRect) return false;
  // 1 px slack absorbs subpixel rounding (Chromium reports rect widths to
  // 0.01 px and the `.label` host typically measures 70 px against an 18.5 px
  // text rect, so any author-defined width shows up as a >1 px gap).
  return hostRect.width - textRect.width > 1;
}

// Inner-layout declaration to apply on a text-leaf wrapper that's emitted as
// a flex item. The outer flexItem branch in renderTextLeaf cannot anchor an
// absolutely-positioned line span (the wrapper itself is no longer
// absolutely positioned), so the text becomes an inline <span> child of the
// wrapper. Without help that span hugs the wrapper's top-left corner and
// loses whatever flex centring / padding the source declared. We re-emit the
// source layout here so the wrapper behaves like the original box:
//   - flex / inline-flex sources forward their full subset-shaped flex
//     configuration (direction, padding, align-items, justify-content) so
//     PAGX treats the inner span as a flex item and recentres it,
//   - non-flex sources whose vertical padding is symmetric (the typical
//     case for buttons / badges / pill labels / count text — `px-N` with
//     no `py`, or no padding at all) emit `display: flex; align-items:
//     center` plus the source padding. This re-creates the implicit
//     vertical centring that the user-agent applies to `<button>` form
//     controls (and that line-height centring delivers for inline text
//     inside a box whose height equals the line height) under PAGX's text
//     engine, which otherwise lays the inner <span> flush against the top
//     of the wrapper. `justify-content` is derived from `text-align` so
//     centred labels (the default for `<button>`) stay centred and
//     end/right-aligned labels stay aligned.
//   - non-flex sources with asymmetric vertical padding fall back to
//     padding-only so the source's deliberately off-centre text isn't
//     re-centred (PAGX's flex centring would override the asymmetry).
function textLeafInnerLayout(computed) {
  const display = computed.display;
  if (display === 'flex' || display === 'inline-flex') {
    return collectFlexProps(computed, false);
  }
  const pad = readPadding(computed);
  const hasPad = pad.top > 0 || pad.right > 0 || pad.bottom > 0 || pad.left > 0;
  const symmetricVPad = Math.abs(pad.top - pad.bottom) < 0.5;
  if (symmetricVPad) {
    const parts = ['display: flex', 'align-items: center'];
    const textAlign = (computed.getPropertyValue('text-align') || '').trim();
    if (textAlign === 'center') {
      parts.push('justify-content: center');
    } else if (textAlign === 'right' || textAlign === 'end') {
      parts.push('justify-content: flex-end');
    }
    if (hasPad) {
      parts.push(`padding: ${paddingShorthand(pad.top, pad.right, pad.bottom, pad.left)}`);
    }
    return parts.join('; ');
  }
  if (hasPad) {
    return `padding: ${paddingShorthand(pad.top, pad.right, pad.bottom, pad.left)}`;
  }
  return '';
}

// Tags the PAGX importer accepts as inline runs inside a text leaf
// (see `IsInlineRunTag` in `src/pagx/html/importer/HTMLDetail.h`). Limiting
// the snapshot-side eligibility check to the same set keeps the inline
// reconstruction reversible by the importer: anything emitted here lands
// in `collectTextFragments` and gets merged into a single TextBox with one
// `<Text>` run per style change.
const INLINE_RUN_TAGS = new Set(['span', 'a']);

const INLINE_BY_DEFAULT_TAGS = new Set([
  'span', 'a', 'b', 'i', 'em', 'strong', 'small', 'big', 'sub', 'sup',
  'mark', 'time', 'abbr', 'cite', 'code', 'kbd', 'samp', 'var', 'q', 's',
  'u', 'del', 'ins', 'dfn', 'bdo', 'bdi', 'wbr', 'ruby', 'rt', 'rp',
]);

// True when `cs` declares any property that paints outside the element's
// text — background, border, shadow, outline, filter, clip. Inline-text-leaf
// reconstruction rejects child elements that carry box visuals because
// PAGX has no per-inline-run box-paint model: the visuals would be
// silently dropped when the run is merged into a `<Text>` element.
//
// Opacity is intentionally NOT rejected: an inline run's opacity has no
// observable effect outside its own text glyphs (the inline box paints no
// background once we've ruled out the rest), so it can be folded into the
// run's text colour alpha during emission — see `multiplyColorAlpha`.
function hasBoxVisualsForInline(cs) {
  const bg = cs.getPropertyValue('background-color').trim();
  if (bg && bg !== 'rgba(0, 0, 0, 0)' && bg !== 'transparent') return true;
  const bgImg = cs.getPropertyValue('background-image').trim();
  if (bgImg && bgImg !== 'none') return true;
  if (borderWidthOf(cs, 'top') > 0) return true;
  if (borderWidthOf(cs, 'right') > 0) return true;
  if (borderWidthOf(cs, 'bottom') > 0) return true;
  if (borderWidthOf(cs, 'left') > 0) return true;
  const shadow = cs.getPropertyValue('box-shadow').trim();
  if (shadow && shadow !== 'none') return true;
  const outline = cs.getPropertyValue('outline-style').trim();
  if (outline && outline !== 'none') return true;
  const filter = cs.getPropertyValue('filter').trim();
  if (filter && filter !== 'none') return true;
  return false;
}

// Multiply the alpha channel of an `rgb()` / `rgba()` colour string by
// `factor` (rounded to 3 fractional digits, trailing zeros trimmed).
// Used to fold an inline run's `opacity` into the emitted `color` so the
// snapshot collapses to a single text-leaf without losing the visual
// composite. Returns the input string unchanged when the format is not
// the standard rgb/rgba serialization (e.g. `transparent`, `currentcolor`,
// or future colour spaces).
function multiplyColorAlpha(colorStr, factor) {
  if (!colorStr) return colorStr;
  if (factor === 1) return colorStr;
  const m = colorStr.trim().match(
      /^rgba?\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*(?:,\s*([\d.]+)\s*)?\)$/);
  if (!m) return colorStr;
  const r = parseInt(m[1], 10);
  const g = parseInt(m[2], 10);
  const b = parseInt(m[3], 10);
  const a = m[4] != null ? parseFloat(m[4]) : 1;
  const newA = Math.max(0, Math.min(1, a * factor));
  const aStr = newA.toFixed(3).replace(/\.?0+$/, '') || '0';
  return `rgba(${r}, ${g}, ${b}, ${aStr})`;
}

// Recursive check: returns true when `el` is a plain inline run whose
// subtree contains only text + further plain inline runs. "Plain" here
// means: tag in INLINE_RUN_TAGS, `display: inline*`, statically positioned,
// no transform, no box visuals, no padding/margin. The eligibility is
// strict by design — anything weirder than `<span>%</span>` or a nested
// styling tag falls back to the existing absolute-positioned container
// path and renders the same as before.
function isInlineRunChild(el) {
  if (el.nodeType !== Node.ELEMENT_NODE) return false;
  const tag = el.tagName.toLowerCase();
  if (!INLINE_RUN_TAGS.has(tag)) return false;
  const cs = getComputedStyle(el);
  if (!isVisible(cs, el)) return false;
  // An inline run carrying its own `pagxAnim*` animation (e.g. a per-character
  // decode-typewriter where each `<span class="ch">` fades/decodes in on its own
  // opacity/color keyframes) must NOT be collapsed into a static text leaf: the
  // inline-run emit path forwards only text-scope declarations and folds the
  // child's `opacity` into its `color` alpha at the static base value, silently
  // dropping the animation (a t=0 `opacity:0` char is frozen fully transparent
  // and never reveals). Bail so the element takes the absolute-positioned
  // container path instead, which preserves each animated child as its own
  // Layer that plays the reveal — matching how a multi-line / overlay-bearing
  // sibling run is already handled.
  if (hasPagxAnimation(cs)) return false;
  const display = cs.display;
  if (display !== 'inline' && display !== 'inline-block') return false;
  if (cs.position !== 'static') return false;
  const t = cs.transform;
  if (t && t !== 'none' && t !== 'matrix(1, 0, 0, 1, 0, 0)') return false;
  if (hasBoxVisualsForInline(cs)) return false;
  const pad = readPadding(cs);
  if (pad.top || pad.right || pad.bottom || pad.left) return false;
  // A non-zero margin shifts the run's painted position, but the inline-run
  // emit path (`emitInlineRunMarkup` → `STYLE_SCHEMA_TEXT`) only forwards
  // text-scope properties (color, font-size, letter-spacing, line-height,
  // text-decoration, white-space, writing-mode) and the PAGX HTML subset
  // intentionally drops `margin*` (see HTMLSubsetPropertyTable: "use
  // padding/gap/flex instead"). Inline-merging a margin-bearing run would
  // therefore silently glue it to its sibling. Falling back to the
  // absolute-positioned container path lets the browser-measured `left`
  // encode the margin offset directly, so PAGX renders the gap correctly
  // without needing a margin notion of its own.
  const margin = readMargin(cs);
  if (margin.top || margin.right || margin.bottom || margin.left) return false;
  for (const c of el.childNodes) {
    if (c.nodeType === Node.TEXT_NODE) continue;
    if (c.nodeType !== Node.ELEMENT_NODE) return false;
    if (!isInlineRunChild(c)) return false;
  }
  return true;
}

// Narrower companion used only to recognise a content-sized inline row that could not be merged
// into one TextBox because one of its runs carries margin. It intentionally allows margin (the
// absolute-to-flex pass recovers it as `gap`) while retaining every other safety condition from
// `isInlineRunChild`.
function isIntrinsicWidthInlineRunChild(el) {
  if (el.nodeType !== Node.ELEMENT_NODE) return false;
  const tag = el.tagName.toLowerCase();
  if (!INLINE_RUN_TAGS.has(tag)) return false;
  const cs = getComputedStyle(el);
  if (!isVisible(cs, el) || hasPagxAnimation(cs)) return false;
  if (cs.display !== 'inline' && cs.display !== 'inline-block') return false;
  if (cs.position !== 'static') return false;
  const transform = cs.transform;
  if (transform && transform !== 'none' && transform !== 'matrix(1, 0, 0, 1, 0, 0)') {
    return false;
  }
  if (hasBoxVisualsForInline(cs)) return false;
  const pad = readPadding(cs);
  if (pad.top || pad.right || pad.bottom || pad.left) return false;
  for (const child of el.childNodes) {
    if (child.nodeType === Node.TEXT_NODE) continue;
    if (!isIntrinsicWidthInlineRunChild(child)) return false;
  }
  return true;
}

// Detect the `<p>NN<span class="text-[28px]">unit</span></p>` family: a
// container whose visible content is one single line of inline text mixed
// with inline-styled spans (different font-size / color / weight). The
// default snapshot path would flatten each child into its own absolutely
// positioned sibling, hard-coding the `left` of every run to the browser's
// measured advance width. PAGX then renders each run with its own (possibly
// fallback) font metrics, and any width difference compounds into a
// visible overlap / gap between adjacent runs.
//
// When this predicate fires, `renderInlineTextLeaf` instead emits a single
// text-leaf `<span>` wrapper preserving the inline structure verbatim
// (`<span>NN<span style="font-size:28px">unit</span></span>`). The PAGX
// importer recognises this as a multi-fragment text leaf
// (`HTMLParserContext::collectTextFragments`) and builds one TextBox with
// one `<Text>` run per style change. PAGX's own text engine then computes
// the inter-run advance with whatever font it actually has loaded, so the
// runs always touch correctly regardless of font fallback.
function isInlineTextLeafCandidate(el, computed, precomputedHasChildren) {
  if (window.__pagxInitialLayouts && window.__pagxInitialLayouts.has(el)) return false;
  if (computed.getPropertyValue('text-align') === 'justify') return false;
  if (paintNeedsSeparateChildren(el)) return false;
  const hasChildren = precomputedHasChildren !== undefined
    ? precomputedHasChildren
    : elementHasChildren(el);
  if (!hasChildren) return false;
  // Box-shape constraints: a wrapper with overflow:hidden / outline / shadow
  // can still be emitted (those live on the wrapper itself and PAGX honours
  // them on the Layer); we only reject what would conflict with delegating
  // text layout to PAGX.
  const wm = String(computed.getPropertyValue('writing-mode') || '').trim().toLowerCase();
  if (wm === 'vertical-rl' || wm === 'vertical-lr') return false;
  const display = computed.display;
  // Flex / grid containers route through the dedicated flex path before this
  // check is reached; reject anything else block-display that we'd be
  // collapsing visible layout for.
  if (display !== 'block' && display !== 'inline' && display !== 'inline-block') return false;
  // All children must be either bare text or further plain inline runs.
  // A single `<br>` (or any disallowed tag) bails out to the absolute path.
  let sawElementChild = false;
  for (const c of el.childNodes) {
    if (c.nodeType === Node.TEXT_NODE) continue;
    if (c.nodeType !== Node.ELEMENT_NODE) return false;
    if (!isInlineRunChild(c)) return false;
    sawElementChild = true;
  }
  if (!sawElementChild) return false;
  // Reject elements whose own padding would shift the inline content: the
  // text-leaf wrapper writes its `width/height` as the bounding rect but
  // PAGX's TextBox renders text from the content-box origin, so padding
  // would visibly move the baseline. Symmetric handling on the wrapper is
  // future work; for now bail.
  const pad = readPadding(computed);
  if (pad.top || pad.right || pad.bottom || pad.left) return false;
  // Must produce a single visual line of inline content.
  //
  // `range.getClientRects()` reports glyph INK bounds, which systematically
  // under-report the line-box height for scripts whose typical glyph ink
  // is shorter than the chosen leading — most notably CJK at 14px / 22.75px
  // line-height, where two wrapped lines union to ~36 px (well under any
  // reasonable `N × line-height` threshold) while the actual border-box is
  // 45.5 px. Slipping past the threshold here would route a multi-line
  // wrapper into `renderInlineTextLeaf`, which then emits a wrapper carrying
  // the layout-truth height plus a forced `white-space: nowrap`; the PAGX
  // importer reads the nowrap and sets `wordWrap="false"`, crushing the
  // wrapped text back onto a single line that overflows its column.
  //
  // Use the element's border-box height as the layout truth. Padding is
  // already pinned to 0 above (`readPadding` reject); subtract the
  // top/bottom border widths so the remaining value is the rendered
  // content/line-box height regardless of script-specific ink quirks.
  // `getClientRects()` is still consulted for the empty-content early-out
  // — an element whose range has no rects is invisible and shouldn't be
  // emitted as an inline text leaf.
  const range = document.createRange();
  range.selectNodeContents(el);
  const rects = Array.from(range.getClientRects()).filter((r) => r.width > 0 && r.height > 0);
  range.detach && range.detach();
  if (rects.length === 0) return false;
  let lineHeightPx = parseFloat(computed.getPropertyValue('line-height'));
  if (!isFinite(lineHeightPx) || lineHeightPx <= 0) {
    const fs = readNum(computed, 'font-size');
    lineHeightPx = fs * 1.2;
  }
  if (lineHeightPx <= 0) return false;
  const borderTop = readBorderSide(computed, 'top').width;
  const borderBottom = readBorderSide(computed, 'bottom').width;
  const layoutHeight = Math.max(0, el.getBoundingClientRect().height - borderTop - borderBottom);
  // Tight `1.5 ×` ratio: the border-box height never overshoots the line
  // box (unlike ink), so the historical `1.8 ×` headroom for tall ink is
  // no longer needed. The remaining slack absorbs one slightly-taller
  // inline-block child — e.g. an emoji rendered at 1.2 em, or a `<sup>`
  // whose own line-height bumps the host's used line-box — without
  // misclassifying a single-line element as wrapped.
  if (layoutHeight > lineHeightPx * 1.5) return false;
  return true;
}

// Resolve the text-scope value for `entry` on `cs`, folding the element's
// own (non-inherited) `opacity` into any colour declaration so the inline
// run can be flattened into a TextBox `<Text>` without losing the visual
// composite. The opacity multiplier is applied here — not at parent
// comparison time — because the wrapper's own opacity is separately
// carried by the box-scope path on the text-leaf wrapper, so an inline
// child inherits a fully opaque rendering context.
function resolveInlineTextValue(cs, entry, opacityFactor) {
  const raw = cs.getPropertyValue(entry.prop).trim();
  const v = entry.normalize ? entry.normalize(raw) : raw;
  if (!v) return v;
  if (opacityFactor !== 1 && (entry.prop === 'color' || entry.prop === 'text-decoration-color')) {
    return multiplyColorAlpha(v, opacityFactor);
  }
  return v;
}

// Emit the inline-run subtree of `el` as a string, preserving text nodes
// verbatim and wrapping each inline-element child in a `<span>` that
// carries only the text-scope style declarations that actually differ
// from the wrapper. The PAGX importer's `appendTextFragment` deduplicates
// styles whose computed value matches the inherited one, but emitting the
// minimum delta keeps the snapshot HTML human-readable and bounded in
// size.
function emitInlineRunMarkup(el, parentComputed) {
  let out = '';
  for (const c of el.childNodes) {
    if (c.nodeType === Node.TEXT_NODE) {
      const t = c.nodeValue;
      if (!t) continue;
      out += escapeHtml(applyTextTransform(t, parentComputed));
      continue;
    }
    if (c.nodeType !== Node.ELEMENT_NODE) continue;
    const cs = getComputedStyle(c);
    const opacityRaw = parseFloat(cs.getPropertyValue('opacity'));
    const opacityFactor = isFinite(opacityRaw) ? opacityRaw : 1;
    const deltaParts = [];
    for (const entry of STYLE_SCHEMA_TEXT) {
      const v = resolveInlineTextValue(cs, entry, opacityFactor);
      if (!v) continue;
      const parentV = resolveInlineTextValue(parentComputed, entry, 1);
      if (v === parentV && !(entry.prop === 'color' && TEXT_COLOR_OWNERS.get(c)?.owner === null)) continue;
      const outProp = entry.outProp || entry.prop;
      deltaParts.push(`${outProp}: ${v}`);
    }
    // `-webkit-text-stroke` is not in STYLE_SCHEMA_TEXT (it coalesces two
    // longhands rather than mapping one property), so emit it as an explicit
    // delta: forward it only when this run's resolved stroke differs from the
    // wrapper's, matching the minimal-delta strategy used for the schema props.
    const stroke = resolveTextStroke(cs);
    if (stroke && stroke !== resolveTextStroke(parentComputed)) {
      deltaParts.push(`-webkit-text-stroke: ${stroke}`);
    }
    const inner = emitInlineRunMarkup(c, cs);
    const language = buildLanguageAttribute(c);
    const parentLanguage = buildLanguageAttribute(el);
    if (deltaParts.length === 0 && language === parentLanguage) {
      out += inner;
    } else {
      out += `<span${language} style="${deltaParts.join('; ')}">${inner}</span>`;
    }
  }
  return out;
}

// An inline-level box (`display: inline`) that wraps across several lines
// paints its background / border / radius / shadow ONCE PER LINE FRAGMENT —
// never as one rectangle spanning the union bounding box. `getBoundingClientRect`
// (the single-box path every renderer uses by default) returns that union box,
// so a wrapped `<mark>` or inline `<span class="badge">` would emit a solid slab
// covering the empty leading space on the first line and the trailing space on
// the last, instead of the tight per-line highlight the browser actually draws.
//
// `inlineBoxLineRects` decides whether the element is a wrapped inline box and,
// if so, returns one per-line border-box rect (each relative to `parentRect`),
// without applying background-size a second time. `getClientRects`
// reports one border box per line fragment for an inline element (block /
// inline-block / flex boxes report a single box, so those fall through to the
// single-box path); `mergeRectsOnSameLine` coalesces same-line glyph-run splits
// (bidi / soft-hyphen) back to one rect per visual line. Returns null when the
// element is not an inline box, carries no box visuals, or occupies a single
// fragment — in every such case the caller keeps its existing
// single-box emission. Kept free of `buildStyle` so it stays
// unit-testable in Node (the style schema lives only in the browser payload).
function inlineBoxLineRects(el, parentRect, computed) {
  if (computed.display !== 'inline') return null;
  if (!hasBoxVisualsForInline(computed)) return null;
  if (typeof el.getClientRects !== 'function') return null;
  const raw = Array.from(el.getClientRects()).filter((r) => r.width > 0 && r.height > 0);
  if (raw.length < 1) return null;
  const wm = String(computed.getPropertyValue('writing-mode') || '').trim().toLowerCase();
  const blockAxis = wm === 'vertical-lr' ? 'x-lr' : wm === 'vertical-rl' ? 'x-rl' : 'y';
  const lineRects = mergeRectsOnSameLine(raw, blockAxis);
  // Keep each measured fragment's border box. Background layout is now preserved in style;
  // shrinking the fragment to a highlighter band here would apply size/position a second time.
  if (lineRects.length <= 1) return null;
  return lineRects.map((r) => ({
    left: r.left - parentRect.left,
    top: r.top - parentRect.top,
    width: r.width,
    height: r.height,
  }));
}

// `emitInlineBoxFragments` turns the per-line rects into one absolutely-
// positioned, visuals-only <div> per line fragment; the caller emits them behind
// a transparent positioning wrapper that still anchors the inner text/children.
// Returns null (single-box path) when `inlineBoxLineRects` declines.
function emitInlineBoxFragments(el, parentRect, computed) {
  const rects = inlineBoxLineRects(el, parentRect, computed);
  if (!rects) return null;
  const out = [];
  for (const r of rects) {
    const style = buildStyle(r.left, r.top, r.width, r.height, computed, { box: true });
    const overlays = borderOverlayHTML(computed, r.width, r.height).join('');
    out.push(`<div style="${style}">${overlays}</div>`);
  }
  return out.join('');
}

// Emit `el` as a single text-leaf wrapper containing inline runs.
// See `isInlineTextLeafCandidate` for the eligibility rationale.
function renderInlineTextLeaf(el, parentRect, rect, left, top, computed, opts) {
  const boxStyle = buildStyle(left, top, rect.width, rect.height, computed, {
    box: true, text: true, ...opts,
  });
  const overlays = borderOverlayHTML(computed, rect.width, rect.height).join('');
  // Force `white-space: nowrap` on the wrapper. The geometry above was
  // taken from a single-line `Range.getClientRects()` measurement, and
  // PAGX's text engine — whose intrinsic glyph metrics differ from
  // Chromium's by a sub-pixel — would otherwise risk introducing a
  // phantom wrap when the natural advance crowds the wrapper width.
  const style = withNowrap(boxStyle);
  const inner = emitInlineRunMarkup(el, computed);
  return `<span${buildLanguageAttribute(el)} style="${style}">${inner}${overlays}</span>`;
}

// Pure-text leaf (no element children): emit one outer <div> carrying the
// box styles plus one nowrap <span> per visually-rendered line. Each line
// span is placed at the text's *actual* rendered rect (from
// Range.getClientRects), not stretched to fill the parent box — otherwise
// the text inherits the parent height and clings to the top of the
// container instead of sitting where the browser's flex/baseline layout
// placed it (e.g. <button>搜索</button> with `inline-flex items-center`:
// button is 56×28, text is 24×16 centered at y=6). The wrapper carries
// background/border/radius/overflow so the visible box still spans the full
// element rect.
function renderTextLeaf(el, parentRect, rect, left, top, computed, directText, opts) {
  const boxStyle = buildStyle(left, top, rect.width, rect.height, computed, {
    box: true, ...opts,
  });
  const overlays = borderOverlayHTML(computed, rect.width, rect.height).join('');

  // Inside a flex parent the wrapper drops `position: absolute`, so per-line
  // abs spans would lose their anchor. classifyFlexContainer guarantees
  // single-line leaves only at this point (multi-line leaves cause the
  // parent to bail to absolute). Force `white-space: nowrap` so PAGX's text
  // engine doesn't introduce a phantom wrap when its intrinsic glyph
  // metrics differ from Chromium's by a sub-pixel — the measured wrapper
  // rect already matches Chromium's natural line width.
  if (opts.flexItem) {
    // A flex-item text leaf that carries its own `pagxAnim*` reveal AND whose
    // base opacity is < 1 (a per-character decode/typewriter where each glyph
    // fades in on its own opacity keyframes) must be emitted as a sized
    // flex-item BOX that keeps that box-level `opacity` + animation — NOT the
    // bare pure-inline `<span>` below. The pure-inline path forwards only
    // text-scope declarations (color/font/letter-spacing/…) and drops the
    // box-scope `opacity`, so the importer folds the reveal into a static
    // colour alpha and freezes the glyph at its resting (fully-visible) state:
    // the loose value text in a `<div class="spec"><b>CLASS</b>/ ROGUE BLADE</div>`
    // flex row then pops in from t=0 while the `<b>` label (which takes the
    // absolute-positioned char-box path) correctly stays hidden until typed.
    // The box mirrors that char-box path — `opacity`/animation on the outer
    // Layer, colour flash on the inner text span — so the reveal plays and the
    // flex row still measures the item's width for layout.
    if (flexCharCarriesReveal(computed)) {
      const textNode = firstTextNodeChild(el);
      const revealSpans = textNode
        ? emitTextSpans(textNode, paddingBoxOrigin(rect, computed), computed)
        : [];
      return `<div style="${boxStyle}">${revealSpans.join('')}${overlays}</div>`;
    }
    const isPure = !opts.flexMainSizePinned && isPureInlineTextLeaf(el, computed);
    const baseTextStyle = buildStyle(0, 0, 0, 0, computed, {
      box: false, text: true, positioned: false, suppressAnimation: !isPure, textElement: el,
    });
    const textStyle = withNowrap(baseTextStyle);
    // Pure-inline text leaf (no box visuals, no padding, no rounding, no
    // background-clip:text, no inline transform) ⇒ emit a bare <span> flex
    // item so PAGX measures the text natural width with its own font
    // metrics. Encoding Chromium's measured width into a `width: Npx`
    // wrapper otherwise overflows when PAGX's font fallback renders wider
    // than Chromium's Times metrics — a tight 40 px "¥4799" wrapper has no
    // headroom and visibly overlaps the next strikethrough ¥5299 sibling.
    // The flex container's `gap` and `align-items` continue to drive
    // sibling spacing because PAGX takes the layer's intrinsic content
    // width as its main-axis size when no explicit width is authored.
    if (isPure) {
      // Pure-inline branch sidesteps `buildStyle`'s flexItem header (no
      // `position: relative`, no `width/height`), so the parent loop's
      // `flex-grow` forwarding doesn't reach this <span>. Read it again
      // here and append `flex: <grow>` directly. This catches the common
      // `.sym { flex: 1 }` shape on text-only flex items (a label that
      // pushes its siblings to the row's far edge); without it, PAGX
      // would see a bare-width <span> and pack everything to the start.
      // `flex-shrink: 0` is dropped when grow is active — `flex: <N>`
      // already implies `1 1 0%`, and stacking `flex-shrink: 0` after
      // would re-pin the item to its content width on the main axis.
      //
      // A main-axis `max-width` / `max-height` on the span caps the grow
      // in the source layout, but PAGX's HTML subset drops those caps
      // (HTMLSubsetPropertyTable.cpp), so forwarding `flex: <grow>` here
      // would let PAGX hand the span the full leftover space. Mirror the
      // capped-axis check from buildStyle and fall back to `flex-shrink:
      // 0` so the measured intrinsic size pins the layout instead.
      const grow = readNum(computed, 'flex-grow');
      const parts = [textStyle];
      const parentMainAxis = opts.flexMainAxis === 'column' ? 'column' : 'row';
      if (canForwardFlexGrow(computed, parentMainAxis) && !opts.flexMainSizePinned) {
        parts.push(`flex: ${formatFlexGrow(grow)}`);
      } else {
        parts.push('flex-shrink: 0');
      }
      return `<span${buildLanguageAttribute(el)} style="${parts.filter(Boolean).join('; ')}">${escapeHtml(applyTextTransform(directText, computed))}</span>`;
    }
    // Mirror the source's own flex / padding declaration onto the wrapper
    // so the inline span lands where the browser painted it. A text-only
    // flex container — e.g. `<button class="inline-flex items-center
    // justify-center h-7 px-3">+ 关注</button>` or `<span class="inline-flex
    // items-center px-2 py-0.5">实名认证</span>` — measures its bounding
    // rect with the centred padding included, but emitting just
    // `width/height` on the wrapper would push the inline span to the
    // wrapper's top-left corner (the visible "+ 关注" / "实名认证" badge
    // misalignment). Re-emitting flex props makes the inner <span> a flex
    // item that PAGX's flex engine re-centres on import. For non-flex
    // wrappers we still want the source padding so the inline span starts
    // inside the padding box.
    const innerLayout = textLeafInnerLayout(computed);
    // A non-inline (block) or padded text leaf that is a flex item still
    // derives its box size from its glyph content — the browser measured it,
    // the author never declared a width. Baking Chromium's measured px pins
    // the box to Chromium's font metrics, so a render host that substitutes a
    // different face (the norm for CJK / web fonts) over- or under-fills it,
    // clipping the text or opening a gap to the next flex sibling. Emit the
    // wrapper unsized — keeping its padding and inner flex — so PAGX's text
    // layout drives the box and the flex parent positions it, exactly like the
    // pure-inline <span> branch above. Two carve-outs keep the measured size:
    //   - an author-reserved gutter (`hasAuthorDefinedFlexSize`), e.g. an
    //     explicit `width` / `min-width` or a stretched cross axis, must
    //     survive so the reserved space is not lost;
    //   - a box-painted leaf (background / border / shadow) needs a concrete
    //     box to paint into, and its importer host nests a `100% x 100%` inner
    //     layer that has nothing to resolve against once the outer is unsized.
    const contentSized =
      !opts.flexMainSizePinned && !hasAuthorDefinedFlexSize(el) &&
      !hasBoxVisualsForInline(computed);
    const wrapperBox = contentSized
      ? buildStyle(left, top, rect.width, rect.height, computed,
                   { box: true, ...opts, flexContentSized: true })
      : boxStyle;
    const wrapperStyle = joinStyles(wrapperBox, innerLayout);
    return `<div style="${wrapperStyle}"><span${buildLanguageAttribute(el)} style="${textStyle}">${escapeHtml(applyTextTransform(directText, computed))}</span>${overlays}</div>`;
  }

  // Inline `transform` on the host (e.g. `<h1 style="transform: skewX(-5deg)">`)
  // re-shapes its bounding rect — `getBoundingClientRect()` and the inner
  // `Range.getClientRects()` both return post-transform geometry — but the
  // PAGX subset has no `transform` property on Layer / generic boxes. When the
  // text leaf carries a transform we therefore measure under
  // `withStrippedTransform` so the wrapper / inner spans capture the
  // unrotated layout, then attach the original transform string to the inner
  // <span> (the actual textLeaf the importer recognises) so PAGX maps the
  // function back onto the TextBox's own skew/rotation/scale fields. Putting
  // the declaration on the outer wrapper would have left the importer's
  // textLeaf path unaware of it (the wrapper is treated as a container, and
  // PAGX Layer has no transform fields). Multi-line transforms degrade
  // gracefully: the per-line spans would each rotate around their own
  // centre instead of the host's, so we drop the transform with a warning.
  const inlineTransform = readInlineTransform(el);
  if (inlineTransform) {
    let preRect = rect;
    let preSpans = [];
    withStrippedTransform(el, () => {
      preRect = el.getBoundingClientRect();
      const tn = firstTextNodeChild(el);
      preSpans = tn ? emitTextSpans(tn, paddingBoxOrigin(preRect, computed), computed) : [];
    });
    const preLeft = preRect.left - parentRect.left;
    const preTop = preRect.top - parentRect.top;
    const preBoxStyle = buildStyle(preLeft, preTop, preRect.width, preRect.height, computed, {
      box: true, ...opts,
    });
    const preOverlays = borderOverlayHTML(computed, preRect.width, preRect.height).join('');
    if (preSpans.length === 1) {
      let transformDecl = `transform: ${inlineTransform.transform}`;
      if (inlineTransform.transformOrigin) {
        transformDecl += `; transform-origin: ${inlineTransform.transformOrigin}`;
      }
      // Inject the transform into the single line span. emitTextSpans returns a fully
      // formed `<span style="...">text</span>`; insert the declaration before the closing
      // quote so the existing styles are preserved verbatim (joinStyles can't be reused
      // here without re-parsing the span markup).
      const spanWithTransform = preSpans[0].replace(
        /style="([^"]*)"/,
        (_, s) => `style="${s.replace(/;\s*$/, '')}; ${transformDecl}"`);
      return `<div style="${preBoxStyle}">${spanWithTransform}${preOverlays}</div>`;
    }
    // Multi-line: emitting per-line spans each carrying the same transform would
    // pivot every line around its own centre, not the host's. PAGX has no model
    // for that today; degrade by dropping the transform with a diagnostic-friendly
    // attribute the importer will warn about.
    return `<div style="${preBoxStyle}" data-pagx-transform-dropped="${escapeHtml(inlineTransform.transform)}">${preSpans.join('')}${preOverlays}</div>`;
  }

  const textNode = firstTextNodeChild(el);
  // Every span emitted here represents a measured visual line, not an authored box. For
  // centered text its width therefore belongs to the glyph content while its center belongs to
  // the fixed host box. Preserve both facts explicitly: the importer drops the measured
  // Chromium width and replaces the baked `left` offset with a PAGX centerX constraint. Merely
  // dropping width would make an edited line grow only to the right and cease to be centered.
  //
  // The `text-align: center` -> `intrinsic-width=center` promotion applies to text leaves whose
  // own box is a fixed-width host: every block-level display (`block`, `flex`, `grid`,
  // `table-cell`, `list-item`, …) plus `inline-block`, whose parent is a real fixed-width box. An
  // inline-level leaf that shares its line box with adjacent content (`display: inline`, e.g.
  // `<em>` inside a centered paragraph) inherits its `text-align: center` for inline-flow
  // character placement, NOT for the line fragment as a whole — Chromium measures each inline
  // fragment at its inline-flow position, and marking those fragments `intrinsic-width=center`
  // would re-center them inside the inline parent (e.g. putting "feel" at the em-container's
  // horizontal centre instead of the line-end Chromium reported), breaking inline layout.
  // `inline-flex` / `inline-grid` / `inline-table` are inline-level the same way and stay out.
  const textAlign = String(computed.getPropertyValue('text-align') || '').trim().toLowerCase();
  const display = String(computed.display || '').trim().toLowerCase();
  const inlineLevelDisplay = display.startsWith('inline') && display !== 'inline-block';
  const intrinsicWidth = (textAlign === 'center' && !inlineLevelDisplay) ? 'center' : false;
  const lineSpans = textNode
    ? emitTextSpans(textNode, paddingBoxOrigin(rect, computed), computed, { intrinsicWidth })
    : [];
  // Wrapped inline box (e.g. a `<mark>` spanning two lines): paint the box
  // visuals once per line fragment behind a transparent positioning wrapper so
  // the highlight hugs each line instead of filling the union bounding box. The
  // text spans are unchanged — they already anchor to the union rect's padding
  // box origin, so only the background moves off the wrapper.
  const fragments = emitInlineBoxFragments(el, parentRect, computed);
  if (fragments) {
    const wrapperStyle = buildStyle(left, top, rect.width, rect.height, computed, {});
    // The leading tag here is a visuals-only line fragment, not this element's box; mark the
    // child-bearing wrapper so `applyLayerName` forwards `name` onto it (see NAME_ANCHOR_ATTR).
    return `${fragments}<div ${NAME_ANCHOR_ATTR} style="${wrapperStyle}">${lineSpans.join('')}</div>`;
  }
  return `<div style="${boxStyle}">${lineSpans.join('')}${overlays}</div>`;
}

// Emit an element whose only visible content comes from its ::before /
// ::after pseudo-element(s) — typically an icon-font glyph such as
// `<i class="ph ph-pen-nib"></i>`. The host has no DOM children and no
// direct text node, so neither the text-leaf nor the container path
// produces any visible output today; this renderer mirrors them by
// wrapping the host as a flex box and emitting one inner <span> per
// non-empty pseudo, styled with the pseudo's own computed font / color
// (so icon-font CSS that sets `font-family: 'Phosphor'` only on the
// pseudo still resolves correctly even when the host itself inherits a
// different font from the body cascade).
//
// Pseudo nodes have no DOM presence, so `Range.getClientRects` can't
// measure them; we centre the inner spans inside the host rect (vertical
// centring is the right default for inline-level pseudos riding on the
// baseline of a fixed-height box; horizontal alignment is derived from
// the host's `text-align` so left-aligned block icons stay against the
// left edge of their parent column).
function renderPseudoTextLeaf(el, parentRect, rect, left, top, hostComputed, opts) {
  const boxStyle = buildStyle(left, top, rect.width, rect.height, hostComputed, {
    box: true, ...opts,
  });
  const overlays = borderOverlayHTML(hostComputed, rect.width, rect.height).join('');

  const spans = [];
  for (const pseudo of ['::before', '::after']) {
    const text = pseudoText(el, pseudo);
    if (!text) continue;
    const pseudoComputed = getComputedStyle(el, pseudo);
    const textStyle = withNowrap(buildStyle(0, 0, 0, 0, pseudoComputed, {
      box: false, text: true, positioned: false,
    }));
    spans.push(`<span${buildLanguageAttribute(el)} style="${textStyle}">${escapeHtml(applyTextTransform(text, pseudoComputed))}</span>`);
  }
  if (spans.length === 0) {
    return `<div style="${boxStyle}">${overlays}</div>`;
  }

  let innerLayout;
  if (opts.flexItem) {
    innerLayout = textLeafInnerLayout(hostComputed);
  } else {
    const textAlign = (hostComputed.getPropertyValue('text-align') || 'left').trim();
    let justify = 'flex-start';
    if (textAlign === 'center') justify = 'center';
    else if (textAlign === 'right' || textAlign === 'end') justify = 'flex-end';
    innerLayout = `display: flex; align-items: center; justify-content: ${justify}`;
  }
  const composed = joinStyles(boxStyle, innerLayout);
  return `<div style="${composed}">${spans.join('')}${overlays}</div>`;
}

// Emit a bare text-node child of a flex container as a sized <span> flex
// item. The text inherits color/font-* from the container's computed style;
// we forward the inherited text props plus an explicit height (so the flex
// engine's cross-axis centring lands on the line-box), but deliberately
// omit `width` so PAGX measures the glyph natural width with its own font
// metrics. Encoding Chromium's `Range.getClientRects` width into the span
// otherwise overflows when PAGX's font fallback renders wider, eating the
// gap to adjacent siblings (the same divergence that motivates
// `isPureInlineTextLeaf` for element-kind children — anonymous text-nodes
// hit the bug too because their measured rect is also Chromium-driven).
// `withNowrap` is mandatory: the measured rect was for a single line and
// PAGX's text engine must not rewrap at a sub-pixel divergence.
//
// Height is expanded to `line-height` when Chromium's `getClientRects`
// reports a shorter glyph-bounds rect than the inherited line-height (e.g.
// "首页" at font-size 16 / line-height 24 measures ~19px tall). Without the
// expansion the flex container's `align-items: center` would centre the
// 19px span box, but the inline text inside still renders against a 24px
// line-box anchored at the span's top — pushing the visible glyph ~2.5px
// below the icon sibling that was centred against its own box. Setting
// height = line-height aligns the span's outer box with the line-box that
// actually drives glyph placement, mirroring how the source HTML's
// anonymous text flex item participates in centring. See `emitTextSpans`
// for the same expansion applied along the absolute-positioning path.
function renderFlexTextItem(child, parentComputed) {
  const r = child.rect;
  const text = (child.node.nodeValue || '').replace(COLLAPSIBLE_WS, ' ').trim();
  const lineHeightPx = readNum(parentComputed, 'line-height');
  const height = lineHeightPx > r.height + 0.1 ? lineHeightPx : r.height;
  const baseStyle = buildStyle(0, 0, 0, 0, parentComputed, {
    box: false, text: true, positioned: false, suppressAnimation: true, textElement: child.node.parentElement,
  });
  const flexBits = `height: ${px(height)}; flex-shrink: 0`;
  const style = withNowrap([baseStyle, flexBits].filter(Boolean).join('; '));
  return `<span${buildLanguageAttribute(child.node.parentElement)} style="${style}">${escapeHtml(applyTextTransform(text, parentComputed))}</span>`;
}

// Render an element + its subtree as a flex container. The container itself
// is either positioned absolutely against `parentRect` (default) or sized as
// a flex item against an outer flex parent (when `opts.flexItem` is true).
// Element children recurse through `render` with `flexItem: true`; anonymous
// text-node children are wrapped in a sized `<span>` flex item — the text
// inherits the container's `color`/`font-*` cascade, so the wrapper only
// needs the explicit dimensions to participate in flex layout (PAGX's flex
// engine then aligns it against its siblings via the container's
// `align-items` setting).
function renderFlexContainer(el, parentRect, computed, flexChildren, opts) {
  const rect = el.getBoundingClientRect();
  const left = rect.left - parentRect.left;
  const top = rect.top - parentRect.top;
  const wrapperBase = buildStyle(left, top, rect.width, rect.height, computed, {
    box: true, ...opts,
  });
  const flexStyle = collectFlexProps(computed, flexChildren.length > 1);
  const style = joinStyles(wrapperBase, flexStyle);
  // Resolve the parent's main axis once and forward it to every child so
  // `buildStyle`'s flex-grow branch can drop the right (main-axis) dimension
  // when a child's `flex-grow > 0`. Reading `flex-direction` here keeps the
  // child path purely state-less.
  const direction = computed.getPropertyValue('flex-direction').trim() || 'row';
  const mainAxis = direction === 'column' || direction === 'column-reverse' ? 'column' : 'row';
  const flexMainSizePinned = shouldPinFlexGrowItems(rect, computed, flexChildren, mainAxis);
  const childParts = [];
  for (const child of flexChildren) {
    if (child.kind === 'text') {
      childParts.push(renderFlexTextItem(child, computed));
    } else {
      // Pass the cached computed style so render() does not have to ask
      // the engine again for the same node.
      childParts.push(render(child.node, rect, {
        flexItem: true,
        flexMainAxis: mainAxis,
        flexMainSizePinned,
      }, child.computed));
    }
  }
  return `<div style="${style}">${childParts.join('')}</div>`;
}

// Returns true when a flex item is a single line of ordinary inline content whose used width is
// exactly its content width and whose authored CSS width is `auto`. The snapshot must retain the
// browser-measured width long enough for HTMLFlexInference to recover margins as flex gaps, but
// the final PAGX Layer must remain content-sized so editing a text run reflows the whole row.
//
// CSS Typed OM is important here: getComputedStyle().width exposes the *used* pixel width for a
// flex item, while computedStyleMap().get('width') preserves the computed `auto` keyword. Requiring
// that keyword keeps a coincidentally equal authored pixel width fixed. The geometric equality
// checks then reject `min-width`, flex-basis, stretch, and other constraints that expand an auto
// box beyond its contents.
function isIntrinsicInlineContentWidth(el, computed, rect, opts) {
  if (!opts || !opts.flexItem || opts.flexMainSizePinned || opts.transform) return false;
  if (readNum(computed, 'flex-grow') > 0) return false;
  if (hasPagxAnimation(computed) || hasBoxVisualsForInline(computed)) return false;
  const overflowX = String(computed.getPropertyValue('overflow-x') || '').trim().toLowerCase();
  if (overflowX && overflowX !== 'visible') return false;
  const pad = readPadding(computed);
  if (pad.left || pad.right) return false;

  // Only the margin-bearing inline-run family is handled here. Plain mixed inline runs already
  // take renderInlineTextLeaf's single-TextBox path; block/replaced descendants need their
  // measured container width for positioning or paint.
  for (const child of el.childNodes) {
    if (child.nodeType === Node.TEXT_NODE) continue;
    if (child.nodeType !== Node.ELEMENT_NODE || !isIntrinsicWidthInlineRunChild(child)) {
      return false;
    }
  }

  let typedWidth;
  try {
    const styleMap = typeof el.computedStyleMap === 'function' ? el.computedStyleMap() : null;
    const value = styleMap && styleMap.get ? styleMap.get('width') : null;
    typedWidth = value && value.value != null ? String(value.value).trim().toLowerCase() : '';
  } catch (_) {
    return false;
  }
  if (typedWidth !== 'auto') return false;

  const range = document.createRange();
  range.selectNodeContents(el);
  const contentRect = range.getBoundingClientRect();
  range.detach && range.detach();
  if (!contentRect || contentRect.width <= 0 || contentRect.height <= 0) return false;

  // The range must occupy the complete horizontal box (within sub-pixel rounding). A wider host
  // is reserved/stretched space; a narrower host is a clipping or wrapping boundary.
  const tolerance = 1.0;
  if (Math.abs(contentRect.left - rect.left) > tolerance ||
      Math.abs(contentRect.right - rect.right) > tolerance ||
      Math.abs(contentRect.width - rect.width) > tolerance) {
    return false;
  }
  const lineHeight = readNum(computed, 'line-height');
  if (lineHeight > 0 && contentRect.height > lineHeight * 1.5) return false;
  return true;
}

// Container with element children (and optionally direct text). Per direct
// text node we measure the actual rendered rect via Range, so the text
// lands where the browser put it (next to an <svg>, inside a flex row, …)
// rather than being smeared across the whole parent and inheriting the
// parent's text-align.
//
// Paint order: browsers paint static-flow descendants first, then
// stackable descendants on top — positioned children, plus flex/grid
// items whose z-index participates in stacking even at `position:
// static` (CSS Flexbox / Grid rule). Since we flatten every box to
// `position: absolute`, we must replay that order ourselves: flow
// children + direct text runs in DOM order, then stackable children
// sorted by z-index (DOM order as tie-break). Otherwise an `<input
// bg-gray>` declared after an `<svg>` would paint over the icon, an
// inline-flex bg-pill <button>'s positioned label would render under
// the bg, a `.center-node { z-index: 20 }` flex item would sort
// underneath its `.satellite-card { z-index: 10 }` siblings, etc.
// Asymmetric border overlays paint *on top* of all children to match
// CSS, which renders borders after content.
function renderContainer(el, parentRect, rect, left, top, computed, opts) {
  const intrinsicWidth = isIntrinsicInlineContentWidth(el, computed, rect, opts);
  const childHTML = renderChildrenInto(el, paddingBoxOrigin(rect, computed), computed, {
    intrinsicWidth,
  });
  const overlays = borderOverlayHTML(computed, rect.width, rect.height).map(markPaintDecoration).join('');
  const intrinsicAttr = !SNAPSHOT_CURRENT_STATE && intrinsicWidth ? ` ${INTRINSIC_WIDTH_ATTR}="true"` : '';
  // Wrapped inline box with element children (e.g. a `<mark>` containing nested
  // styling that spans multiple lines): paint the box visuals per line fragment
  // behind a transparent positioning wrapper, matching how the browser paints a
  // wrapped inline box. See emitInlineBoxFragments.
  const fragments = emitInlineBoxFragments(el, parentRect, computed);
  if (fragments) {
    const wrapperStyle = buildStyle(left, top, rect.width, rect.height, computed, { ...opts });
    // The leading tag here is a visuals-only line fragment, not this element's box; mark the
    // child-bearing wrapper so `applyLayerName` forwards `name` onto it (see NAME_ANCHOR_ATTR).
    return `${fragments}<div ${NAME_ANCHOR_ATTR}${intrinsicAttr} style="${wrapperStyle}">${childHTML}</div>`;
  }
  const style = buildStyle(left, top, rect.width, rect.height, computed, {
    box: true, ...opts,
  });
  return `<div${intrinsicAttr} style="${style}">${childHTML}${overlays}</div>`;
}

// Emit every visible child of `el` (elements + non-empty text nodes) into a
// single HTML string, replaying browser paint order (flow-then-positioned,
// both in DOM order). The host's computed style is passed in so we don't
// have to ask the engine for it again.
function renderChildrenInto(el, parentRect, hostComputed, opts) {
  const items = [];
  let domIndex = 0;
  const computedFor = hostComputed || getComputedStyle(el);
  // CSS Flexbox / Grid both let an item paint by its own `z-index`
  // regardless of `position`. Detect that on the parent so a
  // `position: static` flex/grid child with a non-default z-index
  // still participates in z-index sorting alongside its positioned
  // siblings, matching what the browser actually draws.
  const parentDisplay = computedFor.display;
  const flexOrGridParent =
    parentDisplay === 'flex' ||
    parentDisplay === 'inline-flex' ||
    parentDisplay === 'grid' ||
    parentDisplay === 'inline-grid';
  for (const n of el.childNodes) {
    if (n.nodeType === Node.ELEMENT_NODE) {
      const childComputed = getComputedStyle(n);
      // A materialised pseudo is a real div, so author selectors (including !important)
      // can give it a different stacking identity. Use the original pseudo's resting
      // position/z-index for ordering; the div remains the geometry/animation proxy.
      // This non-DOM property is installed by materializeDecorativePseudoElements and
      // never reaches the serialized HTML.
      const paintStyle = n.__pagxSnapshotPseudoPaintStyle || childComputed;
      const isPositioned = paintStyle.position !== 'static';
      const isStackable = isPositioned || flexOrGridParent;
      items.push({
        stackable: isStackable,
        zIndex: isStackable ? resolveZIndex(paintStyle.zIndex) : 0,
        domIndex: domIndex++,
        order: flexOrGridParent ? (Number(childComputed.order) || 0) : 0,
        // Forward childComputed so render() can skip its own
        // getComputedStyle call on this node.
        html: render(n, parentRect, undefined, childComputed),
      });
    } else if (n.nodeType === Node.TEXT_NODE && n.nodeValue && n.nodeValue.trim()) {
      const spans = emitTextSpans(n, parentRect, computedFor, opts);
      if (spans.length > 0) {
        items.push({
          stackable: false,
          zIndex: 0,
          domIndex: domIndex++,
          order: 0,
          html: spans.join(''),
        });
      }
    }
  }
  // CSS painting is planned across ancestor boundaries after all boxes have been measured.
  // Retain order-modified tree order here; sorting subtrees would hide positioned descendants.
  if (PAINT_CAPTURE.active) items.sort((a, b) => a.order - b.order || a.domIndex - b.domIndex);
  else items.sort(paintOrder);
  return items.map((it) => it.html).join('');
}

// Marker a renderer stamps on the specific box that should carry the author `name` when the
// element's own outer box is NOT the first tag in the emitted markup. A wrapped inline box
// emits `${fragments}<div>…children…</div>`, whose leading tag is a visuals-only line
// fragment — naming that fragment would strand `layer->name` on a box with no children. The
// renderer marks the child-bearing wrapper with this attribute so `applyLayerName` targets it
// instead of the first tag, then removes the marker so it never reaches the output.
// NOTE: `NAME_ANCHOR_ATTR` is declared once near the top of this module (Node scope) and
// re-declared in PAYLOAD_CONSTANTS_SRC (browser scope); the helpers below resolve it in both.

// Removes the (single) NAME_ANCHOR_ATTR marker from `html`. Called on every path where the
// marker must not survive: no name to forward, a `display: contents` host, or the
// stripped-transform re-entry. A no-op when the marker is absent. Written as a free function
// to honour the project's no-lambda rule.
function stripNameAnchor(html) {
  const anchor = ` ${NAME_ANCHOR_ATTR}`;
  const at = html.indexOf(anchor);
  return at === -1 ? html : html.slice(0, at) + html.slice(at + anchor.length);
}

// Render a subtree rooted at `el` into a string. parentRect is its parent's
// bounding rect (used to compute relative left/top). `precomputed`, when
// supplied, is the result of a prior `getComputedStyle(el)` call upstream;
// reusing it avoids a redundant style query on every visited element.
// Forward an author `name` attribute onto the outer box the element emits so the PAGX
// importer can surface it as `layer->name` (mirroring how `id` maps to `layer->id`). The
// snapshot rebuilds every element from computed style rather than cloning the live tree, so
// the attribute has to be re-emitted here or it never reaches the importer. `html` is the
// markup an element renderer produced; its first tag is normally that element's own outer box,
// except in the wrapped-inline-box path where a renderer marks the real wrapper with
// `NAME_ANCHOR_ATTR` (see below). No-op when the element carries no `name`, when `html` is
// empty, when the box already has a `name`, or for `display: contents` hosts (which emit their
// children's markup, not a box of their own).
function applyLayerName(el, html, opts, precomputed) {
  if (!html || !el || typeof el.getAttribute !== 'function') return html;
  // `_strippedTransform` marks the recursive re-entry that re-renders this same element with
  // its transform cleared; let the outer (non-stripped) call own the name so it is added once.
  // Still strip any anchor marker so it never leaks into the re-entry's output.
  if (opts && opts._strippedTransform) return stripNameAnchor(html);
  const name = el.getAttribute('name');
  // A renderer may have stamped the anchor marker on the child-bearing wrapper (it is emitted
  // unconditionally in the fragment path). When there is no name to forward, strip it so the
  // marker never leaks into the snapshot output.
  if (!name) return stripNameAnchor(html);
  const computed = precomputed || getComputedStyle(el);
  if (computed.display === 'contents') return stripNameAnchor(html);
  // Wrapped inline box: the child-bearing wrapper is not the first tag, so its renderer marked
  // it with NAME_ANCHOR_ATTR. Replace the marker with the name attribute so `layer->name` lands
  // on the box that actually carries the element's children rather than a leading line fragment.
  const anchor = ` ${NAME_ANCHOR_ATTR}`;
  const anchorAt = html.indexOf(anchor);
  if (anchorAt !== -1) {
    return html.slice(0, anchorAt) + ` name="${escapeHtml(name)}"` +
           html.slice(anchorAt + anchor.length);
  }
  // Insert the attribute immediately after the opening tag's NAME, never scanning the
  // attribute list: an outer box `style` can legitimately contain a raw '>' (e.g. an
  // inline-SVG `data:` URI in `background-image`), which an attribute-aware splice would
  // mistake for the end of the tag and corrupt. No renderer emits `name`, and the
  // stripped-transform re-entry is guarded above, so a single element box is never named twice.
  const match = html.match(/^<([a-zA-Z][\w-]*)/);
  if (!match) return html;
  return `<${match[1]} name="${escapeHtml(name)}"` + html.slice(match[0].length);
}

// Thin dispatcher wrapper: delegates to `renderElementBox` for the actual markup, then folds
// the author `name` attribute onto the emitted box. Kept separate so every render path (flex
// children, absolute children, body roots, stripped-transform re-entry) picks up name
// forwarding through the single entry point they all already call.
function render(el, parentRect, opts, precomputed) {
  const computed = precomputed || getComputedStyle(el);
  // The camera is read before `renderElementBox` strips the inline transform: stripping also clears
  // `transform-origin`, which would reset `perspective-origin` to the box centre and hide a pivot
  // depth. Only the outermost call wraps — the `_strippedTransform` re-entry renders the pose itself
  // and must not add a second camera layer above the author `name`.
  const camera = opts && opts._strippedTransform ? null : staticCameraFor(computed);
  // Name the element's own box before the camera wrapper is added: an author `name` identifies the
  // layer that carries the content and the animation, not the structural camera layer above it.
  const html = renderElementBox(el, parentRect, opts, computed);
  const named = applyLayerName(el, markPaintSource(el, html, opts), opts, computed);
  return withPerspectiveCamera(named, opts, computed, camera, el);
}

// Camera carried by the element's own static transform (`transform: perspective(<d>) ...`), read
// from the pre-strip computed style. Returns null when the transform carries no projection.
function staticCameraFor(computed) {
  const transform = String((computed && computed.transform) || '').trim();
  if (!/^matrix3d\(/i.test(transform)) {
    return null;
  }
  const split = splitProjectiveTransform(transform);
  // `original` keeps the projection so a declined wrap can put it back; `affine` is what the element
  // carries once the camera has moved onto a wrapper.
  return split ? { distance: split.distance, original: transform, affine: split.affine } : null;
}

// Animation names the element plays, trimmed and without the `none` keyword. An empty list means the
// element has no CSS animation, which lets the callers below return before touching any registry.
function animationNamesFor(computed) {
  const raw = String((computed && computed.animationName) || '');
  if (!raw) return [];
  return raw
    .split(',')
    .map((name) => name.trim())
    .filter((name) => name && name.toLowerCase() !== 'none');
}

// Distance of the camera this element needs, either because its own transform carries a
// `perspective()` (already split out by `renderElementBox`) or because its animation does.
function cameraDistanceForElement(computed) {
  // Most elements have no animation at all; touching the registry for them is pure overhead and makes
  // the payload reach into `globalThis` on every element.
  const names = animationNamesFor(computed);
  if (names.length === 0) return 0;
  const cameras = pagxAnimCameras();
  for (const name of names) {
    const distance = cameras[name];
    if (distance) return distance;
  }
  return 0;
}

// Wraps the element in the camera layer the CSS `perspective` property needs. Falls back to the
// unwrapped html when the element did not render as a plain positioned <div> (flex items, inline
// text runs, replaced elements), which keeps those paths exactly as they were.
// The camera wrapper only reproduces `transform-origin` in the plane: `perspective-origin` takes two
// components, so a pivot with depth (`transform-origin: 0 80 30px`) cannot be carried over. Rewriting
// such an element would silently re-place its vanishing point and move the painted box, so the
// function form is kept instead (the importer then anchors the pivot, which is off by the
// CSS-vs-PAGX projection order but keeps the geometry).
function transformOriginDepth(computed) {
  const parts = String((computed && computed.transformOrigin) || '')
    .trim()
    .split(/\s+/);
  if (parts.length < 3) return 0;
  const depth = parseFloat(parts[2]);
  return isFinite(depth) ? depth : 0;
}

// `perspective-origin` accepts at most two components; passing the computed `transform-origin`
// through verbatim would emit an invalid declaration that browsers drop, which silently moves the
// vanishing point to the wrapper's centre.
function perspectiveOriginXY(computed) {
  const parts = String((computed && computed.transformOrigin) || '50% 50%')
    .trim()
    .split(/\s+/)
    .slice(0, 2);
  return parts.length === 2 ? parts[0] + ' ' + parts[1] : '50% 50%';
}

// Puts the projected transform back on an element whose camera could not be emitted: without this
// the element keeps the affine remainder only, i.e. silently loses its perspective.
function restoreProjectedTransform(html, camera) {
  if (!camera || !camera.original || !camera.affine) return html;
  const affineDecl = 'transform: ' + camera.affine;
  if (html.includes(affineDecl)) {
    return html.replace(affineDecl, 'transform: ' + camera.original);
  }
  // A pure text run or a flex item never carried the affine string, so the replace above would miss
  // and the element would silently stay unprojected. Put the original transform back on the element
  // instead; without a style attribute there was no transform to restore in the first place.
  if (html.includes('style="')) {
    return html.replace('style="', 'style="transform: ' + camera.original + '; ');
  }
  return html;
}

// Points an element whose camera was declined at the un-stripped copy of its keyframes, so the
// projection survives inside the pose instead of disappearing with the wrapper.
function useProjectedKeyframes(html, computed) {
  const clones = pagxAnimCameraClones();
  let out = html;
  for (const name of animationNamesFor(computed)) {
    if (!clones[name]) continue;
    out = out.replace(
      new RegExp('(animation-name:\\s*' + name + ')(\\s*[;\"])'),
      '$1__pagxCam$2',
    );
  }
  return out;
}

// Whether an ancestor already projects this element (`perspective`) or shares a 3D space with it
// (`transform-style: preserve-3d`). A wrapper is a flat `perspective` box inserted *between* that
// ancestor and the element: the ancestor's camera only applies to its direct children's transforms, so
// the element's pose would stop composing with it and the whole subtree would be flattened out of the
// ancestor's 3D space. Those elements keep the projection inside their own pose instead.
function insideAncestorCamera(el) {
  if (!el || !el.parentElement) return false;
  for (let parent = el.parentElement; parent; parent = parent.parentElement) {
    const style = getComputedStyle(parent);
    const perspective = String(style.getPropertyValue('perspective') || '').trim();
    if (perspective && perspective !== 'none') return true;
    const transformStyle = String(style.getPropertyValue('transform-style') || '').trim();
    if (transformStyle === 'preserve-3d') return true;
  }
  return false;
}

function withPerspectiveCamera(html, opts, computed, staticCamera, el) {
  if (!html) return html;
  if (opts && opts._strippedTransform) return html;
  const distance =
    (staticCamera && staticCamera.distance) || cameraDistanceForElement(computed);
  // A keyframe set that kept its own projection needs no wrapper, so the element can end up with no
  // separable distance at all. It still falls back to the function form, which is an element-level
  // outcome and must be counted here; otherwise a mixed-only element reports zero affected elements.
  const projectedNames = pagxAnimProjectedNames();
  const usesProjectedKeyframes = animationNamesFor(computed).some((name) => projectedNames[name]);
  if (!distance) {
    if (usesProjectedKeyframes) {
      recordCameraSkip('element-keyframes-mixed');
    }
    return html;
  }
  // The wrapper is the only encoding that keeps the projection exact, so an element that cannot get
  // one must keep the projection inside its own pose instead of silently turning orthographic.
  const declined = (reason) => {
    recordCameraSkip(reason);
    return useProjectedKeyframes(restoreProjectedTransform(html, staticCamera), computed);
  };
  if (Math.abs(transformOriginDepth(computed)) > 1e-6) {
    return declined('depth-pivot');
  }
  // A wrapper between an ancestor camera and this element would cut the element out of that camera's
  // 3D space, so the pose keeps its own projection (and the `__pagxCam` clone of its keyframes).
  if (insideAncestorCamera(el)) {
    return declined('ancestor-camera');
  }
  // The same element can play several animations; a wrapper would add a second projection on top of
  // any keyframe set that kept its own `perspective()`, so decline instead of mixing the two modes.
  if (usesProjectedKeyframes) {
    // Element-level key, distinct from the per-block 'keyframes-mixed' so the eval report does not
    // read one block plus one element as two affected elements.
    return declined('element-keyframes-mixed');
  }
  const wrapped = liftBoxOntoCameraWrapper(html, distance, perspectiveOriginXY(computed));
  if (!wrapped) {
    return declined('not-a-sized-div');
  }
  return wrapped;
}

function renderElementBox(el, parentRect, opts, precomputed) {
  opts = TEXT_COLOR_OWNERS.has(el) ? { ...opts, textElement: el } : (opts || {});
  const computed = precomputed || getComputedStyle(el);

  // `display: contents` makes the element generate no box, but its children
  // still participate in the parent's layout. The element's own
  // `getBoundingClientRect()` is 0×0 at its DOM-tree position, which would
  // break every descendant's relative offset if we used it as their parent.
  // Instead, render the children directly into `parentRect` (the element's
  // CSS parent's rect) and drop the host entirely.
  if (computed.display === 'contents') {
    const children = renderChildrenInto(el, parentRect, computed);
    if (TEXT_COLOR_OWNERS.get(el)?.owner !== el) return children;
    const style = buildStyle(0, 0, parentRect.width, parentRect.height, computed, opts);
    return `<div style="${style}">${children}</div>`;
  }

  // Generic CSS `transform` preservation. Any non-identity computed
  // transform (rotate/skew/scale/translate, or any `matrix(...)` form
  // including the one Tailwind synthesises from its utility classes) must
  // be forwarded to the wrapper this element emits — otherwise a
  // `<div class="rotate-45">` lays down as an axis-aligned square instead
  // of the diamond Chromium painted.
  //
  // Strategy: temporarily set the inline `transform` to identity (which
  // out-specifies any class-level rule) so all downstream measurements —
  // this element's `getBoundingClientRect()`, every descendant's rect,
  // every text-line `Range.getClientRects()` — see the unrotated layout.
  // The dispatched renderer then emits an absolutely-positioned wrapper
  // sized to the unrotated box, with the original computed transform
  // string injected back via `buildStyle(opts.transform)`. Reopening the
  // snapshot in a browser reproduces the same visual transform, and the
  // PAGX importer reads the `matrix(...)` form into `Layer.matrix` so
  // `pagx render` agrees pixel-for-pixel.
  //
  // Skipped for `_strippedTransform` re-entries (the recursive call below)
  // and for the CSS-triangle path (`renderBorderTriangle` already bakes
  // the transform into its polygon coordinates) — handled by re-checking
  // the flag rather than guarding here so the shared flow stays simple.
  if (!opts._strippedTransform) {
    const boxTransform = readBoxTransform(computed);
    if (boxTransform) {
      // A transform that carries `perspective()` is split so the projection can move onto a wrapper
      // (`perspective` property), which is the encoding PAGX reproduces exactly.
      const split = splitProjectiveTransform(boxTransform.transform);
      const forwarded = split
        ? { transform: split.affine, transformOrigin: boxTransform.transformOrigin }
        : boxTransform;
      return withStrippedTransform(el, () => render(el, parentRect, {
        ...opts, _strippedTransform: true, transform: forwarded,
      }, getComputedStyle(el)));
    }
  }

  // Direct flex preservation: when the live computed style says this
  // element is a flex container and its children can all participate as
  // flex items, emit it as `display: flex` rather than baking everything
  // into `position: absolute`. This keeps the author's flex-direction/gap/
  // padding/align-items/justify-content verbatim instead of forcing the
  // C++ AbsoluteToFlexInferencePass to re-derive them from box geometry.
  // Layouts that don't qualify (mixed abs+flex children, flex-wrap,
  // asymmetric borders, stray text, display:contents middlemen) fall
  // through to the absolute path below — the inference pass remains a
  // backstop.
  capturePaintGeometry(el, parentRect);
  const flexChildren = SNAPSHOT_CURRENT_STATE || needsNativeControlPaint(el, computed)
    ? null : classifyFlexContainer(el, computed);
  if (flexChildren) {
    return renderFlexContainer(el, parentRect, computed, flexChildren, opts);
  }

  const kind = classify(el, computed);
  if (!kind) return '';

  const rect = el.getBoundingClientRect();
  // An empty leaf with a degenerate rect would render as nothing, so skip
  // it. Flex items are always preserved here (even when both axes collapse
  // to zero) because they still count as siblings for the parent's `gap`
  // accounting and for `justify-content` distribution. Two concrete cases:
  //   - `<div style="flex: 1"></div>` under `align-items: center` reports a
  //     non-zero main-axis size but `height: 0` on the cross axis — keep it
  //     so it can keep pushing its siblings along the main axis.
  //   - An empty `<i>` whose icon-font CSS failed to load reports `0x0`.
  //     The parent flex's `gap: Npx` adds N px between this empty box and
  //     every later sibling; dropping it would silently shift those
  //     siblings, breaking alignment with the source paint.
  // Visibility (`display: none` / `visibility: hidden`) is filtered
  // upstream in `flexItemChildren`, so anything that reaches here is
  // layout-active.
  const rectIsDegenerate = !opts.flexItem && !nonZero(rect);
  if (rectIsDegenerate && !elementHasChildren(el) && !gatherDirectText(el) &&
      !syntheticText(el)) {
    return '';
  }

  const left = rect.left - parentRect.left;
  const top = rect.top - parentRect.top;

  // Pre-pass-tagged icon-font hosts: the inline-icon-fonts pass
  // (lib/icon-font.js) replaced the live `::before` glyph with an inline
  // `<svg>` payload, indexed by id under `data-snapshot-icon-svg-id` /
  // `window.__pagxIconSvgs`. Route to the dedicated renderer ahead of
  // every other branch so we never accidentally fall through to the
  // legacy pseudo-text path (which would emit a font-named `<span>` with
  // the original codepoint alongside the SVG, double-painting the icon).
  // This check is cheap enough — `getAttribute` on a missing attribute
  // returns null without touching the attribute table — to leave outside
  // the kind dispatch.
  if (el.getAttribute && el.getAttribute('data-snapshot-icon-svg-id')) {
    return renderInlineIconSvg(el, parentRect, rect, left, top, computed, opts);
  }

  // Dispatch table for the three kinds with dedicated renderers; the `box`
  // kind has its own bifurcation (text-leaf vs container) handled below.
  const handler = KIND_DISPATCH[kind];
  if (handler) return handler(el, parentRect, rect, left, top, computed, opts);

  // CSS triangle hack (`width:0; height:0` + asymmetric solid borders) doesn't
  // fit any of the box renderers — the host has zero content area but its
  // paint box is filled by border triangles. Emit it as an inline <svg> with
  // one <polygon> per visible side so the shape (and any `transform: rotate`
  // baked into the polygon coordinates) survives the trip to PAGX.
  if (isCssBorderTrianglePattern(el, computed)) {
    return renderBorderTriangle(el, parentRect, rect, left, top, computed, opts);
  }

  // Single-pass childNodes scan: the four branches below all consult
  // `elementHasChildren` and/or `gatherDirectText`. Calling them
  // independently re-walks `childNodes` 3–4 times for every box element on
  // the page. The dispatch and triangle branches above don't need either
  // value (and KIND_DISPATCH covers the most common early-return shapes),
  // so the scan is placed here where every remaining branch will actually
  // use the result.
  const { hasElementChild, directText } = scanChildNodes(el);
  if (!hasElementChild && directText) {
    return renderTextLeaf(el, parentRect, rect, left, top, computed, directText, opts);
  }
  // Icon-font / decorative pseudo case: the host has no DOM children and
  // no direct text, but the stylesheet supplies a `::before`/`::after`
  // content string. Emit that as inner spans so the glyph actually shows
  // up; the container path would otherwise return an empty <div>.
  if (!hasElementChild && hasPseudoContent(el)) {
    return renderPseudoTextLeaf(el, parentRect, rect, left, top, computed, opts);
  }
  // Mixed-style inline text leaf (`<p>NN<span class="text-[28px]">unit</span></p>`
  // and friends). Reconstructs the original inline flow so PAGX's text
  // engine — rather than the snapshot's hard-coded `left` values — owns
  // the inter-run spacing. Without this, font-fallback width drift
  // between the snapshot browser and `pagx render` overlaps adjacent
  // runs (e.g. "22.25" eating its trailing "%"). See
  // `isInlineTextLeafCandidate` for the full rationale.
  if (isInlineTextLeafCandidate(el, computed, hasElementChild)) {
    return renderInlineTextLeaf(el, parentRect, rect, left, top, computed, opts);
  }
  return renderContainer(el, parentRect, rect, left, top, computed, opts);
}

// ===== Main snapshot entry =====

// Read the root scroll position from the actual scrolling element. `window.scrollX/Y`
// normally report the same values, but the element is the more reliable source after a
// direct `scrollTop` / `scrollLeft` assignment and is also available in browser-bundle
// callers that replace `window.scrollTo`.
function readRootScrollOffset() {
  const docEl = document.documentElement;
  const body = document.body;
  const root = document.scrollingElement || docEl || body;
  const finite = (value) => typeof value === 'number' && isFinite(value);
  const windowX = typeof window !== 'undefined'
    ? (finite(window.scrollX) ? window.scrollX : window.pageXOffset)
    : 0;
  const windowY = typeof window !== 'undefined'
    ? (finite(window.scrollY) ? window.scrollY : window.pageYOffset)
    : 0;
  return {
    left: root && finite(root.scrollLeft) ? root.scrollLeft : (finite(windowX) ? windowX : 0),
    top: root && finite(root.scrollTop) ? root.scrollTop : (finite(windowY) ? windowY : 0),
  };
}

// Put the document viewport at its geometric origin without depending solely on
// `window.scrollTo`. A page may enable smooth scrolling, replace that method, or leave a
// pending smooth-scroll animation running after the lazy-content sweep. Directly assigning
// every plausible root scroller is synchronous in Chromium and cancels that residual state.
// The second assignment deliberately follows `window.scrollTo`: if a page replaced the
// method with a no-op (or redirected it elsewhere), the DOM properties remain authoritative.
// Returns the residual offset so the tree walk can still normalise ordinary document-flow
// geometry if a browser refuses the reset for any reason.
function resetRootScroll() {
  const docEl = document.documentElement;
  const body = document.body;
  if (docEl && docEl.style) docEl.style.setProperty('scroll-behavior', 'auto', 'important');
  if (body && body.style) body.style.setProperty('scroll-behavior', 'auto', 'important');

  const roots = [];
  const addRoot = (root) => {
    if (root && roots.indexOf(root) === -1) roots.push(root);
  };
  addRoot(document.scrollingElement);
  addRoot(docEl);
  addRoot(body);
  const assignOrigin = () => {
    for (let i = 0; i < roots.length; i++) {
      try { roots[i].scrollLeft = 0; } catch (_) { /* ignore a read-only host object */ }
      try { roots[i].scrollTop = 0; } catch (_) { /* ignore a read-only host object */ }
    }
  };

  assignOrigin();
  if (typeof window !== 'undefined' && typeof window.scrollTo === 'function') {
    try { window.scrollTo(0, 0); } catch (_) { /* ignore */ }
  }
  assignOrigin();
  return readRootScrollOffset();
}

// `getBoundingClientRect()` is viewport-relative. The normal path resets the root scroll and
// therefore returns the familiar `(0,0,width,height)` rect; using the residual offset here is
// a last-line defence for ordinary flow/absolute content when a hostile host prevents the
// scroll reset. Child rect subtraction remains unchanged because both parent and child are in
// the same viewport coordinate space.
function canvasRootRect(canvasWidth, canvasHeight) {
  const scroll = resetRootScroll();
  return {
    left: -scroll.left,
    top: -scroll.top,
    right: canvasWidth - scroll.left,
    bottom: canvasHeight - scroll.top,
    width: canvasWidth,
    height: canvasHeight,
    x: -scroll.left,
    y: -scroll.top,
  };
}

// Neutralise the <html>/<body> boxes exactly as baseline.js does before it
// captures ground truth: zero <body>'s margin/padding, then zero <html>'s
// margin/padding and force `display: block`. `pagx render` roots at <body> and
// ignores <html> entirely, so any html-level padding/centring/flex the author
// applied must not leak into the measured geometry — otherwise the subset's
// child offsets would be shifted relative to the baseline (which measures with
// <html> neutralised). Scroll is reset to (0,0) so every `getBoundingClientRect`
// lands against the document origin rather than the current viewport. Shared by
// `snapshotMain` and the standalone `measureCanvas` entry so the two always
// agree on the neutralised layout. Keeping this in lock-step with baseline.js
// is what makes the two renders comparable.
function prepareBodyForSnapshot() {
  const body = document.body;
  // Reset the geometric clip-path def registry so a re-run (this function is the
  // registered `takeSnapshot` and may be evaluated more than once per page) does
  // not accumulate defs from a previous pass. `appendGeometricClipPath` fills it
  // during the tree walk; it is flushed into a hidden `<svg>` in the output below.
  window.__pagxClipDefs = [];
  window.__pagxClipDefMap = {};
  body.style.margin = '0';
  body.style.padding = '0';
  // Make <body> a containing block before any measurement runs. The output
  // <style> block pins `body{position:relative}` so that the emitted
  // `position: absolute` children resolve against the body's box; mirror that on
  // the LIVE document here so the source page (where <body> is `position: static`
  // by default) resolves `right`/`bottom` anchors of absolute children against
  // the body rather than the initial containing block, keeping the live
  // measurements and the emitted subset on one origin.
  body.style.position = 'relative';
  const docEl = document.documentElement;
  if (docEl && docEl.style) {
    docEl.style.margin = '0';
    docEl.style.padding = '0';
    docEl.style.display = 'block';
  }
  // Reset before changing animation state, then once more after the layout flush below.
  // The second pass handles scroll anchoring caused by those style/layout changes.
  resetRootScroll();
  // Cancel every running CSS animation so the snapshot measures the element
  // in its base (un-animated) state. Without this, `direction: reverse` and
  // any other non-zero starting phase would shift the element away from its
  // CSS-declared position by the time `getBoundingClientRect()` runs — and
  // the same offset would also surface through `getComputedStyle(.).transform`,
  // so both the `top/left` and the static `transform: matrix(...)` written
  // into the subset would carry the animation offset twice (once baked into
  // the rect, once forwarded as a static transform). The PAGX importer then
  // adds the keyframe channel on top, tripling the offset. CSS animations
  // surface as WAAPI `Animation` objects via `getAnimations()`; calling
  // `cancel()` on each removes the effect from computed style without
  // touching the stylesheet rules, so longhand reads (`animation-name`,
  // `-direction`, `-duration`, …) still resolve correctly when the snapshot
  // walker emits them.
  //
  // The canonical `pagxAnim*` animations the capture layer just installed are
  // cancelled too: the shorthand was written into the element's *inline*
  // `style.animation` (animation-capture.ts), and `cancel()` only stops the
  // running WAAPI effect — it does not erase the inline declaration, so
  // `getComputedStyle(.).animation-name/-direction/-duration/…` still resolve
  // to the captured longhand when `appendAnimation()` later serialises the
  // element. Skipping them here was the source of a "double-write" bug:
  // `direction: reverse` keeps the element pinned at its 100% keyframe (e.g.
  // `translateY(120px)` + `opacity: 0`), so `getBoundingClientRect()` and
  // `getComputedStyle().transform` both reported the offset position and the
  // subset emitted the same translation twice (once as `top`, once as
  // `transform: matrix(...)`).
  try {
    if (typeof document.getAnimations === 'function') {
      const all = document.getAnimations();
      for (let i = 0; i < all.length; i++) {
        try {
          all[i].cancel();
        } catch (_) { /* ignore per-anim failure */ }
      }
    }
  } catch (_) { /* ignore */ }
  // Force layout flush.
  void body.offsetHeight;
  resetRootScroll();
}

// Neutralise the page and return the canvas dimensions the subset will use.
// Exposed as its own entry (see `MEASURE_CANVAS_EXPR`) so the snapshot runner
// can resize the browser viewport to this canvas *before* it measures element
// geometry — matching baseline.js, which resizes to the same box before it
// screenshots. Without that resize, any element whose containing block is the
// initial containing block (a `position: absolute` box anchored by
// `right`/`bottom` with no positioned ancestor, `position: fixed`, or a
// `vw`/`vh` length) would resolve against the default 1400x900 viewport and
// land at coordinates the body-rooted `pagx render` can't reproduce.
//
// We deliberately do NOT consult `document.documentElement.scrollWidth/
// scrollHeight` here — the root element is sized to the viewport whenever the
// body is smaller, so a phone-sized mock (`<body style="width: 375px; height:
// 812px">`) would otherwise be inflated to the viewport and rendered as a tiny
// island in the top-left corner. `body.scrollWidth/scrollHeight` already
// includes any child content that overflows past the body's declared size, so
// it correctly captures both fixed-size mocks and fluid pages whose content
// extends past the viewport.
function measureCanvas() {
  prepareBodyForSnapshot();
  const body = document.body;
  const bodyRect = body.getBoundingClientRect();
  // `prepareBodyForSnapshot` forces an inline `position: relative` on the live
  // <body> so that `right`/`bottom`-anchored absolute children resolve against
  // the body (not the initial containing block) during the emission walk. But
  // that role change also makes every body-anchored `position: absolute` child
  // part of the body's scrollable overflow, so `scrollWidth`/`scrollHeight`
  // would grow to include any such child that overflows the body's own box —
  // e.g. a bottom-pinned nav bar whose inner content is wider than the bar,
  // which inflates the canvas past the body (weibo: 390x780 -> 422x796).
  //
  // The canvas must match the eval baseline's screenshot clip, and baseline.js
  // measures `body.scrollWidth/scrollHeight` WITHOUT injecting any position (it
  // only zeroes margin/padding), i.e. against the body's *authored* position.
  // Mirror that here: drop the injected inline `relative` for the scroll read so
  // the body falls back to its authored containing-block role (`static` unless
  // the page's own CSS set it otherwise). In-flow content that overflows the
  // declared size (fixed-size mocks, fluid feeds) still grows the canvas, while
  // an absolute child whose containing block is the initial containing block —
  // not the body — no longer does. The injected `relative` is restored right
  // afterward so the tree walk keeps its body-anchored geometry.
  const savedPosition = body.style.position;
  body.style.position = '';
  void body.offsetHeight;
  let width = Math.max(body.scrollWidth, Math.round(bodyRect.width));
  let height = Math.max(body.scrollHeight, Math.round(bodyRect.height));
  // Fixed-canvas mocks routinely position EVERY child out of flow
  // (`.stage { position: absolute; width: 672px; height: 480px }` with nothing
  // else in the body). An out-of-flow child contributes no content size to its
  // parent, and the scroll read above deliberately drops the injected
  // `relative` so the body is back to its authored `static` role — which takes
  // those children out of its scrollable overflow too. Both `scrollHeight` and
  // `getBoundingClientRect().height` then read 0 even though the page paints
  // normally in a browser. A zero canvas emits an empty <body> and the importer
  // rejects the subset outright, so fall back to the union of the visible boxes
  // — for the mock above that recovers exactly 672x480.
  //
  // `documentElement` is NOT a usable fallback here for the reason above: it is
  // stretched to the viewport, so it would report the 1400x900 default rather
  // than the design's own canvas. Each axis falls back independently: a body
  // can collapse on the block axis alone (the common case, since the inline
  // axis is filled by the containing block).
  if (width <= 0 || height <= 0) {
    const content = visibleContentExtent();
    if (width <= 0 && content.right > 0) width = Math.ceil(content.right);
    if (height <= 0 && content.bottom > 0) height = Math.ceil(content.bottom);
  }
  // Clamp the canvas to a renderable maximum. Infinite-scroll feeds inflate the
  // body far past what a single GL render surface can hold; MAX_CAPTURE_HEIGHT_PX
  // (embedded as a literal in PAYLOAD_CONSTANTS_SRC) keeps the output renderable
  // and matches the same clamp baseline.js applies, so the two stay aligned.
  height = Math.min(MAX_CAPTURE_HEIGHT_PX, height);
  body.style.position = savedPosition;
  void body.offsetHeight;
  resetRootScroll();
  return { width, height };
}

// Far edges of every painted box in the body, measured from the canvas origin.
// Only consulted when the body's own box has collapsed (see `measureCanvas`),
// so the O(n) walk never runs for a page that measures normally.
//
// Rects are viewport-relative and the root scroll is already pinned to (0,0) by
// `prepareBodyForSnapshot`, so `right`/`bottom` are already canvas coordinates.
// Only the far edges matter: the canvas always starts at the origin, and a
// child at a negative offset is clipped by `pagx render` the same way the
// browser clips it above/left of the body.
//
// Visibility uses the same `isVisible` predicate as the snapshot walker — and
// passes `el` so a capture-animated element whose resting state is
// `opacity: 0` / `visibility: hidden` still counts, matching what the walker
// will emit. A genuinely hidden subtree cannot inflate the canvas.
// `getElementsByTagName('*')` does not descend into shadow roots, matching the
// walker's own reach.
function visibleContentExtent() {
  let right = 0;
  let bottom = 0;
  const body = document.body;
  if (!body) return { right, bottom };
  const all = body.getElementsByTagName('*');
  for (let i = 0; i < all.length; i++) {
    const el = all[i];
    const computed = getComputedStyle(el);
    if (!isVisible(computed, el)) continue;
    const rect = el.getBoundingClientRect();
    if (!nonZero(rect)) continue;
    if (rect.right > right) right = rect.right;
    if (rect.bottom > bottom) bottom = rect.bottom;
  }
  return { right, bottom };
}

// Computed resting colors cannot distinguish inheritance from an equal class or
// inline declaration. Probe all color-track roots in two batches after cancelling
// animations. A nested track owns its own subtree regardless of its timing.
function collectTextColorOwners(body) {
  if (!TEXT_COLOR_ANIMATIONS.size) return;
  const roots = new Map();
  const candidates = new Map();
  for (const el of body.querySelectorAll('*')) {
    const computed = getComputedStyle(el);
    const ownTrack = animationNamesFor(computed).some(name => TEXT_COLOR_ANIMATIONS.has(name));
    const owner = ownTrack ? el : candidates.get(el.parentElement)?.owner;
    if (!owner) continue;
    if (ownTrack) roots.set(el, el.getAttribute('style'));
    candidates.set(el, { owner, color: computed.color, follows: true });
  }
  if (!roots.size) return;
  const blocker = document.createElement('style');
  blocker.textContent = '* { transition: none !important }';
  document.head.appendChild(blocker);
  try {
    for (const probe of ['rgb(1, 67, 137)', 'rgb(241, 109, 3)']) {
      for (const el of roots.keys()) el.style.setProperty('color', probe, 'important');
      for (const [el, record] of candidates) {
        if (getComputedStyle(el).color !== probe) record.follows = false;
      }
    }
    for (const [el, record] of candidates) {
      const root = candidates.get(record.owner);
      if (!root.follows) {
        if (el === record.owner) PAINT_CAPTURE.warnings.push('html-snapshot: could not verify text color inheritance');
        continue;
      }
      if (record.follows && record.color === root.color &&
          (el === record.owner || TEXT_COLOR_OWNERS.get(el.parentElement)?.owner === record.owner)) {
        TEXT_COLOR_OWNERS.set(el, record);
      } else if (TEXT_COLOR_OWNERS.get(el.parentElement)?.owner) {
        // Keep the first static override even when its value matches the parent.
        TEXT_COLOR_OWNERS.set(el, { owner: null, color: record.color });
      }
    }
  } finally {
    for (const [el, style] of roots) {
      if (style == null) el.removeAttribute('style');
      else el.setAttribute('style', style);
    }
    // Resolve the restored colors before allowing transitions again.
    for (const el of roots.keys()) void getComputedStyle(el).color;
    blocker.remove();
  }
}

function snapshotMainImpl(opts) {
  opts = opts || {};
  // Rewrite captured keyframes that carry their own `perspective()` into the camera-wrapper form
  // before any element is rendered: the elements consult `pagxAnimCameras()` while emitting.
  const keyframeNode = document.getElementById('__pagx_anim_keyframes');
  // Read the sampler's canonical tracks once. Only a color track moves text paint onto
  // a wrapper. Opacity and background-color must leave the text's own paint intact.
  TEXT_COLOR_ANIMATIONS.clear();
  TEXT_COLOR_OWNERS.clear();
  const sheet = keyframeNode && keyframeNode.tagName === 'STYLE' && keyframeNode.sheet;
  if (sheet) {
    for (const rule of sheet.cssRules) {
      if (!rule.name || !rule.name.startsWith('pagxAnim') || !rule.cssRules) continue;
      if (Array.from(rule.cssRules).some(stop => stop.style?.getPropertyValue('color'))) {
        TEXT_COLOR_ANIMATIONS.add(rule.name);
      }
    }
  }
  // Per-run registries: reset both here so the ordering stays visible in one place (the keyframe
  // walker only reads them).
  window.__pagxCameraSkips = {};
  window.__pagxAnimCameras = {};
  window.__pagxAnimKeyframesText = rewritePerspectiveKeyframes(
    keyframeNode && keyframeNode.textContent ? keyframeNode.textContent : '',
  );
  if (SNAPSHOT_CURRENT_STATE) {
    window.__pagxClipDefs = [];
    window.__pagxClipDefMap = {};
    const full = opts.extent === 'document';
    const width = full ? Math.max(innerWidth, document.documentElement.scrollWidth) : innerWidth;
    const height = full ? Math.max(innerHeight, document.documentElement.scrollHeight) : innerHeight;
    if (full && height > MAX_CAPTURE_HEIGHT_PX) {
      throw new Error(`Current document height ${height}px exceeds the ${MAX_CAPTURE_HEIGHT_PX}px capture limit`);
    }
    const origin = { left: full ? -scrollX : 0, top: full ? -scrollY : 0, width, height };
    const htmlStyle = getComputedStyle(document.documentElement);
    const bodyStyle = getComputedStyle(document.body);
    const propagatesBody = ['rgba(0, 0, 0, 0)', 'transparent'].includes(htmlStyle.backgroundColor) &&
      htmlStyle.backgroundImage === 'none';
    const backgroundNode = propagatesBody ? document.body : document.documentElement;
    const backgroundColor = propagatesBody ? bodyStyle.backgroundColor : htmlStyle.backgroundColor;
    // Chromium's default canvas is white. A propagated body/root color paints
    // that canvas once, rather than a second time inside the body's box.
    const pixel = document.createElement('canvas');
    pixel.width = pixel.height = 1;
    const ctx = pixel.getContext('2d');
    ctx.fillStyle = '#fff'; ctx.fillRect(0, 0, 1, 1);
    ctx.fillStyle = backgroundColor; ctx.fillRect(0, 0, 1, 1);
    const rgba = ctx.getImageData(0, 0, 1, 1).data;
    const rootBackground = `rgb(${rgba[0]}, ${rgba[1]}, ${rgba[2]})`;
    const savedColor = backgroundNode.style.getPropertyValue('background-color');
    const savedPriority = backgroundNode.style.getPropertyPriority('background-color');
    backgroundNode.style.setProperty('background-color', 'transparent', 'important');
    let content;
    let scene;
    try {
      beginPaintCapture(document.documentElement);
      scene = buildPaintScene(render(document.documentElement, origin));
      content = serializePaintScene(scene);
    }
    finally {
      if (savedColor) backgroundNode.style.setProperty('background-color', savedColor, savedPriority);
      else backgroundNode.style.removeProperty('background-color');
    }
    const defs = (window.__pagxClipDefs || []).join('');
    return { width, height, sourceTree: scene.sources, html: `<!DOCTYPE html><html><head><style>` +
      `div,span,img,svg,body{box-sizing:border-box}body{margin:0;padding:0;position:relative}` +
      collectCarryOverFontFaces(document.styleSheets, document.baseURI, true).map(fontFaceRuleCss).join('') +
      `</style></head><body data-pagx-capture-mode="current-state" style="width:${width}px;height:${height}px;overflow:hidden;background-color:${rootBackground}">` +
      (defs ? `<svg width="0" height="0" style="display:none"><defs>${defs}</defs></svg>` : '') +
      content + '</body></html>' };
  }
  // Neutralise the page and measure the canvas. When the runner has already
  // resized the viewport to the canvas (the normal split-payload path) it
  // passes the dimensions it measured *before* the resize via
  // `opts.canvasWidth/canvasHeight`; we honour those so the emitted canvas
  // matches the baseline's screenshot clip exactly, since re-measuring after
  // the resize's reflow could drift by a pixel. Standalone callers (the
  // browser bundle) pass nothing and we fall back to the fresh measurement.
  const measured = measureCanvas();
  const body = document.body;
  beginPaintCapture(body);
  collectTextColorOwners(body);
  const canvasWidth = (typeof opts.canvasWidth === 'number' && opts.canvasWidth > 0)
    ? opts.canvasWidth : measured.width;
  const canvasHeight = (typeof opts.canvasHeight === 'number' && opts.canvasHeight > 0)
    ? opts.canvasHeight : measured.height;

  // Measure the body's children against the canvas origin (0,0), NOT against
  // `bodyRect`. When a block child's vertical margin collapses through the
  // body (CSS parent/first-child margin collapsing: no border/padding/BFC
  // separates them), the collapsed margin is hoisted ABOVE the body, so
  // `bodyRect.top` is pushed down by that amount while the child's own rect
  // stays pinned to the body edge — the rect difference then reads 0 and the
  // visual gap is lost (e.g. `margin: 20px auto` centred a box horizontally
  // but dropped its 20px top offset). The baseline captures from the canvas
  // origin with the body's background propagated into that hoisted-margin
  // band, and `pagx render` roots the body at (0,0), so anchoring children at
  // the canvas origin reproduces the collapsed margin as leading space and
  // keeps the subset aligned with the baseline. `bodyRect.left` is always 0
  // here (block body, zeroed margin), so the horizontal axis is unaffected.
  const rootOrigin = canvasRootRect(canvasWidth, canvasHeight);
  const scene = buildPaintScene(renderChildrenInto(body, rootOrigin, getComputedStyle(body)));
  const content = serializePaintScene(scene);

  const title = (document.title || '').trim();
  const bodyComputed = getComputedStyle(body);
  const bodyBg = bodyComputed.getPropertyValue('background-color').trim();
  const bodyBgImage = normalizeBackgroundImage(
    bodyComputed.getPropertyValue('background-image').trim(),
  );
  const bodyStyle = [
    `width: ${canvasWidth}px`,
    `height: ${canvasHeight}px`,
  ];
  if (bodyBg && !['rgba(0, 0, 0, 0)', 'transparent'].includes(bodyBg)) {
    bodyStyle.push(`background-color: ${bodyBg}`);
  }
  // Body-level gradient (e.g. a full-page hero backdrop) would otherwise be
  // lost because the snapshot's <body> only emits sizing + background-color.
  if (bodyBgImage) {
    bodyStyle.push(`background-image: ${bodyBgImage}`);
  }
  // A camera declared on `<body>` projects its direct children. The snapshot's `<body>` otherwise only
  // carries sizing + background, so the camera has to be forwarded here or the whole page renders
  // without perspective.
  const bodyPerspective = bodyComputed.getPropertyValue('perspective').trim();
  if (bodyPerspective && bodyPerspective !== 'none') {
    bodyStyle.push(`perspective: ${bodyPerspective}`);
    const bodyPerspectiveOrigin = bodyComputed.getPropertyValue('perspective-origin').trim();
    // A centre-pointed camera is the initial value, so it is left out to keep the subset clean. The
    // reference box here is the emitted <body> (canvas-sized, see the width/height above), not the
    // live body's own rect: a body that collapsed to zero height would otherwise look off-centre
    // while its px value is in fact the live centre, and dropping it would move the vanishing point.
    if (bodyPerspectiveOrigin &&
        !perspectiveOriginAtBoxCentre(bodyPerspectiveOrigin, canvasWidth, canvasHeight)) {
      bodyStyle.push(`perspective-origin: ${bodyPerspectiveOrigin}`);
    }
  }

  // The <style> block centralises four rendering invariants that the
  // user-agent doesn't supply by default — without them, opening the
  // snapshot in a browser diverges from both the original page and `pagx
  // render`'s output:
  //   - `box-sizing: border-box` on every box matches the semantics of
  //     `getBoundingClientRect()` (the source for our `width`/`height`):
  //     we record padded/bordered extents, so the browser default
  //     `content-box` would re-add padding on top and inflate every
  //     wrapper. The pagx importer already treats border-box as the
  //     default (HTMLStyleResolver.cpp), so this is purely browser-side
  //     parity.
  //   - `margin: 0` / `padding: 0` on <body> cancel the user-agent 8px
  //     body margin. The snapshot script already zeroes them on the live
  //     DOM before measuring; without echoing that into the output, every
  //     absolute child reads 8 px short on both axes when re-opened.
  //   - `position: relative` on <body> makes it a containing block.
  //     Otherwise our `position: absolute` children resolve to the initial
  //     containing block (the viewport) and escape the body's coordinate
  //     system.
  //   - `<html>` becomes a flex container that centres <body> horizontally
  //     and pads it vertically. Without this, opening the snapshot in a
  //     viewport wider/taller than the captured canvas left the body at
  //     (0, 0) — any `box-shadow` extending above/left of the body (e.g. a
  //     phone-frame's outer ring drawn at y = -12) would be clipped by the
  //     browser viewport. Using flex on <html> doesn't change <body>'s
  //     measured rect, so the pagx importer (which roots at <body> and
  //     ignores <html>) still sees the same canvas.
  // Element selectors inside a single `<style>` block are inside the
  // subset (`spec/html_subset.md` §3.3); the pagx importer parses them,
  // applies the (no-op) declarations, and drops the `<style>` element.
  let styleBlock =
    'div,span,img,svg,body{box-sizing:border-box}' +
    'html{min-height:100vh;display:flex;justify-content:center;' +
    'align-items:flex-start;padding:32px 0}' +
    'body{margin:0;padding:0;position:relative;flex-shrink:0}';

  // animation-capture.ts (run before this snapshot) stashes the canonical
  // `@keyframes` it synthesised in a dedicated <style id="__pagx_anim_keyframes">.
  // Fold them into the single output <style> so the importer's
  // StyleSheetCollectorPass picks them up alongside the `animation-*` longhands
  // that appendAnimation() forwarded onto each element. The block is appended
  // (not prepended) so element selectors above keep their precedence.
  const animKeyframesText = window.__pagxAnimKeyframesText || '';
  if (animKeyframesText) {
    styleBlock += animKeyframesText.trim();
  }

  // Carry the page's web fonts over as `@font-face` rules, either pointing at the absolute
  // file path (the same form local images take) or re-using the rule's own `data:` URI. The
  // importer registers both under the CSS family, so the subset keeps the authored name for
  // every face instead of losing it with the cascade. The weight and style descriptors go
  // with them: a family declared with a single 700 face answers the page's 400 text with
  // those outlines, and the subset has to reproduce that choice rather than imply a regular
  // cut the page never had.
  for (const face of collectCarryOverFontFaces(document.styleSheets, document.baseURI, true)) {
    styleBlock += fontFaceRuleCss(face);
  }

  // Flush the synthesized geometric-clip-path `<clipPath>` defs into a single
  // hidden `<svg>` at the top of <body>. `display:none` keeps it out of the
  // browser preview render, but the pagx importer's `collectSharedDefs` still
  // indexes every id under a `<defs>` from the parsed DOM, so the `url(#pagxClipN)`
  // rewrites resolve into contour masks. Coordinates are in userSpaceOnUse
  // border-box pixels, which is also how a browser applies the url() clip.
  const clipDefs = (window.__pagxClipDefs && window.__pagxClipDefs.length)
    ? window.__pagxClipDefs : [];
  const clipDefsSvg = clipDefs.length
    ? '<svg xmlns="http://www.w3.org/2000/svg" width="0" height="0" ' +
      'style="display:none" aria-hidden="true"><defs>' + clipDefs.join('') +
      '</defs></svg>\n'
    : '';

  return {
    html:
`<!DOCTYPE html>
<html>
  <head>
    <title>${title.replace(/</g, '&lt;').replace(/&/g, '&amp;')}</title>
    <style>${styleBlock}</style>
  </head>
  <body data-pagx-paint-order="fixed" style="${bodyStyle.join('; ')}">
${clipDefsSvg}${content}
  </body>
</html>
`,
    width: canvasWidth,
    height: canvasHeight,
    sourceTree: scene.sources,
    // Per-reason counts of perspective elements that kept the function form (see recordCameraSkip).
    cameraSkips: pagxCameraSkips(),
  };
}

// Standalone/browser-bundle callers may skip the optional image-inlining
// pre-pass. Normalise source-less placeholders here as a final safety net,
// then always restore the live DOM once the flat snapshot has been built.
function snapshotMain(opts) {
  const previous = SNAPSHOT_REFERENCE;
  if (opts?.reference) SNAPSHOT_REFERENCE = opts.reference;
  try { return snapshotWithPaint(opts); }
  finally { SNAPSHOT_REFERENCE = previous; }
}

function snapshotWithPaint(opts) {
  if (opts && opts.mode === 'current-state') {
    SNAPSHOT_CURRENT_STATE = true;
    try {
      const result = snapshotMainImpl(opts);
      result.warnings = [...new Set([...(window.__pagxTextLayoutWarnings || []), ...PAINT_CAPTURE.warnings])];
      return result;
    }
    finally { SNAPSHOT_CURRENT_STATE = false; endPaintCapture(); }
  }
  normalizeEmptyImagePlaceholders();
  window.__pagxInitialRunsUsed = new WeakSet();
  try {
    const result = snapshotMainImpl(opts);
    for (const entry of window.__pagxInitialHosts || []) {
      if (paintSource(entry.node) &&
          entry.runs.some((run) => !window.__pagxInitialRunsUsed.has(run))) {
        PAINT_CAPTURE.warnings.push('html-snapshot: text: first-letter on <' +
          entry.node.tagName.toLowerCase() + '> could not be mapped to emitted DOM text ' +
          '(including generated content); its pseudo style may be missing');
      }
    }
    result.warnings = [...new Set([
      ...(window.__pagxTextLayoutWarnings || []), ...PAINT_CAPTURE.warnings,
    ])];
    return result;
  } finally {
    endPaintCapture();
    restoreEmptyImagePlaceholders();
  }
}

// ===== Browser-side preamble (constants embedded as raw JS source) =====

// All values that can't be cleanly JSON-serialised — Sets, Maps, the
// SIDE_OVERLAY object full of arrow functions, the STYLE_SCHEMA table whose
// `normalize` slots reference helper functions, and the KIND_DISPATCH
// table — are emitted as JS source. Function names referenced here resolve
// via JavaScript's function-declaration hoisting inside the IIFE: the
// helpers are concatenated into the same scope and become visible at the
// top of execution regardless of their textual position.
const PAYLOAD_CONSTANTS_SRC = `
${PAINT_PLAN_CONSTANTS_SRC}
let SNAPSHOT_CURRENT_STATE = false;
let SNAPSHOT_REFERENCE = value => value;
const DROP_TAGS = new Set(${DROP_TAG_NAMES_JSON});

const MAX_CAPTURE_HEIGHT_PX = ${MAX_CAPTURE_HEIGHT_PX_NODE};

const BOUNDARY_SPACE = '\\u00a0';

const NAME_ANCHOR_ATTR = '${NAME_ANCHOR_ATTR}';

const INTRINSIC_WIDTH_ATTR = '${INTRINSIC_WIDTH_ATTR}';

// Browser-scope twin of the module-level COLLAPSIBLE_WS (whitespace collapse
// that spares NBSP; see the module-level declaration for the rationale). The
// raw-JS helpers below run inside this IIFE, so they resolve this payload-side
// const rather than the TS module one.
const COLLAPSIBLE_WS = /[^\\S\\u00a0]+/g;

const INLINE_RUN_TAGS = new Set(['span', 'a']);

const INLINE_BY_DEFAULT_TAGS = new Set([
  'span', 'a', 'b', 'i', 'em', 'strong', 'small', 'big', 'sub', 'sup',
  'mark', 'time', 'abbr', 'cite', 'code', 'kbd', 'samp', 'var', 'q', 's',
  'u', 'del', 'ins', 'dfn', 'bdo', 'bdi', 'wbr', 'ruby', 'rt', 'rp',
]);

const NON_TEXT_INPUT_TYPES = new Set([
  'checkbox', 'radio', 'file', 'range', 'color', 'image', 'hidden',
  'date', 'datetime-local', 'month', 'time', 'week',
]);

const SIDES = ['top', 'right', 'bottom', 'left'];

const SIDE_OVERLAY = {
  top:    (w, h, t) => ({ left: 0,                  top: 0,                  w: w, h: t }),
  bottom: (w, h, t) => ({ left: 0,                  top: Math.max(0, h - t), w: w, h: t }),
  left:   (w, h, t) => ({ left: 0,                  top: 0,                  w: t, h: h }),
  right:  (w, h, t) => ({ left: Math.max(0, w - t), top: 0,                  w: t, h: h }),
};

const ALIGN_ITEMS_OK = new Set(['stretch', 'center', 'flex-start', 'flex-end']);
const JUSTIFY_CONTENT_OK = new Set([
  'flex-start', 'flex-end', 'center',
  'space-between', 'space-around', 'space-evenly',
]);
const ALIGN_ITEMS_ALIAS = new Map([
  ['start', 'flex-start'],
  ['end', 'flex-end'],
  ['self-start', 'flex-start'],
  ['self-end', 'flex-end'],
  ['normal', 'stretch'],
]);
const JUSTIFY_CONTENT_ALIAS = new Map([
  ['start', 'flex-start'],
  ['end', 'flex-end'],
  ['left', 'flex-start'],
  ['right', 'flex-end'],
  ['normal', 'flex-start'],
]);

const TEXT_COLOR_ANIMATIONS = new Set();
const TEXT_COLOR_OWNERS = new Map();
const STYLE_SCHEMA = [
  { prop: 'background-color', scope: 'box',  defaults: ['rgba(0, 0, 0, 0)', 'transparent'] },
  { prop: 'background-image', scope: 'box',  defaults: ['none'], normalize: normalizeBackgroundImage },
  { prop: 'background-clip',  scope: 'box',  defaults: ['border-box'], normalize: normalizeBackgroundClip },
  // background-blend-mode blends an element's background layers (image/gradient over
  // background-color) among themselves. The importer maps a non-default value onto the
  // gradient/image Fill's blendMode and keeps the background-color Fill underneath so the
  // blend has a backdrop (the inverse of a plain opaque gradient that would hide the colour).
  { prop: 'background-blend-mode', scope: 'box', defaults: ['normal'] },
  { prop: 'border-radius',    scope: 'box',  defaults: ['0px', '0px 0px 0px 0px'], normalize: normalizeBorderRadius },
  { prop: 'overflow',         scope: 'box',  defaults: ['visible'], normalize: normalizeOverflow },
  { prop: 'opacity',          scope: 'box',  defaults: ['1'] },
  { prop: 'filter',           scope: 'box',  defaults: ['none'] },
  { prop: 'backdrop-filter',  scope: 'box',  defaults: ['none'] },
  { prop: 'mix-blend-mode',   scope: 'box',  defaults: ['normal'] },
  // Alpha / luminance masks (mask-image: url(data:image/svg+xml,...)) and the
  // mask-mode / mask-size / mask-position / mask-repeat descriptors the HTML
  // exporter emits alongside them. The importer rebuilds a PAGX mask layer from
  // the data-URI SVG (the inverse of HTMLWriter::writeMaskCSS), so the whole
  // group must survive the snapshot. mask-image defaults to none and is dropped;
  // the descriptors are forwarded only when the element actually carries a mask,
  // gated by appendMaskFitting below (they are noise on unmasked boxes).
  { prop: 'mask-image',       scope: 'box',  defaults: ['none'], normalize: normalizeMaskImage },
  // clip-path: url(#id) references a hidden clipPath def the snapshot keeps as an
  // inline svg; the importer resolves the def into a contour mask layer (the
  // inverse of HTMLWriter::writeClipDef). CSS basic shapes (polygon/path/circle/
  // ellipse/inset) are also kept and rebuilt into the same contour mask by the
  // importer; other clip-path values collapse to '' so the defaults filter drops them.
  { prop: 'clip-path',        scope: 'box',  defaults: ['none'], normalize: normalizeClipPath },
  // The perspective declaration on this element is a camera for its children; the importer gives them
  // a camera wrapper layer that carries it, so no child pose mixes in the parent projection.
  { prop: 'perspective',      scope: 'box',  defaults: ['none'] },
  // The vanishing point of the camera above; it is kept together with the distance so the independent
  // camera wrapper layer can express the parent projection, and must survive for authored origins. Chromium's computed value is in px, so the centre
  // (the initial 50% 50%) is recognised by value against the element's own box, not by this string.
  { prop: 'perspective-origin', scope: 'box', defaults: ['50% 50%'], defaultsToBoxCentre: true },
  { prop: 'color',                 scope: 'text', defaults: ['rgb(0, 0, 0)'] },
  { prop: 'font-family',           scope: 'text', normalize: normalizeFontFamily },
  { prop: 'font-size',             scope: 'text' },
  { prop: 'font-variation-settings', scope: 'text', normalize: normalizeFontFamily },
  { prop: 'font-weight',           scope: 'text' },
  { prop: 'font-style',            scope: 'text' },
  { prop: 'font-stretch',          scope: 'text', defaults: ['normal', '100%'] },
  { prop: 'letter-spacing',        scope: 'text', defaults: ['normal', '0px'] },
  { prop: 'line-height',           scope: 'text' },
  { prop: 'text-align',            scope: 'text', defaults: ['start', 'left'] },
  { prop: 'text-decoration-line',  scope: 'text', defaults: ['none'], outProp: 'text-decoration' },
  { prop: 'text-decoration-color', scope: 'text', defaults: ['currentcolor'], skipIfEqualsTextColor: true },
  { prop: 'white-space',           scope: 'text', defaults: ['normal'] },
  { prop: 'writing-mode',          scope: 'text', defaults: ['horizontal-tb'], normalize: normalizeWritingMode },
];
const STYLE_SCHEMA_BY_PROP = new Map(STYLE_SCHEMA.map((e) => [e.prop, e]));
const STYLE_SCHEMA_BOX = STYLE_SCHEMA.filter((e) => e.scope === 'box');
const STYLE_SCHEMA_TEXT = STYLE_SCHEMA.filter((e) => e.scope === 'text');

const KIND_DISPATCH = { svg: renderSvg, img: renderImg, canvas: renderCanvas, text: renderTextInput, control: renderControlPaint };
`;

// ===== Payload assembly =====

// Order matters only for runtime visibility of CONST initialisers; the
// helper function declarations are hoisted to the top of the IIFE scope, so
// references from inside the constants block (e.g. STYLE_SCHEMA's
// `normalize: normalizeFontFamily`) resolve correctly even though the
// helpers' source text appears below the constants in the concatenated
// payload.
const HELPER_FNS = [
  collectLanguage,
  escapeSingleQuotedAttr,
  buildLanguageAttribute,
  cameraRegistry,
  recordCameraSkip,
  animationNamesFor,
  collectTextColorOwners,
  pagxCameraSkips,
  pagxAnimProjectedNames,
  pagxAnimCameraClones,
  restoreProjectedTransform,
  useProjectedKeyframes,
  pagxAnimCameras,
  parseMatrix3DValues,
  invert3x3,
  hasProjectionRow,
  splitProjectiveTransform,
  liftBoxOntoCameraWrapper,
  rewritePerspectiveKeyframes,
  cameraDistanceForElement,
  staticCameraFor,
  transformOriginDepth,
  perspectiveOriginXY,
  insideAncestorCamera,
  withPerspectiveCamera,
  normalizeFontFamily,
  normalizeOverflow,
  normalizeBorderRadius,
  normalizeBackgroundImage,
  normalizeMaskImage,
  normalizeBackgroundClip,
  normalizeClipPath,
  pagxClipNum,
  pagxClipSplitTop,
  pagxEvalLengthPx,
  pagxParseClipShape,
  pagxClipRefRect,
  pagxClipPosition,
  pagxClipRadius,
  pagxClipShapeToInner,
  pagxClipPathInnerMarkup,
  appendGeometricClipPath,
  normalizeWritingMode,
  roundPx,
  px,
  pinnedAxisSize,
  formatFlexGrow,
  canForwardFlexGrow,
  escapeHtml,
  joinStyles,
  withNowrap,
  paddingShorthand,
  nonZero,
  hasPagxAnimation,
  hasHiddenAnimatedAncestor,
  isVisible,
  readNum,
  readBox,
  readPadding,
  readMargin,
  borderWidthOf,
  readBorderSide,
  paddingBoxOrigin,
  isUniformBorder,
  hasAnyBorder,
  resolveZIndex,
  paintBand,
  paintOrder,
  gatherDirectText,
  elementHasChildren,
  scanChildNodes,
  firstTextNodeChild,
  pseudoText,
  hasPseudoContent,
  imgSrc,
  normalizeEmptyImagePlaceholders,
  restoreEmptyImagePlaceholders,
  imgAlt,
  syntheticText,
  needsNativeControlPaint,
  renderControlPaint,
  applyTextTransform,
  classify,
  perspectiveOriginAtBoxCentre,
  appendStyleProp,
  snapshotFontFamily,
  fontMatchRange,
  fontMatchCompare,
  appendBorder,
  appendBoxShadow,
  appendAnimation,
  resolveTextStroke,
  appendTextStroke,
  appendTextShadow,
  appendBackgroundImageFitting,
  appendMaskFitting,
  buildStyle,
  readCornerRadii,
  roundedUniformBorderSvg,
  dashedBorderSideSvg,
  borderOverlayHTML,
  colorAlpha,
  transformOriginXY,
  transformMatrix,
  readInlineTransform,
  readBoxTransform,
  withStrippedTransform,
  isCssBorderTrianglePattern,
  renderBorderTriangle,
  imageInnerStyle,
  replacedImageStyle,
  isSvgSource,
  freezeSvg,
  textFragmentStyle,
  mapLayoutText,
  initialLayoutForText,
  textLayoutWarning,
  measuredTextFragments,
  snapshotTextFragments,
  mergeRectsOnSameLine,
  splitTextNodeIntoLines,
  isInlineLevelSibling,
  boundarySpacePreservation,
  emitTextSpans,
  emitVerticalTextSpans,
  hasBoxVisualsForInline,
  multiplyColorAlpha,
  resolveInlineTextValue,
  isInlineRunChild,
  isIntrinsicWidthInlineRunChild,
  isInlineTextLeafCandidate,
  flexCharCarriesReveal,
  emitInlineRunMarkup,
  hasAuthorDefinedFlexSize,
  isPureInlineTextLeaf,
  inlineBoxLineRects,
  emitInlineBoxFragments,
  renderInlineTextLeaf,
  flexMainGapPx,
  collectFlexProps,
  isMultiLineTextLeafItem,
  flexItemChildren,
  isFlexLayoutFaithful,
  shouldPinFlexGrowItems,
  effectiveFlexAlignItems,
  flexItemCrossMargins,
  isFlexCrossAxisFaithful,
  classifyFlexContainer,
  renderSvg,
  renderInlineIconSvg,
  renderBoxedReplaced,
  forwardDataAttrs,
  renderImg,
  renderCanvas,
  renderTextInput,
  textLeafInnerLayout,
  renderTextLeaf,
  renderPseudoTextLeaf,
  renderFlexTextItem,
  renderFlexContainer,
  isIntrinsicInlineContentWidth,
  renderContainer,
  renderChildrenInto,
  stripNameAnchor,
  applyLayerName,
  renderElementBox,
  render,
  readRootScrollOffset,
  resetRootScroll,
  canvasRootRect,
  prepareBodyForSnapshot,
  visibleContentExtent,
  measureCanvas,
  cssQuotedString,
  fontFaceRuleCss,
  normalizeFontFaceWeight,
  normalizeFontFaceStyle,
  collectCarryOverFontFaces,
  snapshotMainImpl,
  snapshotWithPaint,
  snapshotMain,
];

const HELPERS_SRC = PAINT_PLAN_HELPERS_SRC + '\n\n' + HELPER_FNS.map((fn) => fn.toString()).join('\n\n');

// Single-shot browser-side payload. `page.evaluate` accepts a string and
// will return whatever the expression evaluates to, so the IIFE simply
// returns `snapshotMain()`'s result.
//
// Kept as the legacy "self-contained" form so the standalone browser
// bundle (build-browser-bundle.js) and any external embedder can keep
// calling it without an init-script step. The puppeteer driver in
// snapshot.js prefers the split-payload route (SNAPSHOT_INIT_SCRIPT +
// TAKE_SNAPSHOT_EXPR below) so the ~80 KB helper source is shipped to the
// browser exactly once at navigation time instead of on every evaluate.
const takeSnapshot = `(() => {\n${HELPERS_SRC}\n${PAYLOAD_CONSTANTS_SRC}\nreturn snapshotMain();\n})()`;

// Init-script form: install every helper / constant onto a fresh
// `window.__pagxSnapshot` namespace so subsequent evaluate calls only ship
// the entry expression (`TAKE_SNAPSHOT_EXPR`, ~70 bytes) instead of the
// full helper source. The IIFE runs once per document load (registered via
// `page.evaluateOnNewDocument` / Playwright `addInitScript`), before any
// of the page's own scripts.
const SNAPSHOT_INIT_SCRIPT = `(function() {
${HELPERS_SRC}
${PAYLOAD_CONSTANTS_SRC}
window.__pagxSnapshot = {
  takeSnapshot: snapshotMain,
  measureCanvas: measureCanvas,
  resetRootScroll: resetRootScroll,
};
})();`;

// Entry expression matching SNAPSHOT_INIT_SCRIPT. Compact enough that the
// CDP roundtrip per snapshot is bounded by the protocol overhead, not the
// payload size. Callers that resized the viewport pass the pre-resize canvas
// back in via `takeSnapshot({ canvasWidth, canvasHeight })` (see
// snapshot-runner.ts); this no-arg form re-measures.
const TAKE_SNAPSHOT_EXPR = '(() => window.__pagxSnapshot.takeSnapshot())()';

// Entry expression for the standalone canvas measurement. The runner evaluates
// this first (it neutralises <html>/<body> and returns the body canvas size),
// resizes the viewport to the result, then evaluates the parametrised
// `takeSnapshot({...})` form so element geometry is measured against a viewport
// equal to the canvas — the same box baseline.js screenshots.
const MEASURE_CANVAS_EXPR = '(() => window.__pagxSnapshot.measureCanvas())()';

// ===== Pre-snapshot pass: inline external <img> sources =====

// Walk every <img> in the document and normalise its `src` for `pagx render`,
// which can read `data:` URIs and local files but cannot fetch URLs at render
// time. The result is stashed on `data-snapshot-src`, which the downstream
// snapshot reader (`imgSrc`) prefers over the original attribute:
//
//   - `http(s)://` src  → a `data:` URI of the bytes (self-contained snapshot).
//   - `file://` src      → the absolute filesystem path. A relative <img src>
//     on a local page resolves to a `file://` URL the browser computed against
//     the source document; emitting it as an absolute path keeps the subset
//     valid regardless of where it is written, since PAGX otherwise resolves a
//     bare relative `src` against the subset HTML's own directory.
//
// Two byte sources, in priority order:
//
//   1. `cachedMap` — a `{ url: dataURI }` table populated by snapshot.js
//      from `page.on('response')`. The browser already loaded these images
//      to render the page, so reusing those bytes bypasses the second
//      cross-origin round-trip entirely (and the CORS preflight that the
//      old `fetch(url, { mode: 'cors' })` path silently failed at — most
//      business image CDNs do not return ACAO headers, so the legacy path
//      lost essentially every cross-origin image).
//
//   2. In-page `fetch()` fallback — used when the cache misses (e.g. the
//      browser-bundle entry point in build-browser-bundle.js, which has no
//      Node side to capture responses; or images that loaded before the
//      response listener attached). Limited to 8 concurrent requests so
//      pages with hundreds of icons don't trip same-origin connection
//      caps or upstream 429 throttling.
//
// Failures (network, 404, tainted cache hit) are logged and left in place:
// the snapshot will then fall back to the original URL and render as an
// empty box rather than aborting the pipeline.
async function inlineExternalImages(cachedMap) {
  const bounded = Array.isArray(cachedMap) && cachedMap[0] === 'capture';
  const limits = bounded ? cachedMap[2] : { maxResourceBytes: 64 * 1024 * 1024,
    maxPixels: 16 * 1024 * 1024, remainingPixels: 128 * 1024 * 1024 };
  if (bounded) cachedMap = cachedMap[1];
  const missing = new Map(limits.failed || []);
  const warnings = new Set<string>();
  let blank = limits.transparent;
  const transparent = () => {
    if (!blank) {
      const canvas = document.createElement('canvas');
      canvas.width = canvas.height = 1;
      blank = canvas.toDataURL();
    }
    return blank;
  };
  const reportMissing = url => {
    let name = '';
    try { const parsed = new URL(url, document.baseURI); name = (parsed.origin + parsed.pathname).slice(0, 512); } catch (_) {}
    const status = missing.get(url);
    const message = 'Uncaptured image' + (status ? ' (HTTP ' + status + ')' : '') + ': ' + name;
    if (warnings.size < 100 && !warnings.has(message)) { warnings.add(message); console.warn(message); }
  };
  let usedPixels = 0;
  let failure;
  const limit = message => {
    failure = new Error('PAGX_RASTER_LIMIT: ' + message);
    throw failure;
  };
  const converted = new Map();
  let serial = Promise.resolve();
  const resources = window.__pagxResources;
  const fetchResource = resources ? resources.fetch.bind(resources) : fetch.bind(window);
  // Convert a Blob into a `data:` URI without the FileReader callback dance.
  // Reading bytes via `arrayBuffer()` + chunked btoa avoids the "Maximum
  // call stack size" trap that String.fromCharCode(...big) hits on large
  // images.
  async function blobToDataUri(blob) {
    if (blob.size > limits.maxResourceBytes) limit('encoded image bytes');
    const buf = await blob.arrayBuffer();
    const bytes = new Uint8Array(buf);
    let binary = '';
    const CHUNK = 0x8000;
    for (let i = 0; i < bytes.length; i += CHUNK) {
      binary += String.fromCharCode.apply(null, bytes.subarray(i, i + CHUNK));
    }
    const mime = blob.type || 'application/octet-stream';
    return `data:${mime};base64,${btoa(binary)}`;
  }

  // Formats `<Image>` is allowed to carry, plus SVG (which the HTML importer routes to native
  // vector nodes instead of a raster). Everything else has to be re-encoded: PAGX consumers are
  // only required to decode PNG/JPEG/WebP/GIF, so an AVIF or HEIC that a CDN served would render
  // on the machine that happens to have the codec and silently vanish everywhere else — Windows
  // ships no AV1 decoder by default, and a design tool that reads the file with a narrow codec
  // set drops it outright.
  const PASSTHROUGH_MIMES = [
    'image/png',
    'image/jpeg',
    'image/jpg',
    'image/webp',
    'image/gif',
    'image/svg+xml',
  ];

  // WebP keeps alpha and is in the PAGX supported set with a software decoder in the engine, so it
  // is the one target that every consumer can read. Quality is high enough that a lossy re-encode
  // of an already-lossy source is not visible at the sizes these images are composited at.
  const WEBP_QUALITY = 0.92;

  // Media type declared by a `data:` URI, lower-cased and without parameters. Empty when the URI
  // declares none (`data:;base64,…`), which is treated as "not known to be supported".
  function dataUriMime(src) {
    const match = /^data:([^;,]+)/i.exec(src);
    return match ? match[1].toLowerCase() : '';
  }

  // Chromium is the only image codec available on this side of the pipeline (the Node side carries
  // no AVIF/HEIC decoder), so the re-encode happens here: decode the blob, draw it 1:1 and let the
  // browser's own WebP encoder produce the replacement bytes.
  async function transcodeToWebpDataUri(blob) {
    if (failure) throw failure;
    if (blob.size > limits.maxResourceBytes) limit('encoded image bytes');
    const bitmap = await createImageBitmap(blob);
    try {
      const pixels = bitmap.width * bitmap.height;
      if (pixels > limits.maxPixels || pixels > limits.remainingPixels - usedPixels) limit('image transcode pixels');
      usedPixels += pixels;
      const canvas = new OffscreenCanvas(bitmap.width, bitmap.height);
      canvas.getContext('2d').drawImage(bitmap, 0, 0);
      const encoded = await canvas.convertToBlob({ type: 'image/webp', quality: WEBP_QUALITY });
      // A browser without a WebP encoder hands back a PNG blob; labelling that as WebP would lie
      // about the payload, so treat it as a failure and keep the original bytes.
      if (encoded.type !== 'image/webp') {
        throw new Error('no webp encoder');
      }
      return await blobToDataUri(encoded);
    } finally {
      // The bitmap owns a decoded copy of the image; release it explicitly instead of leaving a
      // page full of large images to the garbage collector.
      bitmap.close();
    }
  }

  // Normalises the bytes of one fetched blob for the snapshot. A format PAGX can carry is inlined
  // as-is; anything else is replaced by its WebP re-encode. Re-encoding failures keep the original
  // bytes and warn — a kept AVIF still renders wherever the codec exists, whereas dropping the
  // image would lose it everywhere.
  async function blobToNormalizedDataUri(blob, version) {
    const mime = (blob.type || '').split(';')[0].trim().toLowerCase();
    if (PASSTHROUGH_MIMES.indexOf(mime) >= 0) {
      return await blobToDataUri(blob);
    }
    let pending = converted.get(version);
    if (!pending) {
      pending = serial.then(() => transcodeToWebpDataUri(blob));
      serial = pending.catch(() => {});
      converted.set(version, pending);
    }
    try {
      return await pending;
    } catch (err) {
      if (failure) throw failure;
      console.warn(
        `html-snapshot: keeping ${mime || 'unlabelled'} image as-is (${err && err.message})`,
      );
      return await blobToDataUri(blob);
    }
  }

  // Normalises an already-resolved source string: a data URI whose format PAGX cannot carry is
  // re-encoded, while a supported format is returned unchanged. Two forms are left alone by
  // design: a remote URL (the callers fetch those separately) and a filesystem path — the shape
  // `--download-images` passes, whose bytes never reach the browser, so the on-disk file keeps
  // whatever format the server sent. That mode is a capture artifact rather than the input the
  // PAGX pipeline consumes, so it is not re-encoded.
  async function normalizeSource(src) {
    if (!src.startsWith('data:')) return src;
    if (PASSTHROUGH_MIMES.indexOf(dataUriMime(src)) >= 0) return src;
    try {
      const res = await fetchResource(src);
      return await blobToNormalizedDataUri(await res.blob(), src);
    } catch (err) {
      if (failure) throw failure;
      const mime = dataUriMime(src) || 'unlabelled';
      console.warn(`html-snapshot: keeping ${mime} image as-is (${err && err.message})`);
      return src;
    }
  }

  // Convert a `file://` URL (the absolute form the browser resolves a local /
  // relative <img src> into) back to a plain filesystem path. PAGX's importer
  // treats a leading `/` (POSIX) or `C:/` (Windows) as absolute and reads the
  // file directly, but does not understand the `file://` scheme, so we strip
  // it and percent-decode the path. Returns '' for anything that isn't a
  // file URL so the caller can fall through to its other branches.
  function fileUrlToPath(fileUrl) {
    try {
      const u = new URL(fileUrl);
      if (u.protocol !== 'file:') return '';
      let p = decodeURIComponent(u.pathname);
      // Windows: `file:///C:/dir/x.png` → pathname `/C:/dir/x.png`; drop the
      // leading slash so the drive letter starts the path.
      if (/^\/[A-Za-z]:/.test(p)) p = p.slice(1);
      return p;
    } catch (_) {
      return '';
    }
  }

  const cache = Array.isArray(cachedMap)
    ? Object.fromEntries(cachedMap[0].map(([url, index]) => [url, cachedMap[1][index]]))
    : cachedMap || {};
  const downloads = new Map();
  function download(url) {
    if (!downloads.has(url)) downloads.set(url, (async () => {
      if (missing.has(url)) throw new Error('Image response failed');
      const res = await fetchResource(url, { credentials: 'omit' });
      if (!res.ok) { missing.set(url, res.status); throw new Error('Image response failed'); }
      return blobToNormalizedDataUri(await res.blob(), url);
    })());
    return downloads.get(url);
  }

  // Same-origin browsers cap parallel connections at ~6, and many CDNs
  // throttle aggressively past that. Keeping the in-flight window at 8
  // lets us saturate the bottleneck without queueing surprises.
  const FETCH_CHUNK_SIZE = 8;

  async function inlineImageElements() {
    const imgs = Array.from(document.querySelectorAll('img'));
    // Resource pixels and CSS natural size are different for density-selected sources. Read
    // selected resources without srcset once, using the browser's decoded-resource cache.
    const pixelSizes = new Map();
    await Promise.all(imgs.map(async img => {
      if (!(img.getAttribute('srcset') || '').trim() && img.parentElement?.tagName !== 'PICTURE') return;
      const selected = img.currentSrc;
      if (!selected || !img.naturalWidth) return;
      if (!pixelSizes.has(selected)) pixelSizes.set(selected, (async () => {
        if (resources) return resources.imageWidth(cache[selected] || selected);
        const probe = new Image();
        probe.src = selected;
        try { await probe.decode(); return probe.naturalWidth; } catch (_) { return 0; }
      })());
      const width = await pixelSizes.get(selected);
      if (width > 0) img.setAttribute('data-snapshot-image-pixel-width', String(width));
    }));
    // `pending` needs a fetch; `inlinePending` already holds its bytes (a response-cache hit, or a
    // data URI the page authored) and only needs normalising.
    const pending = [];
    const inlinePending = [];
    for (const img of imgs) {
      // A placeholder <img> whose `src`/`srcset` attributes are empty or missing
      // is not a real image, but the IDL getters below (`currentSrc` / `img.src`)
      // resolve an empty `src=""` against the document base URL — i.e. they hand
      // back the *page's own URL* (e.g. `file://.../slide-3.html`). Left
      // unchecked, that self-URL gets stamped onto `data-snapshot-src` and the
      // downstream importer emits an `<Image source="....html">` pointing at the
      // page itself. Guard on the raw attributes so these placeholders are
      // skipped outright.
      const rawSrc = (img.getAttribute('src') || '').trim();
      const rawSrcset = (img.getAttribute('srcset') || '').trim();
      const pictureSource = img.parentElement?.tagName === 'PICTURE' && img.currentSrc;
      if (!rawSrc && !rawSrcset && !pictureSource) continue;
      // Skip images an earlier pass already inlined (a `data:` URI or local path
      // stamped on `data-snapshot-src`). This function may run more than once on
      // a JS-driven page — components can mount fresh <img>s after the first pass
      // (e.g. once the animation-capture virtual clock advances) — so this guard
      // keeps the repeat pass from needlessly re-fetching every already-inlined
      // image and only lets the newly mounted ones fall through.
      if ((img.getAttribute('data-snapshot-src') || '').trim()) continue;
      const src = img.currentSrc || img.src || img.getAttribute('src') || '';
      if (!src) continue;
      if (src.startsWith('data:')) {
        // A page that inlines its own images still has to be normalised: the data URI may carry a
        // format PAGX cannot (an AVIF the author embedded, for instance), and no later stage would
        // re-encode it. A supported format is returned unchanged, so this costs a string compare.
        inlinePending.push({ img, src });
        continue;
      }
      // Local image referenced by a relative (or absolute-but-relative-to-the-
      // source) path: the browser has already resolved it to an absolute
      // `file://` URL. Emit that as a plain absolute filesystem path so the
      // subset HTML keeps working no matter which directory it is written to —
      // PAGX otherwise resolves a bare relative `src` against the subset's own
      // location, which breaks the moment the subset and the image files no
      // longer share a directory (e.g. the eval pipeline writes the subset under
      // out/<label>/<case>/ while the images live elsewhere).
      if (/^file:/i.test(src)) {
        const fsPath = fileUrlToPath(src);
        if (fsPath) img.setAttribute('data-snapshot-src', fsPath);
        continue;
      }
      if (!/^(?:https?|blob):/i.test(src)) continue;
      const cached = cache[src];
      if (cached) {
        // Re-encoding an unsupported format needs the browser's codec, so it runs in the same
        // chunked pass as the fetches below instead of one await per element here.
        inlinePending.push({ img, src: cached });
        continue;
      }
      pending.push({ img, src });
    }

    async function processOne(entry) {
      try { entry.img.setAttribute('data-snapshot-src', await download(entry.src)); }
      catch (error) {
        if (failure) throw failure;
        reportMissing(entry.src);
        entry.img.setAttribute('data-snapshot-src', transparent());
      }
    }

    async function applyInlineSource(entry) {
      entry.img.setAttribute('data-snapshot-src', await normalizeSource(entry.src));
    }
    for (let i = 0; i < inlinePending.length; i += FETCH_CHUNK_SIZE) {
      const slice = inlinePending.slice(i, i + FETCH_CHUNK_SIZE);
      await Promise.all(slice.map(applyInlineSource));
    }
    for (let i = 0; i < pending.length; i += FETCH_CHUNK_SIZE) {
      const slice = pending.slice(i, i + FETCH_CHUNK_SIZE);
      await Promise.all(slice.map(processOne));
    }
  }

  async function inlineCssImages() {
    // Pass 2: remote CSS `background-image: url(...)`. Chromium reports the url already resolved
    // to an absolute form. Local `file://` urls are handled at emit time by
    // `normalizeBackgroundImage` (stripped to a plain path the importer loads directly), so only
    // remote `http(s)` bytes need inlining here — fetch them and overwrite the element's inline
    // `background-image` with a `data:` URI so the walker emits a self-contained reference.
    function cssUrls(value) {
      return Array.from(value.matchAll(/url\(\s*(?:"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|[^)]*)\s*\)/gi));
    }
    const bgPending = [];
    const bgInlinePending = [];
    const allEls = Array.from(document.querySelectorAll('*'));
    for (const el of allEls) {
      const computed = getComputedStyle(el);
      for (const property of ['background-image', 'mask-image']) {
        const bg = computed.getPropertyValue(property).trim();
        const matches = cssUrls(bg);
        // Each element owns one mutable token list. Concurrent downloads replace their own token;
        // writing from the original string on each completion would erase previously inlined layers.
        const state = { el, property, bg, matches, replacements: matches.map(m => m[0]) };
        for (let index = 0; index < matches.length; index++) {
          const token = matches[index][0];
          let url = token.slice(token.indexOf('(') + 1, -1).trim();
          if (url[0] === '"' || url[0] === "'") url = url.slice(1, -1);
          url = url.replace(/\\(['"\\])/g, '$1');
          if (!url || /^file:/i.test(url)) continue;
          if (url.startsWith('data:')) {
            bgInlinePending.push({ state, index, src: url, current: url });
          } else if (/^(?:https?|blob):/i.test(url)) {
            if (cache[url]) bgInlinePending.push({ state, index, src: cache[url], current: url });
            else bgPending.push({ state, index, url });
          }
        }
      }
    }

    function writeInlinedBackground(entry, value) {
      const state = entry.state;
      state.replacements[entry.index] = `url('${value.replace(/\\/g, '\\\\').replace(/'/g, "\\'")}')`;
      let at = 0, result = '';
      for (let i = 0; i < state.matches.length; i++) {
        const match = state.matches[i];
        result += state.bg.slice(at, match.index) + state.replacements[i];
        at = match.index + match[0].length;
      }
      state.el.style.setProperty(state.property, result + state.bg.slice(at));
    }

    async function processOneBg(entry) {
      try { writeInlinedBackground(entry, await download(entry.url)); }
      catch (error) {
        if (failure) throw failure;
        reportMissing(entry.url);
        writeInlinedBackground(entry, transparent());
      }
    }

    async function applyInlineBgSource(entry) {
      const normalized = await normalizeSource(entry.src);
      // Skip the write only when the element already declares the value it would receive: an
      // authored data URI that needed no re-encode stays untouched, so a page full of icon data
      // URIs does not pay for a pointless style invalidation per element. Everything else — a cache
      // hit above all — has to replace whatever the element declares now.
      if (normalized !== entry.current) {
        writeInlinedBackground(entry, normalized);
      }
    }
    for (let i = 0; i < bgInlinePending.length; i += FETCH_CHUNK_SIZE) {
      const slice = bgInlinePending.slice(i, i + FETCH_CHUNK_SIZE);
      await Promise.all(slice.map(applyInlineBgSource));
    }
    for (let i = 0; i < bgPending.length; i += FETCH_CHUNK_SIZE) {
      const slice = bgPending.slice(i, i + FETCH_CHUNK_SIZE);
      await Promise.all(slice.map(processOneBg));
    }
  }

  await inlineImageElements();
  await inlineCssImages();
  if (bounded) return { pixels: usedPixels, warnings: [...warnings] };
}

// ===== Pre-snapshot pass: snapshot live <canvas> bitmaps =====

// Walk every <canvas> in the document and stash a `data:image/png;base64,...`
// URI of its current bitmap on `data-snapshot-canvas-src`. The snapshot
// renderer treats a canvas with that attribute as if it were an <img>; charts
// drawn at runtime by ECharts, Chart.js, D3-canvas, etc. therefore survive
// the trip to PAGX as ordinary static images, even though PAGX has no canvas
// model.
//
// Failure modes left as silent drops (snapshot walker treats canvases without
// the attribute as if they were still in DROP_TAGS):
//   - SecurityError ("tainted canvas"): the page drew a cross-origin image
//     into the canvas without CORS, so the browser refuses to serialise it.
//   - WebGL contexts created without `preserveDrawingBuffer: true` may have
//     an empty back buffer by the time we read it. Workaround: pages can
//     preserve the buffer themselves, or call `drawImage` into a 2D canvas
//     before snapshot.
//   - Zero-sized canvas (`width=0` or `height=0`): toDataURL returns the
//     trivial `"data:,"`, which we skip so the renderer drops the element.
async function inlineCanvases() {
  const canvases = Array.from(document.querySelectorAll('canvas'));
  for (const canvas of canvases) {
    if (!canvas.width || !canvas.height) continue;
    let dataUri = '';
    try {
      dataUri = canvas.toDataURL('image/png');
    } catch (err) {
      console.warn(`html-snapshot: canvas.toDataURL failed: ${err && err.message}`);
      continue;
    }
    if (!dataUri || dataUri === 'data:,') continue;
    canvas.setAttribute('data-snapshot-canvas-src', dataUri);
  }
}

// ===== Pre-snapshot pass: materialise decorative ::before / ::after pseudo-elements =====

// CSS pseudo-elements have no DOM presence, so the snapshot walker (which
// reads boxes off `getBoundingClientRect`) sees nothing for a pseudo whose
// rendering is purely decorative — the white slider thumb generated by
// `.ios-switch::after { content: ""; width: 27px; ... }`, the dot inside a
// custom radio, the divider produced by a `::before { content: ""; height:
// 1px; background: #eee; }`. The existing `renderPseudoTextLeaf` covers
// *text*-bearing pseudos (icon-font glyphs whose `content` carries a
// codepoint) but emits nothing for pseudos whose `content` resolves to an
// empty string and whose visible box comes from width/height/background.
//
// This pass first collects each eligible pseudo's resolved style, then inserts a real
// `<div>` child whose inline style mirrors the pseudo's own box. Collecting before any
// DOM writes prevents newly matched selectors from changing later pseudos' source styles.
// The synthetic node carries `data-snapshot-pseudo` so authors can
// trace the emission, and a `data-snapshot-pseudo-host=""` attribute is
// added to the host to suppress the `renderPseudoTextLeaf` fallback (which
// would otherwise still try to emit the now-empty pseudo as inline text).
//
// Text and decorative pseudos share the same layout stand-in, so generated text
// also survives hosts with ordinary text/children. Disable the original in-flow
// pseudo before measuring, to avoid taking its layout slot twice.
//
// The properties copied onto the synthetic div cover the ones the snapshot
// walker (`STYLE_SCHEMA_BOX` + the `position/inset/transform/box-shadow`
// reads scattered across `buildStyle`/`borderOverlayHTML`/`transformMatrix`)
// actually consults; copying every CSS property would balloon the inline
// style attribute without adding visible information. Border longhands are
// emitted per side so asymmetric borders survive.
async function materializeDecorativePseudoElements(resolvedContents) {
  const contents = new WeakMap();
  for (const entry of resolvedContents || []) {
    let node = document;
    for (const index of entry.path) node = node && node.childNodes[index];
    if (!node) continue;
    if (!contents.has(node)) contents.set(node, {});
    contents.get(node)[entry.pseudo] = entry.text;
  }
  // Helper functions duplicated locally so this function stays self-contained
  // when shipped through `page.evaluate`. The Node-side helpers are not in
  // scope inside the browser context — Puppeteer/Playwright serialise the
  // function source and only the lexical body travels across the boundary,
  // so any Node-side identifier used here would throw `ReferenceError` in
  // the page. Mirror the helper from this file's top section verbatim.
  function readNum(computed, prop) {
    return parseFloat(computed.getPropertyValue(prop)) || 0;
  }
  const PSEUDO_TYPES = ['::before', '::after'];
  // Properties whose computed value the snapshot walker reads from the
  // element. Listing them explicitly keeps the synthetic style attribute
  // bounded and deterministic. Border longhands are expanded so asymmetric
  // borders (`border-top: 1px solid ...`) round-trip.
  const COPY_PROPS = [
    'position', 'left', 'right', 'top', 'bottom',
    'width', 'height',
    // Layout identity for in-flow stand-ins: without the exact display / flex
    // participation the synthetic div would occupy a different slot in the
    // host's flow (flex item vs block) and shift the measured children.
    'display',
    'flex-grow', 'flex-shrink', 'flex-basis', 'align-self', 'order',
    'min-width', 'min-height', 'max-width', 'max-height',
    'margin-top', 'margin-right', 'margin-bottom', 'margin-left',
    'padding-top', 'padding-right', 'padding-bottom', 'padding-left',
    'background-color', 'background-image', 'background-clip',
    'background-blend-mode',
    'background-size', 'background-repeat', 'background-position',
    'border-top-width', 'border-right-width', 'border-bottom-width', 'border-left-width',
    'border-top-style', 'border-right-style', 'border-bottom-style', 'border-left-style',
    'border-top-color', 'border-right-color', 'border-bottom-color', 'border-left-color',
    'border-top-left-radius', 'border-top-right-radius',
    'border-bottom-left-radius', 'border-bottom-right-radius',
    'box-shadow', 'opacity', 'mix-blend-mode', 'filter', 'backdrop-filter',
    'overflow',
    'transform', 'transform-origin',
    'z-index',
    'box-sizing',
    'color', 'font-family', 'font-size', 'font-weight', 'font-style',
    'line-height', 'letter-spacing', 'text-align', 'white-space',
    // Animation longhands are forwarded so an *animated* decorative pseudo
    // (e.g. an underline that draws in with `animation: nbLine ... scaleX(0)
    // -> scaleX(1)`) keeps its motion on the synthetic node. The animation is
    // declared against the pseudo selector, which the synthetic `<div>` does
    // not match, so without copying these the div would freeze at whatever
    // phase the capture-pause init script left the pseudo in (t=0 = the 0%
    // keyframe, typically `opacity: 0` / `scaleX(0)`) and then be dropped by
    // the walker's `isVisible` (opacity 0, no `pagxAnim*`) or collapse to a
    // zero-size box (`scaleX(0)`). `animation-play-state` is intentionally
    // omitted: the global capture-pause rule owns it and the sampler drives
    // `currentTime` directly.
    'animation-name', 'animation-duration', 'animation-timing-function',
    'animation-delay', 'animation-iteration-count', 'animation-direction',
    'animation-fill-mode',
  ];

  // A pseudo's `content` value reaches us with quotes preserved
  // ("\"\"" for content: ""). Strip surrounding ASCII quotes so the
  // empty-vs-text branch can be decided on the inner string.
  function unquoteContent(raw) {
    const trimmed = (raw || '').trim();
    if (!trimmed) return '';
    if (trimmed === 'none' || trimmed === 'normal') return null;
    // Concatenate every quoted run; ignore counter() / attr() / url() forms
    // (they don't contribute a stable visible string, and a non-empty
    // catch-all `out` still routes through the `renderPseudoTextLeaf` path
    // for any glyph contribution).
    const re = /"((?:[^"\\]|\\.)*)"|'((?:[^'\\]|\\.)*)'/g;
    let out = '';
    let m;
    while ((m = re.exec(trimmed)) !== null) {
      out += (m[1] !== undefined ? m[1] : m[2]);
    }
    return out;
  }

  // Local copy of the Node-side `applyTextTransform` (see the file's top section). A materialised
  // pseudo carries its glyphs on the stand-in, so `text-transform` has to be baked into that text
  // node the same way `renderPseudoTextLeaf` bakes it into its <span>.
  function applyPseudoTextTransform(text, computed) {
    if (!text) return text;
    const tt = String(computed.getPropertyValue('text-transform') || '').trim().toLowerCase();
    if (!tt || tt === 'none') return text;
    if (tt === 'uppercase') return text.toUpperCase();
    if (tt === 'lowercase') return text.toLowerCase();
    if (tt === 'capitalize') {
      return text.replace(/(^|\s)(\S)/g, (_, prefix, ch) => prefix + ch.toUpperCase());
    }
    return text;
  }

  // Text contributes intrinsic size even when CSS width/height are auto.
  // In-flow stand-ins replace the original pseudo's slot; out-of-flow ones
  // preserve its positioning and stacking identity. Sticky is not flattened.
  function shouldMaterialise(cs, pseudoText) {
    const position = (cs.getPropertyValue('position') || '').trim();
    if (position !== 'absolute' && position !== 'fixed' &&
        position !== 'static' && position !== 'relative') {
      return { ok: false, reason: 'position-' + (position || 'unknown') };
    }
    const outOfFlow = position === 'absolute' || position === 'fixed';
    const widthPx = readNum(cs, 'width');
    const heightPx = readNum(cs, 'height');
    if (widthPx <= 0 && heightPx <= 0 && pseudoText === '') {
      return { ok: false, reason: 'zero-size' };
    }
    return { ok: true, inFlow: !outOfFlow };
  }

  // Computed style declarations are live. Copy strings while the original DOM is still
  // intact, rather than retaining a CSSStyleDeclaration for the insertion phase.
  function copyStyle(cs) {
    const properties = {};
    for (const prop of COPY_PROPS) {
      properties[prop] = (cs.getPropertyValue(prop) || '').trim();
    }
    return properties;
  }

  function emitInlineStyle(properties) {
    const parts = [];
    for (const prop of COPY_PROPS) {
      const raw = properties[prop];
      if (!raw) continue;
      // Keep defaults here: the stand-in still lives under the author's stylesheet.
      // Omitting e.g. z-index:auto or opacity:1 lets a div/descendant rule replace it.
      // Output serialization can compact defaults after the original CSS is gone.
      // Normal priority also lets forwarded keyframes animate these resting values.
      // Rewrite embedded double quotes (e.g. `filter: url("#blur")`,
      // `font-family: "Inter"`) as single quotes — CSS treats them equivalently
      // — so the value embeds safely inside the surrounding style="…" attribute
      // and doesn't break the importer's XML parse. Mirrors appendStyleProp on
      // the main snapshot path.
      parts.push(`${prop}: ${raw.replace(/"/g, "'")}`);
    }
    return parts.join('; ');
  }

  // Return the pseudo's *resting* (un-animated) computed style so the copied
  // box reflects the state the walker will measure after `takeSnapshot`
  // cancels every animation — not the frozen 0%-keyframe phase the
  // capture-pause init script leaves running pseudos in. When the pipeline
  // freezes the page at t=0, an entrance-animated pseudo (e.g. `animation:
  // nbLine ... { 0% { opacity: 0; transform: scaleX(0) } }`) reads as
  // invisible / zero-scaled; baking that in would bury the box's real
  // geometry and paint colour under transient keyframe values. Cancelling the
  // pseudo's own WAAPI animation reverts its computed style to the base rule
  // (the animatable channels fall back to their static / initial values)
  // while leaving `animation-*` longhands intact for the forwarding copy, so
  // the synthetic div lands with correct resting geometry AND the animation
  // that the capture pass then re-samples into a `pagxAnim*`. The pseudo is
  // never serialised itself (the walker only sees DOM nodes), so cancelling
  // its animation on the live page has no output-visible side effect. Falls
  // back to the original style object if `getAnimations` is unavailable or
  // throws (older engines) — the frozen state is still better than dropping
  // the box entirely.
  function restingPseudoStyle(el, pseudo, cs) {
    const animName = (cs.getPropertyValue('animation-name') || '').trim();
    if (!animName || animName === 'none') return cs;
    try {
      if (typeof el.getAnimations !== 'function') return cs;
      const anims = el.getAnimations({ subtree: true });
      let cancelledAny = false;
      for (let a = 0; a < anims.length; a++) {
        const eff = anims[a].effect;
        if (eff && eff.target === el && eff.pseudoElement === pseudo) {
          try { anims[a].cancel(); cancelledAny = true; } catch (_) { /* ignore */ }
        }
      }
      if (!cancelledAny) return cs;
      // Flush style/layout so the fresh read reflects the cancelled state.
      void el.offsetHeight;
      return getComputedStyle(el, pseudo);
    } catch (_) {
      return cs;
    }
  }

  // `<svg>` subtrees are an opaque resolver target downstream — leaving
  // pseudo-elements declared on inline SVG markup alone matches how the
  // snapshot already passes the SVG through verbatim.
  const pseudoOffRules = [];
  const pendingHosts = [];
  function isPseudoHost(el) {
    if (!(el instanceof Element)) return false;
    const tag = el.tagName.toLowerCase();
    if (tag === 'script' || tag === 'style' || tag === 'meta' ||
        tag === 'link' || tag === 'title' || tag === 'head' || tag === 'html') {
      return false;
    }
    // Don't descend into SVG content; stylesheets rarely target ::before/
    // ::after on SVG elements and the snapshot ships SVG opaquely.
    if (el.closest('svg') && tag !== 'svg') return false;
    // Skip our own synthetic nodes from a previous pass (defensive — the
    // pipeline today calls this exactly once per page, but the in-page
    // helpers can also be invoked manually). A host that already went
    // through materialisation is skipped entirely so a second pass cannot
    // stack a second stand-in next to the first.
    if (el.hasAttribute('data-snapshot-pseudo')) return false;
    if (el.hasAttribute('data-snapshot-pseudo-host')) return false;
    // A host whose icon-font pseudo was already converted to an inline `<svg>` (the icon-font pass
    // runs before this one) is rendered by `renderInlineIconSvg`; materialising its pseudo box too
    // would draw the raw glyph next to the converted icon.
    if (el.hasAttribute('data-snapshot-icon-svg-id')) return false;

    return true;
  }

  function readPseudos(el) {
    const pseudoData = [];
    let hasTextPseudo = false;
    for (const pseudo of PSEUDO_TYPES) {
      const cs = getComputedStyle(el, pseudo);
      const contentRaw = (cs.getPropertyValue('content') || '').trim();
      const resolved = contents.get(el);
      const pseudoText = resolved && Object.prototype.hasOwnProperty.call(resolved, pseudo)
        ? resolved[pseudo] : unquoteContent(contentRaw);
      if (pseudoText === null) {
        // content: none / normal — pseudo not generated.
        pseudoData.push(null);
        continue;
      }
      if (pseudoText !== '') hasTextPseudo = true;
      pseudoData.push({ cs, pseudoText, pseudo });
    }
    return { pseudoData, hasTextPseudo };
  }

  function planPseudos(el) {
    // Two-phase decision: first read both pseudos, then decide per pseudo. Every pseudo on the
    // host shares one fallback — appending a stand-in marks the host with
    // `data-snapshot-pseudo-host`, which turns `renderPseudoTextLeaf` off for the *whole* host.
    // A stand-in therefore has to carry every text-bearing pseudo of that host, or the ones left
    // behind silently lose their glyphs; a host whose text pseudos do not all materialise keeps
    // the text-leaf path untouched.
    const { pseudoData, hasTextPseudo } = readPseudos(el);
    const decisions = pseudoData.map((slot) => {
      if (!slot) return null;
      return shouldMaterialise(slot.cs, slot.pseudoText);
    });
    if (hasTextPseudo) {
      let textLeftBehind = false;
      for (let i = 0; i < pseudoData.length; i++) {
        const slot = pseudoData[i];
        if (slot && slot.pseudoText !== '' && !decisions[i].ok) textLeftBehind = true;
      }
      if (textLeftBehind) return null;
    }

    const pending = { el, pseudos: [], skippedReason: '' };
    for (let i = 0; i < pseudoData.length; i++) {
      const slot = pseudoData[i];
      if (!slot) continue;
      const decision = decisions[i];
      if (!decision.ok) {
        pending.skippedReason = decision.reason;
        continue;
      }

      // Read the pseudo's resting style (cancelling its own animation) so an
      // entrance-animated pseudo isn't baked at its invisible 0% keyframe; the
      // forwarded `animation-*` longhands (see COPY_PROPS) keep the motion.
      const restingCs = restingPseudoStyle(el, slot.pseudo, slot.cs);
      pending.pseudos.push({
        pseudo: slot.pseudo,
        inFlow: decision.inFlow,
        properties: copyStyle(restingCs),
        text: applyPseudoTextTransform(slot.pseudoText, restingCs),
      });
    }
    return pending.pseudos.length > 0 || pending.skippedReason ? pending : null;
  }

  function insertPseudos(pending) {
    const el = pending.el;
    if (pending.skippedReason) {
      el.setAttribute('data-snapshot-pseudo-skipped', pending.skippedReason);
    }
    for (const slot of pending.pseudos) {
      const div = document.createElement('div');
      div.setAttribute('data-snapshot-pseudo', slot.pseudo);
      const style = emitInlineStyle(slot.properties);
      if (style) div.setAttribute('style', style);
      // Private JS metadata, shared with renderChildrenInto even when the materializer and
      // walker are installed by separate page.evaluate calls. It is not an HTML attribute.
      Object.defineProperty(div, '__pagxSnapshotPseudoPaintStyle', {
        value: Object.freeze({
          position: slot.properties.position,
          zIndex: slot.properties['z-index'],
        }),
      });
      if (slot.text) {
        div.textContent = slot.text;
      }
      // `::before` is painted before the host's children, `::after` after.
      // Mirror that order in the DOM so the natural document order matches.
      if (slot.pseudo === '::before') {
        if (el.firstChild) {
          el.insertBefore(div, el.firstChild);
        } else {
          el.appendChild(div);
        }
      } else {
        el.appendChild(div);
      }
      // An out-of-flow pseudo never affected the host's layout, so the
      // original can keep rendering until the stylesheet is stripped. An
      // in-flow stand-in DOES take a layout slot: without switching the
      // original off, pseudo + stand-in would double-occupy the flow and
      // shift every measured sibling. Record a `content: none` override and
      // inject all rules after the walk — injecting mid-walk would be safe
      // too (already-read styles are unaffected), but batching keeps the
      // DOM mutation profile flat and the markers deterministic.
      if (slot.inFlow) {
        const marker = 'data-snapshot-pseudo-off-' + pseudoOffRules.length;
        el.setAttribute(marker, '');
        pseudoOffRules.push('[' + marker + ']' + slot.pseudo + ' { content: none !important; }');
      }
    }
    if (pending.pseudos.length > 0) {
      el.setAttribute('data-snapshot-pseudo-host', '');
    }
  }

  // Read all live styles before changing layout.
  for (const el of document.querySelectorAll('*')) {
    if (!isPseudoHost(el)) continue;
    const plan = planPseudos(el);
    if (plan) pendingHosts.push(plan);
  }
  for (const pending of pendingHosts) insertPseudos(pending);

  // Switch off every in-flow pseudo that now has a layout stand-in. The rule
  // lives in the snapshot's <head> style block, so it keeps guarding the
  // stand-in against a double paint if the snapshot is re-rendered with the
  // original stylesheet still attached.
  if (pseudoOffRules.length > 0) {
    const styleEl = document.createElement('style');
    styleEl.setAttribute('data-snapshot-pseudo-off', '');
    styleEl.textContent = pseudoOffRules.join('\n');
    document.head.appendChild(styleEl);
  }
}

/* eslint-enable no-undef, no-inner-declarations */

/* eslint-disable no-undef, no-inner-declarations */

// ===== Pre-snapshot pass: expand sticky scrollytelling blocks =====

// "Scrollytelling" pages pin a viewport-sized `position: sticky` panel inside
// a much taller scroll track and cross-fade between N stacked step layers as
// `scrollY` advances (Flect's `.method-scroll` / `.method-sticky` is the
// canonical case). A static snapshot freezes the page at scroll 0, so:
//
//   - the track keeps its full height (4545px) but only the top panel
//     (766px) has content — the rest renders as blank space, and
//   - the step layers the page's JS left at `opacity: 0` are dropped by
//     `isVisible` (or worse, half-captured by the animation sampler whose
//     state depends on the lazy-load warm-up sweep timing), losing steps 2..N
//     entirely or leaving them as invisible alpha-0 layers.
//
// This pass rewrites the live DOM before the walker runs: the sticky panel is
// cloned N times and the clones are tiled vertically down the track, one per
// step, each showing exactly one layer of every stacked group. The exported
// PAGX then reads top-to-bottom as "page 1, page 2, page 3" instead of "page
// 1, blank, blank".
//
// Detection is heuristic and deliberately conservative — no class names, no
// site-specific selectors:
//
//   1. a sticky element S whose parent track P is at least 2x S's height
//      (the scroll-into interval must exist for scrollytelling to make
//      sense), and
//   2. inside S, a group of >= 2 sibling `position: absolute` layers that
//      stack on top of each other (pairwise vertical overlap, similar size)
//      with mutually exclusive opacities (one >= 0.9, one <= 0.1) — the
//      cross-faded steps. Sticky headers, tab panels without a scroll track,
//      carousels and parallax decorations all fail one of these checks.
//
// Layer handling per segment keeps the page's own geometry: the surviving
// layer's computed `transform` is frozen inline (removing it could snap the
// layer back to an entrance-state CSS rule such as `scale(.965)`), while
// `opacity`/`filter`/`visibility` are forced visible. The track's height is
// pinned inline in case it was content-driven and would collapse once the
// sticky panel leaves the flow.
//
// Idempotent: expanded tracks carry `data-snapshot-sticky-expanded` and both
// the detection loop and this guard skip anything inside such a track (which
// also shields nested stickies inside the cloned panels).
function expandStickyScrollytelling() {
  // Self-contained on purpose: this function is shipped through
  // `page.evaluate`, so only its own body crosses the boundary (same rule as
  // materializeDecorativePseudoElements above).
  function overlapRatio(a, b) {
    const top = Math.max(a.top, b.top);
    const bottom = Math.min(a.bottom, b.bottom);
    if (bottom <= top) return 0;
    const shared = bottom - top;
    return Math.min(shared / Math.max(1, a.height), shared / Math.max(1, b.height));
  }

  function sizeSimilar(a, b) {
    const w = Math.abs(a.width - b.width) / Math.max(1, Math.max(a.width, b.width));
    const h = Math.abs(a.height - b.height) / Math.max(1, Math.max(a.height, b.height));
    return w <= 0.25 && h <= 0.25;
  }

  // Group absolutely-positioned candidates by parent, then keep the buckets
  // that look like a cross-fade step stack: >= 2 layers, pairwise stacked,
  // similar size, mutually exclusive opacities.
  function findLayerGroups(root) {
    const buckets = new Map();
    const all = root.querySelectorAll('*');
    for (const el of all) {
      const cs = getComputedStyle(el);
      if (cs.position !== 'absolute') continue;
      if (cs.display === 'none') continue;
      const rect = el.getBoundingClientRect();
      if (rect.width <= 0 || rect.height <= 0) continue;
      const parent = el.parentElement;
      if (!parent) continue;
      if (!buckets.has(parent)) buckets.set(parent, []);
      buckets.get(parent).push({ el, cs, rect });
    }
    const groups = [];
    for (const layers of buckets.values()) {
      if (layers.length < 2) continue;
      let stacked = true;
      for (let i = 0; i < layers.length && stacked; i++) {
        for (let j = i + 1; j < layers.length; j++) {
          if (overlapRatio(layers[i].rect, layers[j].rect) < 0.6 ||
              !sizeSimilar(layers[i].rect, layers[j].rect)) {
            stacked = false;
            break;
          }
        }
      }
      if (!stacked) continue;
      const ops = layers.map((l) => parseFloat(l.cs.opacity) || 0);
      if (Math.max.apply(null, ops) < 0.9) continue;
      if (Math.min.apply(null, ops) > 0.1) continue;
      groups.push(layers.map((l) => l.el));
    }
    return groups;
  }

  // Freeze one surviving layer into its visible resting state. `transform`
  // keeps the *computed* value: the layer's CSS base rule may hold an
  // entrance transform (e.g. `translateY(-50%)` centering or `scale(.965)`)
  // that inline JS overrode at runtime, and removing the inline value would
  // snap the geometry back. opacity/filter/visibility are forced so the
  // walker's `isVisible` check never prunes the layer.
  function keepLayer(el) {
    const cs = getComputedStyle(el);
    el.style.opacity = '1';
    el.style.filter = 'none';
    el.style.visibility = 'visible';
    el.style.transform = cs.transform;
    el.style.removeProperty('transition');
    el.style.removeProperty('animation');
  }

  const results = [];
  const candidates = Array.from(document.body ? document.body.querySelectorAll('*') : []);
  for (const el of candidates) {
    if (!el.parentElement) continue;
    if (el.closest('[data-snapshot-sticky-expanded]')) continue;
    let cs;
    try {
      cs = getComputedStyle(el);
    } catch (_) {
      continue;
    }
    if (cs.position !== 'sticky') continue;
    if (cs.display === 'none') continue;
    const track = el.parentElement;
    const elRect = el.getBoundingClientRect();
    const trackRect = track.getBoundingClientRect();
    if (elRect.width <= 0 || elRect.height <= 0) continue;
    if (trackRect.height < 2 * elRect.height) continue;
    // The sticky panel must be the track's only in-flow visible child:
    // switching it to absolute releases its layout slot, and any in-flow
    // sibling — including another sticky one, which keeps its own flow slot —
    // would shift up and corrupt the geometry of everything the walker
    // measures afterwards. Scrollytelling tracks are dedicated
    // height-creating wrappers, so this holds for the intended targets and
    // rejects sticky headers living inside a normal content flow.
    let hasFlowSibling = false;
    for (const sibling of Array.from(track.children)) {
      if (sibling === el) continue;
      const sc = getComputedStyle(sibling);
      if (sc.display === 'none') continue;
      if (sc.position === 'absolute' || sc.position === 'fixed') {
        continue;
      }
      if (sibling.getBoundingClientRect().height > 0) {
        hasFlowSibling = true;
        break;
      }
    }
    if (hasFlowSibling) continue;
    const groups = findLayerGroups(el);
    if (groups.length === 0) continue;

    const segments = Math.max.apply(null, groups.map((g) => g.length));
    const segmentHeight = trackRect.height / segments;
    const panelLeft = elRect.left - trackRect.left;
    const panelWidth = elRect.width;

    // Tag every layer with its group + index so the clones (fresh nodes the
    // original references don't reach) can be re-queried per segment.
    groups.forEach((layers, groupIndex) => {
      layers.forEach((layer, layerIndex) => {
        layer.setAttribute('data-snapshot-layer-group', String(groupIndex));
        layer.setAttribute('data-snapshot-layer-index', String(layerIndex));
      });
    });

    // The track must become the containing block for the absolutely
    // positioned panels.
    if (getComputedStyle(track).position === 'static') {
      track.style.position = 'relative';
    }

    const panels = [el];
    for (let i = 1; i < segments; i++) {
      panels.push(el.cloneNode(true));
    }
    panels.forEach((panel, i) => {
      if (i > 0) track.appendChild(panel);
      panel.style.position = 'absolute';
      panel.style.top = (i * segmentHeight + (segmentHeight - elRect.height) / 2) + 'px';
      panel.style.left = panelLeft + 'px';
      // `panelWidth` is a measured border-box width, so pin the sizing model before writing it:
      // a content-box panel would otherwise grow by its own padding and border, shifting every
      // measured child (the same hazard the track-height pin below handles).
      panel.style.boxSizing = 'border-box';
      panel.style.width = panelWidth + 'px';
      panel.style.removeProperty('right');
      panel.style.removeProperty('bottom');
      panel.style.removeProperty('margin-top');
      panel.style.removeProperty('margin-bottom');
      panel.style.removeProperty('margin-left');
      panel.style.removeProperty('margin-right');
      groups.forEach((layers, groupIndex) => {
        const inPanel = panel.querySelectorAll(
          '[data-snapshot-layer-group="' + groupIndex + '"]');
        if (inPanel.length === 0) return;
        const keepIndex = Math.min(i, inPanel.length - 1);
        for (let li = 0; li < inPanel.length; li++) {
          if (li === keepIndex) keepLayer(inPanel[li]);
          else inPanel[li].remove();
        }
      });
    });

    // Only pin the height when the panel leaving the flow actually collapsed
    // the track (a content-driven height). Writing getBoundingClientRect's
    // border-box height into `style.height` unconditionally would inflate a
    // `box-sizing: content-box` track by its padding and border.
    if (Math.abs(track.getBoundingClientRect().height - trackRect.height) > 1) {
      track.style.boxSizing = 'border-box';
      track.style.height = trackRect.height + 'px';
    }

    track.setAttribute('data-snapshot-sticky-expanded', String(segments));
    results.push({ segments });
  }
  return { blocks: results.length, expanded: results };
}

/* eslint-enable no-undef, no-inner-declarations */

// `HELPERS_SRC` / `PAYLOAD_CONSTANTS_SRC` are exposed for the browser-bundle
// build script (see build-browser-bundle.js): the bundle inlines them into a
// UMD wrapper so the same snapshot logic runs without puppeteer when loaded
// via `<script>`. The puppeteer driver only needs `takeSnapshot` /
// `inlineExternalImages`.
export {
  pagxAnimProjectedNames,
  pagxAnimCameraClones,
  restoreProjectedTransform,
  useProjectedKeyframes,
  staticCameraFor,
  withPerspectiveCamera,
  recordCameraSkip,
  PAGX_CAMERA_SKIP_BLOCK_LEVEL_REASONS,
  pagxCameraSkips,
  transformOriginDepth,
  perspectiveOriginXY,
  perspectiveOriginAtBoxCentre,
  insideAncestorCamera,
  splitProjectiveTransform,
  liftBoxOntoCameraWrapper,
  rewritePerspectiveKeyframes,
  buildStyle,
  takeSnapshot,
  SNAPSHOT_INIT_SCRIPT,
  TAKE_SNAPSHOT_EXPR,
  MEASURE_CANVAS_EXPR,
  inlineExternalImages,
  normalizeEmptyImagePlaceholders,
  restoreEmptyImagePlaceholders,
  imgAlt,
  inlineCanvases,
  materializeDecorativePseudoElements,
  expandStickyScrollytelling,
  mergeRectsOnSameLine,
  inlineBoxLineRects,
  emitInlineBoxFragments,
  flexCharCarriesReveal,
  pagxEvalLengthPx,
  pagxParseClipShape,
  pagxClipPathInnerMarkup,
  dashedBorderSideSvg,
  forwardDataAttrs,
  applyLayerName,
  normalizeBackgroundImage,
  canForwardFlexGrow,
  shouldPinFlexGrowItems,
  isIntrinsicInlineContentWidth,
  readRootScrollOffset,
  resetRootScroll,
  canvasRootRect,
  cssQuotedString,
  collectCarryOverFontFaces,
  fontMatchRange,
  fontMatchCompare,
  HELPERS_SRC,
  PAYLOAD_CONSTANTS_SRC,
  snapshotFontFamily,
};
