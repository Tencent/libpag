# HTML Subset for PAGX Conversion

This document defines the restricted HTML/CSS subset accepted by the PAGX HTML importer
(`pagx import --format html` / `pagx::HTMLImporter`). The subset is engineered so that every
allowed construct maps onto a single PAGX equivalent with predictable, near-lossless
fidelity. It is also the contract used to prompt LLMs that produce HTML as a first-pass
visual design: outputs that follow this subset convert deterministically into PAGX and can
then be polished through PAGX editing tools (MCP, `pagx` CLI) and exported losslessly to
the other PAGX targets (Ardot canvas, native runtimes, etc.).

The companion document `spec/pagx_spec.md` is the authoritative PAGX reference.

## 1. Document Skeleton

A valid input is well-formed XHTML (XML-strict HTML) with the following shape:

```html
<!DOCTYPE html>
<html>
  <head>
    <title>Canvas Title</title>
    <style>
      /* optional class selectors (see 3.3) */
    </style>
  </head>
  <body style="width: 800px; height: 600px;">
    <!-- visual content -->
  </body>
</html>
```

- `<html>` and `<body>` are required. Other elements at root are rejected.
- The canvas size is taken from `<body>` `width`/`height` in `style`. When omitted, the
  importer falls back to `HTMLImporter::Options::targetWidth/Height`. If neither is
  provided, the document is rejected with `failed to determine canvas size`.
- `<head>` may contain `<title>` (becomes `data-title`), `<meta>` (ignored), and `<style>`
  (parsed; see 3.3). All other head children are warned and skipped.
- All elements must use lower-case tag names and be properly closed (`<br/>`, `<img/>`).

## 2. Allowed Elements

| Tag | PAGX mapping | Notes |
|-----|--------------|-------|
| `<html>` | document root | required |
| `<head>` | metadata host | only `<title>`/`<meta>`/`<style>` honoured |
| `<title>` | `data-title` on root `<pagx>` | optional |
| `<style>` | CSS class registry | class selectors only (see 3.3) |
| `<body>` | top-level `<Layer>` with canvas size | required |
| `<div>` / `<section>` / `<header>` / `<footer>` / `<main>` / `<aside>` / `<nav>` / `<article>` | `<Layer>` (container) | semantic-neutral; layout comes from CSS |
| `<span>` / `<a>` | inline run inside the nearest text container | `<a>` is rendered visually identical to `<span>`; `href` retained as `data-href` |
| `<p>` / `<h1>` … `<h6>` | text container (`<Layer>` + `<TextBox>` or bare `<Text>`) | default font sizes documented in 4.5 |
| `<br/>` | line break inside text (`&#10;`) | must be self-closed |
| `<img/>` | `<Layer>` with `<Rectangle>` + `<Fill>` `<ImagePattern>` | `src` registered as `<Image>` resource |
| inline `<svg>` | passed through as a PAGX `<svg>` import directive on the host `<Layer>` | `pagx resolve` expands at verify time |

Everything else (`<table>`, `<canvas>`, `<form>`, `<input>`, `<button>`, `<script>`,
`<iframe>`, `<video>`, `<audio>`, custom elements, etc.) is rejected. The element is
skipped, no children are traversed, and a warning is emitted.

## 3. Style Sources

### 3.1 Inline `style="…"` attribute

Inline styles take the highest precedence and are the recommended form for AI-generated
output. The body of `style` is a sequence of `property: value;` declarations and is parsed
identically to CSS (whitespace tolerant, `/* */` comments supported, parenthesised values
recognised).

### 3.2 Element default styles

The importer applies a small style sheet of default values:

| Element | Default styles |
|---------|----------------|
| `<body>` | `font-family: Arial; font-size: 14px; color: #1E293B;` |
| `<h1>` | `font-size: 32px; font-weight: bold;` |
| `<h2>` | `font-size: 24px; font-weight: bold;` |
| `<h3>` | `font-size: 20px; font-weight: bold;` |
| `<h4>` | `font-size: 18px; font-weight: bold;` |
| `<h5>` | `font-size: 16px; font-weight: bold;` |
| `<h6>` | `font-size: 14px; font-weight: bold;` |
| `<a>` | `color: #2563EB; text-decoration: underline;` |

User-provided styles always win over defaults.

### 3.3 `<style>` block

`<style>` elements inside `<head>` are honoured. Multiple `<style>` blocks are concatenated
and parsed together. Only the following selector forms are accepted:

- Class selectors: `.cls { … }`
- Comma-separated class lists: `.cls-a, .cls-b { … }`
- Element (type) selectors: `body { … }`, `h1 { … }`, `p { … }`. Any tag identifier is
  accepted syntactically; rules targeting tags outside the subset simply never match (those
  elements are dropped in normalization).
- Universal selector `*` is **not** allowed.
- Descendant / pseudo / attribute selectors are **not** allowed; declarations are kept,
  selectors are ignored, and a warning is emitted.

CSS rule precedence (effective): `inline style` > `class rules` > `element rules` >
`element defaults` > `inheritance`.

### 3.4 External CSS files

External `<link rel="stylesheet">` is forbidden. The importer never performs HTTP I/O.

### 3.5 Web fonts (`@font-face`)

`@font-face` rules inside a `<style>` block are honoured whether `src` names a font file on
local disk or inlines the font as a `data:` URI:

```css
@font-face { font-family: "Brand"; src: url("fonts/brand.woff2") format("woff2"); }
```

