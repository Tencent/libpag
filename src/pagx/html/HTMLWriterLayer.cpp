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

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>
#include "base/utils/MathUtil.h"
#include "pagx/html/FontSignature.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/types/MergePathMode.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/StringParser.h"

namespace pagx {

using pag::FloatNearlyZero;

// Returns the layer's authored position for left/top. A matrix channel owns the translation, so a
// layer driven by one reports (0, 0): the keyframes carry the position and adding it twice would
// offset the whole layer by its x/y.
static Point LayerPositionForCSS(const Layer* layer, bool matrixDriven) {
  if (matrixDriven) {
    return {0.0f, 0.0f};
  }
  // Mirror the finite checks LayerTransformCSS applies, so a non-finite matrix is treated as absent
  // on both sides and the authored position still reaches left / top.
  bool hasMatrix3D = !layer->matrix3D.isIdentity() && IsFiniteMatrix3D(layer->matrix3D);
  bool hasMatrix = !layer->matrix.isIdentity() && IsFiniteMatrix(layer->matrix);
  if (!hasMatrix3D && !hasMatrix && !HasLayerTransformComponents(layer)) {
    return layer->renderPosition();
  }
  auto layoutPosition = layer->layoutPosition();
  return {std::isnan(layoutPosition.x) ? 0 : layoutPosition.x,
          std::isnan(layoutPosition.y) ? 0 : layoutPosition.y};
}

// Sentinel large value used to seed min/max accumulators when computing axis-aligned bounds.
// Any realistic layer coordinate is many orders of magnitude smaller, so the first observation
// always overwrites the seed. Mirrors the same sentinel used in HTMLWriter::ComputeGeosBoundingBox.
static constexpr float BBOX_SENTINEL_LARGE = 1e9f;

// Chromium's default `line-height: normal` resolves to ≈1.17 × font-size for typical Latin
// fonts. When a span's natural line-height would exceed the TextBox's declared lineHeight we

static void EmitLeftTopCss(std::string& style, bool& positionSet, float x, float y) {
  style += ";left:" + CssFloatToString(x) + "px;top:" + CssFloatToString(y) + "px";
  positionSet = true;
}

// A Group animated on its own that holds nothing but geometry has no painter of its own: whatever
// paints it is declared later in the enclosing element list. The animation forces such a Group into
// its own DOM wrapper, so the enclosing painters have to be forwarded or the wrapper stays empty
// and the geometry loses its color.
static bool GroupNeedsPropagatedPainters(const Group* group, int depth = 0) {
  if (group == nullptr || group->elements.empty() ||
      depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return false;
  }
  for (auto* element : group->elements) {
    if (element == nullptr) {
      continue;
    }
    auto type = element->nodeType();
    if (type == NodeType::Rectangle || type == NodeType::Ellipse || type == NodeType::Path ||
        type == NodeType::Polystar) {
      continue;
    }
    // Geometry can sit one or more Groups deep; those Groups carry no painter either.
    if (type == NodeType::Group &&
        GroupNeedsPropagatedPainters(static_cast<const Group*>(element), depth + 1)) {
      continue;
    }
    return false;
  }
  return true;
}

// Collects the first Fill and the first Stroke declared after `fromIndex`; they paint the geometry
// accumulated above them.
static void CollectPaintersAfter(const std::vector<Element*>& elements, size_t fromIndex,
                                 std::vector<Element*>& out) {
  bool foundFill = false;
  bool foundStroke = false;
  for (size_t i = fromIndex; i < elements.size(); ++i) {
    auto* painter = elements[i];
    if (painter == nullptr) {
      continue;
    }
    if (painter->nodeType() == NodeType::Fill && !foundFill) {
      out.push_back(painter);
      foundFill = true;
    } else if (painter->nodeType() == NodeType::Stroke && !foundStroke) {
      out.push_back(painter);
      foundStroke = true;
    }
    if (foundFill && foundStroke) {
      break;
    }
  }
}

static bool ContainsOnlyLineBreaks(const std::string& text) {
  if (text.empty()) {
    return false;
  }
  for (auto c : text) {
    if (c != '\n') {
      return false;
    }
  }
  return true;
}

static bool CanWriteEmbeddedGlyphText(const Text* text, const HTMLWriterContext* context) {
  if (text == nullptr || text->glyphRuns.empty()) {
    return false;
  }
  for (auto* run : text->glyphRuns) {
    if (run && run->font && context->woff2Fonts.find(run->font) != context->woff2Fonts.end()) {
      return true;
    }
  }
  return false;
}

// CollectRichTextSpans pre-scans an element list to pull out every Group that should be hoisted
// into the enclosing TextBox as a single <span> child instead of being rendered as a stand-alone
// DOM wrapper. A Group qualifies when its children are exactly one Text plus at least one
// Fill/Stroke (and nothing else); see HTMLWriter.h for the RichTextSpan struct itself.

// Outputs of the first pre-scan pass: hasUpcomingRepeater, the first TextBox seen, the rich
// text spans pulled from sibling Groups, and the derived useRichText flag. Multiple qualifying
// Groups indicate exporter-created rich text spans. A single Group is only rich text when the
// TextBox carries an authored layout boundary; auto-size preshaped labels rely on GlyphRun
// positions instead.
struct RichTextScanResult {
  bool hasUpcomingRepeater = false;
  const TextBox* preScannedTextBox = nullptr;
  std::vector<RichTextSpan> richTextSpans;
  bool useRichText = false;
};

// A single text span emitted inside a TextBox container. Collected from TextBox children at the
// top level (Text + Fill / Stroke painters that apply to the spans below them) and recursively
// from nested Group children. Used by renderTextBoxWithSpans.
struct TBSpan {
  const Text* text = nullptr;
  const Fill* fill = nullptr;
  const Stroke* stroke = nullptr;
};

// Recursive helper that flattens Group children into TBSpans. Each Group level may carry its
// own Fill/Stroke which applies to every Text at that same level regardless of their relative
// order (e.g. a Group with [Text, Fill] and a Group with [Fill, Text] both paint the Text with
// the Group's Fill). The painter is resolved with a first pass over direct children before
// emitting spans, otherwise a [Text, Fill] order would leak the caller's parentFill onto the
// Text. Defined as a struct with a static method rather than a free function so the recursive
// call can refer to its own type without an explicit forward declaration.
struct GroupSpanCollector {
  static void Collect(const Group* grp, const Fill* parentFill, const Stroke* parentStroke,
                      std::vector<TBSpan>& spans) {
    const Fill* grpFill = parentFill;
    const Stroke* grpStroke = parentStroke;
    for (auto* ge : grp->elements) {
      if (ge->nodeType() == NodeType::Fill) {
        grpFill = static_cast<const Fill*>(ge);
      } else if (ge->nodeType() == NodeType::Stroke) {
        grpStroke = static_cast<const Stroke*>(ge);
      }
    }
    for (auto* ge : grp->elements) {
      if (ge->nodeType() == NodeType::Text) {
        // Collect all Text nodes in the Group; the previous single-capture pattern dropped any
        // Text beyond the first (e.g. "\nAB" in Box I).
        spans.push_back({static_cast<const Text*>(ge), grpFill, grpStroke});
      } else if (ge->nodeType() == NodeType::Group) {
        Collect(static_cast<const Group*>(ge), grpFill, grpStroke, spans);
      }
    }
  }
};

static bool TextBoxHasAuthoredLayoutBoundary(const TextBox* textBox) {
  if (!textBox) {
    return false;
  }
  return !std::isnan(textBox->width) || !std::isnan(textBox->height) ||
         textBox->overflow == Overflow::Hidden ||
         textBox->customData.count("paragraph-spacing") > 0 ||
         textBox->customData.count("line-types") > 0 ||
         textBox->customData.count("text-truncation") > 0;
}

static RichTextScanResult CollectRichTextSpans(const std::vector<Element*>& elements) {
  RichTextScanResult r;
  int richTextGroupCount = 0;
  for (auto* e : elements) {
    if (e->nodeType() == NodeType::Repeater) {
      r.hasUpcomingRepeater = true;
    } else if (e->nodeType() == NodeType::TextBox) {
      r.preScannedTextBox = static_cast<const TextBox*>(e);
    } else if (e->nodeType() == NodeType::Group && r.preScannedTextBox == nullptr) {
      auto grp = static_cast<const Group*>(e);
      const Text* spanText = nullptr;
      const Fill* spanFill = nullptr;
      const Stroke* spanStroke = nullptr;
      bool isTextSpan = true;
      for (auto* ge : grp->elements) {
        auto gt = ge->nodeType();
        if (gt == NodeType::Text) {
          spanText = static_cast<const Text*>(ge);
        } else if (gt == NodeType::Fill) {
          spanFill = static_cast<const Fill*>(ge);
        } else if (gt == NodeType::Stroke) {
          spanStroke = static_cast<const Stroke*>(ge);
        } else {
          isTextSpan = false;
          break;
        }
      }
      if (isTextSpan && spanText && (spanFill || spanStroke)) {
        richTextGroupCount++;
        r.richTextSpans.push_back({spanText, spanFill, spanStroke});
      }
    }
  }
  r.useRichText =
      r.preScannedTextBox != nullptr &&
      (richTextGroupCount >= 2 ||
       (richTextGroupCount == 1 && TextBoxHasAuthoredLayoutBoundary(r.preScannedTextBox)));
  return r;
}

// Pre-scan Fill/Stroke pairing at targetPlacement so the Fill branch in the main dispatch can
// skip Text elements that a later Stroke will consume (otherwise two stacked <span>s with
// identical CSS end up sub-pixel offset from each other in Chromium, producing a doubled stroke
// edge around the glyphs - visible as e.g. TYPE's "E" sprouting an extra stroke stub to its
// right, or STROKE's "R" showing stroke bleed inside the letter body). Stroke then paints Text
// with (curFill, curStroke) as a single span.
//
// Matching rule: walk elements in order, pairing each Fill at targetPlacement with the next
// Stroke at targetPlacement before another Fill appears. Unpaired Fills still paint Text
// normally. TextModifier / TextPath paths have their own dispatch and are not covered here.
static std::vector<bool> ComputeFillStrokePairing(const std::vector<Element*>& elements,
                                                  LayerPlacement targetPlacement) {
  std::vector<bool> fillWillBePairedWithStroke(elements.size(), false);
  const Fill* lastUnpairedFill = nullptr;
  size_t lastUnpairedFillIndex = 0;
  for (size_t i = 0; i < elements.size(); i++) {
    auto* e = elements[i];
    auto et = e->nodeType();
    if (et == NodeType::Fill) {
      auto* f = static_cast<const Fill*>(e);
      if (f->placement == targetPlacement) {
        lastUnpairedFill = f;
        lastUnpairedFillIndex = i;
      }
    } else if (et == NodeType::Stroke) {
      auto* s = static_cast<const Stroke*>(e);
      if (s->placement == targetPlacement && lastUnpairedFill != nullptr) {
        fillWillBePairedWithStroke[lastUnpairedFillIndex] = true;
        lastUnpairedFill = nullptr;
      }
    }
  }
  return fillWillBePairedWithStroke;
}

//==============================================================================
// HTMLWriter – TextBox span helpers
//==============================================================================

// Builds the CSS style string for a single TextBox span (shared by renderTextBoxWithSpans and
// renderTextBoxAsRichText). The caller passes the existing spanStyle prefix (which may already
// contain white-space/tab-size from the tab detection in renderTextBoxWithSpans).
std::string HTMLWriter::buildTextBoxSpanStyle(const Text* text, const Fill* fill,
                                              const Stroke* stroke, const std::string& prefix,
                                              float* strokeWidth) {
  std::string style = prefix;
  bool fontHoisted =
      !_ctx->fontHoistSignature.fontFamily.empty() || _ctx->fontHoistSignature.renderFontSize > 0;
  if (!fontHoisted) {
    if (!text->fontFamily.empty()) {
      if (!style.empty()) style += ';';
      style += "font-family:'" + EscapeCssFontFamily(text->fontFamily) + "'";
    }
    if (!style.empty()) style += ';';
    style += "font-size:" + CssFloatToString(text->renderFontSize()) + "px";
    if (!text->fontStyle.empty()) {
      auto fontProps = ParseFontStyleToCSS(text->fontStyle);
      if (fontProps.weight != 400) {
        style += ";font-weight:" + fontProps.weightString();
      }
      if (fontProps.italic) {
        style += ";font-style:italic";
      } else if (fontProps.oblique) {
        style += ";font-style:oblique";
      }
    }
    if (text->letterSpacing != 0.0f) {
      style += ";letter-spacing:" + CssFloatToString(text->letterSpacing) + "px";
    }
  }
  if (fill && fill->color) {
    auto ct = fill->color->nodeType();
    if (ct == NodeType::SolidColor) {
      auto sc = static_cast<const SolidColor*>(fill->color);
      if (!style.empty()) style += ';';
      style += "color:" + ColorToRGBA(sc->color, fill->alpha);
    } else {
      float ca = 1.0f;
      std::string css = colorToCSS(fill->color, &ca);
      if (!css.empty()) {
        if (!style.empty()) style += ';';
        style += "background:" + css;
        style += ";-webkit-background-clip:text;background-clip:text";
        style += ";-webkit-text-fill-color:transparent";
      }
    }
  }
  if (text->fauxBold) {
    if (!style.empty()) style += ';';
    style += "font-weight:bold";
  }
  if (stroke && stroke->color && stroke->color->nodeType() == NodeType::SolidColor) {
    auto sc = static_cast<const SolidColor*>(stroke->color);
    bool hasFill = fill && fill->color;
    auto strokeCss = ResolveTextStrokeCss(stroke->width, stroke->align, hasFill);
    if (strokeCss.width > 0.0f) {
      if (strokeWidth != nullptr) {
        *strokeWidth = strokeCss.width;
      }
      if (!style.empty()) style += ';';
      style += "-webkit-text-stroke:" + CssFloatToString(strokeCss.width) + "px " +
               ColorToRGBA(sc->color, stroke->alpha);
      if (strokeCss.paintOrderStrokeFill) {
        style += ";paint-order:stroke fill";
      }
    }
  }
  if (text->fauxItalic) {
    if (!style.empty()) style += ';';
    style += "font-style:italic";
  }
  return style;
}

// Emits between-span <br> elements for TextBox rendering. Empty lines are wrapped in the
// owner span's font-size so the line box matches what tgfx computed.
static void EmitBetweenSpanBreaks(HTMLBuilder& out, size_t prevTrailingBreaks, size_t leadingBreaks,
                                  float prevFontSize, float spanFontSize, bool isFirstSpan) {
  size_t totalBreaks = prevTrailingBreaks + leadingBreaks;
  for (size_t bi = 0; bi < totalBreaks; ++bi) {
    if (bi == 0 && isFirstSpan && prevTrailingBreaks == 0) {
      // Leading \n at TextBox start: tgfx gives this empty line height 0. Emit nothing
      // so Chromium starts the first content line at the box top.
    } else if (bi == 0) {
      out.emitBreaks(1);
    } else {
      float ownerFontSize = (bi <= prevTrailingBreaks) ? prevFontSize : spanFontSize;
      if (ownerFontSize > 0) {
        out.emitRaw("<span style=\"font-size:" + CssFloatToString(ownerFontSize) +
                    "px\"><br></span>");
      } else {
        out.emitBreaks(1);
      }
    }
  }
}

//==============================================================================
// HTMLWriter – element processing
//==============================================================================

void HTMLWriter::paintGeos(HTMLBuilder& out, const std::vector<GeoInfo>& geos, const Fill* fill,
                           const Stroke* stroke, const TextBox* textBox, float alpha, bool hasTrim,
                           const TrimPath* curTrim, bool hasMerge, MergePathMode mergeMode) {
  if (geos.empty()) {
    return;
  }
  bool hasText = false;
  for (auto& g : geos) {
    if (g.type == NodeType::Text) {
      hasText = true;
      break;
    }
  }
  if (hasText) {
    for (auto& g : geos) {
      if (g.type == NodeType::Text) {
        flushPendingSVGDraws(out);
        writeText(out, static_cast<const Text*>(g.element), fill, stroke, textBox, alpha);
      } else {
        std::vector<GeoInfo> single = {g};
        renderGeo(out, single, fill, stroke, alpha, hasTrim, curTrim, hasMerge, mergeMode);
      }
    }
  } else {
    renderGeo(out, geos, fill, stroke, alpha, hasTrim, curTrim, hasMerge, mergeMode);
  }
}

void HTMLWriter::writeElements(HTMLBuilder& out, const std::vector<Element*>& elements, float alpha,
                               bool distribute, bool fadesChildren, LayerPlacement targetPlacement,
                               const Padding* containerPadding) {
  RecursionGuard guard(_ctx);
  if (guard.overflowed()) {
    return;
  }
  auto savedPendingSVGDraws = std::move(_pendingSVGDraws);
  bool savedCoalesceSVGDraws = _coalesceSVGDraws;
  _pendingSVGDraws.clear();
  // Group SVG draws only when exporting animations. Static documents must retain their original
  // per-draw viewBoxes: sharing one SVG changes clipping and gradient/stroke rasterization.
  // A layer that fades its children one by one (`groupOpacity=false`) keeps them apart as well:
  // draws merged into one <svg> share a single opacity, so an overlap would lose the extra opacity
  // its second paint adds.
  _coalesceSVGDraws = !_ctx->animation.elementIds.empty() && !fadesChildren;
  ElementDispatchState state;
  const TextBox* curTextBox = nullptr;
  float roundCornerRadius = 0.0f;

  bool hasUpcomingRepeater = false;
  std::vector<RichTextSpan> richTextSpans = {};
  bool useRichText = false;
  {
    auto scan = CollectRichTextSpans(elements);
    hasUpcomingRepeater = scan.hasUpcomingRepeater;
    richTextSpans = std::move(scan.richTextSpans);
    useRichText = scan.useRichText;
  }

  auto fillWillBePairedWithStroke = ComputeFillStrokePairing(elements, targetPlacement);

  // The runtime applies a modifier wherever it sits in the list, so a TrimPath written after the
  // painter still trims the shape that painter flushes. Collect a lone one up front; two or more
  // keep the positional rule, where "which shape owns it" is ambiguous.
  //
  // Only the animation export takes this route: the frames build their dashed outline on top of the
  // trimmed base, while the static picture keeps the positional rule it has always used. Correcting
  // the static side is a separate change with its own baseline.
  const TrimPath* leadingTrim = nullptr;
  if (_ctx->animationsActive) {
    int trimCount = 0;
    for (auto* element : elements) {
      if (element != nullptr && element->nodeType() == NodeType::TrimPath) {
        leadingTrim = static_cast<const TrimPath*>(element);
        ++trimCount;
      }
    }
    if (trimCount != 1) {
      leadingTrim = nullptr;
    }
  }
  if (leadingTrim != nullptr) {
    // Writing the tag in the dash shape is what lets a frame rewrite `stroke-dashoffset`, so it is
    // only correct when this trim really binds a channel. A trim whose channels were all rejected
    // used to flip the tag into that shape anyway, leaving a `pathLength` and a dash pattern with no
    // animation behind them.
    const bool trimBinds =
        _ctx->animation.elementIds.find(leadingTrim) != _ctx->animation.elementIds.end();
    if (!_ctx->animationsActive || trimBinds) {
      state.hasTrim = true;
      state.curTrim = leadingTrim;
    }
  }

  for (size_t elemIndex = 0; elemIndex < elements.size(); elemIndex++) {
    auto* element = elements[elemIndex];
    auto type = element->nodeType();
    switch (type) {
      case NodeType::Rectangle:
      case NodeType::Ellipse:
      case NodeType::Path:
      case NodeType::Polystar:
      case NodeType::Text:
        state.geos.push_back({type, element, {}, containerPadding});
        break;
      case NodeType::Fill: {
        auto fill = static_cast<const Fill*>(element);
        state.curFill = fill;
        if (fill->placement == targetPlacement && !hasUpcomingRepeater) {
          float a = distribute ? alpha : 1.0f;
          bool deferToStroke = fillWillBePairedWithStroke[elemIndex];
          if (state.curTextModifier && !state.geos.empty()) {
            if (!deferToStroke) {
              flushPendingSVGDraws(out);
              writeTextModifier(out, state.geos, state.curTextModifier, state.curFill, nullptr,
                                curTextBox, a);
            }
          } else if (state.curTextPath && !state.geos.empty()) {
            if (!deferToStroke) {
              flushPendingSVGDraws(out);
              writeTextPath(out, state.geos, state.curTextPath, state.curFill, nullptr, curTextBox,
                            a);
            }
          } else if (deferToStroke) {
            // A later Stroke at this placement will paint Text with (fill, stroke) as a
            // single span. Paint shapes here with fill-only, but skip Text geos so the
            // Stroke pass can merge them into one span instead of two stacked spans.
            std::vector<GeoInfo> shapeGeos;
            for (auto& g : state.geos) {
              if (g.type != NodeType::Text) {
                shapeGeos.push_back(g);
              }
            }
            if (!shapeGeos.empty()) {
              paintGeos(out, shapeGeos, state.curFill, nullptr, curTextBox, a, state.hasTrim,
                        state.curTrim, state.hasMerge, state.mergeMode);
            }
          } else {
            paintGeos(out, state.geos, state.curFill, nullptr, curTextBox, a, state.hasTrim,
                      state.curTrim, state.hasMerge, state.mergeMode);
          }
        }
        break;
      }
      case NodeType::Stroke: {
        auto stroke = static_cast<const Stroke*>(element);
        state.curStroke = stroke;
        if (stroke->placement == targetPlacement && !hasUpcomingRepeater) {
          float a = distribute ? alpha : 1.0f;
          if (state.curTextModifier && !state.geos.empty()) {
            // Merge with the deferred Fill so per-character spans carry both fill and
            // stroke in a single CSS declaration, avoiding Chromium's sub-pixel offset
            // between two stacked <div>s.
            flushPendingSVGDraws(out);
            writeTextModifier(out, state.geos, state.curTextModifier, state.curFill,
                              state.curStroke, curTextBox, a);
          } else if (state.curTextPath && !state.geos.empty()) {
            flushPendingSVGDraws(out);
            writeTextPath(out, state.geos, state.curTextPath, state.curFill, state.curStroke,
                          curTextBox, a);
          } else if (state.curFill != nullptr) {
            // Split geos into Text vs Shape: the Fill+Stroke span merge only matters for Text
            // (Chromium sub-pixel offset between two stacked spans produces doubled glyph
            // edges). For Shapes, the preceding Fill branch already painted every Shape geo
            // as a standalone div/SVG, so carrying curFill here would re-paint it a second
            // time on top — which silently overwrites an earlier Fill in a multi-Fill stack
            // (e.g. painter_multiple's Fill#1 blue + Fill#2 red-multiply: curFill becomes
            // Fill#2, and emitting it again inside Stroke#1's SVG buries Fill#1's blue).
            // Shape geos only need the stroke overlay; fill is intentionally nullptr so the
            // SVG emits fill="none".
            std::vector<GeoInfo> textGeos;
            std::vector<GeoInfo> shapeGeos;
            for (auto& g : state.geos) {
              if (g.type == NodeType::Text) {
                textGeos.push_back(g);
              } else {
                shapeGeos.push_back(g);
              }
            }
            if (!textGeos.empty()) {
              paintGeos(out, textGeos, state.curFill, state.curStroke, curTextBox, a, state.hasTrim,
                        state.curTrim, state.hasMerge, state.mergeMode);
            }
            if (!shapeGeos.empty()) {
              paintGeos(out, shapeGeos, nullptr, state.curStroke, curTextBox, a, state.hasTrim,
                        state.curTrim, state.hasMerge, state.mergeMode);
            }
          } else {
            paintGeos(out, state.geos, nullptr, state.curStroke, curTextBox, a, state.hasTrim,
                      state.curTrim, state.hasMerge, state.mergeMode);
          }
        }
        break;
      }
      case NodeType::TextBox: {
        curTextBox = static_cast<const TextBox*>(element);
        if (!curTextBox->elements.empty()) {
          flushPendingSVGDraws(out);
          renderTextBoxWithSpans(out, curTextBox);
        } else if (useRichText && !richTextSpans.empty()) {
          flushPendingSVGDraws(out);
          renderTextBoxAsRichText(out, curTextBox, richTextSpans);
        }
        break;
      }
      case NodeType::TrimPath:
        state.hasTrim = true;
        state.curTrim = static_cast<const TrimPath*>(element);
        break;
      case NodeType::RoundCorner: {
        auto rc = static_cast<const RoundCorner*>(element);
        roundCornerRadius = rc->radius;
        if (roundCornerRadius > 0) {
          for (auto& g : state.geos) {
            if (g.type == NodeType::Rectangle || g.type == NodeType::Ellipse ||
                g.type == NodeType::Path || g.type == NodeType::Polystar) {
              PathData pathData = PathDataFromSVGString("");
              GeoToPathData(g.element, g.type, pathData);
              PathData rounded = PathDataFromSVGString("");
              ApplyRoundCorner(pathData, roundCornerRadius, rounded);
              g.modifiedPathData = PathDataToSVGString(rounded);
            }
          }
        }
        break;
      }
      case NodeType::MergePath: {
        auto mp = static_cast<const MergePath*>(element);
        state.hasMerge = true;
        state.mergeMode = mp->mode;
        state.curFill = nullptr;
        state.curStroke = nullptr;
        break;
      }
      case NodeType::TextModifier:
        state.curTextModifier = static_cast<const TextModifier*>(element);
        break;
      case NodeType::TextPath:
        state.curTextPath = static_cast<const TextPath*>(element);
        break;
      case NodeType::Group: {
        auto group = static_cast<const Group*>(element);
        if (useRichText) {
          bool isRichSpan = false;
          for (auto& span : richTextSpans) {
            if (span.text != nullptr) {
              for (auto* ge : group->elements) {
                if (ge == span.text) {
                  isRichSpan = true;
                  break;
                }
              }
            }
            if (isRichSpan) {
              break;
            }
          }
          if (isRichSpan) {
            break;
          }
        }
        bool hasPainter = false;
        bool hasText = false;
        bool hasTextBox = false;
        for (auto* ge : group->elements) {
          auto gt = ge->nodeType();
          if (gt == NodeType::Fill || gt == NodeType::Stroke) {
            hasPainter = true;
          } else if (gt == NodeType::Text) {
            hasText = true;
          } else if (gt == NodeType::TextBox) {
            hasTextBox = true;
          }
        }
        // A Group with a non-identity transform (centerX/top/left constraints, scale, rotation…)
        // must keep its own DOM wrapper when it contains a Text child. The flatten path inlines
        // path/ellipse geos via TransformPathDataToSVG but Text is emitted by writeText, which
        // reads Text::renderPosition relative to the Group — not the enclosing Layer — so a
        // flattened Group would drop its constraint offset from the span's top/left and the
        // text would collapse onto the Layer's origin (app_icons Calendar "17" symptom).
        bool groupHasTransform = !BuildGroupMatrix(group).isIdentity();
        // Only use the DOM wrapper (writeGroup) when the Group has a transform AND contains
        // Text — the wrapper is needed so Text can resolve its renderPosition in Group space.
        // Groups with alpha but no transform/text must use the flatten path so their geometry
        // propagates upward to the enclosing scope (per PAGX spec §6.3 "Child Group geometry
        // propagates upward"). A DOM-isolated div would block that propagation, causing outer
        // Painters to miss the geometry (group_isolation: outer cyan Fill can't reach the
        // inner red Rectangle, making it appear unaffected by the group's own fill).
        // TextBox children always need the DOM wrapper: the flatten loop below has no case
        // for NodeType::TextBox (TextBox carries a TextLayout subtree, not bare geometry, and
        // is not something we can fold into the geos vector). Without writeGroup the TextBox
        // would be silently dropped — pagx_features Pipeline buttons (".pagx", ".pag",
        // "Production" labels) symptom: button background renders, label text disappears.
        if ((hasPainter && hasText && groupHasTransform) || hasTextBox ||
            _ctx->animation.elementIds.count(group) > 0) {
          std::vector<Element*> propagatedPainters = {};
          if (_ctx->animation.elementIds.count(group) > 0 && GroupNeedsPropagatedPainters(group)) {
            CollectPaintersAfter(elements, elemIndex + 1, propagatedPainters);
          }
          flushPendingSVGDraws(out);
          writeGroup(out, group, alpha, distribute, {}, &propagatedPainters);
        } else {
          std::vector<Element*> flattenedPainters = {};
          if (GroupNeedsPropagatedPainters(group)) {
            CollectPaintersAfter(elements, elemIndex + 1, flattenedPainters);
          }
          flattenGroup(out, group, alpha, distribute, targetPlacement, hasUpcomingRepeater,
                       curTextBox, state, &flattenedPainters);
        }
        break;
      }
      case NodeType::Repeater: {
        flushPendingSVGDraws(out);
        auto rep = static_cast<const Repeater*>(element);
        // tgfx's Repeater::apply multiplies `copyAlpha` onto the painters that already exist
        // when the repeater runs, i.e. only Fill/Stroke nodes emitted *before* the Repeater.
        // Painters added after the Repeater attach to every copy uniformly with alpha=1.0.
        // Mirror this ordering so the HTML decay (div opacity per copy) only kicks in when
        // the fill/stroke was declared before the Repeater (showcase_mandala Middle Ring has
        // the Stroke after, so every petal must render at full alpha).
        const Fill* repFillBefore = state.curFill;
        const Stroke* repStrokeBefore = state.curStroke;
        const Fill* repFillAfter = nullptr;
        const Stroke* repStrokeAfter = nullptr;
        if (!repFillBefore || !repStrokeBefore) {
          for (auto* e : elements) {
            if (e == element) {
              continue;
            }
            if (e->nodeType() == NodeType::Fill && !repFillBefore && !repFillAfter) {
              auto f = static_cast<const Fill*>(e);
              if (f->placement == targetPlacement) {
                repFillAfter = f;
              }
            } else if (e->nodeType() == NodeType::Stroke && !repStrokeBefore && !repStrokeAfter) {
              auto s = static_cast<const Stroke*>(e);
              if (s->placement == targetPlacement) {
                repStrokeAfter = s;
              }
            }
          }
        }
        const Fill* repFill = repFillBefore ? repFillBefore : repFillAfter;
        const Stroke* repStroke = repStrokeBefore ? repStrokeBefore : repStrokeAfter;
        bool applyDecay = (repFillBefore != nullptr) || (repStrokeBefore != nullptr);
        writeRepeater(out, rep, state.geos, repFill, repStroke, distribute ? alpha : 1.0f,
                      state.curTrim, applyDecay);
        state.geos.clear();
        state.curFill = nullptr;
        state.curStroke = nullptr;
        state.hasTrim = false;
        state.curTrim = nullptr;
        state.hasMerge = false;
        state.mergeMode = MergePathMode::Append;
        roundCornerRadius = 0.0f;
        state.curTextModifier = nullptr;
        state.curTextPath = nullptr;
        // Clear the flag so that geometry appearing after this Repeater (e.g. rotated Group lines
        // in game_hud Background) can be painted immediately by a subsequent Fill/Stroke rather
        // than being deferred indefinitely and silently discarded.
        hasUpcomingRepeater = false;
        break;
      }
      default:
        break;
    }
  }
  flushPendingSVGDraws(out);
  _pendingSVGDraws = std::move(savedPendingSVGDraws);
  _coalesceSVGDraws = savedCoalesceSVGDraws;
}

struct ElementDispatchStateGuard {
  HTMLWriter::ElementDispatchState& state;
  const Fill* savedFill;
  const Stroke* savedStroke;
  bool savedHasTrim;
  const TrimPath* savedTrim;
  const TextPath* savedTextPath;
  const TextModifier* savedTextModifier;
  bool savedHasMerge;
  MergePathMode savedMergeMode;
  std::vector<HTMLWriter::GeoInfo> savedGeos;

