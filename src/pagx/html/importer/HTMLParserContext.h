/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "pagx/HTMLImporter.h"
#include "pagx/PAGXDocument.h"
#include "pagx/html/importer/HTMLAnimationBuilder.h"
#include "pagx/html/importer/HTMLBoxAttributes.h"
#include "pagx/html/importer/HTMLDetail.h"
#include "pagx/html/importer/HTMLDiagnosticSink.h"
#include "pagx/html/importer/HTMLIdAllocator.h"
#include "pagx/html/importer/HTMLImageResources.h"
#include "pagx/html/importer/HTMLInlineSvgEmitter.h"
#include "pagx/html/importer/HTMLLayerBuilder.h"
#include "pagx/html/importer/HTMLObjectLayout.h"
#include "pagx/html/importer/HTMLStyleCascade.h"
#include "pagx/html/importer/HTMLTextFragmentBuilder.h"
#include "pagx/html/importer/HTMLValueParser.h"
#include "pagx/types/Color.h"

namespace pagx {

class Image;
class Layer;
struct DOMNode;
class XMLDOM;

/**
 * Internal HTML parser implementation. Builds a PAGXDocument from an HTML DOM, applying
 * the restricted subset rules documented in `spec/html_subset.md`.
 */
class HTMLParserContext {
 public:
  explicit HTMLParserContext(const HTMLImporter::Options& options);

  /**
   * Parses HTML bytes. Returns nullptr on hard error.
   */
  std::shared_ptr<PAGXDocument> parse(const uint8_t* data, size_t length);

  /**
   * Parses an HTML file. Relative image paths in <img> are resolved against this file's
   * parent directory.
   */
  std::shared_ptr<PAGXDocument> parseFile(const std::string& filePath);

 private:
  std::shared_ptr<PAGXDocument> parseDOM(const std::shared_ptr<XMLDOM>& dom);

  // High-level traversal --------------------------------------------------------------
  // body / canvas size detection
  bool resolveCanvasSize(const std::shared_ptr<DOMNode>& body, float& outW, float& outH);

  // Element conversion ----------------------------------------------------------------
  Layer* convertBody(const std::shared_ptr<DOMNode>& body, float canvasW, float canvasH);

  // Converts a single HTML element to a Layer. Returns nullptr for skipped/unsupported
  // elements (diagnostic is emitted internally). When the element is purely a text
  // leaf, the returned Layer contains a TextBox/Text + Fill.
  Layer* convertElement(const std::shared_ptr<DOMNode>& element,
                        const HTMLInheritedStyle& inherited, int depth);

  void attachParentCamera(const std::shared_ptr<DOMNode>& element,
                          const HTMLInheritedStyle& inherited);
  void warnUnprojectedParentCamera(const std::shared_ptr<DOMNode>& element);

  void forwardParentCamera(const HTMLBoxAttributes& box, HTMLInheritedStyle& childInherited);

  // Container conversion (for <div>-like elements). Emits the standard "outer
  // background + inner padded container" double-layer when both background and
  // padding/layout are present.
  Layer* convertContainer(const std::shared_ptr<DOMNode>& element, const HTMLBoxAttributes& box,
                          const HTMLInheritedStyle& inherited, int depth);

  // Text leaf conversion (for <p>, <h1..6>, <span>, <a>). Thin forwarder to
  // `_textFragmentBuilder->convertTextLeaf`.
  Layer* convertTextLeaf(const std::shared_ptr<DOMNode>& element, const HTMLBoxAttributes& box,
                         const HTMLInheritedStyle& inherited);

  // <img> conversion.
  Layer* convertImage(const std::shared_ptr<DOMNode>& element, const HTMLBoxAttributes& box);

  HTMLImageIntrinsicSize imageIntrinsicSize(const std::shared_ptr<DOMNode>& element, Image* image,
                                            const std::string& svgSource,
                                            const std::string& svgContent);
  void emitImageContent(Layer* layer, const HTMLBoxAttributes& box,
                        const HTMLImageIntrinsicSize& intrinsic, Image* image,
                        const std::string& svgSource, const std::string& svgContent);
  void finishImageLayouts();

  // Recovers a CSS `url(...)` background into an `ImagePattern` Fill appended to `layer`
  // (the inverse of `HTMLWriter`'s ImagePattern emission). `background-size` selects the
  // scaleMode (contain/cover/100% 100% → LetterBox/Zoom/Stretch); any explicit pixel size or a
  // tiling `background-repeat` falls back to ScaleMode::None with the pattern matrix carrying the
  // per-axis scale and the position offset. Returns true when a fill was emitted. The layer's
  // background geometry must already be present (added by `applyBackgroundVisuals`).
  bool applyBackgroundImageFill(const HTMLBoxAttributes& box, Layer* layer);
  HTMLBackgroundImage resolveBackgroundImage(const std::string& value);