- The `font-family`, `src`, `font-weight` and `font-style` descriptors are read. `src` is
  scanned for `url()` sources in order, and the first usable one is taken: a local path (relative
  paths resolve against the HTML file's directory) or a `data:` URI. `local()` names, `format()`
  hints and every other descriptor are ignored.
- `font-weight` / `font-style` say which face the rule declares: one weight (`700`), a variable
  range (`400 900`), and `normal` / `italic` / `oblique` for the slant. Weights are CSS numbers in
  `[1, 1000]` and may be fractional, and the range endpoints are compared at that precision. An
  `oblique` angle needs a CSS angle unit and has to fall within `[-90, 90]` degrees. A rule that
  omits both declares a Regular upright face, and a descriptor value that is not valid CSS is
  dropped the way a browser drops it. When a family is split over several rules, each text request
  resolves
  to the face the browser's font matching picks — the slant first, then the CSS weight preference
  order — and `Text.fontStyle` names the heavier of the request and that face's weight, plus the
  face's own slant when the family has no face on the requested axis. A family that only ships
  `font-weight: 700` therefore exports `Bold` even for text that computes to 400, instead of
  naming a Regular face the family does not have; a family whose only face is
  `font-weight: 700; font-style: italic` exports `Bold Italic`; and a Regular-only family used for
  a 700 heading keeps `Bold`, because that is the weight the browser synthesises rather than
  dropping back to Regular.
- Only a rule whose source the importer loaded can redirect the exported style. A `@font-face`
  whose sources are all remote or unloadable declares a face the document never renders with, so the
  text keeps the style the platform resolves; inside a family split between a loaded face and a
  remote one, only the loaded face counts.
- Both kinds of source are registered under the CSS family the rule declares for import-time
  matching and layout, so the CSS name need not match the font file's internal name. These
  registrations are not serialized as font resources; a host loading the exported document
  must supply the selected fonts through its own font configuration.
- Several rules may declare the same family, as unicode-range subsets of a CJK font do. Every
  source is registered: the last rule's file is the family's primary face, and the others join the
  fallback chain, so a character the primary face lacks still shapes with the subset that has it.
- A local source denied by the resource policy produces `subset:font-face-blocked`. In non-strict
  mode the importer tries the next source in the same rule.
- Remote (`http(s)://`) sources are not used (`subset:font-face-no-local-source`); a source that
  cannot be loaded as a font is skipped (`subset:font-face-unloadable`). A rule without a `url()`
  source is dropped like any other unsupported at-rule.

## 4. Allowed CSS Properties

Lengths are pixels. Percentages are accepted only on `width` and `height` (resolved
against the parent's inside-padding box, matching PAGX semantics). Relative units `em`,
`rem`, `pt`, `vw`, and `vh` are **converted** to pixels during normalization (`em` against
the parent's computed `font-size`, `rem` against a 16px base, `pt` as `pt × 4/3`, `vw`/`vh`
against the canvas size) and emit a `subset:unit-coerced` warning. `vw`/`vh` are dropped with
a `subset:unsupported-property` warning when the canvas size is not yet known. `calc()`,
`var()`, `min()`, `max()`, and `clamp()` are rejected with a `subset:unsupported-property`
warning.

### 4.1 Layout

| CSS | PAGX | Notes |
|-----|------|-------|
| `display: block` | default (`Layer` without `layout`) | block stacking is the default |
| `display: flex` | enables `layout` on the parent Layer | required to activate flexbox |
| `display: inline` / `inline-block` | downgraded to `block` (warning) | not a true inline model |
| `flex-direction: row` | `layout="horizontal"` | default of flex |
| `flex-direction: column` | `layout="vertical"` | |
| `flex-direction: row-reverse` / `column-reverse` | falls back to `row` / `column` (warning) | reverse ordering not modelled |
| `gap: N` | `gap="N"` | single value only |
| `padding: …` | `padding="…"` | CSS shorthands `N`, `T R`, `T R B L` |
| `margin: …` / `margin-*` | folded into positioning / a transparent padding wrapper (see below) | no PAGX per-child margin; supported, not dropped |
| `align-items: stretch | center | flex-start | flex-end | baseline` | `alignment="stretch|center|start|end"` (`baseline` passed through) | |
| `justify-content: flex-start | center | flex-end | space-between | space-evenly | space-around` | `arrangement="start|center|end|spaceBetween|spaceEvenly|spaceAround"` | |
| `flex: N` | `flex="N"` | integer/unitless grow only; `none`→`0`, `auto`/`initial`→`1` |
| `flex-shrink: 0` | dropped silently (PAGX never shrinks) | other values warn — use `flex: N` |

`margin` is part of the subset: PAGX has no per-child margin, so the importer reproduces it.
On `position: absolute` elements the margins fold into the existing `left/right/top/bottom`
anchors; on flow / flex children the importer wraps the element in a transparent outer Layer
whose `padding` equals the four-side margin. Uniform per-child main-axis margins on a flex
container are additionally promoted onto the container's `gap` (see §11).

Disallowed (warning + skip): `flex-wrap`, `flex-grow`, `flex-basis`
(use `flex: N` shorthand), `display: grid`, `grid-*`, `float`,
`order`, `align-content`, `align-self`, `direction`.

### 4.2 Sizing

| CSS | PAGX |
|-----|------|
| `width: N px` / `height: N px` | `width="N"` / `height="N"` |
| `width: N%` / `height: N%` | `width="N%"` / `height="N%"` |
| `box-sizing: border-box` | default (and only) behaviour |

`min-*` / `max-*` and `aspect-ratio` are warned and ignored.

### 4.3 Positioning

| CSS | PAGX |
|-----|------|
| `position: absolute` + `left/right/top/bottom: N` | `includeInLayout="false"` + `left|right|top|bottom="N"` on the Layer |
| `position: relative` | silently dropped (no-op) |
| Negative offsets (e.g. `top: -6px`) | passed through unchanged |

`position: relative` is dropped silently — PAGX has no containing-block concept (child
Layers always anchor to their direct parent), so the declaration has no PAGX-side
effect. Pairing `position: relative` with `left/right/top/bottom` offsets is therefore
also a no-op (the offsets are ignored alongside the dropped position).

`position: fixed`, `position: sticky`, and absolute positioning on text leaves
(`<p>`, `<span>`) are warned and downgraded to absolute on the surrounding Layer.

### 4.4 Painting and Effects

| CSS | PAGX |
|-----|------|
| `background-color: <color>` | `<Rectangle width="100%" height="100%" roundness="…"/>` + `<Fill color="…"/>` (background pair, see §5) |
| `background-image: linear-gradient(angle, c1 [p], c2 [p], …)` | inline `<LinearGradient>` inside `<Fill>` (`startPoint`/`endPoint` derived from angle) |
| `background-image: radial-gradient(…)` | inline `<RadialGradient>` (center/radius derived from `circle at … N%`) |
| `background-image: conic-gradient(from angle at position, …)` | a full `0..360°` `<ConicGradient>` with a rotation matrix of `angle − 90°` about its center; resolved tiles use pixel coordinates and `fitsToGeometry="false"` |
| `background-clip: text` (alias `-webkit-background-clip: text`) | routes the element's background onto descendant text fills (`<TextBox>` / `<Text>` get a `<Fill>` carrying the gradient, or the solid colour when no gradient layer is present) and suppresses the rectangle that would otherwise paint behind the text. This mirrors CSS, where the inherited transparent `text-fill-color` leaves the clipped background as the only glyph paint, so the background outranks `color`. A gradient `background-image` wins over a solid `background-color` (CSS paints the colour below the image layers). A fully transparent `background-color` carries no paint: the property is a no-op for that element. |
| `background-image: url(...)` | raster images use tile-sized `<ImagePattern>` fills; SVG tiles remain vector import directives |
| `background-size`, `background-position`, `background-repeat`, `background-origin`, `background-clip` | per-image layout for both URLs and gradients on resolved pixel boxes; supports `auto`, lengths/percentages, `contain`/`cover`, position keywords and edge offsets, and two-axis `repeat`/`no-repeat`/`space`/`round` |
| `background-blend-mode: <mode>, …` | each background layer blends against preceding background layers in an isolated background stack, below the element's content and border |
| `mask-image: url(data:image/svg+xml,...)` (+ `mask-mode` / `mask-size` / `mask-position` / `mask-repeat`) | the referenced SVG becomes a PAGX mask layer; `mask-mode` selects Alpha vs Luminance, `mask-size` / `mask-position` drive its scale / offset |
| `clip-path: url(#id)` | resolves the referenced hidden `<clipPath>` into a contour mask layer. Static geometric forms (`inset()`/`circle()`/`ellipse()`/`polygon()`/`path()`) have no PAGX primitive and are dropped with a warning — but an *animated* geometric `clip-path` is supported as a contour-mask morph (see §13.2) |
| `border-radius` with 1–4 px or percentage values per axis, optionally separated by `/` | Percentages use the used width horizontally and height vertically. Overlapping corners shrink by a common factor. Uniform circular corners use `Rectangle.roundness`, an inscribed ellipse uses `Ellipse` and other corners use a `Path`. |
| `border: W <style> C` | `<Stroke color="C" width="W" align="inside"/>` (`solid`/`dashed`/`dotted` first-class; other styles downgraded to `solid` with a warning) |
| `box-shadow: X Y [B [S]] [C]` (one or more, optional `inset`) | `<DropShadowStyle>` or `<InnerShadowStyle>` per shadow; for a resolved box, non-zero spread `S` is rendered using the expanded or contracted box geometry |
| `opacity: A` | `Layer.alpha = A` |
| `mix-blend-mode: <mode>` | `Layer.blendMode = <mode>` |
| `isolation: isolate \| auto` | `isolate` sets `Layer.passThroughBackground = false`; `auto` keeps the default background pass-through |
| `filter: blur(X) drop-shadow(X Y [B] [C])` (no spread or `inset`) | chain of `<BlurFilter>` / `<DropShadowFilter>`; static colour adjustments use `<ColorMatrixFilter>` |
| `filter: url(#id)` backed by `feTurbulence(type="fractalNoise", numOctaves="3")` + `feDisplacementMap` | `<TextureFilter>`; the noise must use `type="fractalNoise"` and `numOctaves="3"`, and the displacement must select `xChannelSelector="R"` / `yChannelSelector="G"` with `in2` naming that noise (an omitted input defaults to the previous primitive). Frequency maps to Size X/Y and half the displacement scale maps to radius; size and radius are clamped to `[0, 100]`. `baseFrequency` must contain one or two finite non-negative values, otherwise the primitive is not imported as Texture. A zero size is emitted as zero frequency, so it remains distinguishable from the default size without metadata. The optional `data-pagx-seed`, `data-pagx-size-x`, `data-pagx-size-y`, and `data-pagx-radius` attributes preserve editable values that the approximation may not infer exactly. `clipToShape` is carried solely by the `feComposite operator="atop"` stage, keeping the filter graph as the visual source of truth. Valid size and radius metadata takes precedence over the standard attributes; a material mismatch emits a warning. When a zero size forces the displacement scale to zero, radius metadata remains authoritative without a mismatch warning. A malformed size or radius metadata value is ignored with a warning and the standard SVG attributes remain authoritative |
| `backdrop-filter: blur(X)` | `<BackgroundBlurStyle>` |
| `transform: <fn-list>` | composed in CSS order into a 4x4 pose. Every function is supported: `translate[X\|Y\|Z\|3d]`, `scale[X\|Y\|Z\|3d]`, `rotate[X\|Y\|Z\|3d]`, `skewX`/`skewY`/`skew`, `matrix`, `matrix3d`, `perspective`. Functions need no separator (`rotate(45deg)scale(2)` is legal), and a length argument may be `px`, or a percentage of the element box (width on X, height on Y). `calc()` is not supported: it needs CSS type checking, and the snapshot path already hands over computed values. Angle arguments accept `deg` / `grad` / `rad` / `turn` case insensitively; a unitless angle is only valid as `0`, and any other unit invalidates the declaration. A pose that stays on the z = 0 plane is written onto `Layer.matrix`; a pose with depth or perspective onto `Layer.matrix3D` (3D poses must be invertible). `transform-style: preserve-3d` maps onto `Layer.preserve3D` |
| `perspective` / `perspective-origin` | the declaring element acts as a camera for its **direct children**: the distance must be a non-negative length; values below 1px are clamped to 1px for rendering, and only `none` disables the camera. A fixed camera wrapper preserves the child's own pose. Unpositioned children of a non-flex layout host retain the camera without changing percentage or intrinsic sizing; their `preserve-3d` descendants remain projected. Children whose position or camera cannot be represented (including flex placement and unresolved far-edge positioning) remain unprojected with a diagnostic. See §13.7 |
| `transform-origin` | resolved against the element box (`px`, `%`, `left`/`center`/`right`/`top`/`bottom`, plus the optional px depth) and written onto `Layer.anchor` / `anchorZ`; the pose itself stays un-pivoted. An invalid token (bad unit, bad percentage, a fourth component) is rejected with a warning and the pivot falls back to the **box centre**; a legal value that needs a box size which is not available warns and pivots at the top-left corner |
| `overflow: hidden` on a Layer | `Layer.clipToBounds = true` |
| `overflow: <x> <y>` (two-value shorthand) on a Layer | `Layer.clipToBounds = true` when either axis is not `visible` (`hidden` / `clip` / `scroll` / `auto` / `overlay`), matching CSS's rule that a non-`visible` axis makes the box a clipping container; `visible visible` leaves the box unclipped. `scroll` / `auto` / `overlay` additionally warn, since PAGX cannot model the scroll affordance they imply |

`background-clip: text` fills the glyphs (see the row above). Box clips use rounded contour
masks independently from `background-origin` (default `padding-box`). The background color
uses the bottom image layer's clip. Short property lists cycle; `none` image entries retain
their indices. The `background` shorthand preserves these per-layer descriptors.

Generated gradients have no intrinsic dimensions or aspect ratio: `20px auto` uses a 20px
tile width and the positioning area's height. Gradient repetition describes colors within a
tile; background repetition places tiles. Repeated vector tiles use `Repeater`, with shared
internal edges drawn without per-tile antialiasing and outer edges clipped separately.
The importer limits a background image to 65,536 visible tiles (4,096 SVG tiles), and expanded
gradient periods to 4,096 color stops; exceeding a limit emits a diagnostic and omits that
image. Unsupported layout syntax also emits a diagnostic. Position `calc()` supports sums
of absolute lengths and percentages.

Disallowed (warning + skip): `border-{top,right,bottom,left}`, per-corner `border-*-radius`,
`outline`, and geometric `clip-path` forms (`inset`/`circle`/`ellipse`/`polygon`/`path`).

The importer paints sibling layers in document order; it does not resolve CSS `z-index`.
`tools/html-snapshot` resolves the source page's stacking contexts and paint phases before
emitting this subset. It retains compositing groups with `isolation: isolate`, and marks
planned containers `data-pagx-paint-order="fixed"`. Flex inference must leave these containers'
absolute children in their emitted order: geometric separation alone does not prove that
descendants, shadows or overflowing content can be reordered safely. Explicit flex layouts
remain supported.

The snapshot builds a `PaintScene` before serializing the subset. Its `sources` table records
source identity and DOM parent ids; ordered paint items separately record stacking contexts and
clip scopes. The snapshot API exposes this table as `sourceTree`. A contiguous element decoration
and its content share one source box. Non-contiguous anonymous coordinate ancestors are omitted
when their offsets can be composed exactly; named elements, custom data, effect scopes and clips
remain explicit. Clip-local coordinate conversion does not require a reset wrapper. Normal and
current-state captures share this lowering. Private paint attributes are consumed by the importer
and are not PAGX custom data.

### 4.5 Text

| CSS | PAGX |
|-----|------|
| `color: <color>` | `<Fill color="…"/>` next to the text (inherited) |
| `text-decoration-color: <color>` | colour of the underline / strike overlay rectangle (inherited; see §6) |
| `font-family: name` | `Text.fontFamily` |
| `font-size: N px` | `Text.fontSize` |
| `font-weight: normal | bold | N` | CSS numeric weight (1–1000, without rounding) selects an available face after width and slant matching; the actual face name is written to `Text.fontStyle`, without synthetic bold. For an `@font-face` family, a heavier declared face can raise the exported weight, but a heavier CSS request is not lowered (see §3.5) |
| `font-style: normal | italic | oblique` | selects the face slant before weight matching; synthetic italic remains a fallback for an upright face |
| `font-stretch: <keyword> | N%` | selects the face width first (normal is 100%); inherited, including captured text runs |
| `letter-spacing: N px` | `Text.letterSpacing` |
| `-webkit-text-stroke: W C` (or the `-webkit-text-stroke-width` / `-webkit-text-stroke-color` longhands) | adds a text `<Stroke color="C" width="W"/>` to the glyph run |
| `text-align: start | left | center | right | justify` | `TextBox.textAlign = "start|center|end|justify"` (`left` → `start`, `right` → `end`) |
| `line-height: N px` / `line-height: N` (unitless multiplier) / `N%` | `TextBox.lineHeight` (unitless and % are resolved against the element's `font-size`) |
| `text-decoration: underline | line-through` | 1px `<Rectangle>` overlay (`bottom="0"` / `centerY="0"`), see §6 |
| `white-space: nowrap` | `TextBox.wordWrap = false` |
| `writing-mode: vertical-rl | vertical-lr` | `TextBox.writingMode = "Vertical"` (horizontal modes are the default) |
| `overflow: hidden` (or any non-`visible` axis) on a text container | `TextBox.overflow = "hidden"` |
| `text-overflow: ellipsis` | warning (not implemented in PAGX) |

Disallowed (warning + skip): `text-transform`, `text-indent`, `word-spacing`, `direction`,
`unicode-bidi`, `font-variant`, `font` shorthand. Web fonts are accepted through local
or inline `@font-face` sources (see §3.5).

Font matching uses platform/font metadata for installed and registered static faces. Exact PAGX face names remain exact-name requests. Missing faces use the CSS width, slant and weight search order within the same family. Snapshot web fonts use their declared `@font-face` descriptors and preserve ordered Unicode subsets. Arbitrary variable-axis instantiation is outside this subset.

**Inline text shrink-to-fit.** A non-wrapping inline text leaf (`<span>` / `<a>` with
`white-space: nowrap` or `pre`) drops its authored inline-axis size and lets the shaped text
drive the box, matching CSS shrink-to-fit. This keeps the box consistent with the glyphs PAGX
actually renders instead of freezing the browser-measured px width baked in by
`tools/html-snapshot` (which pegs the box to the browser's font metrics and mis-centres or
clips text once a render host substitutes a different face — common for CJK / web fonts). The
size is kept — not dropped — when any of these hold, since it is then load-bearing: a
block-level leaf (`<p>` / `<h1>`…`<h6>`), a wrapping leaf (the width is the wrap boundary), a
leaf whose box paints a background/border/shadow, a leaf anchored against its far edge
(`right` / `bottom`), or a flex-grow child.

### 4.6 Custom Data

Attributes prefixed `data-*` are preserved on the produced PAGX node as `data-*` custom
attributes (matches PAGX `data-*` convention in `spec/pagx_spec.md` §2.3). The HTML
`id` attribute is propagated to the corresponding Layer `id` after collision-avoidance.

## 5. Container vs. Background

An HTML container owns its background and its direct children in one PAGX Layer. The Layer's
`padding` includes the CSS padding and border. `contentsPadding="0"` keeps background and border
geometry in the border box independently of child layout (see `spec/pagx_spec.md` §4.2):

```xml
<Layer width="100%" height="100%" layout="vertical" padding="…" contentsPadding="0">
  <Rectangle width="100%" height="100%" roundness="…"/>
  <Fill color="…"/>
  <!-- direct children -->
</Layer>
```

Absolute children use `referencePadding` equal to the parent's CSS border widths, so percentage
sizes and positional constraints resolve against its padding box. Generated decoration and mask
children use `referencePadding="0"`. Effect scopes may still require a wrapper, for example an
outer box shadow outside an overflow clip; padding alone never does.

## 6. Text Decoration

Underline and strike-through are rendered as overlay rectangles inside the same `Layer`:

- `text-decoration: underline` → 1px `<Rectangle>` at `bottom="0"`
- `text-decoration: line-through` → 1px `<Rectangle>` at `centerY="0"`

When the decoration color differs from the text color, the rectangle is wrapped in a Group
to isolate its `<Fill>`.

## 7. Images and Inline SVG

- `<img src="path" width="W" height="H"/>` resolves `src` into a `<Image>` resource (data
  URI accepted; relative paths are resolved against the input file's directory) and emits
  `<Rectangle width="100%" height="100%"/>` filled with `<ImagePattern image="@id"/>`.
  `border-radius` set directly on the `<img>` rounds that rectangle.
- All five `object-fit` values are supported. The default is `fill`. `none` uses natural
  CSS dimensions; `scale-down` selects the smaller of `none` and `contain`.
- `object-position` defaults to `50% 50%`. Keywords, percentages, absolute lengths,
  four-token edge offsets, and affine `calc()` expressions are supported. Percentages resolve
  against **content-box size minus concrete object size**, including negative space for `cover`.
  The generic one/two/four-token position grammar is distinct from background's three-token form.
- Simple centered raster images retain `Stretch` / `LetterBox` / `Zoom` fills. Other images use
  a positioned content layer, sized after percentage/flex layout, with a content-box clip. Border,
  padding, rounded content corners, backgrounds and shadows remain independent of image fitting.
  The resulting geometry captures the import-time layout; editing the outer size or replacing
  a resource later does not re-run CSS object sizing.
- Snapshot images carry private `data-pagx-image-width` / `data-pagx-image-height` metadata
  for the browser's natural CSS dimensions, separately from encoded resource pixels. This preserves
  density-selected sources and browser fallback viewports for dimensionless SVG without changing
  a shared resource. The metadata is consumed by the importer and is not exported as custom data.
  Direct SVG import treats `viewBox` as an aspect ratio, not a natural size; its concrete object
  rectangle becomes the SVG viewport, with native `preserveAspectRatio` semantics.
- The object sizing algorithm follows CSS Images. Chromium currently applies the `scale-down`
  no-enlargement limit to encoded pixels for density-selected raster images; those browser captures
  can differ from the CSS-correct result. `none` uses density-corrected natural dimensions in both.
- Inline `<svg>...</svg>` is captured verbatim and stored as the host `Layer`'s
  `<svg>` import directive. The SVG is resolved during `pagx verify` / `pagx resolve`.
- `<img src="path.svg"/>` is converted into an external import directive
  (`Layer import="path.svg"/>`).

### 7.1 Rounded image wrappers (CSS avatar pattern)

The standard CSS rounded-avatar pattern wraps an `<img>` in a `border-radius` + `overflow:
hidden` container to clip the image to a circular (or rounded-rect) shape:

```html
<div style="border-radius: 9999px; overflow: hidden">
  <img src="avatar.png" style="width: 64px; height: 64px"/>
</div>
```

A literal translation would emit a wrapper layer with `clipToBounds="true"` plus a child
image layer — but `clipToBounds` clips to **rectangular** bounds only (see
`spec/pagx_spec.md` §5.5.2), so the image's square geometry would leak past the wrapper's
rounded corners. To match CSS semantics, the importer folds the `<img>` into the wrapper's
rounded `Rectangle` directly when **all** of the following hold:

- the wrapper has `border-radius: N` and `overflow: hidden`,
- the wrapper has no `padding` / `display: flex` / `gap` (otherwise the importer needs the
  standard outer-background + inner-padded host split),
- the wrapper has exactly one element child, which is an `<img>` (no other elements; only
  whitespace text), and
- that `<img>` exactly covers the wrapper's content box (matching `width` / `height`,
  anchored at `(0, 0)`), has no independent effects, padding, border or animation, and uses
  centered `fill`, `contain` or `cover`. Other cases retain separate geometry and clipping.

The importer walks through up to three nested layout-only wrapper `<div>`s (wrappers that only
pass layout through, with no paint of their own) to find the `<img>`, so common
`div > div > img` avatar markup still folds.

When folded, the emitted PAGX is the canonical rounded-image pattern:

```xml
<Layer width="64" height="64">
  <Rectangle width="100%" height="100%" roundness="9999"/>
  <Fill><ImagePattern image="@avatar"/></Fill>
</Layer>
```

Any background colour / gradient / border / shadow declared on the wrapper is preserved
underneath the folded image fill (i.e. it shows through the image's transparent pixels,
matching CSS painting order). SVG image sources (`.svg`) are never folded — they go
through their own external-import directive path.

## 8. Coordinate / Angle Conventions

- All HTML coordinates are converted to PAGX's top-left origin (y-down).
- CSS gradient angles are measured from the top going clockwise. PAGX gradient angles are
  measured from the +X axis. Linear directions use `css_angle − 90°`. Conic gradients rotate
  a canonical full turn by that angle, instead of changing the native sweep endpoints.
- `linear-gradient` `to bottom right` style keywords are converted to numeric angles.

## 9. Pitfalls

- `margin` is supported (folded into positioning / a padding wrapper, or promoted to `gap`),
  but `padding`, `gap`, and `flex: N` map more directly — prefer them when laying out flex
  children. 
- Don't size flex children with explicit width/height on the main axis — let `flex: N`
  distribute the remaining space.
- Don't mix `position: absolute` children with a flex parent that already has `gap` /
  `align-items` for that axis; the importer downgrades flex but it is rarely the intent.
- Don't use text characters as icons (`+`, `×`, `→`, etc.). Use inline `<svg>`.

## 10. Diagnostics

The importer surfaces issues through `PAGXDocument::errors`. Two severity levels exist:

- **error**: structural problems that prevent producing a document (no `<body>`, no canvas
  size). Returned via `ImportResult::error` in the CLI.
- **warning**: an element/property was skipped or downgraded. Surfaced via
  `ImportResult::warnings`. The `pagx import` CLI **suppresses** these by default; pass
  `--verbose` / `-v` to print them to stderr. API consumers always see them.

Behavior is controlled through `HTMLImporter::Options` (API-level; `pagx import` exposes no
`--html-*` command-line flags — the HTML path is fixed in code):

- `strict` (default false): treat warnings as hard errors (CI use).
- `preserveUnknownElements` (default false): keep unknown tags as empty Layers tagged
  `data-html-unknown="<tag>"` for forensic debugging.
- `autoNormalize` (default true): run the subset normalizer pre-pass (see §11). Disable for
  debugging the raw importer against already-subset HTML.
- `inferFlexFromAbsolute` (**default true**): run the `HTMLFlexInference` pass (see §11),
  which recovers `display: flex` semantics from a flat `position: absolute` input (typically
  the output of `tools/html-snapshot/snapshot.js`). No effect when `autoNormalize` is false.

## 11. Auto-normalization

Before the importer traverses the DOM it runs `HTMLSubsetTransformer` (see
`src/pagx/html/importer/HTMLSubsetTransformer.h`). The transformer rewrites the input into strict subset
form so that the rest of the pipeline only ever sees compliant HTML. It is on by default;
`HTMLImporter::Options::autoNormalize = false` disables it (API-level only — `pagx import`
exposes no `--html-*` flag for it).

The transformer runs as a fixed pipeline of nine core passes plus one optional pass (the
optional `HTMLFlexInference` runs between PropertyFilter and MarginToGapPromotion).
Behaviour:

| Pass | Silently rewrites | Warns and drops |
|------|-------------------|-----------------|
| DocumentSkeleton | merges duplicate `<head>` / `<body>`, lowercases tags, strips comments / processing instructions, drops `<head>` children other than `<title>` / `<meta>` / `<style>` | `<script>` and other disallowed `<head>` content (`subset:unsupported-tag`); external `<link rel="stylesheet">` (`subset:external-stylesheet`); stray top-level elements between `<html>` and `<body>` (`subset:unsupported-tag`) |
| StyleSheetCollector | inlines class- and element-selector rules from a single `<style>` block into the per-element cascade and removes the `<style>` element, re-emitting a `<style>` that carries only the `@keyframes` (§13) and `@font-face` (§3.5) rules | universal `*`, descendant / pseudo / attribute selectors (`subset:unsupported-selector`); `@media`, `@font-face` without a `url()` source and any other at-rule (`subset:unsupported-at-rule`) |
| ComputedStyle | resolves the cascade (inherited → element defaults → element rules → class rules → inline `style`) and writes the merged map back as inline style; coalesces `-webkit-`-prefixed declarations onto their standard name (e.g. `-webkit-background-clip` → `background-clip`) | — |
| PropertyFilter | converts `em` → px (resolved against the parent's computed `font-size`), `rem` → px (16-px base), `vw`/`vh` → px (resolved against canvas size), `pt` → px (`subset:unit-coerced`); collapses `flex: <grow> <shrink> <basis>` to `flex: <grow>` (`subset:flex-shorthand-collapsed`); maps `flex: none`→`0`, `auto`/`initial`→`1`; drops `flex-shrink: 0` (PAGX never shrinks); downgrades `display: inline \| inline-block` to `block`, `flex-direction: *-reverse` to `row`/`column`; silently drops `position: relative` (no-op in PAGX, see §4.3); downgrades `position: fixed \| sticky` to `position: absolute`; keeps `margin*` (folded later), `transform`/`transform-origin` (any supported function list), `transform-style`, `object-fit`, `object-position` (including affine `calc()`), `writing-mode`, `background-image` + per-layer `background-size`/`background-repeat`/`background-position`/`background-origin` (URLs and gradients), `mask-*`, `clip-path: url(#id)`, `-webkit-text-stroke*` | `transform` functions outside the supported set, `flex-shrink` (non-zero), geometric `clip-path` forms, `outline`, `float`, `order`, `align-content`, `align-self`, `direction`, `unicode-bidi`, `flex-wrap`, `flex-grow`, `flex-basis`, `min-*`, `max-*`, `aspect-ratio`, `text-transform`, `text-indent`, `word-*`, `overflow-wrap`, `font-variant`, `font` shorthand, `grid-*`, per-side `border-*`, per-corner `border-*-radius`, `z-index`, `cursor`, `pointer-events`, `user-select`, `visibility` (`subset:unsupported-property`); `var()`, `calc()`, `min/max/clamp()` (`subset:unsupported-property`); other unknown units (`subset:unsupported-property`) |
| HTMLFlexInference *(on by default: `Options::inferFlexFromAbsolute`; no effect when `autoNormalize` is false)* | rewrites a container whose children form a clean 1D row or column of `position: absolute` boxes into `display: flex` with inferred `gap`, `padding`, `align-items`, `flex-direction`; when the container has an explicit main-axis size and the content sits with (near-)equal leading/trailing insets, emits `justify-content: center` instead of symmetric main-axis padding; strips the children's `position` / `left` / `right` / `top` / `bottom` (`subset:flex-inferred`) | containers whose children overlap on both axes, mix cross-axis alignment, or have inconsistent main-axis spacing are left untouched (`subset:flex-inference-skipped`) |
| MarginToGapPromotion | on a `display: flex` container whose in-flow children carry a uniform per-child main-axis margin (leading or trailing pattern), lifts that margin onto the container's `gap` and clears the per-child margins (`subset:margin-promoted-to-gap`) | bails out (leaving margins for `wrapForMargin` to fold) when the container wraps, already has a positive `gap`, has fewer than two participating children, a child has `flex` grow, or any margin is non-px |
| SpaceJustifyOverflowCollapse | on a `display: flex` container using `space-between` / `space-around` / `space-evenly` whose children overflow the main axis, rewrites `justify-content` to `flex-start` so PAGX's flex engine does not overlap items (`subset:space-justify-collapsed-on-overflow`) | left untouched when the size data is incomplete (no explicit px main-axis size, non-px padding/gap, unresolvable child size, or a child with `flex` grow) |
| SpaceEvenlyPaddingCompensation | on a `display: flex` container using `space-evenly`, rewrites `justify-content` to `space-between` and adds the freed step `g = R / (n + 1)` (`R` = free space left after the children and the `n - 1` gaps) to both main-axis paddings, which places every child exactly where `space-evenly` would (`subset:space-evenly-padding-compensated`) | left untouched unless the container has an explicit px main-axis size, a px `gap`, and free space left on the line; an in-flow child whose main-axis size does not resolve to px, that declares `flex` grow, or that carries a non-zero main-axis margin also bails out, as does a padding that does not resolve to px |
| StructureNormalization | wraps stray text inside a container in `<p>` (`subset:text-wrapped`); drops whitespace-only text nodes between elements; leaves `<svg>` subtrees opaque so the SVG resolver can see them verbatim | unknown tags (`<table>`, `<form>`, `<input>`, `<button>`, custom elements, etc.) are removed (`subset:unsupported-tag`); with `HTMLImporter::Options::preserveUnknownElements` they're kept as `<div data-html-unknown="<tag>">` instead |
| InlineStyleEmitter | rewrites every element's resolved style map back into `style="…"` with alphabetically sorted properties for deterministic output; drops the now-redundant `class` attribute (kept when `Options::preserveClassAttribute` is true) | — |

All diagnostics share the `subset:<category>` code namespace and are surfaced through
`PAGXDocument::errors` (and `ImportResult::warnings` for the CLI). In strict mode the first
warning is upgraded to a hard error and the import aborts.

## 12. Worked Example

Input:

```html
<!DOCTYPE html>
<html>
  <body style="width: 320px; height: 96px;">
    <div style="display: flex; flex-direction: row; align-items: center; gap: 12px; padding: 12px;
                background-color: #FFFFFF; border-radius: 12px;
                box-shadow: 0 2px 6px #00000026;">
      <div style="width: 48px; height: 48px; border-radius: 24px; background-color: #6366F1;"></div>
      <div style="display: flex; flex-direction: column; gap: 4px;">
        <span style="font-size: 16px; font-weight: bold; color: #1E293B;">Alice Chen</span>
        <span style="font-size: 13px; color: #64748B;">alice@example.com</span>
      </div>
    </div>
  </body>
</html>
```

Resulting PAGX (after `PAGXOptimizer`):

```xml
<pagx width="320" height="96">
  <Layer width="100%" height="100%">
    <Rectangle width="100%" height="100%" roundness="12"/>
    <Fill color="#FFFFFF"/>
    <Layer width="100%" height="100%" layout="horizontal" gap="12" padding="12" alignment="center">
      <Layer width="48" height="48">
        <Ellipse width="100%" height="100%"/>
        <Fill color="#6366F1"/>
      </Layer>
      <Layer layout="vertical" gap="4">
        <Layer>
          <Text text="Alice Chen" fontFamily="Arial" fontStyle="Bold" fontSize="16"/>
          <Fill color="#1E293B"/>
        </Layer>
        <Layer>
          <Text text="alice@example.com" fontFamily="Arial" fontSize="13"/>
          <Fill color="#64748B"/>
        </Layer>
      </Layer>
    </Layer>
    <DropShadowStyle offsetY="2" blurX="6" blurY="6" color="#00000026"/>
  </Layer>
</pagx>
```

## 13. Animation

The subset supports a single, declarative animation form: CSS `@keyframes` rules combined with
the `animation` shorthand on elements. This is the canonical contract between the
`tools/html-snapshot` capture layer and the importer: the snapshot tool normalizes animations
from many sources (plain CSS `@keyframes`, the Web Animations API, and JS animation libraries
such as GSAP / anime.js — see `tools/html-snapshot/README.md`) into this one form, and the
importer maps it onto the PAGX animation model (`<Animations>` + `Animation` / `Object` /
`Channel` / `Key`).

### 13.1 Accepted form

```html
<head>
  <style>
    @keyframes fadeMove {
      0%   { opacity: 0; transform: translateX(0px); }
      100% { opacity: 1; transform: translateX(40px); }
    }
  </style>
</head>
<body style="width: 200px; height: 100px;">
  <div id="card" style="animation: fadeMove 2s linear infinite;"></div>
</body>
```

- A `@keyframes <name> { <stop> { … } … }` block defines a named timeline. Stops are
  percentages (`0%` … `100%`) or the keywords `from` (= `0%`) / `to` (= `100%`); a single stop
  may list several comma-separated selectors.
- `@keyframes` blocks survive the `<style>`-inlining normalization (a `<style>` element carrying
  only the surviving `@keyframes` is preserved so the importer can read them).
- The `animation` shorthand attaches a `@keyframes` timeline to the element. The longhand
  `animation-name` / `animation-duration` / `animation-timing-function` /
  `animation-iteration-count` / `animation-direction` / `animation-delay` properties are also
  accepted and folded into the shorthand during normalization.
- One animation per element. Comma-separated animation lists keep only the first entry
  (`subset:animation-multiple` warning).

### 13.2 Channel mapping

Only properties that map to a PAGX channel the runtime can actually play back are emitted.
Everything else inside a `@keyframes` stop is warned and dropped
(`subset:animation-unsupported-property`).

| CSS animated property | PAGX channel | Target node | Value type |
|-----------------------|--------------|-------------|------------|
| `opacity` | `alpha` | the element's `Layer` | float |
| `transform` (pure translation only) | `x` / `y` | the element's `Layer` | float |
| `transform` (scale / rotate / skew / any non-pure-translation, staying on the plane) | `matrix` | the element's `Layer` | matrix |
| `transform` (depth or perspective) | `matrix3D` | the element's `Layer` | matrix3D |
| `color` | `color` | the element's bound primary text `SolidColor` | color |
| `background-color` | `color` | the element's bound background `SolidColor` | color |
| `filter: drop-shadow(...)` | `offsetX` / `offsetY` / `blurX` / `blurY` / `color` | a `DropShadowFilter` on the element's `Layer` | float / color |
| `filter: blur(...)` | `blurX` / `blurY` | a `BlurFilter` on the element's `Layer` | float |
| `filter: brightness(...)` | `alpha` (clamped to `[0,1]`) | a generated nested `Layer` | float |
| `clip-path` (geometric `inset`/`circle`/`ellipse`/`polygon`/`path`) | `point{i}.x` / `point{i}.y` | a `Path` inside a contour-mask `Layer` | float |

`transform` is parsed per keyframe into the same 4x4 pose the static path builds (a whitespace
separated function list composed in CSS order). When *every* keyframe is a pure translation the
animation uses the cheaper `x` / `y` channels (which stack on top of the layout-assigned position).
A flat pose routes the whole affine through one `matrix` channel, and a pose with depth or
perspective through one `matrix3D` channel. Rejection and regularization happen at different stages
and must not be conflated: a stop whose pose cannot be placed is rejected while it is parsed (that
stop is dropped), and a flat stop the placement already accepted — `scale(0)` is the canonical case —
becomes singular when it is lifted onto `matrix3D`, which PAGX cannot persist because every
`matrix3D` keyframe must be invertible. A zero scale written as a **factor** (`rotateY(-90deg)
scale(0)`) therefore has that factor clamped to `epsilon = min(1e-3, 0.5 / max(width, height))`
*before* the multiply, so the stop keeps its rotation instead of losing it. The substitute takes the smaller of a fixed upper
bound and a budget derived from the reference box: `1e-3` keeps a box of up to 500px within half a
pixel and stays far from the float32 noise floor where the runtime's rotation / scale decomposition
would start to wobble, while `0.5 / max(width, height)` tightens it for larger boxes — a 60px box
uses `1e-3` (a 0.06px edge), a 20000px box uses `2.5e-5`. That bound is **local to the box's own
coordinates**, not a promise about the composed result: an ancestor transform or a camera can still
enlarge the remainder into visible pixels, and with `overflow: visible` the painted content may
exceed the reference box the budget was derived from.
Clamping after the multiply cannot work — zero times anything is still
zero, and the direction is already gone. A singular stop that comes from an authored **matrix**
(`matrix3d(0, …)`) carries no direction to recover, so it is still dropped and reported
(`subset:animation-unsupported-property`). The same clamp fills the `matrix3D` channel's fill-mode
hold, so an element whose static pose is `scale(0)` stays sub-pixel outside the active window instead
of showing at full size. When that hold's singular static pose comes from a **matrix**, no direction
can be restored, so the hold is `diag(epsilon, epsilon, 1)` with the authored translation: still
invertible, and invisible at the element's own position under the same half-pixel bound. Static poses
and 2D tracks keep the authored `0`: the 2D `matrix` channel accepts a singular matrix, which is also
what CSS interpolates discretely.

Two CSS behaviours are deliberately not reproduced, and cannot be without changing the PAGX
keyframe format:

* `transform` is interpolated **per function parameter** in CSS, while PAGX interpolates the
  decomposed keyframe matrix (translation, rotation, scale, skew). A track whose stops repeat the
  same function list can therefore differ between keyframes even though both endpoints match — two
  different authored paths (`translateX(100px)` then `rotate(90deg)` versus the reverse order) can
  produce identical endpoint matrices and different midpoints, and a matrix cannot recover which
  path was meant. Only the endpoints are guaranteed.
* An authored `perspective()` combined with a pivot that has depth cannot be reproduced: CSS
  conjugates `transform-origin` across the whole function list, while PAGX conjugates only the
  affine part through `anchor`. The importer reports it and keeps the pose it can express. Neither channel carries the pivot:
`transform-origin` stays on the animated layer as `anchor` / `anchorZ`, which the runtime applies
once after interpolation, so the pivot cannot drift between keyframes. Layout-affecting properties
(`width`, `height`, `margin`, `padding`, `gap`, `flex`, …) are never animatable (see §4.4) and are
dropped with `subset:animation-unsupported-property`.

> Matrix-channel interpolation decomposes each keyframe into translation / scale / rotation / shear
> and interpolates those components (`pagx/runtime/MatrixDecompose.h`); it cannot recover full turns
> or rotations crossing ±180° between two adjacent keyframes, so very large per-segment rotations
> take the short way around. Authoring intermediate `@keyframes` stops (the common case) avoids this.

The animated element's `Layer` is given a generated `id` (prefix `anim`) when it has no author
`id`, so the emitted `<Object target="…">` can reference it. Text and background emitters bind
their own paint targets before animation lowering; wrappers and nesting depth do not affect
ownership. `color` and `background-color` produce independent channels and restore their own
baselines. When the corresponding solid paint is absent, the channel is dropped with
`subset:animation-unsupported-property`; another descendant's fill is never substituted.

**Filter animation.** A `filter` chain animated between `none` and supported filter functions
(or an animated `box-shadow`, which the capture layer folds into an equivalent `drop-shadow`) lowers
onto runtime animation channels. Every `drop-shadow` in the chain is kept in author order
— a "chromatic aberration" stack of several offset-only shadows becomes one animated
`DropShadowFilter` per slot, so the whole stack composites rather than a single representative. A
stop that omits a given shadow slot drives that slot's `color` alpha to zero so the ghost fades in
and out instead of snapping. `blur(...)` folds onto a single `BlurFilter` radius. An existing static
filter node on the element is reused as the animation target; otherwise a zero/transparent baseline
node is minted so fill-mode can restore the "off" state. `brightness()` is approximated by an
independent nested Layer opacity so it composes with authored `opacity`; values above `1` clamp to
`1` because opacity cannot amplify RGB. Other animated colour-adjustment functions are dropped with
`subset:animation-unsupported-property`.

**Clip-path animation.** A `clip-path` animated through geometric shapes (`inset()` / `circle()` /
`ellipse()` / `polygon()` / `path()`) becomes an animated contour mask — a wipe / reveal / iris.
This is broader than the static path, which only accepts `clip-path: url(#id)` and drops geometric
forms (§4.4): the capture layer normalizes every keyframe shape to a canonical `path("d")` in
border-box pixels, and the importer drives the mask's `Path` with per-point `point{i}.x` / `.y`
channels. All keyframes must resolve to the **same** shape structure (same verb / point count); CSS
itself refuses to interpolate mismatched shapes, so a mismatch drops the clip channel with
`subset:animation-unsupported-property`. Only the point coordinates that actually vary across the
timeline emit a channel.

### 13.3 Timing mapping

- Frame rate is fixed at 60 fps. `@keyframes` percentages are converted to frame times:
  `time = round(percent / 100 * duration_seconds * 60)`. `animation-duration` accepts `s` and
  `ms` units.
- `animation-timing-function`: `linear` → `linear`; `ease` / `ease-in` / `ease-out` /
  `ease-in-out` and `cubic-bezier(x1, y1, x2, y2)` → `bezier` (the easing is written onto the
  keyframe's `bezier-out` / next keyframe's `bezier-in` handles). `steps(n, <jump>)` /
  `step-start` / `step-end` are not a runtime interpolation type; each `@keyframes` segment is
  expanded into `n` `hold` sub-keyframes reproducing the CSS staircase (all four jump terms —
  `jump-start` / `jump-end` / `jump-none` / `jump-both` — are honoured).
- `animation-iteration-count`: `infinite` → `Animation.loop="loop"`; any finite count → `once`
  (PAGX has no finite repeat count — a finite count > 1 warns with `subset:animation-finite-count`).
  A non-positive count suppresses playback (dropped with the same diagnostic).
- `animation-direction`: `alternate` → `Animation.loop="pingPong"` **only when the count is
  infinite** (finite `alternate` cannot be expressed and is downgraded to `once` with
  `subset:animation-finite-count`); `reverse` / `alternate-reverse` reverse both the keyframe order
  and the easing (`ease-in` becomes `ease-out`, step jumps swap); `normal` keeps source order.
- `animation-delay`: delays keep their signed value when grouping playable animations; unsupported
  animations do not move the timeline. If a group's earliest delay is negative, the importer shifts
  every member's keyframes and the group's
  playback end forward by the same amount until the earliest keyframe starts at frame 0. No
  negative keytimes are emitted and no keyframe is truncated. The PAGX playback window always
  begins at frame 0; HTML `t=0` then lies *after* PAGX frame 0 (by the magnitude of the earliest
  negative delay), so default playback includes the original HTML negative-time segment rather
  than starting on the browser's initial frame. This is reported as
  `subset:animation-timeline-shifted`. For example, a 60-frame cycle with delays -30, 0 and 15
  becomes keyframe intervals 0–60, 30–90 and 45–105; `Animation.duration` is 105 and HTML
  `t=0` corresponds to PAGX frame 30. `once` animations with `none` / `backwards` fill extend
  one frame past the shifted active end to sample the trailing baseline. Each timing group shifts
  independently: animations in different groups keep separate playback windows, so their HTML
  `t=0` can land on different PAGX frames and their absolute start times may no longer align.
  Shifting the entire document for one group's negative delay would unnecessarily move every
  unrelated animation.
  - **Looping animations (deliberate trade-off).** CSS applies the delay to the first iteration
    only and then loops seamlessly. A PAGX `Animation` repeats its whole `[0, duration]` window,
    so a nonzero delay changes repeated playback and warns with
    `subset:animation-delay-replayed`. Positive delays create pauses on every pass; a negative
    delay may change the starting phase without adding a pause. Seamless looping would require either a first-iteration
    offset in the PAGX model or keyframes rotated by the delay and split at the cycle seam; both
    are rejected so the imported keyframes stay a plain, editable offset of the CSS `@keyframes`.
  - **Staggered groups.** Looping animations with the same cycle length and loop mode share one
    `Animation` whose duration reaches the latest keyframe after the shared time shift, so the
    stagger stays aligned on every pass. Let `start = min(0, minDelay)`. The shared period is
    `duration + maxDelay - start` (`pingPong` round trips take twice as long). Each member pauses
    for `delay - start` at the head and `maxDelay - delay` at the tail: every member is still for
    `maxDelay - start` frames per pass, including members without a delay. With only nonnegative
    delays, this reduces to a still share of `maxDelay / (maxDelay + duration)` and a period of
    `maxDelay + duration`, slower than the browser. The original CSS cycle is used only while
    grouping during import; the exported `Animation.duration` includes the delay and group shift,
    so downstream consumers cannot recover the original CSS cycle from that value alone;
    - at the window ends (the `pingPong` turning points and the loop seam) all members reach
      their extreme values at the same time, so the stagger collapses there.
    - Example: four bars with a `1.1s` (66-frame) `alternate` cycle staggered by `0.15s` (9
      frames) share `duration="93"`. The undelayed bar holds its last value for 27 frames per
      pass, and a round trip takes 186 frames instead of the browser's 132.
- `animation-fill-mode`: `none` (default) shows the element's non-animated baseline before the
  delay elapses and after a `once` animation ends; `forwards` holds the final keyframe past the
  end; `backwards` shows the first keyframe during the delay; `both` combines the two. Implemented
  by injecting baseline `hold` keyframes at the boundaries (`Loop` / `PingPong` have no "after"
  region, so only the leading baseline applies there). Because looping animations replay the
  delay, the leading baseline also reappears on every pass under `none` / `forwards`.

### 13.4 Resulting PAGX

The example in §13.1 converts to:

```xml
<pagx width="200" height="100">
  <Layer id="card" width="100%" height="100%"/>
  <Animations>
    <Animation id="card_anim" duration="120" frameRate="60" loop="loop">
      <Object target="card">
        <Channel name="alpha" type="float">
          <Key time="0" value="0"/>
          <Key time="120" value="1"/>
        </Channel>
        <Channel name="x" type="float">
          <Key time="0" value="0"/>
          <Key time="120" value="40"/>
        </Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>
```

### 13.5 Inline SVG shape animation

Animations on inline `<svg>` shapes are lowered onto the per-shape painter nodes rather than the
element `Layer`, unlocking icon and line-art motion:

| SVG animated property | PAGX channel | Target node |
|-----------------------|--------------|-------------|
| `opacity` | `alpha` | the shape's `Layer` |
| `transform` (pure translation only) | `x` / `y` | the shape's `Layer` |
| `fill` | `color` | the shape's `Fill` |
| `fill-opacity` | `alpha` | the shape's `Fill` |
| `stroke` | `color` | the shape's `Stroke` |
| `stroke-opacity` | `alpha` | the shape's `Stroke` |
| `stroke-dashoffset` | `dashOffset` | the shape's `Stroke` |

`stroke-dashoffset` drives the path-trace **line-draw** idiom (`stroke-dasharray: 1;
stroke-dashoffset: 1 → 0` with `pathLength="1"`); the captured author-space value is rescaled into
user units exactly like the static dash import. A non-translation `transform` on an SVG shape has no
`matrix` channel (unlike a regular HTML element) and is dropped with
`subset:animation-unsupported-property`. Unlike regular elements, one inline-SVG shape may carry a
**comma-separated `animation` list** — each entry becomes its own `Animation` (the line-draw + fill-in
idiom `animation: draw 1s …, fill 0.4s …` is the common case).

### 13.6 Diagnostics

| Code | Meaning |
|------|---------|
| `subset:animation-unsupported-property` | a `@keyframes` declaration targets a property/channel the runtime cannot play; dropped |
| `subset:animation-filter-approximated` | animated `brightness()` is mapped to opacity and values above 1 are clamped |
| `subset:animation-unknown-keyframes` | `animation` references a `@keyframes` name that was not defined; the animation is dropped |
| `subset:animation-finite-count` | `animation-iteration-count` is a finite value > 1; coerced to `once` |
| `subset:animation-delay-replayed` | an infinite animation has a nonzero `animation-delay`; PAGX repeats the converted playback window instead of applying the delay only to initial playback |
| `subset:animation-timeline-shifted` | a negative `animation-delay` moved the group's origin before CSS `t=0`; PAGX playback starts with the pre-roll |
| `subset:animation-multiple` | a comma-separated `animation` list was truncated to its first entry |
### 13.7 Perspective semantics

CSS has two ways to declare a camera, and they disagree about the pivot:

| Form | Where the projection lives | Does `transform-origin` conjugate it? |
|------|----------------------------|----------------------------------------|
| parent `perspective: <d>` + child `transform` | parent (a camera) | no — same as PAGX / AE / Lottie |
| `transform: perspective(<d>) …` on the element | element (a camera of its own) | yes — CSS conjugates the whole function list |

PAGX keeps the projection outside `anchor` (`M = P · T(anchor) · L · T(-anchor)`), i.e. the
first form. `tools/html-snapshot` therefore rewrites the second form into the first: the element
becomes a child of a wrapper carrying `perspective: <d>` and
`perspective-origin: <the element's transform-origin>`, and its own transform loses the
`perspective()` term. The two forms are algebraically equal for a pivot **on** the layer plane.

Limits of that rewrite, in order of how often they are hit:

* A pivot with depth (`transform-origin: 0 80px 30px`) cannot be carried over, because
  `perspective-origin` has no z component. The rewrite is skipped (counted as `camera-skips:
  depth-pivot` in `eval-animation`) and the element keeps the function form: its pose still carries
  the projection, but PAGX composes `P · T(a) · L · T(-a)` where CSS composes `T(a) · P · L · T(-a)`,
  so the projected size differs by that ordering term (a few percent at `d = 600px` with a 30px
  pivot depth). Skipping the rewrite must never drop the projection itself.
* With a resolved declaring box and vanishing point, an unpositioned flow child of a non-flex layout
  host is placed at its padding origin. A branch-local camera wrapper takes the child's sizing slot
  and carries `T(origin) * P * T(-origin)` there; percentage allocation, intrinsic measurement and
  the child's own pose stay separate. The original `preserve-3d` flag and generated margin hosts
  retain descendant depth; real flat or clipping boundaries are not opened. Sibling branches are
  not merged into a shared 3D context. A child placed by flex, or whose camera/position cannot be
  represented, is still left **unprojected** with a diagnostic; no initial layout position is frozen
  and the camera is not folded into object keyframes.
* An authored `perspective()` whose element also declares a pivot with depth is reported at import:
  the projection centre cannot be reproduced (see the interpolation limits in §13.2), and the pose
  keeps the expression PAGX can hold.
* A `perspective-origin` that cannot be resolved against the declaring box (no absolute size)
  warns once and is **not applied**: the vanishing point cannot be reproduced, so the children are
  left unprojected instead of being projected about the layer origin.
* The wrapper doubles as the child's containing block, so it is only built when the declaring box has
  a **resolved reference size** — a resolvable `perspective-origin` is not enough. With an unknown
  size (`width: auto`, a percentage) the camera is **not applied**, the layout and the pose stay as
  authored, and one diagnostic reports the dropped projection; a size-less wrapper would collapse
  every percentage inside it.
* A child positioned only by `right` / `bottom` is wrapped like any other positioned child: the far
  edges shift by `+origin` and the near ones by `-origin`.
* An inline-SVG shape animation ignores the parent camera. That is not a loss: shape transforms are
  restricted to the z = 0 plane (a 3D shape pose is rejected with a diagnostic), and a flat pose
  projects to itself (`w = 1`), so folding the camera in would not change a pixel.