  ElementDispatchStateGuard(HTMLWriter::ElementDispatchState& s) : state(s) {
    savedFill = state.curFill;
    savedStroke = state.curStroke;
    savedHasTrim = state.hasTrim;
    savedTrim = state.curTrim;
    savedTextPath = state.curTextPath;
    savedTextModifier = state.curTextModifier;
    savedHasMerge = state.hasMerge;
    savedMergeMode = state.mergeMode;
    savedGeos = std::move(state.geos);
    state.curFill = nullptr;
    state.curStroke = nullptr;
    state.hasTrim = false;
    state.curTrim = nullptr;
    state.hasMerge = false;
    state.mergeMode = MergePathMode::Append;
    state.curTextPath = nullptr;
    state.curTextModifier = nullptr;
    state.geos.clear();
  }

  ~ElementDispatchStateGuard() {
    state.curFill = savedFill;
    state.curStroke = savedStroke;
    state.hasTrim = savedHasTrim;
    state.curTrim = savedTrim;
    state.curTextPath = savedTextPath;
    state.curTextModifier = savedTextModifier;
    state.hasMerge = savedHasMerge;
    state.mergeMode = savedMergeMode;
    state.geos = std::move(savedGeos);
  }
};

void HTMLWriter::flattenGroup(HTMLBuilder& out, const Group* group, float alpha, bool distribute,
                              LayerPlacement targetPlacement, bool hasUpcomingRepeater,
                              const TextBox* curTextBox, ElementDispatchState& state,
                              const std::vector<Element*>* enclosingPainters) {
  ElementDispatchStateGuard stateGuard(state);
  std::vector<GeoInfo> groupGeos;
  Matrix gm = BuildGroupMatrix(group);
  // When a Group has alpha < 1, its Painters render with that alpha applied. In the
  // flatten path, carry the group's alpha into every paintGeos/writeTextPath/
  // writeTextModifier call so the fill-opacity matches the tgfx compositing result.
  float groupAlpha = group->alpha;
  // The group's own padding insets its children's constraint frame, mirroring Layer's
  // behaviour; propagate it so stretch-rect children avoid the `inset:0` shortcut.
  const Padding* groupPadding = group->padding.isZero() ? nullptr : &group->padding;
  // Mirror the outer `hasUpcomingRepeater` scan: a Fill/Stroke that appears before a
  // Repeater inside the group must NOT paint immediately, otherwise the pre-repeater
  // single copy would render and the Repeater's path-level expansion would have no
  // painter to attach to (complete_example Modifiers cyan ellipse only shows 1 of 5).
  bool groupHasUpcomingRepeater = false;
  for (auto* ge : group->elements) {
    if (ge->nodeType() == NodeType::Repeater) {
      groupHasUpcomingRepeater = true;
      break;
    }
  }
  for (size_t elemIndex = 0; elemIndex < group->elements.size(); ++elemIndex) {
    auto* ge = group->elements[elemIndex];
    auto gt = ge->nodeType();
    if (gt == NodeType::Rectangle || gt == NodeType::Ellipse || gt == NodeType::Path ||
        gt == NodeType::Polystar) {
      PathData pathData = PathDataFromSVGString("");
      GeoToPathData(ge, gt, pathData);
      if (!pathData.isEmpty()) {
        std::string svgPath =
            gm.isIdentity() ? PathDataToSVGString(pathData) : TransformPathDataToSVG(pathData, gm);
        GeoInfo info = {gt, ge, svgPath, groupPadding};
        state.geos.push_back(info);
        groupGeos.push_back(info);
      }
    } else if (gt == NodeType::Text) {
      GeoInfo info = {gt, ge, {}, groupPadding};
      state.geos.push_back(info);
      groupGeos.push_back(info);
    } else if (gt == NodeType::TextPath) {
      // Flatten path mirrors the top-level TextPath handler: capture the element so
      // the subsequent Fill/Stroke triggers per-character path emission via
      // writeTextPath instead of a plain <span> (text_path Group TextPath symptom).
      state.curTextPath = static_cast<const TextPath*>(ge);
    } else if (gt == NodeType::TextModifier) {
      state.curTextModifier = static_cast<const TextModifier*>(ge);
    } else if (gt == NodeType::Fill) {
      auto fill = static_cast<const Fill*>(ge);
      state.curFill = fill;
      if (fill->placement == targetPlacement && !hasUpcomingRepeater && !groupHasUpcomingRepeater) {
        float a = groupAlpha * (distribute ? alpha : 1.0f);
        if (state.curTextPath && !state.geos.empty()) {
          flushPendingSVGDraws(out);
          writeTextPath(out, state.geos, state.curTextPath, state.curFill, nullptr, curTextBox, a);
          state.geos.clear();
          groupGeos.clear();
        } else if (state.curTextModifier && !state.geos.empty()) {
          flushPendingSVGDraws(out);
          writeTextModifier(out, state.geos, state.curTextModifier, state.curFill, nullptr,
                            curTextBox, a);
          state.geos.clear();
          groupGeos.clear();
        } else {
          paintGeos(out, state.geos, state.curFill, nullptr, curTextBox, a, state.hasTrim,
                    state.curTrim, state.hasMerge, state.mergeMode);
        }
      }
    } else if (gt == NodeType::Stroke) {
      auto stroke = static_cast<const Stroke*>(ge);
      state.curStroke = stroke;
      if (stroke->placement == targetPlacement && !hasUpcomingRepeater &&
          !groupHasUpcomingRepeater) {
        float a = groupAlpha * (distribute ? alpha : 1.0f);
        if (state.curTextPath && !state.geos.empty()) {
          flushPendingSVGDraws(out);
          writeTextPath(out, state.geos, state.curTextPath, state.curFill, state.curStroke,
                        curTextBox, a);
          state.geos.clear();
          groupGeos.clear();
        } else if (state.curTextModifier && !state.geos.empty()) {
          flushPendingSVGDraws(out);
          writeTextModifier(out, state.geos, state.curTextModifier, state.curFill, state.curStroke,
                            curTextBox, a);
          state.geos.clear();
          groupGeos.clear();
        } else if (state.curFill != nullptr) {
          // A Fill from an earlier sibling Group may have propagated into the enclosing element
          // stream. Keep it when merging Text fill/stroke into one span, but never apply it to
          // Shape geometry in this Group: the Shape fill was already painted in the background
          // pass. Reusing the stale Fill here would turn a foreground stroke into an opaque
          // foreground shape and cover all child layers below it.
          std::vector<GeoInfo> textGeos;
          std::vector<GeoInfo> shapeGeos;
          for (auto& geo : state.geos) {
            if (geo.type == NodeType::Text) {
              textGeos.push_back(geo);
            } else {
              shapeGeos.push_back(geo);
            }
          }
          if (!textGeos.empty()) {
            paintGeos(out, textGeos, state.curFill, state.curStroke, curTextBox, a, state.hasTrim,
                      state.curTrim, state.hasMerge, state.mergeMode);
          }
          if (!shapeGeos.empty()) {
            paintGeos(out, shapeGeos, nullptr, state.curStroke, curTextBox, a, state.hasTrim,
                      state.curTrim, state.hasMerge, state.mergeMode);
          }
        } else {
          paintGeos(out, state.geos, nullptr, state.curStroke, curTextBox, a, state.hasTrim,
                    state.curTrim, state.hasMerge, state.mergeMode);
        }
      }
    } else if (gt == NodeType::TrimPath) {
      state.hasTrim = true;
      state.curTrim = static_cast<const TrimPath*>(ge);
    } else if (gt == NodeType::Repeater) {
      // Expand the Repeater at path level inside the Group: instead of emitting N copy
      // <div>s here (which would need Group-internal painters, undoing the "defer Fill
      // to outer Repeater" contract), we grow groupGeos from K to K*copies and stamp
      // each copy's transform into the geo's modifiedPathData. The outer Repeater then
      // sees the fully expanded path set and applies its own transforms on top, which
      // matches tgfx's Repeater-inside-Group semantics (inner multiplies geometry,
      // outer multiplies the result). Alpha decay ramps on the inner Repeater would
      // need a per-geo alpha to survive this collapse; carrying one through GeoInfo is
      // an open issue, so samples relying on inner startAlpha/endAlpha will lose the
      // decay — we keep the default alpha=1 case (verify_c6) correct and flag the
      // restriction for follow-up if it surfaces.
      auto innerRep = static_cast<const Repeater*>(ge);
      if (!std::isfinite(innerRep->copies) || innerRep->copies <= 0) {
        break;
      }
      int copies = static_cast<int>(std::ceil(innerRep->copies));
      if (copies <= 0 || groupGeos.empty()) {
        break;
      }
      std::vector<GeoInfo> originalGeos = groupGeos;
      // Drop original-index entries we are about to re-emit in the expansion loop. We
      // also trim `geos` (which mirrors groupGeos at this point thanks to the dual
      // push_back pattern above) so we do not paint the pre-expansion copy twice.
      state.geos.resize(state.geos.size() - originalGeos.size());
      groupGeos.clear();
      for (int i = 0; i < copies; i++) {
        Matrix cm = BuildRepeaterCopyMatrix(innerRep, i);
        // Compose (gm ∘ cm): apply the repeater copy transform in Group-local space
        // first, then translate/rotate/scale the whole Group into the enclosing Layer's
        // space via gm. The previous code pulled the already-gm-baked path out of
        // `modifiedPathData` and rotated it around the Layer origin, which multiplied
        // any Group offset by sin/cos of the rotation angle and produced huge
        // off-viewBox coordinates (complete_example Modifiers cyan Repeater symptom:
        // ellipses scattered at ±500px instead of ±28px around the Group centre).
        Matrix combined = gm.isIdentity() ? cm : (gm * cm);
        for (const auto& orig : originalGeos) {
          GeoInfo copy = orig;
          PathData pathData = PathDataFromSVGString("");
          if (orig.type == NodeType::Rectangle || orig.type == NodeType::Ellipse ||
              orig.type == NodeType::Path || orig.type == NodeType::Polystar) {
            GeoToPathData(orig.element, orig.type, pathData);
          }
          if (!pathData.isEmpty()) {
            copy.modifiedPathData = combined.isIdentity()
                                        ? PathDataToSVGString(pathData)
                                        : TransformPathDataToSVG(pathData, combined);
          }
          groupGeos.push_back(copy);
          state.geos.push_back(copy);
        }
      }
      // If a Fill or Stroke was declared BEFORE this Repeater, its paint was deferred
      // (see `groupHasUpcomingRepeater` above) so the expansion now needs to render the
      // N copies explicitly. Without this a Group shaped like `<Ellipse/> <Fill/>
      // <Repeater copies=5/>` would fall off the end of the loop with `groupGeos`
      // holding all 5 copies but no paintGeos call to emit them (complete_example
      // Modifiers cyan 5-ellipse symptom: only 1 copy visible when the later Fill path
      // also forgot to paint).
      if (state.curFill || state.curStroke) {
        if (hasUpcomingRepeater) {
          // An outer Repeater will consume the expanded geos as its geometry source;
          // calling paintGeos here would render them once and then clear the vector,
          // leaving the outer Repeater with an empty geo list and producing only the
          // outer copy-0 div (verify_c6_nested_repeater: 1 row instead of 18).
          // Instead, keep geos in place so the outer Repeater sees all 30 copies.
        } else {
          float a = groupAlpha * (distribute ? alpha : 1.0f);
          paintGeos(out, state.geos, state.curFill, state.curStroke, curTextBox, a, state.hasTrim,
                    state.curTrim, state.hasMerge, state.mergeMode);
          state.geos.clear();
          groupGeos.clear();
          // `groupHasUpcomingRepeater` was only about deferring the pre-repeater paint;
          // now that we have painted, any later Fill/Stroke for the same group should
          // paint immediately again (not that PAGX samples normally need both).
          groupHasUpcomingRepeater = false;
        }
      }
    } else if (gt == NodeType::Group) {
      flushPendingSVGDraws(out);
      auto* childGroup = static_cast<const Group*>(ge);
      // Same propagation as the top-level path: an animated pure-geometry Group inside a flattened
      // Group is painted by painters declared later in this element list, not by its own contents.
      std::vector<Element*> propagatedPainters = {};
      if (_ctx->animation.elementIds.count(childGroup) > 0 &&
          GroupNeedsPropagatedPainters(childGroup)) {
        CollectPaintersAfter(group->elements, elemIndex + 1, propagatedPainters);
        if (propagatedPainters.empty() && enclosingPainters != nullptr) {
          // The painters live outside this flattened Group; the child cannot propagate its
          // geometry up to them, so they have to be forwarded instead.
          propagatedPainters = *enclosingPainters;
        }
      }
      writeGroup(out, childGroup, alpha, distribute, gm, &propagatedPainters);
    } else if (gt == NodeType::RoundCorner) {
      // Mirror the top-level RoundCorner handler (case above): apply the radius to
      // every shape geo that came before it in the group's element list, replacing
      // each geo's modifiedPathData with the rounded path. Without this a Group that
      // wraps `<Rectangle/> <RoundCorner/> <Fill/>` would paint a sharp rectangle
      // (complete_example Modifiers emerald rect symptom).
      auto rc = static_cast<const RoundCorner*>(ge);
      float rcRadius = rc->radius;
      if (rcRadius > 0) {
        for (auto& g : groupGeos) {
          if (g.type == NodeType::Rectangle || g.type == NodeType::Ellipse ||
              g.type == NodeType::Path || g.type == NodeType::Polystar) {
            PathData pathData = PathDataFromSVGString("");
            GeoToPathData(g.element, g.type, pathData);
            PathData rounded = PathDataFromSVGString("");
            ApplyRoundCorner(pathData, rcRadius, rounded);
            std::string svgPath = gm.isIdentity() ? PathDataToSVGString(rounded)
                                                  : TransformPathDataToSVG(rounded, gm);
            g.modifiedPathData = svgPath;
            if (!gm.isIdentity()) {
              // The path data carries the flattened Group's matrix, so a frame that rebuilds it has
              // to reapply the same transform: the tag has no `transform` of its own left.
              _ctx->animation.bakedShapeMatrices[g.element] = gm;
            }
          }
        }
        // `geos` mirrors groupGeos — keep them in sync so the later paintGeos sees
        // the rounded data as well.
        size_t headSize = state.geos.size() - groupGeos.size();
        for (size_t i = 0; i < groupGeos.size(); i++) {
          state.geos[headSize + i].modifiedPathData = groupGeos[i].modifiedPathData;
        }
      }
    } else if (gt == NodeType::MergePath) {
      // Propagate MergePath into the shared flag used by renderSVG / canCSS, mirroring
      // the top-level element handler. Without this, a Group containing
      // `<Rectangle/> <Ellipse/> <MergePath mode="xor"/> <Fill/>` would emit the two
      // shapes as independent SVG paths instead of combining them (complete_example
      // Modifiers purple rect+ellipse xor symptom).
      auto mp = static_cast<const MergePath*>(ge);
      state.hasMerge = true;
      state.mergeMode = mp->mode;
      state.curFill = nullptr;
      state.curStroke = nullptr;
    }
  }
  // Propagate the Group's Fill/Stroke out to the enclosing element stream. Without
  // this, a Group that declares a Fill (to be consumed by an outer Repeater that
  // copies the Group's geos 18× worth of times, say) would lose the Fill on Group exit
  // — the outer Repeater would then paint uncoloured paths. Only override the outer
  // painter when it was unset; an outer painter that existed before the Group enters
  // is preserved to keep the existing "Repeater consumes pre-existing painter" rule.
  if (!stateGuard.savedFill && state.curFill) {
    stateGuard.savedFill = state.curFill;
  }
  if (!stateGuard.savedStroke && state.curStroke) {
    stateGuard.savedStroke = state.curStroke;
  }
  stateGuard.savedGeos.insert(stateGuard.savedGeos.end(), groupGeos.begin(), groupGeos.end());
}

void HTMLWriter::appendTextBoxContainerStyle(std::string& style, const TextBox* tb,
                                             const std::string& extraTransform) {
  if (!_ctx->animationsActive) {
    // The static picture keeps the form it had before this exporter learned to animate a TextBox:
    // its container never carried the group matrix or the node alpha. Correcting that is a static
    // change with its own baseline, so it stays out of the animation gate.
    return;
  }
  // A TextBox is a Group, so its container carries the same two things writeGroup emits for a plain
  // Group: the group matrix (anchor, scale, skew, rotation) and the node alpha. Both TextBox paths
  // build their own style string and used to skip this, which left every TextBox transform-only
  // channel (rotation / scale / skew / anchor) and its alpha on the floor.
  //
  // The matrix translation is dropped on purpose: the caller already emits it as `left`/`top` from
  // renderPosition(), and folding it into both would place the box twice. For a TextBox authored
  // only with `position` that translation is (0,0): TextBox::onMeasure never seeds preferredX/Y the
  // way Group::onMeasure does, so the authored position never reaches layoutBounds(), and the PAGX
  // renderer drops it as well (`pagx render --time 0` equals a plain render). Matching that here is
  // therefore correct — adding `position` would move the box away from the reference picture.
  Matrix matrix = BuildGroupMatrix(tb);
  // BuildGroupMatrix applies the render position last, so removing it is a plain subtraction on the
  // translation; the anchor translation (which is composed inside the rotation/scale) survives.
  auto renderPos = tb->renderPosition();
  matrix.tx -= renderPos.x;
  matrix.ty -= renderPos.y;
  std::string transform = matrix.isIdentity() ? std::string() : MatrixTransformToCSS(matrix);
  if (!extraTransform.empty()) {
    transform = transform.empty() ? extraTransform : transform + " " + extraTransform;
  }
  if (!transform.empty()) {
    style += ";transform:" + transform + ";transform-origin:0 0";
  }
  // The node's own alpha. Ancestor divs emit their own opacity (writeGroup / writeLayer) and CSS
  // opacity multiplies down the tree, which is the same layering PAGX renders, so this is not a
  // second application of this node's alpha.
  if (tb->alpha < 1.0f) {
    style += ";opacity:" + CssFloatToString(tb->alpha);
  }
}

void HTMLWriter::renderTextBoxWithSpans(HTMLBuilder& out, const TextBox* tb) {
  // TextBox with child elements: render as a positioned container with text styling.
  auto tbBounds = tb->layoutBounds();
  auto tbPos = tb->renderPosition();
  // Determine whether the TextBox has an externally-determined width/height (as opposed to
  // auto-sizing from text content). The width can come from three sources:
  //   1. Explicit authored attribute: width="160"
  //   2. Opposite-edge constraints: left="0" right="0" (resolved by PerformConstraintLayout)
  //   3. Percent of parent: percentWidth="50"
  // When none of these apply, the box is auto-sized and we emit `width:max-content` so
  // Chromium sizes it to its own text measurement (avoiding unwanted line breaks from the
  // slight metric difference between tgfx and Chromium).
  bool layoutW = !std::isnan(tb->width) || (!std::isnan(tb->left) && !std::isnan(tb->right)) ||
                 !std::isnan(tb->percentWidth);
  bool layoutH = !std::isnan(tb->height) || (!std::isnan(tb->top) && !std::isnan(tb->bottom)) ||
                 !std::isnan(tb->percentHeight);
  float tbW = tbBounds.width;
  float tbH = tbBounds.height;
  float tbLeft = tbPos.x;
  float tbTop = tbPos.y;
  std::string style = "position:absolute;left:" + CssFloatToString(tbLeft) +
                      "px;top:" + CssFloatToString(tbTop) + "px";
  if (layoutW && tbW > 0) {
    style += ";width:" + CssFloatToString(tbW) + "px";
  } else if (!layoutW) {
    // For vertical writing-mode TextBoxes, tgfx has already measured the exact column
    // width needed; use that fixed value so Chromium produces the same column layout.
    // For horizontal auto-sized boxes, keep max-content so Chromium's slightly wider
    // font metrics don't trigger an unwanted line break at the tgfx boundary.
    if (tb->writingMode == WritingMode::Vertical && tbW > 0) {
      style += ";width:" + CssFloatToString(tbW) + "px";
    } else {
      style += ";width:max-content";
    }
  }
  if (layoutH && tbH > 0) {
    style += ";height:" + CssFloatToString(tbH) + "px";
  }
  // PAGX `<TextBox padding="...">` insets the text content from the box edges:
  // tgfx subtracts padding from layoutWidth/Height before line breaking, so the
  // wrapped lines obey the inner content rectangle. Emit the same inset in CSS
  // via `padding:...; box-sizing:border-box` so Chromium wraps at the same
  // inner width — without this, layoutWidth=200 leaks the full 200 to the line
  // breaker and we get one fewer line wrap than PAGX (visible in
  // layout/padding_unified where the HTML squeezes "The text" onto line 1).
  if (!tb->padding.isZero()) {
    style += ";padding:" + PaddingToCSS(tb->padding);
    style += ";box-sizing:border-box";
  }
  if (tb->textAlign == TextAlign::Center) {
    style += ";text-align:center";
  } else if (tb->textAlign == TextAlign::End) {
    style += ";text-align:end";
  } else if (tb->textAlign == TextAlign::Justify) {
    // text-align-last:left aligns the final paragraph line (after the last <br> or at end
    // of content) to the start, matching tgfx where the last line is not justified.
    style += ";text-align:justify;text-align-last:left";
  }
  // Anchor mode: TextBox authored with width="0" / height="0" (explicit zero, not NaN)
  // uses the TextBox's origin as a single anchor point and relies on textAlign /
  // paragraphAlign to place the text relative to that point. tgfx collapses the box to
  // zero size and lets each line flow past the anchor. CSS `text-align` alone can't
  // reproduce the horizontal case because our emitted container has `width:max-content`
  // (hugging the glyph run); `display:flex; justify-content:center/flex-end` alone can't
  // reproduce the vertical case because the box height is also `max-content`. Shift the
  // entire box with `transform:translate(-X%, -Y%)` so the anchor lands on the correct
  // glyph edge — -50% for Center/Middle, -100% for End/Far.
  bool widthAnchor =
      !std::isnan(tb->width) && tb->width == 0.0f && tb->textAlign != TextAlign::Start;
  bool heightAnchor =
      !std::isnan(tb->height) && tb->height == 0.0f && tb->paragraphAlign != ParagraphAlign::Near;
  std::string anchorTransform;
  if (widthAnchor || heightAnchor) {
    std::string tx = "0";
    std::string ty = "0";
    if (widthAnchor) {
      tx = (tb->textAlign == TextAlign::Center) ? "-50%" : "-100%";
    }
    if (heightAnchor) {
      ty = (tb->paragraphAlign == ParagraphAlign::Middle) ? "-50%" : "-100%";
    }
    // Kept as a separate transform function and composed *after* the group matrix (CSS applies the
    // list left to right, so `matrix(...) translate(...)` shifts the already-transformed box, which
    // is the order PAGX uses: the box shift sits inside the group's rotation/scale/anchor).
    anchorTransform = "translate(" + tx + "," + ty + ")";
  }
  appendTextBoxContainerStyle(style, tb, anchorTransform);
  if (tb->paragraphAlign != ParagraphAlign::Near) {
    style += ";display:flex;flex-direction:column";
    if (tb->paragraphAlign == ParagraphAlign::Middle) {
      style += ";justify-content:center";
    } else if (tb->paragraphAlign == ParagraphAlign::Far) {
      style += ";justify-content:flex-end";
    }
  }
  if (tb->writingMode == WritingMode::Vertical) {
    style += ";writing-mode:vertical-rl";
  }
  // Only enable word-wrap when the box has an explicit width that was authored
  // to contain multi-line text. When the width comes from tgfx's own content
  // measurement (no explicit width), Chromium's slightly wider font metrics would
  // immediately overflow that measured width and trigger an unwanted line break.
  // Vertical writing-mode boxes rely on the box height to trigger column breaks;
  // white-space:nowrap would suppress column wrapping entirely, so skip it.
  //
  // Note: container-level `white-space:pre-wrap` is avoided because pretty-printed
  // HTML puts indentation and newlines between the container <div> and its inner
  // <span> tags; `pre-wrap` on the container would render those as leading blank
  // lines. TAB handling is applied per-span instead (see spanStyle below).
  if (tb->wordWrap && layoutW && tbW > 0) {
    style += ";word-wrap:break-word";
  } else if (tb->writingMode != WritingMode::Vertical) {
    style += ";white-space:nowrap";
  }
  // Defer the Overflow::Hidden emit until after tbSpans is collected: when the
  // TextBox has a known height and line-height we can translate tgfx's whole-line
  // drop semantics into CSS `-webkit-line-clamp`, which matches tgfx much more
  // closely than a raw `overflow:hidden` pixel clip (which otherwise renders a
  // partial line whose glyphs tgfx would have dropped entirely).
  std::vector<TBSpan> tbSpans;
  const Fill* topFill = nullptr;
  const Stroke* topStroke = nullptr;
  for (auto* childElem : tb->elements) {
    if (childElem->nodeType() == NodeType::Fill) {
      auto fill = static_cast<const Fill*>(childElem);
      topFill = fill;
      for (auto& s : tbSpans) {
        if (!s.fill) {
          s.fill = fill;
        }
      }
    } else if (childElem->nodeType() == NodeType::Stroke) {
      auto stroke = static_cast<const Stroke*>(childElem);
      topStroke = stroke;
      for (auto& s : tbSpans) {
        if (!s.stroke) {
          s.stroke = stroke;
        }
      }
    } else if (childElem->nodeType() == NodeType::Text) {
      tbSpans.push_back({static_cast<const Text*>(childElem), topFill, topStroke});
    } else if (childElem->nodeType() == NodeType::Group) {
      GroupSpanCollector::Collect(static_cast<const Group*>(childElem), topFill, topStroke,
                                  tbSpans);
    }
  }
  if (!tbSpans.empty()) {
    // Honour the authored TextBox.lineHeight only. The previous fallback derived a
    // container line-height from per-glyph fontLineHeight metrics; that path was removed
    // along with Text::fontLineHeight(), so when no lineHeight is authored Chromium falls
    // back to its own line-height:normal (read from the font's OS/2 metrics).
    float lineH = tb->lineHeight > 0 ? tb->lineHeight : 0.0f;
    if (lineH > 0) {
      // The block below carries its own line-height (PAGX's rounded advance, or this authored value),
      // so the container must not compete with it.
      style += ";line-height:" + CssFloatToString(lineH) + "px";
    }
    // Translate PAGX Overflow::Hidden with a simple pixel clip. tgfx's TextLayout drops
    // any line whose bottom extends past the box. A max-height based on tgfx's line count
    // would differ from CSS when Chromium wraps lines differently; using only overflow:hidden
    // clips at the declared box boundary and matches tgfx when line counts agree, and
    // gracefully clips at the box edge when they diverge.
    if (tb->overflow == Overflow::Hidden) {
      style += ";overflow:hidden";
      if (tb->writingMode == WritingMode::Vertical) {
        // CSS overflow:hidden pixel-clips; tgfx drops entire columns. The visual difference
        // (partial column visible in HTML vs fully hidden in PAGX) is accepted as a known
        // divergence until tgfx aligns with CSS pixel-clip semantics.
      } else {
        // Horizontal overflow:hidden — CSS pixel-clips naturally; no height manipulation.
      }
    }
    // Detect RTL paragraph direction from the first span's text so text aligns right
    // within the box, matching tgfx's bidi-resolved layout (paragraphRTL=true).
    if (!tbSpans.empty() && !tbSpans[0].text->text.empty()) {
      if (TextStartsWithRTL(tbSpans[0].text->text)) {
        style += ";direction:rtl";
      }
    }
    out.openTag("div");
    {
      auto animId = _ctx->claimAnimatedDomId({tb});
      if (!animId.empty()) {
        out.addAttr("id", animId);
        // The residual wrapper needs the positioning this tag actually emitted; record it here so
        // the animation pass never has to read it back out of the markup.
        auto& facts = _ctx->animation.tagFacts[animId];
        facts.tagName = "div";
        facts.inlineAbsolute = style.find("position:absolute") != std::string::npos;
      }
    }
    out.addAttr("style", style);
    out.closeTagStart();
    bool needsInnerWrap = tb->paragraphAlign != ParagraphAlign::Near;
    if (needsInnerWrap) {
      out.openTag("div");
      out.closeTagStart();
    }
    // Track the previous span's trailing newline count and font-size so we can wrap
    // empty-line `<br>`s in the previous span's font-size when the next span has its
    // own font-size. PAGX uses the fontLineHeight of the `\n` glyph that started the
    // empty line; CSS `<br>` inherits its parent's font-size, so a bare `<br>` between
    // two spans of different sizes would inherit the container's strut and produce a
    // line-box too short for what tgfx renders.
    size_t prevTrailingBreaks = 0;
    float prevFontSize = 0;
    bool isFirstSpan = true;
    for (auto& span : tbSpans) {
      // Detect TAB characters for pre-wrap handling.
      std::string spanPrefix;
      if (span.text && span.text->text.find('\t') != std::string::npos) {
        float spanSize = span.text->renderFontSize();
        spanPrefix += "white-space:pre-wrap";
        if (spanSize > 0) {
          spanPrefix += ";tab-size:" + CssFloatToString(spanSize * 4) + "px";
        }
      }
      float spanStrokeWidth = -1.0f;
      std::string spanStyle =
          buildTextBoxSpanStyle(span.text, span.fill, span.stroke, spanPrefix, &spanStrokeWidth);
      float spanFontSize = span.text->renderFontSize();
      size_t leadingBreaks = HTMLBuilder::CountLeadingBreaks(span.text->text);
      EmitBetweenSpanBreaks(out, prevTrailingBreaks, leadingBreaks, prevFontSize, spanFontSize,
                            isFirstSpan);
      if (ContainsOnlyLineBreaks(span.text->text)) {
        prevTrailingBreaks = 0;
        prevFontSize = spanFontSize;
        isFirstSpan = false;
        continue;
      }
      if (CanWriteEmbeddedGlyphText(span.text, _ctx)) {
        writeEmbeddedShapeGlyphs(out, span.text, span.fill, span.stroke, 1.0f);
        prevTrailingBreaks = HTMLBuilder::CountTrailingBreaks(span.text->text);
        prevFontSize = spanFontSize;
        isFirstSpan = false;
        continue;
      }
      // Detect single-span horizontal justify-with-\n upfront — when true, we emit
      // a <div> per \n-segment instead of a single <span>...<br>... so each segment
      // becomes its own justify paragraph. CSS treats every <br> as a paragraph
      // terminator for `text-align:justify` purposes, so this rewrite is the only
      // way to get the line-before-<br> justified the way tgfx does.
      //
      // PAGX justify semantic: lines before \n ARE justified.
      // CSS justify semantic: lines before <br> are NOT justified (treated as last line).
      // When tgfx aligns with CSS justify semantics (not justifying lines before \n),
      // this paragraph-split logic should be removed.
      bool useJustifyParagraphSplit =
          tb->textAlign == TextAlign::Justify && tb->writingMode != WritingMode::Vertical &&
          tbSpans.size() == 1 && span.text && span.text->text.find('\n') != std::string::npos;
      if (useJustifyParagraphSplit) {
        const std::string& src = span.text->text;
        size_t pos = 0;
        std::vector<std::string> segments;
        while (pos <= src.size()) {
          size_t nl = src.find('\n', pos);
          if (nl == std::string::npos) {
            segments.push_back(src.substr(pos));
            break;
          }
          segments.push_back(src.substr(pos, nl - pos));
          pos = nl + 1;
        }
        for (size_t si = 0; si < segments.size(); ++si) {
          bool isLast = (si + 1 == segments.size());
          std::string segStyle = spanStyle;
          if (!isLast) {
            if (!segStyle.empty()) segStyle += ';';
            segStyle += "text-align-last:justify";
          }
          out.openTag("div");
          if (!segStyle.empty()) {
            out.addAttr("style", segStyle);
          }
          out.closeTagWithText(segments[si]);
        }
        prevTrailingBreaks = HTMLBuilder::CountTrailingBreaks(span.text->text);
        prevFontSize = spanFontSize;
        isFirstSpan = false;
        continue;
      }
      out.openTag("span");
      {
        auto animId = _ctx->claimAnimatedDomId({span.fill, span.stroke, span.text});
        if (!animId.empty()) {
          out.addAttr("id", animId);
          // The residual wrapper needs the positioning this tag actually emitted; record it here so
          // the animation pass never has to read it back out of the markup.
          auto& facts = _ctx->animation.tagFacts[animId];
          facts.tagName = "span";
          facts.inlineAbsolute = spanStyle.find("position:absolute") != std::string::npos;
          facts.textStrokeWidth = spanStrokeWidth;
        }
      }
      out.addAttr("style", spanStyle);
      // For vertical-writing-mode TextBoxes with textAlign=justify (or an explicit
      // lineHeight that exceeds the glyph's natural advance), emit per-CJK-character
      // wrappers so each CJK glyph's inline-axis advance is pinned to the value tgfx
      // computed (including justifyGap). CSS `text-align:justify` in vertical-rl does
      // not insert inter-CJK gaps (only inter-word), so we have to wrap the glyphs
      // ourselves to reproduce tgfx's justify distribution on mixed CJK/Latin runs.
      {
        // Use closeTagWithTextBreaks so U+000A (from &#10;) inside the inner content
        // renders as <br> rather than being folded into a space by the browser's
        // default white-space handling. Leading/trailing <br>s are hoisted outside
        // the span by HTMLWriterLayer (above) so they can be wrapped in the
        // appropriate empty-line owner font-size.
        std::string spanText = span.text->text;
        out.closeTagWithTextBreaks(spanText);
      }
      prevTrailingBreaks = HTMLBuilder::CountTrailingBreaks(span.text->text);
      prevFontSize = spanFontSize;
      isFirstSpan = false;
    }
    // Flush any trailing breaks left over from the last span. These are dangling
    // empty lines after the final visible content; emit them so the box's reported
    // ink height matches PAGX (relevant for boxes that auto-measure cross-axis).
    for (size_t bi = 0; bi < prevTrailingBreaks; ++bi) {
      if (bi == 0) {
        out.emitBreaks(1);
      } else if (prevFontSize > 0) {
        out.emitRaw("<span style=\"font-size:" + CssFloatToString(prevFontSize) +
                    "px\"><br></span>");
      } else {
        out.emitBreaks(1);
      }
    }
    if (needsInnerWrap) {
      out.closeTag();
    }
    out.closeTag();
  }
}

void HTMLWriter::renderTextBoxAsRichText(HTMLBuilder& out, const TextBox* tb,
                                         const std::vector<RichTextSpan>& richTextSpans) {
  auto tbPos = tb->renderPosition();
  std::string style = "position:absolute;left:" + CssFloatToString(tbPos.x) +
                      "px;top:" + CssFloatToString(tbPos.y) + "px";
  appendTextBoxContainerStyle(style, tb, std::string());
  if (!std::isnan(tb->width)) {
    style += ";width:" + CssFloatToString(tb->width) + "px";
  }
  if (!std::isnan(tb->height)) {
    style += ";height:" + CssFloatToString(tb->height) + "px";
  }
  // Match the tbSpans branch above: emit TextBox padding so Chromium wraps at
  // the same inner content rect tgfx used during layout.
  if (!tb->padding.isZero()) {
    style += ";padding:" + PaddingToCSS(tb->padding);
    style += ";box-sizing:border-box";
  }
  if (tb->paragraphAlign != ParagraphAlign::Near) {
    style += ";display:flex;flex-direction:column";
    if (tb->paragraphAlign == ParagraphAlign::Middle) {
      style += ";justify-content:center";
    } else if (tb->paragraphAlign == ParagraphAlign::Far) {
      style += ";justify-content:flex-end";
    }
  }
  if (tb->textAlign == TextAlign::Center) {
    style += ";text-align:center";
  } else if (tb->textAlign == TextAlign::End) {
    style += ";text-align:end";
  } else if (tb->textAlign == TextAlign::Justify) {
    style += ";text-align:justify;text-align-last:left";
  }
  if (tb->wordWrap) {
    style += ";word-wrap:break-word";
  }
  // Defer Overflow::Hidden until after line-height is known so we can apply
  // `-webkit-line-clamp` (matching tgfx's whole-line drop) whenever eligible.
  // Honour the authored TextBox.lineHeight only. The previous fallback derived a
  // container line-height from per-glyph fontLineHeight metrics; that path was removed
  // along with Text::fontLineHeight().
  float rtLineH = tb->lineHeight > 0 ? tb->lineHeight : 0.0f;
  if (rtLineH > 0) {
    style += ";line-height:" + CssFloatToString(rtLineH) + "px";
  }
  if (tb->overflow == Overflow::Hidden) {
    style += ";overflow:hidden";
  }
  out.openTag("div");
  {
    auto animId = _ctx->claimAnimatedDomId({tb});
    if (!animId.empty()) {
      out.addAttr("id", animId);
      // The residual wrapper needs the positioning this tag actually emitted; record it here so
      // the animation pass never has to read it back out of the markup.
      auto& facts = _ctx->animation.tagFacts[animId];
      facts.tagName = "div";
      facts.inlineAbsolute = style.find("position:absolute") != std::string::npos;
    }
  }
  out.addAttr("style", style);
  out.closeTagStart();
  bool needsInnerWrap = tb->paragraphAlign != ParagraphAlign::Near;
  if (needsInnerWrap) {
    out.openTag("div");
    out.closeTagStart();
  }
  // Same between-span <br> handling as the tbSpans branch above: empty-line <br>s
  // (those that aren't terminating the prior span's content line) need to inherit
  // the fontLineHeight of the `\n` that produced them, not the container strut.
  size_t rtPrevTrailingBreaks = 0;
  float rtPrevFontSize = 0;
  for (auto& span : richTextSpans) {
    std::string spanPrefix = tb->wordWrap ? "" : "white-space:nowrap";
    if (span.text && span.text->text.find('\t') != std::string::npos) {
      float spanSize = span.text->renderFontSize();
      if (!spanPrefix.empty()) spanPrefix += ';';
      spanPrefix += "white-space:pre-wrap";
      if (spanSize > 0) {
        spanPrefix += ";tab-size:" + CssFloatToString(spanSize * 4) + "px";
      }
    }
    float spanStrokeWidth = -1.0f;
    std::string spanStyle =
        buildTextBoxSpanStyle(span.text, span.fill, span.stroke, spanPrefix, &spanStrokeWidth);
    float rtSpanFontSize = span.text->renderFontSize();
    size_t rtLeadingBreaks = HTMLBuilder::CountLeadingBreaks(span.text->text);
    EmitBetweenSpanBreaks(out, rtPrevTrailingBreaks, rtLeadingBreaks, rtPrevFontSize,
                          rtSpanFontSize, false);
    if (ContainsOnlyLineBreaks(span.text->text)) {
      rtPrevTrailingBreaks = 0;
      rtPrevFontSize = rtSpanFontSize;
      continue;
    }
    if (CanWriteEmbeddedGlyphText(span.text, _ctx)) {
      writeEmbeddedShapeGlyphs(out, span.text, span.fill, span.stroke, 1.0f);
      rtPrevTrailingBreaks = HTMLBuilder::CountTrailingBreaks(span.text->text);
      rtPrevFontSize = rtSpanFontSize;
      continue;
    }
    out.openTag("span");
    {
      auto animId = _ctx->claimAnimatedDomId({span.fill, span.stroke, span.text});
      if (!animId.empty()) {
        out.addAttr("id", animId);
        // The residual wrapper needs the positioning this tag actually emitted; record it here so
        // the animation pass never has to read it back out of the markup.
        auto& facts = _ctx->animation.tagFacts[animId];
        facts.tagName = "span";
        facts.inlineAbsolute = spanStyle.find("position:absolute") != std::string::npos;
        facts.textStrokeWidth = spanStrokeWidth;
      }
    }
    out.addAttr("style", spanStyle);
    std::string rtSpanText = span.text->text;
    out.closeTagWithTextBreaks(rtSpanText);
    rtPrevTrailingBreaks = HTMLBuilder::CountTrailingBreaks(span.text->text);
    rtPrevFontSize = rtSpanFontSize;
  }
  // Flush remaining trailing breaks from the last rich-text span.
  for (size_t bi = 0; bi < rtPrevTrailingBreaks; ++bi) {
    if (bi == 0) {
      out.emitBreaks(1);
    } else if (rtPrevFontSize > 0) {
      out.emitRaw("<span style=\"font-size:" + CssFloatToString(rtPrevFontSize) +
                  "px\"><br></span>");
    } else {
      out.emitBreaks(1);
    }
  }
  if (needsInnerWrap) {
    out.closeTag();
  }
  out.closeTag();
}

static std::string ClipPathFromContents(const Layer* layer) {
  auto layerBounds = layer->layoutBounds();
  float containerW = layerBounds.width;
  float containerH = layerBounds.height;
  if (containerW <= 0 || containerH <= 0) {
    return {};
  }
  for (auto* e : layer->contents) {
    if (e->nodeType() == NodeType::Rectangle) {
      auto r = static_cast<const Rectangle*>(e);
      auto bounds = r->layoutBounds();
      if (bounds.isEmpty()) {
        continue;
      }
      float top = bounds.y;
      float left = bounds.x;
      float bottom = containerH - (bounds.y + bounds.height);
      float right = containerW - (bounds.x + bounds.width);
      if (top < 0) top = 0;
      if (left < 0) left = 0;
      if (bottom < 0) bottom = 0;
      if (right < 0) right = 0;
      std::string clip = ";clip-path:inset(" + CssFloatToString(top) + "px " +
                         CssFloatToString(right) + "px " + CssFloatToString(bottom) + "px " +
                         CssFloatToString(left) + "px";
      if (r->roundness > 0) {
        clip += " round " + CssFloatToString(r->roundness) + "px";
      }
      clip += ")";
      return clip;
    }
    if (e->nodeType() == NodeType::Ellipse) {
      auto el = static_cast<const Ellipse*>(e);
      auto bounds = el->layoutBounds();
      if (bounds.isEmpty()) {
        continue;
      }
      float cx = bounds.x + bounds.width / 2;
      float cy = bounds.y + bounds.height / 2;
      return ";clip-path:ellipse(" + CssFloatToString(bounds.width / 2) + "px " +
             CssFloatToString(bounds.height / 2) + "px at " + CssFloatToString(cx) + "px " +
             CssFloatToString(cy) + "px)";
    }
  }
  return {};
}

// Returns a CSS border-radius value string (without the property prefix, e.g. "20px" or "50%")
// when the layer's visual contour can be expressed by applying border-radius directly to the
// layer's own <div>. Only matches the narrow case where the first contents child is a Rectangle
// or Ellipse that fully covers the layer: this is the only shape whose box-shadow outline must
// trace a plain rounded rectangle. Returns empty string when no matching shape exists.
//
// Used exclusively by the DropShadowStyle + BackgroundBlurStyle coexistence workaround: CSS
// `filter: drop-shadow()` establishes an isolated stacking context that breaks the sibling
// `backdrop-filter` sampling path. `box-shadow` does not establish that context, but it paints
// along the element's own border-box — only correct when we can also put the matching
// border-radius on that border-box.
static std::string LayerBoxShadowBorderRadius(const Layer* layer) {
  auto layerBounds = layer->layoutBounds();
  float containerW = layerBounds.width;
  float containerH = layerBounds.height;
  if (containerW <= 0 || containerH <= 0) {
    return {};
  }
  for (auto* e : layer->contents) {
    if (e->nodeType() == NodeType::Rectangle) {
      auto r = static_cast<const Rectangle*>(e);
      auto bounds = r->layoutBounds();
      if (bounds.isEmpty()) {
        continue;
      }
      // Rectangle must fully cover the layer (same logic as ClipPathFromContents: top/left/
      // bottom/right insets are all zero). Otherwise box-shadow would trace the wrong outline.
      if (bounds.x > 0.5f || bounds.y > 0.5f || bounds.x + bounds.width < containerW - 0.5f ||
          bounds.y + bounds.height < containerH - 0.5f) {
        return {};
      }
      if (r->roundness > 0) {
        return CssFloatToString(r->roundness) + "px";
      }
      return "0";
    }
    if (e->nodeType() == NodeType::Ellipse) {
      auto el = static_cast<const Ellipse*>(e);
      auto bounds = el->layoutBounds();
      if (bounds.isEmpty()) {
        continue;
      }
      // Ellipse must exactly match the layer bounds (centered, full size).
      if (bounds.x > 0.5f || bounds.y > 0.5f || bounds.x + bounds.width < containerW - 0.5f ||
          bounds.y + bounds.height < containerH - 0.5f) {
        return {};
      }
      return "50%";
    }
    // Non-primitive first element (Group, Path, Text, etc.) cannot be represented as a simple
    // rounded box-shadow outline, so leave the caller to fall back to filter:drop-shadow.
    return {};
  }
  return {};
}

// Tests whether `bounds` is anchored at the layer box's top-left origin, within a half-pixel
// tolerance. `overflow:hidden` clips at the element's own box, whose position cannot move
// independently of the layer div (children position against it), so only an origin-anchored
// mask can be swapped in; the box size itself is overridable via width/height.
static bool ShapeAnchoredAtOrigin(const Rect& bounds) {
  return std::fabs(bounds.x) <= 0.5f && std::fabs(bounds.y) <= 0.5f;
}

// A contour mask reduced to a CSS rounded box: the border-radius value and the mask box size in
// layer-local coordinates. `radius` empty means the mask is not reducible. `width`/`height` may
// differ from the layer's border box (e.g. a mask 2px shorter than the layer); the caller
// overrides the div's width/height with them so `overflow:hidden` clips exactly where the mask
// did.
struct ContourMaskBox {
  std::string radius;
  float width = 0.0f;
  float height = 0.0f;
};

// Returns the rounded-box reduction of `layer`'s contour mask when it is a single untransformed
// Rectangle or Ellipse anchored at the layer box's origin, meaning the clip can be emitted as
// `overflow:hidden` plus a border-radius, with width/height following the mask box. Returns an
// empty radius for any other mask geometry.
//
// Used to keep a nested BackgroundBlurStyle working: `clip-path` turns the layer into a CSS
// Backdrop Root, so a `backdrop-filter` emitted anywhere below it can only sample pixels painted
// inside the clip (recent Chromium versions degrade it to a near no-op even for content painted
// inside). The layer's own Fill is emitted as a sibling of the mask target and the page behind it
// is outside the clip entirely, so the sampled backdrop is almost fully transparent and the blur
// silently degrades to a no-op. `overflow:hidden` clips the same box without becoming a Backdrop
// Root.
static ContourMaskBox ContourMaskBorderRadius(const Layer* layer) {
  auto* mask = layer->mask;
  // writeClipContent also walks the mask's children and composition, contributing geometry that a
  // border-radius box cannot reproduce.
  if (mask == nullptr || !mask->children.empty() || mask->composition != nullptr) {
    return {};
  }
  // writeClipContent folds the mask layer's local transform and generated layout slot into the
  // clip geometry, so only an identity 2D mask transform leaves the shape bounds comparable to
  // this box. A 2D border-radius cannot represent a full 3D transform.
  if (HasLayer3DTransform(mask)) {
    return {};
  }
  Matrix maskMatrix = BuildLayerMatrix(mask);
  if (!maskMatrix.isIdentity()) {
    return {};
  }
  // A Repeater sizes the layer div from the union bounds of all copies instead of layoutBounds(),
  // so the border box `overflow:hidden` would clip against is not the box validated here.
  for (auto* e : layer->contents) {
    if (e->nodeType() == NodeType::Repeater) {
      return {};
    }
  }
  auto layerBounds = layer->layoutBounds();
  if (layerBounds.width <= 0 || layerBounds.height <= 0) {
    return {};
  }
  // writeClipContent emits one SVG shape per geometry element and ignores paint elements, so the
  // clip reduces to a border-radius box only when a lone Rectangle or Ellipse carries it.
  const Element* shape = nullptr;
  for (auto* e : mask->contents) {
    auto type = e->nodeType();
    if (type == NodeType::Fill || type == NodeType::Stroke) {
      continue;
    }
    // Path and Polystar contribute geometry of their own, while MergePath, TrimPath, RoundCorner,
    // Repeater and Group reshape it; none of those survive a reduction to border-radius.
    if (shape != nullptr || (type != NodeType::Rectangle && type != NodeType::Ellipse)) {
      return {};
    }
    shape = e;
  }
  if (shape == nullptr) {
    return {};
  }
  ContourMaskBox box = {};
  if (shape->nodeType() == NodeType::Rectangle) {
    auto r = static_cast<const Rectangle*>(shape);
    auto bounds = r->layoutBounds();
    if (bounds.width <= 0 || bounds.height <= 0 || !ShapeAnchoredAtOrigin(bounds)) {
      return {};
    }
    box.radius = r->roundness > 0 ? CssFloatToString(r->roundness) + "px" : "0";
    box.width = bounds.width;
    box.height = bounds.height;
    return box;
  }
  auto el = static_cast<const Ellipse*>(shape);
  auto bounds = el->layoutBounds();
  if (bounds.width <= 0 || bounds.height <= 0 || !ShapeAnchoredAtOrigin(bounds)) {
    return {};
  }
  box.radius = "50%";
  box.width = bounds.width;
  box.height = bounds.height;
  return box;
}

// Returns true when `layer` or any descendant carries a BackgroundBlurStyle that emits a CSS
// `backdrop-filter`, meaning no ancestor along that path may use `clip-path`.
static bool SubtreeHasBackgroundBlur(const Layer* layer, int depth) {
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return false;
  }
  for (auto* ls : layer->styles) {
    if (ls->nodeType() != NodeType::BackgroundBlurStyle) {
      continue;
    }
    auto blur = static_cast<const BackgroundBlurStyle*>(ls);
    if ((blur->blurX + blur->blurY) * 0.5f > 0) {
      return true;
    }
  }
  for (auto* child : layer->children) {
    if (SubtreeHasBackgroundBlur(child, depth + 1)) {
      return true;
    }
  }
  if (layer->composition != nullptr) {
    for (auto* compLayer : layer->composition->layers) {
      if (SubtreeHasBackgroundBlur(compLayer, depth + 1)) {
        return true;
      }
    }
  }
  return false;
}