  // Recovers a CSS `url(...)` background whose source is an SVG — an inline `data:image/svg+xml`
  // URI (`svgContent` carries the decoded payload) or an external `.svg` reference
  // (`svgContent` empty, `svgSource` the path) — as an inline-`<svg>` import directive instead of
  // a raster `ImagePattern`. `<Image>` only carries the formats every renderer is required to
  // decode (PNG/JPEG/WebP/GIF), so an SVG registered as an image would never paint anywhere;
  // routing it through the directive keeps the icon as editable vector nodes after `pagx resolve`.
  // `background-size` / `background-position` replay onto the directive host with the same CSS
  // model as the raster path. A tiling `background-repeat` whose tile is smaller than the element
  // box needs repeated copies that a single directive cannot express, and returns false so the
  // caller falls back to the raster path. Returns true when the directive was emitted. The layer's
  // background geometry must already be present (added by `applyBackgroundVisuals`).
  bool applyVectorBackgroundImageFill(const HTMLBoxAttributes& box, Layer* layer,
                                      const std::string& svgSource, const std::string& svgContent);

  // Intrinsic size in CSS pixels of an SVG payload or local file, or {NaN, NaN} when the source
  // does not parse or carries no resolvable size. `sourceIsFile` selects SVGImporter::Parse()
  // instead of ParseString(); results are memoised by source kind and value.
  std::pair<float, float> resolveSvgIntrinsicSize(const std::string& svgSource, bool sourceIsFile);

  // Folds the standard CSS rounded-image wrapper pattern (a container whose only role is
  // to round-clip a single <img> child via `border-radius` + `overflow: hidden`) into a
  // single Layer whose rounded Rectangle is filled directly by the image. PAGX's only
  // clip primitive (`clipToBounds`) is rectangular, so a naive translation lets the
  // image leak past the wrapper's rounded corners. Returns true (with `layer`
  // populated) on a successful fold; otherwise leaves `layer` unchanged for the
  // caller's normal container-emission path.
  bool foldRoundedImageWrapper(const std::shared_ptr<DOMNode>& element,
                               const HTMLBoxAttributes& box, Layer* layer);

  // Inline <svg> conversion.
  Layer* convertInlineSvg(const std::shared_ptr<DOMNode>& element, const HTMLBoxAttributes& box,
                          const HTMLInheritedStyle& inherited);

  // Walks an inline `<svg>` subtree (before it is serialised into the layer's import directive) and
  // records every shape descendant carrying an inline `style="animation:…"`. Each such shape is
  // given a stable DOM `id` (minted when absent) so the SVG importer can derive its Fill / Stroke
  // painter ids from it, and a `PendingSvgShapeAnimation` is queued targeting those derived ids.
  // `stroke-dashoffset` scaling (real path length / author `pathLength`) is resolved here where the
  // geometry `d` is available, mirroring the static dash scaling in the SVG importer.
  // classRules is the document's SVG class rule table (see CollectSvgClassRules); it supplies the
  // baseline transform for animated shapes so it matches the matrix the SVG importer resolves.
  void collectInlineSvgShapeAnimations(
      const std::shared_ptr<DOMNode>& node,
      const std::unordered_map<std::string, std::string>& classRules);

  // Reserves the element's `id` on the allocator, then records the element when it carries an
  // `animation` declaration so the post-tree-build animation pass can emit a PAGX animation
  // bound to this layer. All `<img>`, inline `<svg>`, and container conversion paths funnel
  // their final outer Layer through this helper to ensure animation capture is exhaustive.
  void assignElementId(Layer* layer, const std::shared_ptr<DOMNode>& element);

  // Rebuilds a PAGX mask layer from the element's CSS `mask-image` (alpha / luminance) or
  // `clip-path` (contour) — the latter from a `url(#id)` <clipPath> reference or a CSS basic
  // shape (`polygon()` / `path()` / `circle()` / `ellipse()` / `inset()`) synthesised into
  // equivalent SVG geometry — and attaches it to `layer` as `layer->mask` / `maskType`
  // (the inverse of `HTMLWriter::writeMaskCSS` / `writeClipDef`). The mask geometry SVG is parsed
  // through `SVGImporter`, and its nodes are transplanted into `_document`. The mask layer is added
  // as a layout-excluded child of `layer` so it shares the masked layer's local
  // coordinate space and is reachable by the renderer's mask lookup. No-op when the box carries
  // neither a mask nor a clip-path reference. `box` supplies the masked layer's resolved size used
  // to frame a contour clip-path SVG.
  void applyMaskOrClip(Layer* layer, const HTMLBoxAttributes& box);

  // Rebuilds an alpha / luminance mask layer from a raster `mask-image: url(...)` (a PNG / JPEG /
  // WebP referenced by file path, `http(s)` URL, or `data:image/<raster>` URI) and attaches it to
  // `layer`. The image is loaded into an `ImagePattern` fill on a Rectangle sized to the image's
  // native pixels, then `mask-size` / `mask-position` scale and offset it onto the masked box (via
  // `applyMaskSizeAndPosition`), mirroring the SVG-mask path. Returns false when `url` is empty or
  // the image cannot be loaded / decoded, so the caller can fall back to warning and dropping the
  // mask. The complement of the SVG data-URI branch handled directly in `applyMaskOrClip`.
  bool applyRasterImageMask(Layer* layer, const HTMLBoxAttributes& box, const std::string& url);

  // Rebuilds an alpha / luminance mask layer from a `mask-image` that is a CSS gradient function
  // (`linear-gradient(...)` / `radial-gradient(...)` / `conic-gradient(...)`, incl. `repeating-*`).
  // The browser hands those over as the computed gradient itself rather than as a `url(...)`, so
  // there is no payload to unpack: the gradient is resolved into the mask positioning area
  // (`mask-size` / `mask-position` applied) and carried by a mask layer's own Fill, which is the
  // form `HTMLWriter::writeMaskGeometry` emits back as an SVG gradient. `mask-repeat` is not
  // modelled — PAGX gradients cannot tile, so an explicit `mask-size` smaller than the element
  // paints one tile rather than repeating it. Returns false when the box is unsized or the value
  // does not parse as a gradient, so the caller can fall back to its other mask sources.
  bool applyGradientImageMask(Layer* layer, const HTMLBoxAttributes& box);

  // Replaces the rectangular `overflow: hidden` clip (`clipToBounds`) with a mask shaped like the
  // element's `border-radius` geometry, so descendants are clipped to the rounded outline rather
  // than the layer rectangle. PAGX's only native clip primitive (`clipToBounds`) squares off the
  // corners a rounded container is meant to cut, and `foldRoundedImageWrapper` only handles the
  // narrow single-full-cover-image case; this generalises rounded clipping to any content (text,
  // multiple children, bordered rings, ...). The mask is an Ellipse for `border-radius: 50%`, a
  // uniform rounded Rectangle, or a per-corner Path — filled opaque white and read as a contour
  // mask. No-op unless the box both rounds its corners and clips overflow; when a CSS
  // mask-image / clip-path already claimed the layer's single mask slot the rectangular clip is
  // kept and a diagnostic is emitted. Must run after `applyMaskOrClip` so that check is accurate.
  void applyRoundedOverflowClip(Layer* layer, const HTMLBoxAttributes& box);

  // Applies the CSS `mask-size` / `mask-position` transform onto a rebuilt alpha/luminance mask
  // layer (the inverse of the size/position emission in `HTMLWriter::writeMaskCSS`). The mask SVG
  // is imported at its intrinsic pixel size; CSS then scales it to `mask-size` and offsets it by
  // `mask-position`, both anchored at the masked element's top-left origin and resolved against
  // its box for percentage / keyword values. `intrinsicW` / `intrinsicH` are the mask SVG's own
  // dimensions; `box` supplies the masked element's size. No-op when size and position are absent
  // or `auto`, or when the intrinsic size is degenerate.
  void applyMaskSizeAndPosition(Layer* maskLayer, const HTMLBoxAttributes& box, float intrinsicW,
                                float intrinsicH);

  // Resolves one axis of CSS `mask-position` into a top-left pixel offset. `token` is a length, a
  // percentage, or an edge keyword (`left`/`right`/`top`/`bottom`/`center`); percentages and
  // keywords resolve against `(boxAxis - maskAxis)` per the CSS background/mask positioning model,
  // while a bare length is the offset from the box's leading edge.
  float resolveMaskPositionAxis(const std::string& token, float boxAxis, float maskAxis);

  // Image resource registration. Thin forwarder to `_imageResources->registerResource`, preceded
  // by `warnIfUnsupportedImageSource`.
  Image* registerImageResource(const std::string& imageSource);