// Describes the geometry of a layer's primary fill shape (the first Rectangle or Ellipse in
// layer->contents) in layer-local coordinates, so a sibling <div> can reproduce just that outline
// without inheriting the alpha of the layer's other descendants or filter outputs.
//
// Used by DropShadowStyle emission: rendering the shadow as a blurred sibling div whose alpha
// comes from the layer's own geometry mirrors tgfx's DropShadowStyle (source = opaque content
// silhouette), whereas applying `filter:drop-shadow` on the layer div would include every child
// and every child's filter halo in the shadow source — producing a visibly stronger/larger
// shadow, especially in nested DropShadow scenarios like drop_shadow_show_behind.pagx Row 2.
struct ShadowShape {
  float left = 0;
  float top = 0;
  float width = 0;
  float height = 0;
  // CSS border-radius value without the property name (e.g. "12px" or "50%"). Empty when the
  // shape is a square-cornered Rectangle.
  std::string radius;
  bool valid = false;
};

static ShadowShape FindLayerShadowShape(const Layer* layer) {
  ShadowShape s = {};
  // The shadow source div is a solid-filled CSS box. This only makes sense when the layer has a
  // Fill — a stroke-only layer (e.g. game_hud circle outline) must not produce a filled shadow
  // div because that would paint a solid disc over the interior of the stroke shape.
  bool hasFill = false;
  for (auto* e : layer->contents) {
    if (e->nodeType() == NodeType::Fill) {
      hasFill = true;
      break;
    }
  }
  if (!hasFill) {
    return s;
  }
  for (auto* e : layer->contents) {
    if (e->nodeType() == NodeType::Rectangle) {
      auto r = static_cast<const Rectangle*>(e);
      auto bounds = r->layoutBounds();
      if (bounds.isEmpty()) {
        continue;
      }
      s.left = bounds.x;
      s.top = bounds.y;
      s.width = bounds.width;
      s.height = bounds.height;
      if (r->roundness > 0) {
        s.radius = CssFloatToString(r->roundness) + "px";
      }
      s.valid = true;
      return s;
    }
    if (e->nodeType() == NodeType::Ellipse) {
      auto el = static_cast<const Ellipse*>(e);
      auto bounds = el->layoutBounds();
      if (bounds.isEmpty()) {
        continue;
      }
      s.left = bounds.x;
      s.top = bounds.y;
      s.width = bounds.width;
      s.height = bounds.height;
      s.radius = "50%";
      s.valid = true;
      return s;
    }
    // Non-primitive geometry (Path, Polystar, Text fill, Group, etc.) cannot be rendered as a
    // simple CSS-styled div, so fall back to the SVG filter path.
    return s;
  }
  return s;
}