  // Warns when a `data:` image source carries a format outside the `<Image>` supported set
  // (PNG/JPEG/WebP/GIF), which the exported PAGX preserves verbatim and no renderer is required to
  // decode. A `data:` source that declares no media type, or only a generic one, is named by the
  // format sniffed from its magic bytes instead. Reporting it at import time — with the element
  // context the diagnostics carry — is the earliest point the author can act on it; a renderer that
  // cannot decode the payload simply paints nothing. Non-`data:` sources are left alone: a file
  // path is read by the renderer.
  void warnIfUnsupportedImageSource(const std::string& imageSource);

  // Decodes an `Image` node's native pixel size (from inline data, a `data:` URI, or a file
  // path). Returns {0, 0} when the bytes cannot be decoded. Used to recover the per-axis scale
  // of a tiled `background-image` (CSS tile px / native px).
  std::pair<int, int> decodeImageNativeSize(const Image* image);

  // Resolves a raw `<img src>` URL via `_imageResources->resolveSource`.
  std::string resolveImageSource(const std::string& src) const;

  // Inline SVG capture -----------------------------------------------------------------
  // Serialises the given <svg> DOM node back into XML so that we can use it as a PAGX
  // import directive content.
  std::string serializeSvg(const std::shared_ptr<DOMNode>& svgNode);

  // Post-tree cleanup: drops `BackgroundBlurStyle` (CSS `backdrop-filter: blur`) from any layer
  // that sits under an ancestor (or is itself) whose opacity is animated below 1. PAGX renders an
  // `opacity < 1` group into an isolated offscreen surface, so a descendant backdrop-filter samples
  // that empty/self surface instead of the page behind and tints the box with its own colour.
  // Chromium samples the real backdrop, so the blur is invisible when nothing sits behind the box;
  // dropping it matches the baseline far better than the tint artifact. Runs after the animation
  // pass so the fading layers are known. Static `opacity < 1` is handled separately by the
  // box-shadow fallback path in the HTML writer.
  void suppressBackdropBlurUnderOpacityFade();

  // Post-tree animation coalescing: `HTMLAnimationBuilder` emits one `Animation` per animated
  // element (each driving a single element's channels), so a page that animates many siblings
  // (a staggered grid, a list of cards) produces a long run of separate `<Animation>` blocks.
  // A single timeline is easier to read, edit, and drive, so animations that share the same timing
  // are merged into one `Animation` (their objects concatenated): Once animations by original
  // (unshifted) end time / `frameRate` / `loop`; infinite animations by CSS cycle length /
  // `frameRate` / `loop`. Negative delays shift the entire group's origin to its earliest start,
  // so no keyframe has a negative time; the merged duration is the latest shifted end.
  //
  // For infinite animations the merge is not just structural: it decides each member's period.
  // With all delays nonnegative, the merged duration is `maxDelay + cycle`; every member pauses for
  // its own delay at the head and for `maxDelay - delay` at the tail of every pass (a still share of
  // `maxDelay / (maxDelay + cycle)`, including members without a delay). A negative minimum delay
  // instead makes the shared duration `maxDelay - minDelay + cycle`, with each member's leading
  // pause measured from `minDelay`. This keeps the stagger aligned on every pass at the cost of a
  // longer period than CSS; splitting members would let the stagger drift apart over time.
  // Animations with different cycle lengths or loop behaviour stay in separate `Animation` nodes.
  // Runs after both animation build passes.
  void coalesceAnimations();

  // Wraps multiple independent top-level animations in one parallel StateMachine so hosts that
  // drive only PAGScene::getDefaultTimeline() still play every imported HTML animation.
  void buildAnimationStateMachine();

  // Diagnostics ------------------------------------------------------------------------
  // Short forwarders to `_diagnostics`; kept for the very common warn / hardError call
  // sites where the unique_ptr-deref boilerplate would dominate the surrounding code.
  void warn(const std::string& message);
  void hardError(const std::string& message);

  // Member fields ----------------------------------------------------------------------
  HTMLImporter::Options _options = {};
  std::shared_ptr<PAGXDocument> _document = nullptr;

  // Allocates / reserves DOM-side ids and generates fresh non-colliding ones for synthetic
  // layers (e.g. registered images).
  std::unique_ptr<HTMLIdAllocator> _idAllocator = nullptr;