std::string PaintOpacityCss(const std::vector<std::string>& fadeVars, float value) {
  if (fadeVars.empty()) {
    return ";opacity:" + CssFloatToString(value);
  }
  std::string product = {};
  for (const auto& name : fadeVars) {
    product += "var(" + name + ", 1) * ";
  }
  return ";opacity:calc(" + product + CssFloatToString(value) + ")";
}

void HTMLWriter::writeLayerContents(HTMLBuilder& out, const Layer* layer, float alpha,
                                    bool distribute, LayerPlacement targetPlacement) {
  // Forward the layer's padding (when non-zero) so inner GeoInfo carries it. Skipping the
  // pointer when padding is zero keeps downstream fast paths unchanged for the common case.
  const Padding* layerPadding = layer->padding.isZero() ? nullptr : &layer->padding;
  // A layer that fades its children one by one keeps them apart: merging their draws into one <svg>
  // would give the whole paint a single opacity, so an overlap would lose the extra opacity its
  // second paint adds. `distribute` already says the children carry the alpha; an animated alpha
  // does the same through the `> *` rule while the authored value is still 1.
  bool fadesChildren =
      distribute || (!layer->groupOpacity && _ctx->animation.alphaAnimatedNodes.count(layer) > 0);
  // The paints of an alpha-animated distributing layer read that layer's animated variable (pushed
  // by writeLayer, which also covers child layers) and fade on their own instead of through one
  // container opacity.
  writeElements(out, layer->contents, alpha, distribute, fadesChildren, targetPlacement,
                layerPadding);
}