  // Parses CSS string values (color / length / shadow / filter / gradient) into typed PAGX
  // values. Borrows `_diagnostics`, `_canvasWidth` / `_canvasHeight` and `_document`.
  std::unique_ptr<HTMLValueParser> _valueParser = nullptr;

  // Owns the CSS rule tables, the resolved-style cache, the inheritance walk, and the
  // box-attribute parser. Borrows `_diagnostics` and `_valueParser`.
  std::unique_ptr<HTMLStyleCascade> _styleCascade = nullptr;

  // Maps the `@keyframes` + `animation` subset onto PAGX animations. Borrows `_diagnostics`,
  // `_valueParser` and `_idAllocator`; document handle + keyframes registry bound in parseDOM.
  std::unique_ptr<HTMLAnimationBuilder> _animationBuilder = nullptr;

  // Camera attachments that cannot preserve the child's layout report once per document.
  bool _flowChildPerspectiveWarned = false;

  // Resolve attachment after conversion, when the parent's layout host and the child's sizing
  // slot are known. Child keys prevent recursive conversion from overwriting a pending camera.
  struct PendingCamera {
    HTMLParentCamera camera = {};
    // Declaring box reference, used by the positioned wrapper and the flow attachment admission.
    float referenceWidthPx = NAN;
    float referenceHeightPx = NAN;
  };
  std::unordered_map<const DOMNode*, PendingCamera> _pendingChildCamera = {};

  void appendElementChild(Layer* parent, Layer* child, const std::shared_ptr<DOMNode>& element,
                          const HTMLBoxAttributes& box);
  Layer* wrapInCameraLayer(Layer* parent, Layer* child, const std::shared_ptr<DOMNode>& element,
                           const HTMLParentCamera& camera, float referenceWidthPx,
                           float referenceHeightPx);

  // Recorded during `assignElementId` and processed after the whole tree is built (so background
  // fills used by `color` channels already exist).
  struct PendingAnimation {
    std::shared_ptr<DOMNode> element = nullptr;
    Layer* layer = nullptr;
  };
  std::vector<PendingAnimation> _pendingAnimations = {};

  struct PendingImageLayout {
    Layer* layer = nullptr;
    std::shared_ptr<DOMNode> element;
    HTMLBoxAttributes box;
    HTMLImageIntrinsicSize intrinsic;
    Image* image = nullptr;
    std::string svgSource;
    std::string svgContent;
  };
  std::vector<PendingImageLayout> _pendingImageLayouts;
  std::unordered_map<std::string, HTMLImageIntrinsicSize> _imageIntrinsicSizes;

  // Inline-SVG shape descendants (`<path>`, `<rect>`, …) that declare a CSS animation. The wrapping
  // `<svg>` is serialised into a single import directive that is expanded (resolved) only after the
  // layer tree is built, so these shapes have no PAGX painter node yet. `convertInlineSvg` assigns
  // each such shape a stable DOM `id`; the SVG importer later derives its Fill / Stroke ids from it
  // (`<id>__fill` / `<id>__stroke`). The animation is built after the tree exists, targeting those
  // derived painter ids by string (the nodes materialise during resolve, before export).
  struct PendingSvgShapeAnimation {
    std::unordered_map<std::string, std::string> style = {};
    std::string shapeTargetId = {};
    // Optional Group created by the SVG resolver for fixed-origin rotation channels.
    std::string rotationTargetId = {};
    std::string fillTargetId = {};
    std::string strokeTargetId = {};
    float dashScale = 1.0f;
  };
  std::vector<PendingSvgShapeAnimation> _pendingSvgShapeAnimations = {};

  // Builds and mutates `Layer` instances from `HTMLBoxAttributes`. Borrows `_diagnostics`,
  // `_valueParser` and `_idAllocator`; document handle is bound after `PAGXDocument::Make`.
  std::unique_ptr<HTMLLayerBuilder> _layerBuilder = nullptr;

  // Converts text-leaf elements (`<p>`, `<h1..6>`, `<span>`, `<a>`) into Layer subtrees.
  // Borrows `_diagnostics`, `_valueParser`, `_layerBuilder`, `_styleCascade`, `_idAllocator`;
  // document handle is bound after `PAGXDocument::Make`.
  std::unique_ptr<HTMLTextFragmentBuilder> _textFragmentBuilder = nullptr;

  // Image deduplication, source-path resolution, and synthesis of the document-side `Image`
  // resource nodes used by `<img>` and CSS `background-image: url(...)` references.
  std::unique_ptr<HTMLImageResources> _imageResources = nullptr;