//==============================================================================
// HTMLWriter – layer helpers
//==============================================================================

void HTMLWriter::emitFlexContainerStyle(std::string& style, const Layer* layer, bool isFlexItem) {
  style += ";display:flex;box-sizing:border-box";
  if (layer->layout == LayoutMode::Horizontal) {
    style += ";flex-direction:row";
  } else {
    style += ";flex-direction:column";
  }
  bool isSpace = layer->arrangement == Arrangement::SpaceBetween ||
                 layer->arrangement == Arrangement::SpaceEvenly ||
                 layer->arrangement == Arrangement::SpaceAround;
  if (!isSpace && layer->gap > 0) {
    style += ";gap:" + CssFloatToString(layer->gap) + "px";
  }
  if (!layer->padding.isZero()) {
    style += ";padding:" + PaddingToCSS(layer->padding);
  }
  if (layer->alignment != Alignment::Stretch) {
    style += ";align-items:";
    style += AlignmentToCSS(layer->alignment);
  }
  if (layer->arrangement != Arrangement::Start) {
    style += ";justify-content:";
    style += ArrangementToCSS(layer->arrangement);
  }
  if (isSpace && isFlexItem && layer->flex <= 0) {
    bool horizontal = layer->layout == LayoutMode::Horizontal;
    auto bounds = layer->layoutBounds();
    if (horizontal && std::isnan(layer->width) && bounds.width > 0) {
      if (style.find("width:") == std::string::npos) {
        style += ";width:" + CssFloatToString(bounds.width) + "px";
      }
    } else if (!horizontal && std::isnan(layer->height) && bounds.height > 0) {
      if (style.find("height:") == std::string::npos) {
        style += ";height:" + CssFloatToString(bounds.height) + "px";
      }
    }
  }
}

void HTMLWriter::emitBlendAndIsolation(std::string& style, const Layer* layer) {
  if (layer->blendMode != BlendMode::Normal) {
    bool emittedPlusDarkerFilter = false;
    if (layer->blendMode == BlendMode::PlusDarker) {
      auto it = _ctx->plusDarkerBackdrops.find(layer);
      if (it != _ctx->plusDarkerBackdrops.end()) {
        emitPlusDarkerFilterDef(it->second);
        style += ";filter:url(#" + it->second.filterId + ")";
        emittedPlusDarkerFilter = true;
      }
    }
    if (!emittedPlusDarkerFilter) {
      auto blendStr = BlendModeToMixBlendMode(layer->blendMode);
      if (blendStr) {
        style += ";mix-blend-mode:";
        style += blendStr;
      }
    }
  }
  bool needsPainterBlendIsolation = false;
  for (auto* element : layer->contents) {
    if (element == nullptr) {
      continue;
    }
    auto et = element->nodeType();
    if (et == NodeType::Fill) {
      if (static_cast<const Fill*>(element)->blendMode != BlendMode::Normal) {
        needsPainterBlendIsolation = true;
        break;
      }
    } else if (et == NodeType::Stroke) {
      if (static_cast<const Stroke*>(element)->blendMode != BlendMode::Normal) {
        needsPainterBlendIsolation = true;
        break;
      }
    }
  }
  if (!layer->passThroughBackground || needsPainterBlendIsolation) {
    style += ";isolation:isolate";
  }
}

//==============================================================================
// HTMLWriter – layer style filter helpers
//==============================================================================

std::string HTMLWriter::emitDropShadowFilterDef(
    const std::vector<const DropShadowStyle*>& dropShadows) {
  if (dropShadows.empty()) {
    return {};
  }
  std::string signature = "dss:" + std::to_string(dropShadows.size());
  for (auto* ds : dropShadows) {
    signature += "|" + CssFloatToString(ds->offsetX) + "," + CssFloatToString(ds->offsetY) + "," +
                 CssFloatToString(ds->blurX) + "," + CssFloatToString(ds->blurY) + "," +
                 ColorToRGBA(ds->color) + "," + (ds->showBehindLayer ? "1" : "0");
  }
  std::string fid = lookupFilterId(signature);
  if (fid.empty()) {
    fid = _ctx->nextId("filter");
    _defs->openTag("filter");
    _defs->addAttr("id", fid);
    _defs->addAttr("x", "-50%");
    _defs->addAttr("y", "-50%");
    _defs->addAttr("width", "200%");
    _defs->addAttr("height", "200%");
    _defs->addAttr("color-interpolation-filters", "sRGB");
    _defs->closeTagStart();
    // Saturate SourceAlpha once and feed every DropShadowStyle from that same contour. CSS filter
    // chains would otherwise feed the previous shadow output into the next shadow's SourceAlpha,
    // while tgfx draws every layer style from the original layer-style source.
    _defs->openTag("feColorMatrix");
    _defs->addAttr("in", "SourceAlpha");
    _defs->addAttr("type", "matrix");
    _defs->addAttr("values", "0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 255 0");
    _defs->addAttr("result", "opaqueAlpha");
    _defs->closeTagSelfClosing();

    std::vector<std::string> shadowResults;
    shadowResults.reserve(dropShadows.size());
    for (size_t i = 0; i < dropShadows.size(); i++) {
      auto* ds = dropShadows[i];
      std::string suffix = std::to_string(i);
      std::string blurResult = "blur" + suffix;
      std::string offsetResult = "off" + suffix;
      std::string shadowResult = "shadow" + suffix;
      _defs->openTag("feGaussianBlur");
      _defs->addAttr("in", "opaqueAlpha");
      _defs->addAttr("stdDeviation",
                     CssFloatToString(ds->blurX) + " " + CssFloatToString(ds->blurY));
      _defs->addAttr("result", blurResult);
      _defs->closeTagSelfClosing();
      _defs->openTag("feOffset");
      _defs->addAttr("in", blurResult);
      if (!FloatNearlyZero(ds->offsetX)) {
        _defs->addAttr("dx", CssFloatToString(ds->offsetX));
      }
      if (!FloatNearlyZero(ds->offsetY)) {
        _defs->addAttr("dy", CssFloatToString(ds->offsetY));
      }
      _defs->addAttr("result", offsetResult);
      _defs->closeTagSelfClosing();
      _defs->openTag("feColorMatrix");
      _defs->addAttr("in", offsetResult);
      _defs->addAttr("type", "matrix");
      _defs->addAttr("values", "0 0 0 0 " + CssFloatToString(ds->color.red) + " 0 0 0 0 " +
                                   CssFloatToString(ds->color.green) + " 0 0 0 0 " +
                                   CssFloatToString(ds->color.blue) + " 0 0 0 " +
                                   CssFloatToString(ds->color.alpha) + " 0");
      _defs->addAttr("result", shadowResult);
      _defs->closeTagSelfClosing();
      if (!ds->showBehindLayer) {
        std::string clippedResult = "shadowClipped" + suffix;
        _defs->openTag("feComposite");
        _defs->addAttr("in", shadowResult);
        _defs->addAttr("in2", "opaqueAlpha");
        _defs->addAttr("operator", "out");
        _defs->addAttr("result", clippedResult);
        _defs->closeTagSelfClosing();
        shadowResults.push_back(clippedResult);
      } else {
        shadowResults.push_back(shadowResult);
      }
    }

    _defs->openTag("feMerge");
    _defs->closeTagStart();
    for (const auto& result : shadowResults) {
      _defs->openTag("feMergeNode");
      _defs->addAttr("in", result);
      _defs->closeTagSelfClosing();
    }
    _defs->openTag("feMergeNode");
    _defs->addAttr("in", "SourceGraphic");
    _defs->closeTagSelfClosing();
    _defs->closeTag();
    _defs->closeTag();
    registerFilterId(signature, fid);
  }
  return "url(#" + fid + ")";
}

std::string HTMLWriter::emitInnerShadowFilterDef(const InnerShadowStyle* is) {
  std::string signature = "iss:" + CssFloatToString(is->offsetX) + "," +
                          CssFloatToString(is->offsetY) + "," + CssFloatToString(is->blurX) + "," +
                          CssFloatToString(is->blurY) + "," + ColorToRGBA(is->color);
  std::string fid = lookupFilterId(signature);
  if (fid.empty()) {
    fid = _ctx->nextId("filter");
    _defs->openTag("filter");
    _defs->addAttr("id", fid);
    _defs->addAttr("x", "-50%");
    _defs->addAttr("y", "-50%");
    _defs->addAttr("width", "200%");
    _defs->addAttr("height", "200%");
    _defs->addAttr("color-interpolation-filters", "sRGB");
    _defs->closeTagStart();
    // Invert source alpha -> blur -> offset -> flood -> clip twice. Matches tgfx
    // ImageFilter::InnerShadowOnly that InnerShadowStyle::onDraw uses; the old
    // arithmetic "SourceAlpha - offsetAlpha" only produced a one-sided band that
    // vanished for low-alpha shadow colours (e.g. showcase_infographic #00000010).
    _defs->openTag("feComponentTransfer");
    _defs->addAttr("in", "SourceAlpha");
    _defs->addAttr("result", "iInv");
    _defs->closeTagStart();
    _defs->openTag("feFuncA");
    _defs->addAttr("type", "table");
    _defs->addAttr("tableValues", "1 0");
    _defs->closeTagSelfClosing();
    _defs->closeTag();
    std::string sd = CssFloatToString(is->blurX);
    if (is->blurX != is->blurY) {
      sd += " " + CssFloatToString(is->blurY);
    }
    _defs->openTag("feGaussianBlur");
    _defs->addAttr("in", "iInv");
    _defs->addAttr("stdDeviation", sd);
    _defs->addAttr("result", "iBlur");
    _defs->closeTagSelfClosing();
    std::string blurredResult = "iBlur";
    if (!FloatNearlyZero(is->offsetX) || !FloatNearlyZero(is->offsetY)) {
      _defs->openTag("feOffset");
      _defs->addAttr("in", blurredResult);
      if (!FloatNearlyZero(is->offsetX)) {
        _defs->addAttr("dx", CssFloatToString(is->offsetX));
      }
      if (!FloatNearlyZero(is->offsetY)) {
        _defs->addAttr("dy", CssFloatToString(is->offsetY));
      }
      _defs->addAttr("result", "iOff");
      _defs->closeTagSelfClosing();
      blurredResult = "iOff";
    }
    _defs->openTag("feFlood");
    {
      // A colour channel animates flood-color on this element, which CSS can do.
      auto floodIt = _ctx->animation.filterFloodIds.find(is);
      if (floodIt != _ctx->animation.filterFloodIds.end()) {
        _defs->addAttr("id", floodIt->second);
      }
    }
    _defs->addAttr("flood-color", ColorToSVGHex(is->color));
    if (is->color.alpha < 1.0f) {
      _defs->addAttr("flood-opacity", CssFloatToString(is->color.alpha));
    }
    _defs->addAttr("result", "iFlood");
    _defs->closeTagSelfClosing();
    _defs->openTag("feComposite");
    _defs->addAttr("in", "iFlood");
    _defs->addAttr("in2", blurredResult);
    _defs->addAttr("operator", "in");
    _defs->addAttr("result", "iShadow");
    _defs->closeTagSelfClosing();
    _defs->openTag("feComposite");
    _defs->addAttr("in", "iShadow");
    _defs->addAttr("in2", "SourceAlpha");
    _defs->addAttr("operator", "in");
    _defs->addAttr("result", "iClip");
    _defs->closeTagSelfClosing();
    _defs->openTag("feMerge");
    _defs->closeTagStart();
    _defs->openTag("feMergeNode");
    _defs->addAttr("in", "SourceGraphic");
    _defs->closeTagSelfClosing();
    _defs->openTag("feMergeNode");
    _defs->addAttr("in", "iClip");
    _defs->closeTagSelfClosing();
    _defs->closeTag();
    _defs->closeTag();
    registerFilterId(signature, fid);
  }
  return "url(#" + fid + ")";
}

//==============================================================================
// HTMLWriter – layer
//==============================================================================

void HTMLWriter::ExpandStrokePaddedExtent(const std::vector<Element*>& elems,
                                          const Matrix& parentMat, float& maxRight,
                                          float& maxBottom) {
  std::vector<GeoInfo> scopeGeos;
  float maxPad = 0.0f;
  for (auto* elem : elems) {
    if (!elem) {
      continue;
    }
    auto t = elem->nodeType();
    if (t == NodeType::Rectangle || t == NodeType::Ellipse || t == NodeType::Path ||
        t == NodeType::Polystar) {
      PathData pd = PathDataFromSVGString("");
      GeoToPathData(elem, t, pd);
      if (!pd.isEmpty()) {
        std::string svgPath = parentMat.isIdentity() ? PathDataToSVGString(pd)
                                                     : TransformPathDataToSVG(pd, parentMat);
        scopeGeos.push_back({t, elem, svgPath, nullptr});
      }
    } else if (t == NodeType::Stroke) {
      maxPad = std::max(maxPad, StrokeExtentPad(static_cast<const Stroke*>(elem)));
    } else if (t == NodeType::Group) {
      auto* grp = static_cast<const Group*>(elem);
      Matrix gm = BuildGroupMatrix(grp);
      Matrix combined = parentMat.isIdentity() ? gm : (parentMat * gm);
      ExpandStrokePaddedExtent(grp->elements, combined, maxRight, maxBottom);
    }
  }
  if (!scopeGeos.empty()) {
    float gx = 0, gy = 0, gw = 0, gh = 0;
    if (HTMLWriter::ComputeGeosBoundingBox(scopeGeos, maxPad, true, gx, gy, gw, gh)) {
      maxRight = std::max(maxRight, gx + gw);
      maxBottom = std::max(maxBottom, gy + gh);
    }
  }
}