  // Captures inline `<svg>` subtrees as PAGX import-directive content (currentColor resolution
  // + XML serialisation).
  std::unique_ptr<HTMLInlineSvgEmitter> _svgEmitter = nullptr;

  // Routes warnings / hard errors. Owns the pre-document buffer and the strict-mode policy;
  // see `HTMLDiagnosticSink` for the binding contract.
  std::unique_ptr<HTMLDiagnosticSink> _diagnostics = nullptr;

  // Concrete (post-quote-strip, post-generic-map) family names seen anywhere in the
  // document's font-family stacks. Insertion-ordered for deterministic FontConfig
  // output; the set field deduplicates entries in O(1).
  std::vector<std::string> _fallbackFamilyNames = {};
  std::unordered_set<std::string> _fallbackFamilyNameSet = {};

  // CSS family names declared by the loaded @font-face rules. Layout registers every source under
  // its own rule's family, so a font-family stack that names one of them resolves at render time
  // regardless of the family name stored inside the file.
  std::unordered_set<std::string> _webFontFamilies = {};
  // Memoises `isFontFamilyAvailable` (family name -> resolvable) so each distinct CSS family is
  // probed against the font system at most once during traversal.
  std::unordered_map<std::string, bool> _fontAvailabilityCache = {};

  // Memoises `resolveFontFaceNames` (family + '\n' + style -> the resolved pair) so each distinct
  // authored pair pays for the platform font lookup at most once.
  std::unordered_map<std::string, std::pair<std::string, std::string>> _fontFaceNameCache = {};

  // Memoises `resolveSvgIntrinsicSize` so a payload or local file shared by many background layers
  // is parsed once.
  std::unordered_map<std::string, std::pair<float, float>> _svgIntrinsicSizeCache = {};

  float _canvasWidth = 0;
  float _canvasHeight = 0;
  // Records concrete family names from a font-family stack into the document-wide
  // dedup set. Empty inputs and duplicates are silently skipped.
  void recordFontFallbacks(const std::vector<std::string>& chain);

  // Static trampoline that adapts the cascade's `FontFallbackThunk` (function pointer + opaque
  // user data) to the parser context's `recordFontFallbacks` member, so the cascade can stay
  // independent of `HTMLParserContext` and we avoid `std::bind` / lambda at the wiring site.
  static void RecordFontFallbacksThunk(void* userData, const std::vector<std::string>& chain);

  // Reports whether `family` will resolve at render time without triggering system font
  // substitution: it is carried by a loaded `@font-face` file, it is registered/embedded in the
  // document's FontConfig, or it is a genuinely installed system font (the family the platform resolves matches the request). A name the
  // renderer would silently swap for a mismatched default (e.g. the hidden "SF Mono" system font,
  // which `MakeFromName` replaces with a proportional face) counts as unavailable. Results are
  // memoised in `_fontAvailabilityCache`.
  bool isFontFamilyAvailable(const std::string& family);

  // Static trampoline adapting the cascade's `FontAvailabilityThunk` to `isFontFamilyAvailable`.
  static bool IsFontFamilyAvailableThunk(void* userData, const std::string& family);

  // Rewrites `family` / `style` in place to the names the platform resolves for the pair, so the
  // exported PAGX carries names a host process can look up with an exact-matching font lookup
  // (`pingfang SC` -> `PingFang SC`, an absent style -> the face the family actually ships).
  // Families carried by a loaded `@font-face` file keep their names verbatim: the layout registers
  // them under the authored CSS name, and the exported label already names the face the loaded file
  // provides. A family registered in the document's FontConfig retains its alias and reports the
  // registration style key the request selects; a family the platform substitutes with a different
  // one keeps the authored name. Results are memoised in `_fontFaceNameCache`.
  void resolveFontFaceNames(std::string& family, std::string& style, const CSSFontStyle& request);

  // Static trampoline adapting the cascade's `FontFaceNameThunk` to `resolveFontFaceNames`.
  static void ResolveFontFaceNamesThunk(void* userData, std::string& family, std::string& style,
                                        const CSSFontStyle& request);

  // Flushes `_fallbackFamilyNames` into `_document->fontConfig()` as deferred user
  // fallback fonts. Called once at the tail of `parseDOM` so every font-family stack
  // discovered during the walk is available for per-glyph fallback at layout time.
  void flushFontFallbacksToDocument();

  // Registers local or inline @font-face sources before matching text against their descriptors.
  void loadWebFontFiles();
  void registerMappedFontAliases(const void* bytes, size_t length);
};

}  // namespace pagx