void HTMLWriter::writeLayer(HTMLBuilder& out, const Layer* layer, float parentAlpha,
                            bool distributeAlpha, bool isFlexItem, LayoutMode parentLayout) {
  RecursionGuard guard(_ctx);
  if (guard.overflowed()) {
    return;
  }
  // Save-and-restore the six Repeater-related offset fields across this entire writeLayer
  // scope: the setters below mutate them in place, and at least one early-return path
  // (hasContent == false, after the ctx writes) exits without clearing them, which would leak
  // a stale offset to the next sibling layer's writeLayer invocation. The guard restores the
  // caller's offsets at destruction regardless of how writeLayer returns.
  // A layer that hands its animated alpha to its paints publishes it under its own variable, and
  // everything it renders - elements and child layers alike - multiplies that variable into its
  // opacity. The scope covers the child loop too, so a nested fading layer compounds with this one
  // instead of replacing it (R16).
  struct FadeScope {
    HTMLWriterContext* ctx;
    bool active = false;
    explicit FadeScope(HTMLWriterContext* c) : ctx(c) {
    }
    ~FadeScope() {
      if (active) {
        ctx->fadeVars.pop_back();
      }
    }
  } fadeScope(_ctx);
  if (!layer->groupOpacity && layer->filters.empty() &&
      _ctx->animation.alphaAnimatedNodes.count(layer) > 0) {
    auto nameIt = _ctx->fadeVarNames.find(layer);
    if (nameIt == _ctx->fadeVarNames.end()) {
      nameIt = _ctx->fadeVarNames
                   .emplace(layer,
                            std::string(kFadeVariableName) + std::to_string(++_ctx->fadeVarCounter))
                   .first;
    }
    _ctx->fadeVars.push_back(nameIt->second);
    fadeScope.active = true;
  }
  RepeaterOffsetGuard offsetGuard(_ctx);
  if (!layer->visible && _ctx->animation.visibleLayers.count(layer) == 0) {
    out.openTag("div");
    out.addAttr("style", "display:none");
    if (!layer->id.empty()) {
      out.addAttr("id", layer->id);
    }
    out.closeTagSelfClosing();
    return;
  }

  bool isFlexContainer = (layer->layout != LayoutMode::None);
  bool needScrollRectWrapper = layer->hasScrollRect;

  std::string style;
  style.reserve(300);

  if (isFlexItem) {
    // Flex item: positioned by parent's flexbox, no absolute positioning needed.
    //
    // PAGX flex semantics (src/pagx/nodes/Layer.cpp:370, HasExplicitMainSize): a child with
    // `flex > 0` only participates in flex distribution when the main-axis size is NOT declared.
    // When the child has an explicit main-axis width/height (or percent) the declared value is
    // used verbatim and the `flex` factor is ignored. CSS shorthand `flex: N` expands to
    // `flex: N 1 0%`, which resets flex-basis to 0 and would grow the child past its declared
    // width, so we must skip the `flex` declaration whenever the PAGX child already has an
    // explicit main-axis size. `parentLayout` tells us which axis is the main axis.
    bool mainAxisDeclared = false;
    if (parentLayout == LayoutMode::Horizontal) {
      mainAxisDeclared = !std::isnan(layer->width) || !std::isnan(layer->percentWidth);
    } else if (parentLayout == LayoutMode::Vertical) {
      mainAxisDeclared = !std::isnan(layer->height) || !std::isnan(layer->percentHeight);
    }
    // When the layer owns rendered content or child layers, it needs explicit size so that CSS
    // flexbox measures it from PAGX layout bounds instead of ignoring absolute-positioned DOM.
    bool needsSize = !layer->contents.empty() || !layer->styles.empty() ||
                     layer->composition != nullptr || !layer->children.empty() ||
                     needScrollRectWrapper;
    auto bounds = needsSize ? layer->layoutBounds() : Rect{};
    float resolvedMainSize = NAN;
    if (parentLayout == LayoutMode::Horizontal) {
      resolvedMainSize = bounds.width;
    } else if (parentLayout == LayoutMode::Vertical) {
      resolvedMainSize = bounds.height;
    }
    bool mainAxisResolved = !std::isnan(resolvedMainSize) && resolvedMainSize > 0;
    // PAGX can resolve a flex child's main-axis size from its TextBox/content even when the raw
    // width/height attribute is unset. CSS `flex:N` uses a 0% flex-basis and can collapse that
    // resolved size inside auto-sized flex parents, so keep such children at their resolved size.
    bool emitFlexGrow = layer->flex > 0 && !mainAxisDeclared && !mainAxisResolved;
    if (emitFlexGrow) {
      style += "flex:" + CssFloatToString(layer->flex);
    } else {
      // PAGX has no negative free-space shrink pass. Fixed/measured flex children keep their
      // main-axis size and may overflow into the parent's scrollRect clip, while CSS flex items
      // default to flex-shrink:1 and would compress those children back into the visible area.
      style += "flex-shrink:0";
    }
    float outputW = !std::isnan(layer->width) ? layer->width : (needsSize ? bounds.width : NAN);
    float outputH = !std::isnan(layer->height) ? layer->height : (needsSize ? bounds.height : NAN);
    if (needScrollRectWrapper) {
      if ((std::isnan(outputW) || outputW <= 0) && layer->scrollRect.width > 0) {
        outputW = layer->scrollRect.width;
      }
      if ((std::isnan(outputH) || outputH <= 0) && layer->scrollRect.height > 0) {
        outputH = layer->scrollRect.height;
      }
    }
    if (!std::isnan(outputW) && outputW > 0) {
      if (!style.empty()) {
        style += ';';
      }
      style += "width:" + CssFloatToString(outputW) + "px";
    }
    if (!std::isnan(outputH) && outputH > 0) {
      if (!style.empty()) {
        style += ';';
      }
      style += "height:" + CssFloatToString(outputH) + "px";
    }
    // Flex item needs position:relative for absolute-positioned contents or child layers.
    if (isFlexContainer || needsSize || !layer->children.empty()) {
      if (!style.empty()) {
        style += ';';
      }
      style += "position:relative";
    }
    // Flex items normally have their position controlled by the parent flexbox, but they may
    // still carry a non-identity matrix (e.g. a 180° rotation that cancels a parent rotation).
    // Without emitting the transform here, the visual cancellation is lost and contents appear
    // mirrored/flipped.
    std::string flexTransform = LayerTransformCSS(layer);
    if (!flexTransform.empty()) {
      if (!style.empty()) {
        style += ';';
      }
      style += "transform:" + flexTransform + ";transform-origin:0 0";
    }
  } else {
    style += "position:absolute";
    auto renderPos =
        LayerPositionForCSS(layer, _ctx->animation.matrixDrivenLayers.count(layer) > 0 ||
                                       _ctx->animation.poseDrivenLayers.count(layer) > 0);
    // If the parent layer's div was shifted to cover Repeater union bounds, child layers need
    // the inverse shift added to their own left/top so they still paint at the correct document
    // position. Consume and clear the offset so it is not applied to grandchild layers.
    if (!FloatNearlyZero(_ctx->childLayerOffsetX) || !FloatNearlyZero(_ctx->childLayerOffsetY)) {
      renderPos.x += _ctx->childLayerOffsetX;
      renderPos.y += _ctx->childLayerOffsetY;
      _ctx->childLayerOffsetX = 0;
      _ctx->childLayerOffsetY = 0;
    }
    std::string transform = LayerTransformCSS(layer);
    // `positionSet` becomes true after we emit `left/top`. The Repeater branch below may need
    // to shift `renderPos` by the union-bounds offset (uL, uT) so the layer div extends into
    // the negative quadrants of the layer origin (needed for stacking-context clipping like
    // mix-blend-mode, which otherwise drops Repeater copies that live at negative x/y).
    bool positionSet = false;
    // Absolute-positioned layers need explicit size when they have contents that use inset:0,
    // or when they are flex containers that need a reference frame for child layout.
    // When contents contain a Repeater, compute the union bounds of all repeated copies
    // instead of using layoutBounds(), which only covers the original (un-repeated) geometry.
    const Repeater* repeater = nullptr;
    for (auto* e : layer->contents) {
      if (e->nodeType() == NodeType::Repeater) {
        repeater = static_cast<const Repeater*>(e);
        break;
      }
    }
    // Repeater-copy origin offset: when union bounds extend into negative quadrants we shift
    // the layer div by (uL, uT) so the layer origin sits at (-uL, -uT) inside the div; each
    // Repeater copy then needs a compensating `translate(-uL, -uT)` prepended so its content
    // still paints at the layer origin in world space. See `_ctx->repeaterOriginOffset`.
    float repeaterOffsetX = 0;
    float repeaterOffsetY = 0;
    if (repeater && repeater->copies > 0) {
      // Collect bounds of geometry elements before the Repeater.
      float geoL = BBOX_SENTINEL_LARGE, geoT = BBOX_SENTINEL_LARGE, geoR = -BBOX_SENTINEL_LARGE,
            geoB = -BBOX_SENTINEL_LARGE;
      bool hasGeo = false;
      for (auto* e : layer->contents) {
        if (e == repeater) {
          break;
        }
        auto* node = LayoutNode::AsLayoutNode(e);
        if (!node) {
          continue;
        }
        auto nb = node->layoutBounds();
        if (nb.isEmpty()) {
          continue;
        }
        geoL = std::min(geoL, nb.x);
        geoT = std::min(geoT, nb.y);
        geoR = std::max(geoR, nb.x + nb.width);
        geoB = std::max(geoB, nb.y + nb.height);
        hasGeo = true;
      }
      if (hasGeo) {
        // Transform this rect through every Repeater copy matrix and compute union bounds.
        float uL = BBOX_SENTINEL_LARGE, uT = BBOX_SENTINEL_LARGE, uR = -BBOX_SENTINEL_LARGE,
              uB = -BBOX_SENTINEL_LARGE;
        int n = std::isfinite(repeater->copies) ? static_cast<int>(std::ceil(repeater->copies)) : 0;
        for (int i = 0; i < n; i++) {
          float prog = static_cast<float>(i) + repeater->offset;
          Matrix m = {};
          if (repeater->anchor.x != 0 || repeater->anchor.y != 0) {
            m = Matrix::Translate(-repeater->anchor.x, -repeater->anchor.y);
          }
          float sx = std::pow(repeater->scale.x, prog);
          float sy = std::pow(repeater->scale.y, prog);
          if (sx != 1.0f || sy != 1.0f) {
            m = Matrix::Scale(sx, sy) * m;
          }
          float rot = repeater->rotation * prog;
          if (rot != 0) {
            m = Matrix::Rotate(rot) * m;
          }
          float px = repeater->position.x * prog;
          float py = repeater->position.y * prog;
          if (px != 0 || py != 0) {
            m = Matrix::Translate(px, py) * m;
          }
          if (repeater->anchor.x != 0 || repeater->anchor.y != 0) {
            m = Matrix::Translate(repeater->anchor.x, repeater->anchor.y) * m;
          }
          // Map the 4 corners of the geometry rect.
          Point corners[4] = {{geoL, geoT}, {geoR, geoT}, {geoR, geoB}, {geoL, geoB}};
          for (auto& c : corners) {
            auto p = m.mapPoint(c);
            uL = std::min(uL, p.x);
            uT = std::min(uT, p.y);
            uR = std::max(uR, p.x);
            uB = std::max(uB, p.y);
          }
        }
        float uw = uR - uL;
        float uh = uB - uT;
        // Shift the layer div so its border-box covers all Repeater copies, including those
        // that sit in negative quadrants relative to the layer origin. Without this, the
        // stacking context created by mix-blend-mode (seen in showcase_mandala's Middle/Outer
        // Ring) clips copies whose bounds fall outside the border-box, producing the visible
        // "half the petals disappear" artefact.
        if (uL < 0 || uT < 0) {
          repeaterOffsetX = uL;
          repeaterOffsetY = uT;
        }
        EmitLeftTopCss(style, positionSet, renderPos.x + repeaterOffsetX,
                       renderPos.y + repeaterOffsetY);
        if (uw > 0) {
          style += ";width:" + CssFloatToString(uw) + "px";
        }
        if (uh > 0) {
          style += ";height:" + CssFloatToString(uh) + "px";
        }
        style += ";overflow:visible";
      }
    }
    if (!positionSet) {
      if (!FloatNearlyZero(renderPos.x) || !FloatNearlyZero(renderPos.y)) {
        EmitLeftTopCss(style, positionSet, renderPos.x, renderPos.y);
      } else if (!transform.empty()) {
        EmitLeftTopCss(style, positionSet, 0, 0);
      }
    }
    if (!transform.empty()) {
      style += ";transform:" + transform;
      style += ";transform-origin:0 0";
    }
    // Stash the Repeater origin offset so writeRepeater can prepend a compensating translate
    // to each copy's transform; the matrix stays in layer-local coordinates as before.
    _ctx->repeaterOriginOffsetX = repeaterOffsetX;
    _ctx->repeaterOriginOffsetY = repeaterOffsetY;
    // Child layers (layer->children) are absolutely positioned inside this div and use their
    // own renderPos for CSS left/top. When this div was shifted up/left by the union-bounds
    // expansion, child layers need the inverse offset added to their renderPos so they remain
    // at the correct document position (e.g. game_hud ReticleComplex: div shifts up by 228px
    // but the circle/triangle children must still paint at the layer origin, not 228px higher).
    _ctx->childLayerOffsetX = -repeaterOffsetX;
    _ctx->childLayerOffsetY = -repeaterOffsetY;
    _ctx->savedChildLayerOffsetX = _ctx->childLayerOffsetX;
    _ctx->savedChildLayerOffsetY = _ctx->childLayerOffsetY;
    // The legacy branch below handled non-Repeater layers and still runs when `repeater` is
    // null. When a Repeater was present and sized the div above, skip this fallback.
    if (!repeater && (isFlexContainer || !layer->contents.empty() ||
                      layer->composition != nullptr || !layer->children.empty())) {
      auto bounds = layer->layoutBounds();
      float outW = bounds.width;
      float outH = bounds.height;
      // When a non-flex Layer has no authored width/height, `layoutBounds()` comes from
      // content geometry without stroke expansion (e.g. Path::onMeasure). Meanwhile child
      // `<svg>` elements emitted by `renderSVG` expand their box by `stroke->width`, which can
      // make the child SVG wider/taller than the parent div and mislead downstream Flex
      // inference on round-trip import. Expand un-authored axes to cover the stroke-padded
      // extent of contents.
      // Only the animated export needs this: it coalesces the child draws into one <svg>, whose
      // padded box can exceed the Layer box. A static export keeps one <svg> per draw and must stay
      // byte-identical to the behaviour before animation support was added.
      if (!_ctx->animation.elementIds.empty() && layer->layout == LayoutMode::None &&
          !layer->contents.empty() && (std::isnan(layer->width) || std::isnan(layer->height))) {
        float maxRight = outW;
        float maxBottom = outH;
        ExpandStrokePaddedExtent(layer->contents, Matrix::Identity(), maxRight, maxBottom);
        if (std::isnan(layer->width)) {
          outW = maxRight;
        }
        if (std::isnan(layer->height)) {
          outH = maxBottom;
        }
      }
      if (outW > 0) {
        style += ";width:" + CssFloatToString(outW) + "px";
      }
      if (outH > 0) {
        style += ";height:" + CssFloatToString(outH) + "px";
      }
    }
  }

  std::string scrollRectContentStyle;
  // Flex container properties
  if (isFlexContainer) {
    if (needScrollRectWrapper) {
      emitFlexContainerStyle(scrollRectContentStyle, layer, isFlexItem);
      auto bounds = layer->layoutBounds();
      if (bounds.width > 0 && scrollRectContentStyle.find("width:") == std::string::npos) {
        scrollRectContentStyle += ";width:" + CssFloatToString(bounds.width) + "px";
      }
      if (bounds.height > 0 && scrollRectContentStyle.find("height:") == std::string::npos) {
        scrollRectContentStyle += ";height:" + CssFloatToString(bounds.height) + "px";
      }
    } else {
      emitFlexContainerStyle(style, layer, isFlexItem);
    }
  }

  if (layer->preserve3D) {
    style += ";transform-style:preserve-3d";
  }

  bool groupOp = layer->groupOpacity;
  float layerAlpha = layer->alpha;
  if (distributeAlpha) {
    layerAlpha *= parentAlpha;
  }
  // Tentatively set up distribution; box-shadow fallback may override further below because
  // CSS `opacity < 1` creates a stacking context that breaks the sibling `backdrop-filter`
  // sampling path, which defeats the whole point of using box-shadow in the first place.
  bool childDistribute = !groupOp && layerAlpha < 1.0f;
  bool suppressGroupOpacity = false;  // set by the box-shadow fallback path below

  emitBlendAndIsolation(style, layer);

  if (!layer->antiAlias) {
    style += ";shape-rendering:crispEdges;image-rendering:pixelated";
  }

  std::string filterValues;

  // Detect BlurFilter.tileMode=Mirror: we switch to a 3x3 mirror-tile DOM emission path below
  // so the layer's own `filter:` property should NOT carry the blur (it's applied on the inner
  // grid wrapper instead), and the outer div gains `overflow:hidden` to clip the mirrored tiles
  // back to the source layer's size. The tile geometry uses the layer's own size, falling back
  // to its laid-out bounds when width/height are NaN.
  bool useMirrorTile = NeedsMirrorTiling(layer);
  float mirrorTileWidth = 0;
  float mirrorTileHeight = 0;
  if (useMirrorTile) {
    auto bounds = layer->layoutBounds();
    mirrorTileWidth = !std::isnan(layer->width) ? layer->width : bounds.width;
    mirrorTileHeight = !std::isnan(layer->height) ? layer->height : bounds.height;
    if (mirrorTileWidth <= 0 || mirrorTileHeight <= 0) {
      // Fall back to decal (current behaviour) when size is indeterminate: the grid wrapper
      // needs a concrete W/H to position the 9 tiles.
      useMirrorTile = false;
    }
  }

  if (!layer->filters.empty() && !useMirrorTile) {
    std::string filterCSS = writeFilterDefs(layer->filters);
    if (!filterCSS.empty()) {
      filterValues += filterCSS;
    }
    // The frame rewrites `filter` every stop with CSS functions, which only cover blur and
    // drop-shadow. Whatever else the chain holds (a blend, an inner shadow, a colour matrix) gets its
    // own def so the frame can append it as `url(#id)` instead of dropping it - a multiply blend was
    // lost that way. Emitted unconditionally: the animation pass resolves after the body is
    // written, so "is anything animated?" is not answerable here; a static document simply carries an
    // unreferenced def.
    std::vector<LayerFilter*> residual = {};
    if (_ctx->animationsActive) {
      for (auto* f : layer->filters) {
        if (f == nullptr) {
          continue;
        }
        if (!IsCssAnimatableFilter(f)) {
          residual.push_back(f);
        }
      }
    }
    if (!residual.empty() && residual.size() != layer->filters.size()) {
      std::string id = writeFilterDefs(residual);
      if (!id.empty()) {
        _ctx->animation.residualFilterIds[layer] = id;
      }
    }
  }

  std::vector<std::pair<NodeType, const LayerStyle*>> belowStyles = {};
  std::vector<std::pair<NodeType, const LayerStyle*>> aboveStyles = {};

  // Chromium evaluates `backdrop-filter` against the nearest enclosing stacking context that
  // does NOT itself have a `filter`. When a layer has BOTH BackgroundBlurStyle (which renders
  // via child `backdrop-filter` divs) and DropShadowStyle (which usually renders via the
  // parent's `filter: drop-shadow`), the drop-shadow creates an isolated stacking context and
  // the child backdrop-filter samples the empty group surface instead of the page below.
  // Visual symptom: glass cards fail to blur whatever is behind them.
  //
  // Swap drop-shadow for `box-shadow` in that specific combination. `box-shadow` paints into
  // the same stacking context as the element's siblings, so the child backdrop-filter still
  // sees the pre-layer backdrop. `box-shadow` only reproduces the right outline when the
  // layer's visible contour IS the element's rounded border-box, which we detect via
  // LayerBoxShadowBorderRadius.
  bool hasBackdropBlurFill = false;
  for (auto* ls : layer->styles) {
    if (ls->nodeType() == NodeType::BackgroundBlurStyle && ls->blendMode == BlendMode::Normal) {
      auto blur = static_cast<const BackgroundBlurStyle*>(ls);
      if ((blur->blurX + blur->blurY) * 0.5f > 0) {
        hasBackdropBlurFill = true;
        break;
      }
    }
  }
  std::string boxShadowValue;  // non-empty when the drop-shadow branch is redirected here
  std::string
      boxShadowBorderRadius;  // border-radius to apply on the layer div when using box-shadow
  // DropShadowStyle emissions that avoid the `filter:url(...)` path. Each entry is the full
  // `style=""` value for a sibling <div> placed below the layer's children in z-order. Using a
  // sibling div (instead of the layer's own `filter`) keeps the shadow source confined to the
  // layer's primary fill shape — critical for parity with tgfx when the layer has descendants
  // that paint their own filters (otherwise those descendants leak into the shadow's alpha
  // source and darken/widen the shadow beyond the layer silhouette).
  // (id, style): the id is non-empty only for a DropShadowStyle whose channels animate, so an
  // untouched shadow keeps byte-identical output.
  std::vector<std::pair<std::string, std::string>> pendingSiblingShadows;
  std::vector<const DropShadowStyle*> pendingFilterDropShadows;
  bool hasNestedDomContent = !layer->children.empty() || layer->composition != nullptr;
  auto appendBoxShadow = [&boxShadowValue](const DropShadowStyle* ds) {
    if (!boxShadowValue.empty()) {
      boxShadowValue += ", ";
    }
    boxShadowValue += CssFloatToString(ds->offsetX) + "px " + CssFloatToString(ds->offsetY) +
                      "px " + CssFloatToString(ds->blurX) + "px " + ColorToRGBA(ds->color);
  };

  for (auto* ls : layer->styles) {
    bool hasBlendMode = ls->blendMode != BlendMode::Normal;

    if (ls->nodeType() == NodeType::DropShadowStyle) {
      auto ds = static_cast<const DropShadowStyle*>(ls);
      if (ds->spread != 0) {
        std::cerr
            << "HTMLExporter: DropShadowStyle spread is not supported and was ignored on layer '"
            << layer->id << "'.\n";
      }
      if (hasBlendMode) {
        if (!pendingFilterDropShadows.empty()) {
          std::string filterRef = emitDropShadowFilterDef(pendingFilterDropShadows);
          if (!filterValues.empty()) filterValues += ' ';
          filterValues += filterRef;
          pendingFilterDropShadows.clear();
        }
        belowStyles.push_back({NodeType::DropShadowStyle, ls});
      } else if (ds->blurX == ds->blurY && ds->showBehindLayer && hasBackdropBlurFill &&
                 boxShadowValue.empty()) {
        std::string radius = LayerBoxShadowBorderRadius(layer);
        if (!radius.empty()) {
          if (!pendingFilterDropShadows.empty()) {
            std::string filterRef = emitDropShadowFilterDef(pendingFilterDropShadows);
            if (!filterValues.empty()) filterValues += ' ';
            filterValues += filterRef;
            pendingFilterDropShadows.clear();
          }
          // box-shadow fallback: preserves the sibling backdrop-filter sampling path. Also
          // propagate group opacity down to children, because `opacity < 1` on the layer div
          // would re-introduce the stacking context we just eliminated.
          appendBoxShadow(ds);
          boxShadowBorderRadius = radius;
          suppressGroupOpacity = true;
          continue;
        }
        // Fall through to the SVG filter path below; CSS `filter: drop-shadow()` is avoided
        // because it reads source alpha as-is, so semi-transparent fills produce proportionally
        // weaker shadows while PAGX's shadow shape comes from a saturated opaque silhouette.
      }
      if (!hasBlendMode && !ds->showBehindLayer && ds->blurX == ds->blurY && hasNestedDomContent) {
        std::string radius = LayerBoxShadowBorderRadius(layer);
        if (!radius.empty() && FindLayerShadowShape(layer).valid) {
          if (!pendingFilterDropShadows.empty()) {
            std::string filterRef = emitDropShadowFilterDef(pendingFilterDropShadows);
            if (!filterValues.empty()) filterValues += ' ';
            filterValues += filterRef;
            pendingFilterDropShadows.clear();
          }
          appendBoxShadow(ds);
          if (boxShadowBorderRadius.empty()) {
            boxShadowBorderRadius = radius;
          }
          continue;
        }
      }
      // Sibling-div shadow path: emit one <div> that reproduces the layer's primary fill shape
      // (Rectangle/Ellipse), tinted with the shadow color and CSS-blurred. Avoids the
      // filter-cascade darkening that a `filter:url(...)` on the layer div suffers when the
      // layer has children painting their own filters. For showBehindLayer=false, a simple
      // full-cover Rectangle/Ellipse can use CSS box-shadow on the layer box; non-box shapes
      // still fall through to the SVG filter path.
      if (!hasBlendMode && ds->showBehindLayer) {
        ShadowShape shape = FindLayerShadowShape(layer);
        if (shape.valid) {
          if (!pendingFilterDropShadows.empty()) {
            std::string filterRef = emitDropShadowFilterDef(pendingFilterDropShadows);
            if (!filterValues.empty()) filterValues += ' ';
            filterValues += filterRef;
            pendingFilterDropShadows.clear();
          }
          std::string style =
              "position:absolute;left:" + CssFloatToString(shape.left + ds->offsetX) +
              "px;top:" + CssFloatToString(shape.top + ds->offsetY) +
              "px;width:" + CssFloatToString(shape.width) +
              "px;height:" + CssFloatToString(shape.height) +
              "px;background-color:" + ColorToRGBA(ds->color);
          if (!shape.radius.empty()) {
            style += ";border-radius:" + shape.radius;
          }
          // CSS filter:blur is Gaussian with the given radius; matches feGaussianBlur
          // stdDeviation numerically when the values are equal.
          float blurAvg = (ds->blurX + ds->blurY) * 0.5f;
          if (blurAvg > 0) {
            style += ";filter:blur(" + CssFloatToString(blurAvg) + "px)";
          }
          std::string shadowId = {};
          auto idIt = _ctx->animation.shadowStyleIds.find(ds);
          if (idIt != _ctx->animation.shadowStyleIds.end()) {
            shadowId = idIt->second;
            // The frame recomputes the box from these values plus the channel values.
            HTMLWriterContext::AnimationState::ShadowBox box = {};
            box.left = shape.left;
            box.top = shape.top;
            box.width = shape.width;
            box.height = shape.height;
            if (!shape.radius.empty()) {
              box.hasRadius = true;
              if (shape.radius.back() == '%') {
                box.radiusPercent = true;
              } else {
                box.radius = std::strtof(shape.radius.c_str(), nullptr);
              }
            }
            _ctx->animation.shadowBoxes[ds] = box;
          }
          pendingSiblingShadows.emplace_back(shadowId, style);
          continue;
        }
      }
      pendingFilterDropShadows.push_back(ds);
    } else if (ls->nodeType() == NodeType::InnerShadowStyle) {
      if (!pendingFilterDropShadows.empty()) {
        std::string filterRef = emitDropShadowFilterDef(pendingFilterDropShadows);
        if (!filterValues.empty()) filterValues += ' ';
        filterValues += filterRef;
        pendingFilterDropShadows.clear();
      }
      auto is = static_cast<const InnerShadowStyle*>(ls);
      if (is->spread != 0) {
        std::cerr
            << "HTMLExporter: InnerShadowStyle spread is not supported and was ignored on layer '"
            << layer->id << "'.\n";
      }
      if (hasBlendMode) {
        aboveStyles.push_back({NodeType::InnerShadowStyle, ls});
      } else {
        std::string filterRef = emitInnerShadowFilterDef(is);
        if (!filterValues.empty()) filterValues += ' ';
        filterValues += filterRef;
      }
    } else if (ls->nodeType() == NodeType::BackgroundBlurStyle) {
      if (!pendingFilterDropShadows.empty()) {
        std::string filterRef = emitDropShadowFilterDef(pendingFilterDropShadows);
        if (!filterValues.empty()) filterValues += ' ';
        filterValues += filterRef;
        pendingFilterDropShadows.clear();
      }
      if (hasBlendMode) {
        belowStyles.push_back({NodeType::BackgroundBlurStyle, ls});
      }
    } else if (ls->nodeType() == NodeType::GlassStyle) {
      // GlassStyle (frost / refraction / chromatic dispersion / edge lighting) is a GPU-shader
      // backdrop effect that CSS cannot reproduce faithfully — a bare `backdrop-filter: blur()`
      // would only capture the frost component and misrepresent the rest. Intentionally skipped
      // so the layer's base content still renders and no wrong approximation is emitted.
    }
  }
  if (!pendingFilterDropShadows.empty()) {
    std::string filterRef = emitDropShadowFilterDef(pendingFilterDropShadows);
    if (!filterValues.empty()) filterValues += ' ';
    filterValues += filterRef;
  }

  if (!filterValues.empty()) {
    style += ";filter:" + filterValues;
  }
  // Note: for useMirrorTile we intentionally do NOT add `overflow:hidden` on this outer layer
  // div. The clip is instead applied on an inner wrapper whose bounds are expanded outward by
  // `2 * blur-radius` on each side, so the mirror blur halo can extend beyond the layer's
  // original rect (matching tgfx's BlurFilter output bounds = layer rect outset by 2*sigma),
  // while the flex/layout-relevant outer div keeps its original W x H.
  if (!boxShadowValue.empty()) {
    style += ";border-radius:" + boxShadowBorderRadius;
    style += ";box-shadow:" + boxShadowValue;
  }
  // Now that we know whether the box-shadow fallback fired, apply group opacity. Under the
  // fallback path we switch to child alpha distribution so the layer div itself stays opaque,
  // preserving backdrop-filter semantics.
  if (groupOp && layerAlpha < 1.0f) {
    if (suppressGroupOpacity) {
      childDistribute = true;
    } else {
      style += ";opacity:" + CssFloatToString(layerAlpha);
    }
  }

  if (layer->mask != nullptr) {
    if (layer->maskType == MaskType::Contour) {
      // Prefer `overflow:hidden` over `clip-path` whenever a BackgroundBlurStyle lives below this
      // layer: `clip-path` would make the layer a Backdrop Root and starve that blur's backdrop.
      // When the mask box is smaller or larger than the layer's border box, the div's width/height
      // are overridden with the mask box so overflow clips exactly where the mask did (later
      // inline properties win over the width/height emitted further up).
      ContourMaskBox maskBox;
      if (SubtreeHasBackgroundBlur(layer, 0)) {
        maskBox = ContourMaskBorderRadius(layer);
      }
      if (maskBox.radius.empty()) {
        auto clipId = writeClipDef(layer->mask);
        style += ";clip-path:url(#" + clipId + ")";
      } else {
        style += ";overflow:hidden";
        // The mask radius deliberately overrides the border-radius written by the box-shadow
        // fallback above: overflow:hidden has to clip along the mask outline, so when the mask
        // and the layer's own fill shape disagree the shadow traces the mask corners instead.
        // The width/height override below applies to the same element for the same reason,
        // which also moves the box-shadow and the belowStyles `inset:0` sibling div. clip-path
        // is not an alternative here: it makes the layer a Backdrop Root and starves the
        // backdrop-filter this branch exists to preserve.
        if (maskBox.radius != "0") {
          style += ";border-radius:" + maskBox.radius;
        }
        auto layerBounds = layer->layoutBounds();
        if (std::fabs(maskBox.width - layerBounds.width) > 0.5f ||
            std::fabs(maskBox.height - layerBounds.height) > 0.5f) {
          style += ";width:" + CssFloatToString(maskBox.width) + "px";
          style += ";height:" + CssFloatToString(maskBox.height) + "px";
        }
      }
    } else if (_ctx->animation.animatedMaskHosts.count(layer) > 0) {
      // A coverage mask with animated geometry cannot become a clip polygon without losing its
      // paint. Emit it as an inline <mask> so its content stays a live SVG subtree the keyframes
      // can animate, which keeps the soft edge and the file small.
      auto maskId = writeAnimatedMaskDef(layer->mask, layer->maskType);
      _ctx->animation.svgMaskIds[layer] = maskId;
      std::string maskImage = "url(#" + maskId + ")";
      style += ";-webkit-mask-image:" + maskImage + ";mask-image:" + maskImage;
      style += ";-webkit-mask-repeat:no-repeat;mask-repeat:no-repeat";
      // Mask coordinates are the masked element's own space, so pin the image to 1:1.
      std::string maskSize =
          CssFloatToString(_ctx->docWidth) + "px " + CssFloatToString(_ctx->docHeight) + "px";
      style += ";-webkit-mask-size:" + maskSize + ";mask-size:" + maskSize;
    } else {
      style += writeMaskCSS(layer->mask, layer->maskType);
    }
  }

  // Font hoist: when all direct-child Text nodes share the same font signature, append the
  // shared font CSS to the Layer's style so child spans can inherit it. Skip when the Layer
  // style already contains font-* properties (defensive guard against future extensions).
  FontSignature fontSig = {};
  bool fontHoisted = false;
  if (style.find("font-") == std::string::npos) {
    fontSig = CollectUniformSignature(layer->contents);
    if (!fontSig.fontFamily.empty() || fontSig.renderFontSize > 0) {
      std::string fontCss = FontSignatureToCss(fontSig);
      if (!fontCss.empty()) {
        style += ';';
        style += fontCss;
        fontHoisted = true;
      }
    }
  }

  if (!layer->visible) {
    // Keep the contents of an initially hidden animated Layer so a later visible key can reveal it.
    if (!style.empty()) {
      style += ';';
    }
    style += "visibility:hidden";
  }
  out.openTag("div");
  // A Composition may be mounted more than once: each animated child Layer needs its own DOM id
  // and timing even though all instances share the same source Layer node.
  auto animatedId = _ctx->animation.scope != 0 ? _ctx->claimAnimatedDomId({layer}) : std::string{};
  if (!animatedId.empty()) {
    out.addAttr("id", animatedId);
    // Whatever this tag's style says about its positioning is the fact the residual wrapper needs;
    // record it here rather than letting the animation pass read it back out of the markup.
    auto& facts = _ctx->animation.tagFacts[animatedId];
    facts.tagName = "div";
    facts.inlineAbsolute = style.find("position:absolute") != std::string::npos;
    // Where the residual group sits in the authored chain, so the frame can keep that order.
    bool sawAnimated = false;
    bool residualBeforeAnimated = false;
    for (auto* filter : layer->filters) {
      if (filter == nullptr) {
        continue;
      }
      if (IsCssAnimatableFilter(filter)) {
        sawAnimated = true;
      } else if (!sawAnimated) {
        residualBeforeAnimated = true;
      } else {
        // A residual stage after an animatable one: if another one came before, the group is split.
        facts.residualChainSplit = residualBeforeAnimated;
      }
    }
    facts.residualPrecedesAnimated = residualBeforeAnimated;
    facts.hasPadding = style.find("padding") != std::string::npos;
    facts.isLayoutContainer = isFlexContainer;
  } else {
    // A plain document layer keeps its authored id: it is still a host the residual wrapper may need,
    // so it gets the same record. Registration must not depend on the id having been claimed.
    std::string tagId = animatedId;
    if (tagId.empty() && !layer->id.empty()) {
      out.addAttr("id", layer->id);
      tagId = layer->id;
    }
    if (!tagId.empty()) {
      auto& facts = _ctx->animation.tagFacts[tagId];
      facts.tagName = "div";
      facts.inlineAbsolute = style.find("position:absolute") != std::string::npos;
      bool sawAnimated = false;
      bool residualBeforeAnimated = false;
      for (auto* filter : layer->filters) {
        if (filter == nullptr) {
          continue;
        }
        if (IsCssAnimatableFilter(filter)) {
          sawAnimated = true;
        } else if (!sawAnimated) {
          residualBeforeAnimated = true;
        } else {
          facts.residualChainSplit = residualBeforeAnimated;
        }
      }
      facts.residualPrecedesAnimated = residualBeforeAnimated;
      facts.hasPadding = style.find("padding") != std::string::npos;
      facts.isLayoutContainer = isFlexContainer;
    }
  }
  if (!layer->name.empty()) {
    out.addAttr("data-name", layer->name);
  }
  for (auto& [key, value] : layer->customData) {
    // IsValidCustomDataKey() is enforced at import time, but programmatic PAGXDocument
    // construction can bypass that check. Re-validate here so a crafted key cannot inject
    // attribute boundary characters (", >, space) into the emitted HTML tag.
    if (!IsValidCustomDataKey(key)) {
      continue;
    }
    out.addAttr(("data-" + key).c_str(), value);
  }
  out.addAttr("style", style);

  bool hasContent = !layer->contents.empty() || !layer->children.empty();
  if (layer->composition) {
    hasContent = true;
  }
  if (!hasContent) {
    out.closeTagSelfClosing();
    return;
  }

  out.closeTagStart();

  // Emit sibling-div DropShadow shadows first so they sit beneath both belowStyles-driven
  // elements and the layer's own contents/children in painter's order.
  for (const auto& shadowStyle : pendingSiblingShadows) {
    out.openTag("div");
    if (!shadowStyle.first.empty()) {
      out.addAttr("id", shadowStyle.first);
    }
    out.addAttr("style", shadowStyle.second);
    out.closeTagSelfClosing();
  }

  for (auto& [styleType, ls] : belowStyles) {
    auto blendStr = BlendModeToMixBlendMode(ls->blendMode);
    if (styleType == NodeType::DropShadowStyle) {
      auto ds = static_cast<const DropShadowStyle*>(ls);
      std::string shadowStyle = "position:absolute;inset:0";
      if (blendStr) {
        shadowStyle += ";mix-blend-mode:";
        shadowStyle += blendStr;
      }
      bool isUniformBlur = FloatNearlyZero(ds->blurX - ds->blurY);
      if (isUniformBlur && ds->showBehindLayer) {
        shadowStyle += ";filter:drop-shadow(" + CssFloatToString(ds->offsetX) + "px " +
                       CssFloatToString(ds->offsetY) + "px " + CssFloatToString(ds->blurX) + "px " +
                       ColorToRGBA(ds->color) + ")";
        out.openTag("div");
        out.addAttr("style", shadowStyle);
        out.closeTagSelfClosing();
      } else {
        std::string filterId = _ctx->nextId("dsblend");
        _defs->openTag("filter");
        _defs->addAttr("id", filterId);
        _defs->addAttr("x", "-50%");
        _defs->addAttr("y", "-50%");
        _defs->addAttr("width", "200%");
        _defs->addAttr("height", "200%");
        _defs->closeTagStart();
        _defs->openTag("feGaussianBlur");
        _defs->addAttr("in", "SourceGraphic");
        _defs->addAttr("stdDeviation",
                       CssFloatToString(ds->blurX) + " " + CssFloatToString(ds->blurY));
        _defs->addAttr("result", "blur");
        _defs->closeTagSelfClosing();
        _defs->openTag("feOffset");
        _defs->addAttr("in", "blur");
        _defs->addAttr("dx", CssFloatToString(ds->offsetX));
        _defs->addAttr("dy", CssFloatToString(ds->offsetY));
        _defs->addAttr("result", "offsetBlur");
        _defs->closeTagSelfClosing();
        _defs->openTag("feFlood");
        _defs->addAttr("flood-color", ColorToSVGHex(ds->color));
        if (ds->color.alpha < 1.0f) {
          _defs->addAttr("flood-opacity", CssFloatToString(ds->color.alpha));
        }
        _defs->addAttr("result", "color");
        _defs->closeTagSelfClosing();
        _defs->openTag("feComposite");
        _defs->addAttr("in", "color");
        _defs->addAttr("in2", "offsetBlur");
        _defs->addAttr("operator", "in");
        _defs->addAttr("result", "shadow");
        _defs->closeTagSelfClosing();
        if (!ds->showBehindLayer) {
          _defs->openTag("feComposite");
          _defs->addAttr("in", "shadow");
          _defs->addAttr("in2", "SourceGraphic");
          _defs->addAttr("operator", "out");
          _defs->addAttr("result", "shadow");
          _defs->closeTagSelfClosing();
        }
        _defs->closeTag();  // </filter>
        shadowStyle += ";filter:url(#" + filterId + ")";
        out.openTag("div");
        out.addAttr("style", shadowStyle);
        out.closeTagSelfClosing();
      }
    } else if (styleType == NodeType::BackgroundBlurStyle) {
      auto blur = static_cast<const BackgroundBlurStyle*>(ls);
      float avg = (blur->blurX + blur->blurY) / 2.0f;
      if (avg > 0) {
        std::string blurStyle = "position:absolute;inset:0;backdrop-filter:blur(" +
                                CssFloatToString(avg) + "px);-webkit-backdrop-filter:blur(" +
                                CssFloatToString(avg) + "px)";
        blurStyle += ClipPathFromContents(layer);
        if (blendStr) {
          blurStyle += ";mix-blend-mode:";
          blurStyle += blendStr;
        }
        out.openTag("div");
        out.addAttr("style", blurStyle);
        out.closeTagSelfClosing();
      }
    }
  }

  for (auto* ls : layer->styles) {
    if (ls->nodeType() == NodeType::BackgroundBlurStyle && ls->blendMode == BlendMode::Normal) {
      auto blur = static_cast<const BackgroundBlurStyle*>(ls);
      float avg = (blur->blurX + blur->blurY) / 2.0f;
      if (avg > 0) {
        std::string blurStyle = "position:absolute;inset:0;backdrop-filter:blur(" +
                                CssFloatToString(avg) + "px);-webkit-backdrop-filter:blur(" +
                                CssFloatToString(avg) + "px)" + ClipPathFromContents(layer);
        // The box-shadow fallback pushes group opacity down to siblings. The backdrop-filter
        // div is its own sibling, so it also needs the distributed alpha; otherwise the blurred
        // backdrop renders at full strength while the glass/inner content appear dimmed.
        if (suppressGroupOpacity && layerAlpha < 1.0f) {
          blurStyle += ";opacity:" + CssFloatToString(layerAlpha);
        }
        out.openTag("div");
        out.addAttr("style", blurStyle);
        out.closeTagSelfClosing();
      }
    }
  }

  if (needScrollRectWrapper) {
    auto& sr = layer->scrollRect;
    out.openTag("div");
    out.addAttr("style", "position:absolute;left:0px;top:0px;width:" + CssFloatToString(sr.width) +
                             "px;height:" + CssFloatToString(sr.height) + "px;overflow:hidden");
    out.closeTagStart();
    out.openTag("div");
    std::string contentStyle = "position:relative;left:" + CssFloatToString(-sr.x) +
                               "px;top:" + CssFloatToString(-sr.y) + "px";
    contentStyle += scrollRectContentStyle;
    out.addAttr("style", contentStyle);
    out.closeTagStart();
  }

  float contentAlpha = childDistribute ? layerAlpha : 1.0f;
  if (fadeScope.active) {
    // The paints read this layer's animated alpha from its own variable, which carries the absolute
    // value, so they must not multiply the authored one on top of it.
    contentAlpha = distributeAlpha ? parentAlpha : 1.0f;
  }

  // Set font hoist context so writeText can skip inherited font properties.
  auto savedFontHoistSig = _ctx->fontHoistSignature;
  if (fontHoisted) {
    _ctx->fontHoistSignature = fontSig;
  } else {
    _ctx->fontHoistSignature = {};
  }

  if (useMirrorTile) {
    // Simulate BlurFilter.tileMode=Mirror with a 3-layer DOM:
    //   <clip>      position:absolute, left:-margin, top:-margin, size=(W+2m) x (H+2m),
    //               overflow:hidden — the visible blur-halo window (matches tgfx's
    //               filterBounds = rect.makeOutset(2*sigma, 2*sigma)).
    //   <grid>        position:absolute, size=(W+2m) x (H+2m), filter:blur(radius) —
    //                 receives the 9 mirrored tiles; the blur convolves across tile seams.
    //     <tile[0..8]> 9 copies of the layer's inner content, flipped via scale(±1,±1) and
    //                  translated into a 3x3 arrangement. Center tile sits at (margin, margin),
    //                  so after the overflow:hidden clip the visible rect is exactly the
    //                  layer's original W x H plus a `margin`-wide halo on every side.
    auto* bf = static_cast<const BlurFilter*>(layer->filters[0]);
    float blurRadius =
        bf->blurX;  // NeedsMirrorTiling only matches uniform blur (filters.size()==1)
    // Match tgfx's GaussianBlurImageFilter::onFilterBounds which outsets by 2*sigma. Using the
    // same margin keeps HTML's visible halo bbox consistent with PAGX native rendering.
    float margin = 2.0f * blurRadius;
    float clipW = mirrorTileWidth + 2.0f * margin;
    float clipH = mirrorTileHeight + 2.0f * margin;

    out.openTag("div");
    std::string clipStyle = "position:absolute;left:" + CssFloatToString(-margin) +
                            "px;top:" + CssFloatToString(-margin) +
                            "px;width:" + CssFloatToString(clipW) +
                            "px;height:" + CssFloatToString(clipH) + "px;overflow:hidden";
    out.addAttr("style", clipStyle);
    out.closeTagStart();

    out.openTag("div");
    std::string gridStyle = "position:absolute;left:0;top:0;width:" + CssFloatToString(clipW) +
                            "px;height:" + CssFloatToString(clipH) + "px;filter:blur(" +
                            CssFloatToString(blurRadius) + "px)";
    out.addAttr("style", gridStyle);
    out.closeTagStart();

    // Tile positions and mirror transforms. Tile wrappers are anchored at (0,0) with size
    // W x H; `transform: translate(tx, ty) scale(sx, sy)` places them in a 3x3 grid whose
    // center tile lands at (margin, margin) inside the clip+grid wrapper. Because CSS applies
    // scale with the default origin (box center), scale(-1,1) flips pixels around the tile's
    // vertical midline without changing its bounding box, and `translate(-W + margin, margin)
    // scale(-1, 1)` places the flipped tile so its right edge (now source x=0) is adjacent to
    // the center tile's left edge (source x=0) — the mirror-repeat seam.
    struct Tile {
      float tx, ty, sx, sy;
    };
    const float W = mirrorTileWidth;
    const float H = mirrorTileHeight;
    const Tile tiles[9] = {
        {-W + margin, -H + margin, -1.0f, -1.0f},  // TL
        {margin, -H + margin, 1.0f, -1.0f},        // T
        {W + margin, -H + margin, -1.0f, -1.0f},   // TR
        {-W + margin, margin, -1.0f, 1.0f},        // L
        {margin, margin, 1.0f, 1.0f},              // C
        {W + margin, margin, -1.0f, 1.0f},         // R
        {-W + margin, H + margin, -1.0f, -1.0f},   // BL
        {margin, H + margin, 1.0f, -1.0f},         // B
        {W + margin, H + margin, -1.0f, -1.0f},    // BR
    };
    for (const auto& t : tiles) {
      out.openTag("div");
      std::string ts = "position:absolute;left:0;top:0;width:" + CssFloatToString(W) +
                       "px;height:" + CssFloatToString(H) + "px";
      if (t.tx != 0 || t.ty != 0 || t.sx != 1.0f || t.sy != 1.0f) {
        ts += ";transform:translate(" + CssFloatToString(t.tx) + "px," + CssFloatToString(t.ty) +
              "px)";
        if (t.sx != 1.0f || t.sy != 1.0f) {
          ts += " scale(" + CssFloatToString(t.sx) + "," + CssFloatToString(t.sy) + ")";
        }
      }
      out.addAttr("style", ts);
      out.closeTagStart();
      writeLayerInner(out, layer, contentAlpha, childDistribute, isFlexContainer);
      out.closeTag();
    }
    out.closeTag();  // grid wrapper (blur)
    out.closeTag();  // clip wrapper
  } else {
    writeLayerInner(out, layer, contentAlpha, childDistribute, isFlexContainer);
  }

  for (auto& [styleType, ls] : aboveStyles) {
    auto blendStr = BlendModeToMixBlendMode(ls->blendMode);
    if (styleType == NodeType::InnerShadowStyle) {
      auto is = static_cast<const InnerShadowStyle*>(ls);
      std::string signature = "issb:" + CssFloatToString(is->offsetX) + "," +
                              CssFloatToString(is->offsetY) + "," + CssFloatToString(is->blurX) +
                              "," + CssFloatToString(is->blurY) + "," + ColorToRGBA(is->color);
      std::string fid = lookupFilterId(signature);
      if (fid.empty()) {
        fid = _ctx->nextId("isf");
        _defs->openTag("filter");
        _defs->addAttr("id", fid);
        _defs->addAttr("x", "-50%");
        _defs->addAttr("y", "-50%");
        _defs->addAttr("width", "200%");
        _defs->addAttr("height", "200%");
        _defs->addAttr("color-interpolation-filters", "sRGB");
        _defs->closeTagStart();
        _defs->openTag("feOffset");
        _defs->addAttr("in", "SourceAlpha");
        if (!FloatNearlyZero(is->offsetX)) {
          _defs->addAttr("dx", CssFloatToString(is->offsetX));
        }
        if (!FloatNearlyZero(is->offsetY)) {
          _defs->addAttr("dy", CssFloatToString(is->offsetY));
        }
        _defs->addAttr("result", "iOff");
        _defs->closeTagSelfClosing();
        _defs->openTag("feComposite");
        _defs->addAttr("in", "SourceAlpha");
        _defs->addAttr("in2", "iOff");
        _defs->addAttr("operator", "arithmetic");
        _defs->addAttr("k2", "-1");
        _defs->addAttr("k3", "1");
        _defs->addAttr("result", "iComp");
        _defs->closeTagSelfClosing();
        std::string sd = CssFloatToString(is->blurX);
        if (is->blurX != is->blurY) {
          sd += " " + CssFloatToString(is->blurY);
        }
        _defs->openTag("feGaussianBlur");
        _defs->addAttr("in", "iComp");
        _defs->addAttr("stdDeviation", sd);
        _defs->addAttr("result", "iBlur");
        _defs->closeTagSelfClosing();
        _defs->openTag("feColorMatrix");
        _defs->addAttr("in", "iBlur");
        _defs->addAttr("type", "matrix");
        _defs->addAttr("values", "0 0 0 0 " + CssFloatToString(is->color.red) + " 0 0 0 0 " +
                                     CssFloatToString(is->color.green) + " 0 0 0 0 " +
                                     CssFloatToString(is->color.blue) + " 0 0 0 " +
                                     CssFloatToString(is->color.alpha) + " 0");
        _defs->closeTagSelfClosing();
        _defs->closeTag();
        registerFilterId(signature, fid);
      }
      std::string shadowStyle = "position:absolute;inset:0;filter:url(#" + fid + ")";
      if (blendStr) {
        shadowStyle += ";mix-blend-mode:";
        shadowStyle += blendStr;
      }
      out.openTag("div");
      out.addAttr("style", shadowStyle);
      out.closeTagSelfClosing();
    }
  }

  if (needScrollRectWrapper) {
    out.closeTag();  // inner offset div
    out.closeTag();  // clip wrapper div
  }

  _ctx->fontHoistSignature = savedFontHoistSig;

  out.closeTag();
}

void HTMLWriter::writeLayerInner(HTMLBuilder& out, const Layer* layer, float contentAlpha,
                                 bool childDistribute, bool isFlexContainer) {
  // Snapshot the child-layer offset before any recursive processing; writeLayerContents and
  // writeComposition may invoke nested writeLayer calls that overwrite savedChildLayerOffset.
  float childOffX = _ctx->savedChildLayerOffsetX;
  float childOffY = _ctx->savedChildLayerOffsetY;

  // Recurses through Group / TextBox containers so a foreground painter buried inside a nested
  // Group still triggers the second pass — the shallow flat-list scan would otherwise leave it
  // suppressed by both passes' filters.
  bool hasForeground = HasForegroundPainter(layer->contents);

  writeLayerContents(out, layer, contentAlpha, childDistribute, LayerPlacement::Background);

  if (layer->composition) {
    // The guard restores the enclosing scope on every exit path, including early returns inside
    // writeComposition, so a nested slot cannot leak its scope to later siblings.
    HTMLWriterContext::AnimationScopeGuard scopeGuard(*_ctx, layer->composition, layer);
    writeComposition(out, layer->composition, contentAlpha, childDistribute);
  }

  // Restore childLayerOffset before each child writeLayer call: the offset is consumed (cleared)
  // by each child's own writeLayer entry, so it must be re-set for every sibling. We snapshot
  // the value into local variables here — after writeLayerContents, the ctx values may have been
  // overwritten by recursive writeLayer calls inside nested Group/Composition processing.
  // savedChildLayerOffset* was set by the parent writeLayer immediately after computing the
  // Repeater union-bounds shift; for layers without a Repeater it is (0,0).
  for (auto* child : layer->children) {
    // The mask layer is authored as an invisible child of the layer it masks (the PAGX / HTML
    // importer attaches the rebuilt mask this way). It defines the clip shape, not visible content:
    // its geometry is already emitted into the CSS mask / <clipPath> def (see writeClipDef /
    // writeMaskCSS above) and referenced by this layer's style. Emitting it again here as a normal
    // child would paint the mask's own fill (e.g. a solid rounded rect) on top of the masked
    // content as an opaque patch. The node stays in `children` because the clip-def writer
    // (writeClipContent) and the tgfx bake path both still need it.
    if (child == layer->mask || maskReferenceLayers.count(child) != 0) {
      continue;
    }
    bool childIsFlexItem = isFlexContainer && child->includeInLayout;
    if (childIsFlexItem) {
      // The flex container already places this child in its slot. The animated transform has to
      // know, or it folds the slot position into `translate` a second time.
      _ctx->animation.flexItems.insert(child);
    }
    _ctx->childLayerOffsetX = childOffX;
    _ctx->childLayerOffsetY = childOffY;
    writeLayer(out, child, contentAlpha, childDistribute, childIsFlexItem, layer->layout);
  }
  _ctx->savedChildLayerOffsetX = 0;
  _ctx->savedChildLayerOffsetY = 0;

  if (hasForeground) {
    writeLayerContents(out, layer, contentAlpha, childDistribute, LayerPlacement::Foreground);
  }
}

void HTMLWriter::emitPlusDarkerFilterDef(const PlusDarkerBackdrop& backdrop) {
  // filterUnits/primitiveUnits default to "objectBoundingBox" / "userSpaceOnUse" respectively in
  // SVG, which makes percentage widths refer to the bounding box while primitive widths refer to
  // user-space units (pixels) — a mix that is hard to reason about. We pin both to userSpaceOnUse
  // so all coordinates are plain CSS pixels; the filter region matches the layer's cropped bbox
  // exactly, and feImage's width/height match the backdrop PNG dimensions 1:1.
  _defs->openTag("filter");
  _defs->addAttr("id", backdrop.filterId);
  _defs->addAttr("x", "0");
  _defs->addAttr("y", "0");
  _defs->addAttr("width", CssFloatToString(backdrop.cropWidth));
  _defs->addAttr("height", CssFloatToString(backdrop.cropHeight));
  _defs->addAttr("filterUnits", "userSpaceOnUse");
  _defs->addAttr("primitiveUnits", "userSpaceOnUse");
  _defs->addAttr("color-interpolation-filters", "sRGB");
  _defs->closeTagStart();
  _defs->openTag("feImage");
  _defs->addAttr("href", backdrop.backdropDataURL);
  _defs->addAttr("x", "0");
  _defs->addAttr("y", "0");
  _defs->addAttr("width", CssFloatToString(backdrop.cropWidth));
  _defs->addAttr("height", CssFloatToString(backdrop.cropHeight));
  _defs->addAttr("preserveAspectRatio", "none");
  _defs->addAttr("result", "bg");
  _defs->closeTagSelfClosing();
  _defs->openTag("feComposite");
  _defs->addAttr("in", "SourceGraphic");
  _defs->addAttr("in2", "bg");
  _defs->addAttr("operator", "arithmetic");
  _defs->addAttr("k1", "0");
  _defs->addAttr("k2", "1");
  _defs->addAttr("k3", "1");
  _defs->addAttr("k4", "-1");
  _defs->closeTagSelfClosing();
  _defs->closeTag();
}

}  // namespace pagx
