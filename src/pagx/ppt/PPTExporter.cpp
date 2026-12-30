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

#include "pagx/PPTExporter.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "pagx/LayoutContext.h"
#include "pagx/PAGXChannelValidation.h"
#include "pagx/PAGXDocument.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/ppt/PPTBoilerplate.h"
#include "pagx/ppt/PPTContourUtils.h"
#include "pagx/ppt/PPTFeatureProbe.h"
#include "pagx/ppt/PPTGeomEmitter.h"
#include "pagx/ppt/PPTWriter.h"
#include "pagx/ppt/PPTWriterContext.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/types/Data.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/MemZip.h"
#include "pagx/utils/OutputView.h"
#include "pagx/utils/RasterUtils.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/StrokeGeometryUtils.h"
#include "pagx/utils/TextUtils.h"
#include "pagx/xml/XMLBuilder.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/layers/DisplayList.h"
#include "zip.h"

namespace pagx {

using pag::FloatNearlyZero;
using pag::RadiansToDegrees;

namespace {

// True when an ImagePattern fill was already emitted as a standalone <p:pic>
// and the surrounding shape adds nothing because it has no stroke painter.
// Layer effects belong to the enclosing group. The caller can skip emitting a
// redundant <p:sp> envelope and return early. Centralizes the guard shared by
// writeRectangle / writeEllipse / writePath.
bool CanSkipShapeAfterPicture(bool imageWritten, const FillStrokeInfo& fs) {
  return imageWritten && !fs.stroke;
}

struct EditableTextScope {
  size_t textCount = 0;
  bool hasPainter = false;
  LayerPlacement placement = LayerPlacement::Background;
};

// A modifier-only TextBox can be emitted as one native PowerPoint rich-text shape when the
// surrounding scope contains only untransformed Text/style groups. Keeping all runs in the same
// a:p lets PowerPoint apply one baseline and choose its own platform emoji fallback consistently.
// Mixed geometry, transformed groups, nested TextBoxes, and mixed painter placements keep using
// the ordinary per-geometry walk because collapsing those cases would change z-order or transforms.
bool AnalyzeEditableTextScope(const std::vector<Element*>& elements, const TextBox* textBox,
                              EditableTextScope* scope) {
  for (const auto* element : elements) {
    switch (element->nodeType()) {
      case NodeType::Text: {
        const auto* text = static_cast<const Text*>(element);
        if (!text->text.empty()) {
          scope->textCount++;
        }
        break;
      }
      case NodeType::Fill:
      case NodeType::Stroke: {
        LayerPlacement placement = element->nodeType() == NodeType::Fill
                                       ? static_cast<const Fill*>(element)->placement
                                       : static_cast<const Stroke*>(element)->placement;
        if (scope->hasPainter && placement != scope->placement) {
          return false;
        }
        scope->hasPainter = true;
        scope->placement = placement;
        break;
      }
      case NodeType::Group: {
        const auto* group = static_cast<const Group*>(element);
        if (group->alpha != 1.0f || !BuildGroupMatrix(group).isIdentity() ||
            FindModifierTextBox(group->elements) != nullptr ||
            !AnalyzeEditableTextScope(group->elements, textBox, scope)) {
          return false;
        }
        break;
      }
      case NodeType::TextBox: {
        const auto* current = static_cast<const TextBox*>(element);
        if (current != textBox || !current->elements.empty()) {
          return false;
        }
        break;
      }
      default:
        return false;
    }
  }
  return true;
}

}  // namespace

// ── Transform decomposition ────────────────────────────────────────────────

PPTWriter::Xform PPTWriter::DecomposeXform(float localX, float localY, float localW, float localH,
                                           const Matrix& m) {
  float cx = localX + localW / 2.0f;
  float cy = localY + localH / 2.0f;
  float tcx = m.a * cx + m.c * cy + m.tx;
  float tcy = m.b * cx + m.d * cy + m.ty;

  float sx = 0;
  float sy = 0;
  DecomposeScale(m, &sx, &sy);

  float tw = localW * sx;
  float th = localH * sy;

  float theta = RadiansToDegrees(std::atan2(m.b, m.a));

  Xform xf;
  xf.offX = PxToEMU(tcx - tw / 2.0f);
  xf.offY = PxToEMU(tcy - th / 2.0f);
  xf.extCX = std::max(int64_t(1), PxToEMU(tw));
  xf.extCY = std::max(int64_t(1), PxToEMU(th));
  xf.rotation = FloatNearlyZero(theta) ? 0 : AngleToPPT(theta);
  return xf;
}

void PPTWriter::WriteXfrm(XMLBuilder& out, const Xform& xf) {
  if (xf.rotation != 0) {
    out.openElement("a:xfrm").addRequiredAttribute("rot", xf.rotation).closeElementStart();
  } else {
    out.openElement("a:xfrm").closeElementStart();
  }
  out.openElement("a:off")
      .addRequiredAttribute("x", xf.offX)
      .addRequiredAttribute("y", xf.offY)
      .closeElementSelfClosing();
  out.openElement("a:ext")
      .addRequiredAttribute("cx", xf.extCX)
      .addRequiredAttribute("cy", xf.extCY)
      .closeElementSelfClosing();
  out.closeElement();  // a:xfrm
}

// ── Shape envelope ─────────────────────────────────────────────────────────

void PPTWriter::beginShape(XMLBuilder& out, const char* name, int64_t offX, int64_t offY,
                           int64_t extCX, int64_t extCY, int rot) {
  int id = _ctx->nextShapeId();
  out.openElement("p:sp").closeElementStart();

  out.openElement("p:nvSpPr").closeElementStart();
  out.openElement("p:cNvPr")
      .addRequiredAttribute("id", id)
      .addRequiredAttribute("name", name)
      .closeElementSelfClosing();
  out.openElement("p:cNvSpPr").closeElementSelfClosing();
  out.openElement("p:nvPr").closeElementSelfClosing();
  out.closeElement();  // p:nvSpPr

  out.openElement("p:spPr").closeElementStart();
  WriteXfrm(out, {offX, offY, extCX, extCY, rot});
}

void PPTWriter::endShape(XMLBuilder& out) {
  out.closeElement();  // p:spPr
  out.openElement("p:txBody").closeElementStart();
  out.openElement("a:bodyPr").closeElementSelfClosing();
  out.openElement("a:lstStyle").closeElementSelfClosing();
  out.openElement("a:p").closeElementStart();
  // Default to en-US as a language-neutral fallback.
  out.openElement("a:endParaRPr").addRequiredAttribute("lang", "en-US").closeElementSelfClosing();
  out.closeElement();  // a:p
  out.closeElement();  // p:txBody
  out.closeElement();  // p:sp
}

void PPTWriter::writeGlyphShape(XMLBuilder& out, const Fill* fill, float alpha) {
  writeFill(out, fill, alpha);
  out.openElement("a:ln").closeElementStart();
  out.openElement("a:noFill").closeElementSelfClosing();
  out.closeElement();
  endShape(out);
}

void PPTWriter::writeShapeTail(XMLBuilder& out, const FillStrokeInfo& fs, float alpha,
                               const Rect& shapeBounds, bool imageWritten) {
  if (imageWritten) {
    out.openElement("a:noFill").closeElementSelfClosing();
  } else {
    writeFill(out, fs.fill, alpha, shapeBounds);
  }
  writeStroke(out, fs.stroke, alpha);
  endShape(out);
}

// ── Lazy build result ───────────────────────────────────────────────────────

const LayerBuildResult& PPTWriter::ensureBuildResult() {
  if (!_buildResultReady) {
    _buildResult = LayerBuilder::BuildWithMap(_doc);
    _buildResultReady = true;
  }
  return _buildResult;
}

// ── Shared XML helpers ──────────────────────────────────────────────────────

// ── Custom geometry ────────────────────────────────────────────────────────

// Bridging is only meaningful with multiple contours — with a single contour
// there's nothing to stitch together, so emit it flat. When bridging is
// disabled globally, always emit flat regardless of contour count.
void PPTWriter::writeContourGeom(XMLBuilder& out, std::vector<PathContour>& contours,
                                 int64_t pathWidth, int64_t pathHeight, float scaleX, float scaleY,
                                 float scaledOfsX, float scaledOfsY, FillRule fillRule) {
  if (!_bridgeContours || contours.size() <= 1) {
    EmitFlatContourGeom(out, contours, pathWidth, pathHeight, scaleX, scaleY, scaledOfsX,
                        scaledOfsY);
    return;
  }
  auto groups = PrepareContourGroups(contours, fillRule);
  EmitContourGeomFromGroups(out, contours, groups, pathWidth, pathHeight, scaleX, scaleY,
                            scaledOfsX, scaledOfsY);
}

// ── Shape writers ──────────────────────────────────────────────────────────

void PPTWriter::writeRectangle(XMLBuilder& out, const Rectangle* rect, const FillStrokeInfo& fs,
                               const Matrix& m, float alpha) {
  auto renderPos = rect->renderPosition();
  auto renderSize = rect->renderSize();
  float x = renderPos.x - renderSize.width / 2.0f;
  float y = renderPos.y - renderSize.height / 2.0f;
  float w = renderSize.width;
  float h = renderSize.height;
  auto radii = rect->resolvedRoundness();

  // OOXML strokes are always centre-aligned on the geometry, so to mimic
  // StrokeAlign::Inside / Outside we shift this stroke painter's geometry in /
  // out by half the stroke width.  Fill-only painters skip this branch (they
  // see fs.stroke == nullptr from processVectorScope), so the fill geometry
  // remains untouched.
  ApplyStrokeBoxInsetRadii(fs.stroke, x, y, w, h, &radii);

  Rect shapeBounds = Rect::MakeXYWH(x, y, w, h);

  const bool uniformRoundness = IsUniformRoundness(radii);
  const bool smoothPath =
      rect->resolvedSmoothness() > 0.0f && HasVisibleRoundness(ScaledRectangleRadii(radii, w, h));
  // A standalone picture is rectangular and would paint outside a smooth-corner outline; keep
  // such shapes on the custom-geometry path so their image fill is clipped to the contour.
  bool imageWritten = false;
  if (!smoothPath) {
    imageWritten = writeImagePatternAsPicture(out, fs.fill, shapeBounds, m, alpha);
    if (CanSkipShapeAfterPicture(imageWritten, fs)) {
      return;
    }
  }

  auto xf = DecomposeXform(x, y, w, h, m);
  beginShape(out, "Rectangle", xf.offX, xf.offY, xf.extCX, xf.extCY, xf.rotation);

  float roundness = uniformRoundness ? radii[0] : 0.0f;
  if (!uniformRoundness || smoothPath) {
    PathData pathData = PathDataFromSVGString("");
    RoundedRectPath outline = {};
    outline.bounds = shapeBounds;
    outline.radii = radii;
    outline.smoothness = rect->resolvedSmoothness();
    outline.reversed = rect->reversed;
    AppendRoundedRectPath(&pathData, outline);
    auto contours = ParsePathContours(&pathData);
    int64_t pw = std::max<int64_t>(1, PxToEMU(w));
    int64_t ph = std::max<int64_t>(1, PxToEMU(h));
    writeContourGeom(out, contours, pw, ph, 1.0f, 1.0f, x, y, FillRule::Winding);
  } else if (roundness > 0) {
    float minSide = std::min(w, h);
    int adj =
        (minSide > 0) ? std::clamp(static_cast<int>(roundness * 100000.0f / minSide), 0, 50000) : 0;
    out.openElement("a:prstGeom").addRequiredAttribute("prst", "roundRect").closeElementStart();
    out.openElement("a:avLst").closeElementStart();
    out.openElement("a:gd")
        .addRequiredAttribute("name", "adj")
        .addRequiredAttribute("fmla", "val " + std::to_string(adj))
        .closeElementSelfClosing();
    out.closeElement();  // a:avLst
    out.closeElement();  // a:prstGeom
  } else {
    out.openElement("a:prstGeom").addRequiredAttribute("prst", "rect").closeElementStart();
    out.openElement("a:avLst").closeElementSelfClosing();
    out.closeElement();
  }

  writeShapeTail(out, fs, alpha, shapeBounds, imageWritten);
}

void PPTWriter::writeEllipse(XMLBuilder& out, const Ellipse* ellipse, const FillStrokeInfo& fs,
                             const Matrix& m, float alpha) {
  auto renderSize = ellipse->renderSize();
  float rx = renderSize.width / 2.0f;
  float ry = renderSize.height / 2.0f;
  auto renderPos = ellipse->renderPosition();
  float x = renderPos.x - rx;
  float y = renderPos.y - ry;
  float w = renderSize.width;
  float h = renderSize.height;

  // See writeRectangle: emulate StrokeAlign::Inside / Outside by inset/outset
  // because OOXML can only draw centre-aligned strokes on the geometry.
  ApplyStrokeBoxInset(fs.stroke, x, y, w, h);

  Rect shapeBounds = Rect::MakeXYWH(x, y, w, h);

  bool imageWritten = writeImagePatternAsPicture(out, fs.fill, shapeBounds, m, alpha);
  if (CanSkipShapeAfterPicture(imageWritten, fs)) {
    return;
  }

  auto xf = DecomposeXform(x, y, w, h, m);
  beginShape(out, "Ellipse", xf.offX, xf.offY, xf.extCX, xf.extCY, xf.rotation);

  out.openElement("a:prstGeom").addRequiredAttribute("prst", "ellipse").closeElementStart();
  out.openElement("a:avLst").closeElementSelfClosing();
  out.closeElement();

  writeShapeTail(out, fs, alpha, shapeBounds, imageWritten);
}

void PPTWriter::writePath(XMLBuilder& out, const Path* path, const FillStrokeInfo& fs,
                          const Matrix& m, float alpha) {
  if (!path->data || path->data->isEmpty()) {
    return;
  }
  Rect dataBounds = path->data->getBounds();
  if (dataBounds.width <= 0 && dataBounds.height <= 0) {
    return;
  }

  // Apply layout-resolved placement (matches LayerBuilder::convertPath):
  // shapePath->setPosition(renderPosition()) + path is pre-scaled by renderScale().
  // Without this the raw path data is emitted at its authored origin, losing any
  // flex / centerX / layoutBounds-driven centring.
  float scale = path->renderScale();
  auto renderPos = path->renderPosition();
  float scaledBoundsX = renderPos.x + dataBounds.x * scale;
  float scaledBoundsY = renderPos.y + dataBounds.y * scale;
  float scaledBoundsW = dataBounds.width * scale;
  float scaledBoundsH = dataBounds.height * scale;

  float strokePad = (fs.stroke && fs.stroke->width > 0) ? fs.stroke->width : 0;
  float minDim = std::max(1.0f, strokePad);
  float adjustedW = std::max(scaledBoundsW, minDim);
  float adjustedH = std::max(scaledBoundsH, minDim);
  float adjustedX = scaledBoundsX - (adjustedW - scaledBoundsW) / 2.0f;
  float adjustedY = scaledBoundsY - (adjustedH - scaledBoundsH) / 2.0f;
  Rect shapeBounds = Rect::MakeXYWH(adjustedX, adjustedY, adjustedW, adjustedH);

  bool imageWritten = writeImagePatternAsPicture(out, fs.fill, shapeBounds, m, alpha);
  if (CanSkipShapeAfterPicture(imageWritten, fs)) {
    return;
  }

  auto xf = DecomposeXform(adjustedX, adjustedY, adjustedW, adjustedH, m);
  FillRule fillRule = (fs.fill) ? fs.fill->fillRule : FillRule::Winding;

  auto contours = ParsePathContours(path->data);
  int64_t pw = std::max(int64_t(1), PxToEMU(adjustedW));
  int64_t ph = std::max(int64_t(1), PxToEMU(adjustedH));

  // CoordScale maps a raw path point `p` to shape-local coordinates via
  // `p * scale - offset`. We want `p * scale + renderPos - adjustedXY`, so the
  // offset passed in is `adjustedXY - renderPos`.
  float ofsX = adjustedX - renderPos.x;
  float ofsY = adjustedY - renderPos.y;

  // Fast path: bridging off or nothing to bridge → emit one flat custGeom.
  if (!_bridgeContours || contours.size() <= 1) {
    beginShape(out, "Path", xf.offX, xf.offY, xf.extCX, xf.extCY, xf.rotation);
    writeContourGeom(out, contours, pw, ph, scale, scale, ofsX, ofsY, fillRule);
    writeShapeTail(out, fs, alpha, shapeBounds, imageWritten);
    return;
  }

  auto groups = PrepareContourGroups(contours, fillRule);

  // Multiple disjoint groups: emit one <p:sp> per group so each keeps its own
  // bounds marker. StandaloneStrokelessPath keeps the corner markers from
  // showing as dots under a round-capped sp-level stroke.
  if (groups.size() > 1) {
    for (const auto& group : groups) {
      beginShape(out, "Path", xf.offX, xf.offY, xf.extCX, xf.extCY, xf.rotation);
      EmitGroupCustGeom(out, contours, group, pw, ph, scale, scale, ofsX, ofsY,
                        BoundsMarkerStyle::StandaloneStrokelessPath, _bridgeContours);
      writeShapeTail(out, fs, alpha, shapeBounds, imageWritten);
    }
    return;
  }

  // Single bridged group: emit directly (skip the redundant grouping pass
  // that writeContourGeom would otherwise repeat).
  beginShape(out, "Path", xf.offX, xf.offY, xf.extCX, xf.extCY, xf.rotation);
  EmitContourGeomFromGroups(out, contours, groups, pw, ph, scale, scale, ofsX, ofsY);
  writeShapeTail(out, fs, alpha, shapeBounds, imageWritten);
}

// Dispatch a single accumulated geometry through the appropriate per-shape
// writer with the given Painter applied. Each painter that renders a geometry
// goes through this function so that multi-fill / multi-stroke produces one
// PowerPoint shape per painter (overlapping in document order). The supplied
// `alpha` is the alpha of the Painter's enclosing scope, NOT the alpha that
// was in effect when the entry was collected — see processVectorScope.
void PPTWriter::emitGeometryWithFs(XMLBuilder& out, const AccumulatedGeometry& entry,
                                   const FillStrokeInfo& fs, float alpha) {
  FillStrokeInfo localFs = fs;
  if (localFs.textBox == nullptr) {
    localFs.textBox = entry.textBox;
  }
  switch (entry.element->nodeType()) {
    case NodeType::Rectangle:
      writeRectangle(out, static_cast<const Rectangle*>(entry.element), localFs, entry.transform,
                     alpha);
      break;
    case NodeType::Ellipse:
      writeEllipse(out, static_cast<const Ellipse*>(entry.element), localFs, entry.transform,
                   alpha);
      break;
    case NodeType::Path:
      writePath(out, static_cast<const Path*>(entry.element), localFs, entry.transform, alpha);
      break;
    case NodeType::Text: {
      auto* text = static_cast<const Text*>(entry.element);
      // Any Text that carries GlyphRun elements is treated as the authoritative
      // geometry: PowerPoint's native a:r runs can't express arbitrary glyph
      // IDs / per-glyph xOffsets / anchors / rotations / skews / scales, so
      // going through writeNativeText would silently drop everything the
      // GlyphRun specifies and fall back to PPT-driven layout, producing
      // visibly wrong output. This also covers the common case of a Text that
      // keeps its readable `text` for accessibility alongside pre-shaped
      // GlyphRuns.
      // The convertTextToPath flag has the same effect, but only when GlyphRun
      // data is available to walk — without glyphRuns there is no geometry to
      // emit and we must fall back to native text anyway.
      // The ignoreGlyphRuns flag is the inverse override: it discards the
      // GlyphRun geometry and forces native text even when GlyphRun data is
      // present, trading glyph-level fidelity for editable PowerPoint text.
      if (!text->glyphRuns.empty() && !_ignoreGlyphRuns) {
        writeTextAsPath(out, text, localFs, entry.transform, alpha);
      } else {
        writeNativeText(out, text, localFs, entry.transform, alpha);
      }
      break;
    }
    default:
      break;
  }
}

// Walk a single scope's element list, growing `accumulator` with new geometry
// and emitting a copy of every visible geometry whenever a Painter is hit.
// `scopeStart` is the index where the current Group's scope begins — Painters
// inside this scope can only render entries from [scopeStart, end), enforcing
// the "Painters within the group only render geometry accumulated within the
// group" rule from the spec while allowing geometry to propagate upward when
// the scope unwinds.
void PPTWriter::processVectorScope(XMLBuilder& out, const std::vector<Element*>& elements,
                                   const Matrix& transform, float alpha,
                                   const TextBox* parentTextBox,
                                   std::vector<AccumulatedGeometry>& accumulator, size_t scopeStart,
                                   LayerPlacement targetPlacement) {
  // The TextBox modifier-association rule is "first <TextBox> in this element
  // list applies to all sibling Text geometry"; we pre-scan once to mirror the
  // legacy CollectFillStroke().textBox behaviour, then fall back to the
  // parent's TextBox so Text inside a Group still inherits an outer one.
  const TextBox* localTextBox = FindModifierTextBox(elements);
  if (_ignoreGlyphRuns && localTextBox != nullptr) {
    EditableTextScope editableScope;
    if (AnalyzeEditableTextScope(elements, localTextBox, &editableScope) &&
        editableScope.textCount >= 2 && editableScope.hasPainter) {
      if (editableScope.placement == targetPlacement) {
        auto textBoxMatrix = transform * BuildGroupMatrix(localTextBox);
        writeTextBoxGroup(out, localTextBox, elements, textBoxMatrix, alpha);
      }
      return;
    }
  }
  if (localTextBox == nullptr) {
    localTextBox = parentTextBox;
  }
  // A modifier-only TextBox may lay out several Text nodes as one fixed-line-height block, while
  // the embedded file stores the whole block bounds only on the first Text's first GlyphRun.
  // Capture that first line's baseline offset before painters emit any sibling. Later native-text
  // shapes can then derive line-box tops from their embedded baselines without depending on the
  // fallback font metrics used to re-shape editable text.
  if (_ignoreGlyphRuns && localTextBox != nullptr &&
      localTextBox->writingMode == WritingMode::Horizontal && localTextBox->lineHeight > 0 &&
      _embeddedBaselineOffsets.count(localTextBox) == 0) {
    // Inspect only Text nodes in this exact vector scope. Nested Group/TextBox scopes run this
    // same pre-scan recursively with their own effective modifier, so a nested override cannot
    // accidentally seed the parent TextBox's baseline cache.
    for (const auto* element : elements) {
      if (element->nodeType() != NodeType::Text) {
        continue;
      }
      const auto* text = static_cast<const Text*>(element);
      float baselineY = 0.0f;
      if (!firstEmbeddedBaselineY(*text, &baselineY)) {
        continue;
      }
      for (const auto* run : text->glyphRuns) {
        if (run != nullptr && run->bounds.height > 0) {
          _embeddedBaselineOffsets[localTextBox] = baselineY - run->bounds.y;
          break;
        }
      }
      if (_embeddedBaselineOffsets.count(localTextBox) > 0) {
        break;
      }
    }
  }

  for (auto* element : elements) {
    auto type = element->nodeType();
    switch (type) {
      case NodeType::Fill:
      case NodeType::Stroke: {
        FillStrokeInfo painterFs = {};
        LayerPlacement painterPlacement = LayerPlacement::Background;
        if (type == NodeType::Fill) {
          auto* fill = static_cast<const Fill*>(element);
          painterFs.fill = fill;
          painterPlacement = fill->placement;
        } else {
          auto* stroke = static_cast<const Stroke*>(element);
          painterFs.stroke = stroke;
          painterPlacement = stroke->placement;
        }
        // Painters at a non-matching placement do not paint in this pass — geometry still
        // accumulates from prior elements, and the matching pass (background or foreground)
        // will visit this same painter and emit it then. Mirrors HTMLWriter::writeLayerInner
        // and SVGWriter::writeLayerBody.
        if (painterPlacement != targetPlacement) {
          break;
        }
        // The painter's effective alpha is the alpha of THIS scope, not the
        // alpha that was in effect when each geometry was collected. A Group
        // that contains geometry but whose Painter lives outside the Group
        // must NOT multiply its own alpha into the outer painter's output —
        // Group is an isolation boundary for painters even though geometry
        // propagates upward.
        for (size_t i = scopeStart; i < accumulator.size(); ++i) {
          emitGeometryWithFs(out, accumulator[i], painterFs, alpha);
        }
        break;
      }
      case NodeType::Rectangle:
      case NodeType::Ellipse:
      case NodeType::Path:
      case NodeType::Text: {
        AccumulatedGeometry entry;
        entry.element = element;
        entry.transform = transform;
        entry.textBox = localTextBox;
        accumulator.push_back(entry);
        break;
      }
      case NodeType::TextBox: {
        auto* tb = static_cast<const TextBox*>(element);
        if (tb->elements.empty()) {
          // Modifier-only TextBox — already captured by FindModifierTextBox above.
          break;
        }
        Matrix tbMatrix = transform * BuildGroupMatrix(tb);
        float tbAlpha = alpha * tb->alpha;
        if (_convertTextToPath) {
          // Container TextBox under glyph-path mode: process as its own scope so
          // child Text is added to the accumulator with the box's transform/alpha
          // and box-level params surface as their textBox. Geometry still
          // propagates upward like Group, and an outer Painter can render it.
          // Path-modifier resolution is scoped per Group/TextBox so that a
          // TrimPath / RoundCorner / MergePath / Repeater nested inside the
          // box only sees its sibling shapes (matches the renderer behaviour).
          const std::vector<Element*>& innerWalked =
              _resolveModifiers ? _resolver.resolve(tb->elements) : tb->elements;
          processVectorScope(out, innerWalked, tbMatrix, tbAlpha, tb, accumulator,
                             accumulator.size(), targetPlacement);
        } else {
          // Native PowerPoint text rendering still goes through the dedicated
          // multi-run text-box writer: PPTX represents multi-style text with
          // its own a:p/a:r runs and we don't accumulate Text geometry into
          // the surrounding scope in that mode.
          writeTextBoxGroup(out, tb, tb->elements, tbMatrix, tbAlpha);
        }
        break;
      }
      case NodeType::Group: {
        auto* group = static_cast<const Group*>(element);
        Matrix groupMatrix = transform * BuildGroupMatrix(group);
        float groupAlpha = alpha * group->alpha;
        // New scope start: Painters inside the Group can only see geometry
        // added from this point forward. After the recursive call returns the
        // accumulator still contains the Group's geometry, so outer Painters
        // can render it (geometry propagates upward across Group boundaries).
        // Re-run the path-modifier resolver on the inner element list so that
        // TrimPath / RoundCorner / MergePath / Repeater nested inside this
        // Group are baked into editable geometry. Group is a scope boundary —
        // these modifiers only operate on sibling shapes inside the same
        // Group, matching the tgfx renderer's per-Group VectorContext.
        const std::vector<Element*>& innerWalked =
            _resolveModifiers ? _resolver.resolve(group->elements) : group->elements;
        processVectorScope(out, innerWalked, groupMatrix, groupAlpha, localTextBox, accumulator,
                           accumulator.size(), targetPlacement);
        break;
      }
      case NodeType::Repeater:
        // Reaching this case means the resolver was disabled or the input
        // contained a Repeater inside an empty scope (output cleared by a
        // copies==0 case, etc.); silently skip so the remaining content still
        // renders (matches the behaviour for other unresolved modifiers like
        // TrimPath / RoundCorner / MergePath).
        break;
      default:
        // TextPath, TextModifier, RangeSelector, Polystar (when the resolver
        // is disabled), and any unrecognized element type fall through
        // silently. The layer-level rasterization probe runs in writeLayer to
        // escalate cases where dropping these elements would change the
        // visual result.
        break;
    }
  }
}

void PPTWriter::writeElements(XMLBuilder& out, const std::vector<Element*>& elements,
                              const Matrix& transform, float alpha, const TextBox* parentTextBox,
                              LayerPlacement targetPlacement) {
  // Bake every path-modifier (Polystar -> Path, Repeater -> grouped copies,
  // TrimPath / RoundCorner / MergePath -> editable Path via tgfx). Painters
  // (Fill / Stroke), Group, and text-related elements pass through unchanged
  // so the accumulator walk below behaves exactly as in the unresolved case.
  const std::vector<Element*>& walked = _resolveModifiers ? _resolver.resolve(elements) : elements;

  std::vector<AccumulatedGeometry> accumulator;
  accumulator.reserve(walked.size());
  processVectorScope(out, walked, transform, alpha, parentTextBox, accumulator,
                     /*scopeStart=*/0, targetPlacement);
}

// Rasterize the entire layer (including its sub-tree) to a single embedded PNG
// and emit it as a positioned p:pic. Returns true on success, including the
// no-op case where the layer's visible bounds are empty (everything clipped
// out by scrollRect / clipToBounds / mask) — callers MUST treat that as
// "successfully rasterized to nothing" and not fall through to emit children
// unclipped. Returns false only for environmental failures (no GPU, encoder
// error, missing layer-map entry, etc.) so the caller can attempt a degraded
// fallback.
bool PPTWriter::rasterizeLayerAsPicture(XMLBuilder& out, const Layer* layer,
                                        const std::shared_ptr<tgfx::Layer>& tgfxLayer,
                                        bool withBackdrop) {
  auto& buildResult = ensureBuildResult();
  if (!buildResult.root || !tgfxLayer) {
    return false;
  }
  (void)layer;

  // Keep the picture's on-slide xfrm in sync with the surface that produced
  // the PNG: when the target layer has its own scrollRect, the PNG is sized to
  // and clipped against the scrollRect window (RenderMaskedLayer and
  // RenderLayerCompositeWithBackdrop both apply the clip because tgfx's
  // Layer::draw skips the layer's own scrollRect). Using the raw getBounds()
  // here would place the bitmap with the unclipped extent and visually break
  // scrollRect clipping.
  auto bounds = ComputeRasterizedLayerBounds(buildResult.root, tgfxLayer);

  // Empty visible bounds means the layer's content is completely clipped out.
  // Report success without emitting anything: the caller's `return` short-
  // circuits the fall-through path that would otherwise emit children
  // unclipped, which would leak shapes that should be invisible (PAGX render
  // shows nothing; pre-fix PPTX showed them at their pre-clip world position).
  if (bounds.isEmpty() || bounds.width() <= 0 || bounds.height() <= 0) {
    return true;
  }
  // RasterUtils allocates ceil(bounds * rasterScale) pixels. Keep the picture frame on the same
  // integer logical bounds so the consumer does not resample the PNG across a fractional edge.
  auto clipBounds = bounds;
  bounds.roundOut();

  auto pixelScale = _rasterScale;
  auto pngData = withBackdrop ? RenderLayerCompositeWithBackdrop(&_gpu, buildResult.root, tgfxLayer,
                                                                 bounds, clipBounds, pixelScale)
                              : RenderMaskedLayer(&_gpu, buildResult.root, tgfxLayer,
                                                  buildResult.root.get(), bounds, pixelScale);
  if (!pngData) {
    return false;
  }
  auto offX = PxToEMU(bounds.left);
  auto offY = PxToEMU(bounds.top);
  auto extCX = std::max(int64_t(1), PxToEMU(bounds.width()));
  auto extCY = std::max(int64_t(1), PxToEMU(bounds.height()));
  auto relId = _ctx->addRawImage(std::move(pngData));
  writePicture(out, relId, offX, offY, extCX, extCY);
  return true;
}

void PPTWriter::writeLayer(XMLBuilder& out, const Layer* layer,
                           const std::shared_ptr<tgfx::Layer>& tgfxLayer,
                           const Matrix& parentMatrix, float parentAlpha) {
  if (!layer->visible && layer->mask == nullptr) {
    return;
  }

  Matrix layerMatrix = parentMatrix * BuildLayerMatrix(layer);
  float layerAlpha = parentAlpha * layer->alpha;

  if (layer->mask != nullptr && _bakeUnsupported) {
    if (rasterizeLayerAsPicture(out, layer, tgfxLayer)) {
      return;
    }
    // Bake failed environmentally (no GPU, encoder error, etc.) - fall through
    // to writing the layer as a regular layer so its content is at least
    // visible without the mask effect. Empty-bounds (fully-masked-out) layers
    // are handled inside rasterizeLayerAsPicture as a successful no-op and
    // never reach this fallback.
  }

  // OOXML has no native clipping primitive for arbitrary shape children, so a
  // layer that carries a scrollRect (set explicitly or generated by clipToBounds
  // during layout) can only be honoured by rasterizing the whole layer subtree
  // through the renderer, which already applies setScrollRect via tgfx. When
  // bakeUnsupported is off the clip is silently dropped and child shapes are
  // emitted unclipped (matches the behaviour of unsupported features
  // elsewhere).
  if (layer->hasScrollRect && _bakeUnsupported) {
    if (rasterizeLayerAsPicture(out, layer, tgfxLayer)) {
      return;
    }
    // Bake failed environmentally (no GPU, encoder error, etc.) - fall through
    // and emit the layer's content unclipped so it remains at least partially
    // visible. Empty-bounds layers (everything clipped out by scrollRect) are
    // handled inside rasterizeLayerAsPicture as a successful no-op so they
    // don't leak through this fallback.
  }

  // Probe the layer for features that OOXML cannot represent natively. Features
  // with no meaningful vector fallback (TextPath, TextModifier, ColorMatrix,
  // conic/diamond gradients, shear transforms) always bake to a PNG; features
  // with a degraded-but-valid fallback (unsupported blend modes, wide-gamut
  // color) only bake when the caller opts in via `bakeUnsupported`. The
  // alternative (silently dropping unsupported elements) was the V1 behaviour
  // and produced obviously wrong slides for documents with TextPath, complex
  // blends, ColorMatrix filters, or wide-gamut colors.
  auto features = ProbeLayerFeatures(layer);
  if (features.needsRasterization(_bakeUnsupported)) {
    // Backdrop-aware features (non-Normal blend mode, backdrop styles)
    // require rendering the whole scene clipped to the layer's bounds —
    // this turns any editable native content beneath the patch into baked
    // pixels, which is the main reason a caller might disable
    // `bakeUnsupported` (it defaults to true so the slide matches the tgfx
    // renderer out of the box). Every other unsupported feature (TextPath,
    // ColorMatrix, wide-gamut color, diamond/conic gradient, shear transform)
    // is self-contained and renders fine against an empty canvas.
    bool withBackdrop = features.requiresBackdrop(_bakeUnsupported);
    if (rasterizeLayerAsPicture(out, layer, tgfxLayer, withBackdrop)) {
      return;
    }
  }

  // scrollRect's translation half (-rectX, -rectY) shifts children so the
  // rect's top-left maps to the layer origin (matches tgfx setScrollRect).
  // OOXML can't express the clip half natively, but the translation is a
  // plain affine and we can apply it here so children land at the correct
  // position even when rasterization is disabled or fails. Without this the
  // children would render at their pre-scroll authored positions, visibly
  // offset from the rect's intended viewport.
  if (layer->hasScrollRect) {
    layerMatrix = layerMatrix * Matrix::Translate(-layer->scrollRect.x, -layer->scrollRect.y);
  }

  // PPTX has no generic layer node, but a group shape is the correct scope for effects that PAGX
  // applies to a Layer's composited output. Applying those effects independently to every emitted
  // descendant changes their source alpha and duplicates shadows/blur on child text and geometry.
  // Wrap only layers with an OOXML-representable effect; otherwise keep the historical flat output.
  // Child coordinates already include the full PAGX matrix chain, so this group uses an identity
  // document-sized coordinate mapping and exists solely as an effect/compositing boundary.
  auto effectSources = CollectEffectSources(layer->filters, layer->styles);
  bool hasGroupEffects = !effectSources.empty();
  if (hasGroupEffects) {
    int id = _ctx->nextShapeId();
    out.openElement("p:grpSp").closeElementStart();
    out.openElement("p:nvGrpSpPr").closeElementStart();
    out.openElement("p:cNvPr")
        .addRequiredAttribute("id", id)
        .addRequiredAttribute("name", layer->name.empty() ? "Layer" : layer->name)
        .closeElementSelfClosing();
    out.openElement("p:cNvGrpSpPr").closeElementSelfClosing();
    out.openElement("p:nvPr").closeElementSelfClosing();
    out.closeElement();  // p:nvGrpSpPr

    auto width = std::max(int64_t(1), PxToEMU(_doc->width));
    auto height = std::max(int64_t(1), PxToEMU(_doc->height));
    out.openElement("p:grpSpPr").closeElementStart();
    out.openElement("a:xfrm").closeElementStart();
    out.openElement("a:off")
        .addRequiredAttribute("x", 0)
        .addRequiredAttribute("y", 0)
        .closeElementSelfClosing();
    out.openElement("a:ext")
        .addRequiredAttribute("cx", width)
        .addRequiredAttribute("cy", height)
        .closeElementSelfClosing();
    out.openElement("a:chOff")
        .addRequiredAttribute("x", 0)
        .addRequiredAttribute("y", 0)
        .closeElementSelfClosing();
    out.openElement("a:chExt")
        .addRequiredAttribute("cx", width)
        .addRequiredAttribute("cy", height)
        .closeElementSelfClosing();
    out.closeElement();  // a:xfrm
    writeEffects(out, effectSources);
    out.closeElement();  // p:grpSpPr
  }

  // PAGX placement: Fill/Stroke with placement="foreground" paint AFTER child layers and
  // composition layers, so they overlay child content. Mirror HTMLWriter::writeLayerInner's
  // two-pass dispatch (Background → children → Foreground) so the slide matches the PAGX
  // renderer and the HTML preview. The check recurses through Group / TextBox containers so
  // a foreground painter buried inside a nested Group still triggers the second pass — the
  // shallow flat-list scan would otherwise leave it suppressed by both passes' filters.
  bool hasForeground = HasForegroundPainter(layer->contents);

  writeElements(out, layer->contents, layerMatrix, layerAlpha,
                /*parentTextBox=*/nullptr, LayerPlacement::Background);

  // Descend into the matching tgfx subtree: LayerBuilder pushes one tgfx::Layer per child in the
  // order [composition->layers ..., layer->children ...] under tgfxLayer, so a positional walk
  // through tgfxLayer->children() recovers the per-instance tgfx::Layer for each PAGX child even
  // when the PAGX subtree is shared by multiple Composition references.
  size_t tgfxChildIndex = 0;
  const auto* tgfxChildren = tgfxLayer ? &tgfxLayer->children() : nullptr;

  if (layer->composition != nullptr) {
    for (const auto* compLayer : layer->composition->layers) {
      std::shared_ptr<tgfx::Layer> childTgfx;
      if (tgfxChildren && tgfxChildIndex < tgfxChildren->size()) {
        childTgfx = (*tgfxChildren)[tgfxChildIndex];
      }
      ++tgfxChildIndex;
      writeLayer(out, compLayer, childTgfx, layerMatrix, layerAlpha);
    }
  }

  for (const auto* child : layer->children) {
    std::shared_ptr<tgfx::Layer> childTgfx;
    if (tgfxChildren && tgfxChildIndex < tgfxChildren->size()) {
      childTgfx = (*tgfxChildren)[tgfxChildIndex];
    }
    ++tgfxChildIndex;
    // The mask layer is authored as an invisible child of the layer it masks (the PAGX / HTML
    // importer attaches the rebuilt mask this way). It defines the clip shape, not visible content,
    // so tgfx never draws it (LayerBuilder marks it visible only for hasValidMask() and skips it via
    // maskOwner). When the mask clip itself is dropped here (bakeUnsupported off, or an unbakeable
    // environment) we must still skip emitting the mask layer's own geometry — otherwise its fill
    // (e.g. a solid rounded rect) paints as an opaque patch over the masked content. The tgfx child
    // slot is still consumed above so later children stay aligned with the tgfx subtree.
    if (child == layer->mask || _maskReferenceLayers.count(child) != 0) {
      continue;
    }
    writeLayer(out, child, childTgfx, layerMatrix, layerAlpha);
  }

  if (hasForeground) {
    writeElements(out, layer->contents, layerMatrix, layerAlpha,
                  /*parentTextBox=*/nullptr, LayerPlacement::Foreground);
  }

  if (hasGroupEffects) {
    out.closeElement();  // p:grpSp
  }
}

void PPTWriter::writeDocument(XMLBuilder& out) {
  auto& buildResult = ensureBuildResult();
  // The build-time root has one child per top-level document layer (LayerBuilder pushes them in
  // order). Pairing them up lets writeLayer descend into the matching tgfx subtree even when a
  // Composition is referenced multiple times.
  const auto* topChildren = buildResult.root ? &buildResult.root->children() : nullptr;
  size_t topIndex = 0;
  CollectMaskReferenceLayers(*_doc, &_maskReferenceLayers);
  for (const auto* layer : _doc->layers) {
    std::shared_ptr<tgfx::Layer> tgfxLayer;
    if (topChildren && topIndex < topChildren->size()) {
      tgfxLayer = (*topChildren)[topIndex];
    }
    ++topIndex;
    // A layer referenced as another layer's mask is a clip shape, not content. Importers keep it
    // visible for downstream consumers, so the visibility check alone cannot skip it.
    if (_maskReferenceLayers.count(layer) != 0) {
      continue;
    }
    writeLayer(out, layer, tgfxLayer);
  }
}

//==============================================================================
// ZIP helpers
//==============================================================================

static bool AddZipEntry(zipFile zf, const char* name, const void* data, unsigned size) {
  zip_fileinfo zi = {};
  if (zipOpenNewFileInZip(zf, name, &zi, nullptr, 0, nullptr, 0, nullptr, Z_DEFLATED,
                          Z_DEFAULT_COMPRESSION) != ZIP_OK) {
    return false;
  }
  if (zipWriteInFileInZip(zf, data, size) != ZIP_OK) {
    zipCloseFileInZip(zf);
    return false;
  }
  zipCloseFileInZip(zf);
  return true;
}

static bool AddZipString(zipFile zf, const char* name, const std::string& content) {
  // minizip's zipWriteInFileInZip takes a 32-bit length, so a >4GB single part
  // would be silently truncated. Matches the guard applied to image payloads
  // further down.
  if (content.size() > std::numeric_limits<unsigned>::max()) {
    return false;
  }
  return AddZipEntry(zf, name, content.data(), static_cast<unsigned>(content.size()));
}

//==============================================================================
// Shared assembly
//==============================================================================

namespace {

// Serializes the document into the single slide XML string and populates
// `context` with the media entries referenced by that slide. Shared by ToFile
// and ToData so both entry points produce byte-identical archives.
std::string BuildSlideXml(PAGXDocument& doc, const PPTExportOptions& options,
                          PPTWriterContext& context, LayoutContext* layoutContext) {
  PPTWriter writer(&context, &doc, options, layoutContext);

  XMLBuilder body(false, 2, 0, 16384);
  writer.writeDocument(body);
  std::string bodyContent = body.release();

  std::string slide;
  slide.reserve(2048 + bodyContent.size());
  slide += "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>";
  slide +=
      "<p:sld xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
      "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
      "xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\">";
  slide += "<p:cSld><p:spTree>";
  slide += "<p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr>";
  slide +=
      "<p:grpSpPr><a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/>"
      "<a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/></a:xfrm></p:grpSpPr>";
  slide += bodyContent;
  slide += "</p:spTree></p:cSld>";
  slide += "<p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr>";
  slide += "</p:sld>";
  return slide;
}

// One serialized slide: the slide XML plus the media context that XML
// references. The context is kept alive because WriteZipEntries streams the
// slide's media (and its slideN.xml.rels) out of it; the LayoutContext that
// produced the XML is short-lived and freed as soon as the XML is built.
struct SlideBuild {
  std::string xml;
  std::unique_ptr<PPTWriterContext> context;
};

PPTExportOptions NormalizePPTExportOptions(const PPTExportOptions& options) {
  PPTExportOptions result = {};
  result.convertTextToPath = ReadExportOption(
      options, offsetof(PPTExportOptions, convertTextToPath), result.convertTextToPath);
  result.ignoreGlyphRuns = ReadExportOption(options, offsetof(PPTExportOptions, ignoreGlyphRuns),
                                            result.ignoreGlyphRuns);
  result.bridgeContours =
      ReadExportOption(options, offsetof(PPTExportOptions, bridgeContours), result.bridgeContours);
  result.resolveModifiers = ReadExportOption(options, offsetof(PPTExportOptions, resolveModifiers),
                                             result.resolveModifiers);
  result.bakeUnsupported = ReadExportOption(options, offsetof(PPTExportOptions, bakeUnsupported),
                                            result.bakeUnsupported);
  result.rasterScale =
      ReadExportOption(options, offsetof(PPTExportOptions, rasterScale), result.rasterScale);
  result.fontConfig =
      ReadExportOption(options, offsetof(PPTExportOptions, fontConfig), result.fontConfig);
  return result;
}

// Serializes every document into its own slide. Returns an empty vector when the
// input is invalid (empty list, nullptr entry, unresolved import, or a newly
// reported layout error) so callers can bail out. A structurally valid document
// with no visible content is intentionally retained as a blank slide. Each
// slide's media numbering is offset by the running image total so all slides can
// share the single ppt/media/ directory without file-name collisions.
std::vector<SlideBuild> BuildSlides(const std::vector<PAGXDocument*>& documents,
                                    const PPTExportOptions& options, std::string* errorMsg) {
  std::vector<SlideBuild> slides;
  if (documents.empty()) {
    return slides;
  }
  // Reject every declared target view before laying out any page. ToFile() and ToData() both go
  // through here, so a rejection cannot leave earlier pages partially laid out or let the two
  // entry points disagree about which documents are exportable.
  for (auto* doc : documents) {
    if (doc != nullptr) {
      std::vector<std::string> channelErrors = {};
      if (!ValidateNodeChannels(*doc, &channelErrors, nullptr)) {
        if (errorMsg != nullptr && !channelErrors.empty()) {
          *errorMsg = channelErrors.front();
        }
        return {};
      }
      std::string outputViewError;
      if (!CheckOutputViewExportSupport(*doc, "PPT", &outputViewError)) {
        if (errorMsg != nullptr) {
          *errorMsg = std::move(outputViewError);
        }
        return {};
      }
    }
  }
  slides.reserve(documents.size());
  int imageBase = 0;
  for (auto* doc : documents) {
    if (doc == nullptr) {
      return {};
    }
    auto errorCount = doc->errors.size();
    if (!doc->isLayoutApplied()) {
      doc->applyLayout();
    }
    // applyLayout reports structural failures (for example, a cyclic external
    // composition) through the document's error list. Do not silently turn the
    // failed document into an empty slide while returning success for the deck.
    if (!doc->isLayoutApplied() || doc->hasUnresolvedImports() ||
        doc->errors.size() != errorCount) {
      return {};
    }
    SlideBuild slide;
    slide.context = std::make_unique<PPTWriterContext>(imageBase);
    // The LayoutContext only backs the writer while the slide XML is produced;
    // once BuildSlideXml returns the XML is self-contained, so scope it to this
    // iteration instead of holding one per slide alive for the whole deck.
    auto layoutContext = std::make_unique<LayoutContext>(options.fontConfig);
    slide.xml = BuildSlideXml(*doc, options, *slide.context, layoutContext.get());
    imageBase += static_cast<int>(slide.context->images().size());
    slides.push_back(std::move(slide));
  }
  return slides;
}

// Writes every OOXML part (boilerplate XML + per-slide XML + media) into the
// already-opened zip handle. `slideW` / `slideH` are the deck-wide slide size
// taken from the first document. Returns false on the first write failure so
// callers can discard the partial archive.
bool WriteZipEntries(zipFile zf, const std::vector<SlideBuild>& slides, float slideW,
                     float slideH) {
  size_t slideCount = slides.size();
  bool hasPNG = false;
  bool hasJPEG = false;
  for (const auto& slide : slides) {
    hasPNG = hasPNG || slide.context->hasPNG();
    hasJPEG = hasJPEG || slide.context->hasJPEG();
  }

  bool ok = true;
  ok = ok &&
       AddZipString(zf, "[Content_Types].xml", GenerateContentTypes(hasPNG, hasJPEG, slideCount));
  ok = ok && AddZipString(zf, "_rels/.rels", GenerateRootRels());
  ok = ok &&
       AddZipString(zf, "ppt/presentation.xml", GeneratePresentation(slideW, slideH, slideCount));
  ok = ok &&
       AddZipString(zf, "ppt/_rels/presentation.xml.rels", GeneratePresentationRels(slideCount));
  for (size_t i = 0; i < slideCount && ok; i++) {
    std::string n = std::to_string(i + 1);
    std::string slidePath = "ppt/slides/slide" + n + ".xml";
    std::string slideRelsPath = "ppt/slides/_rels/slide" + n + ".xml.rels";
    ok = ok && AddZipString(zf, slidePath.c_str(), slides[i].xml);
    ok = ok && AddZipString(zf, slideRelsPath.c_str(), GenerateSlideRels(*slides[i].context));
  }
  ok = ok && AddZipString(zf, "ppt/slideMasters/slideMaster1.xml", GenerateSlideMaster());
  ok = ok &&
       AddZipString(zf, "ppt/slideMasters/_rels/slideMaster1.xml.rels", GenerateSlideMasterRels());
  ok = ok && AddZipString(zf, "ppt/slideLayouts/slideLayout1.xml", GenerateSlideLayout());
  ok = ok &&
       AddZipString(zf, "ppt/slideLayouts/_rels/slideLayout1.xml.rels", GenerateSlideLayoutRels());
  ok = ok && AddZipString(zf, "ppt/theme/theme1.xml", GenerateTheme());
  ok = ok && AddZipString(zf, "ppt/presProps.xml", GeneratePresProps());
  ok = ok && AddZipString(zf, "ppt/viewProps.xml", GenerateViewProps());
  ok = ok && AddZipString(zf, "ppt/tableStyles.xml", GenerateTableStyles());
  ok = ok && AddZipString(zf, "docProps/core.xml", GenerateCoreProps());
  ok = ok && AddZipString(zf, "docProps/app.xml", GenerateAppProps(slideCount));

  for (const auto& slide : slides) {
    for (const auto& img : slide.context->images()) {
      if (!ok) {
        break;
      }
      if (img.cachedData && img.cachedData->size() > 0) {
        // minizip's zipWriteInFileInZip takes a 32-bit length. Reject entries
        // that would be silently truncated rather than writing a corrupt PPTX.
        if (img.cachedData->size() > std::numeric_limits<unsigned>::max()) {
          ok = false;
          break;
        }
        ok = AddZipEntry(zf, img.mediaPath.c_str(), img.cachedData->bytes(),
                         static_cast<unsigned>(img.cachedData->size()));
      }
    }
    if (!ok) {
      break;
    }
  }
  return ok;
}

}  // namespace

//==============================================================================
// PPTExporter::ToFile
//==============================================================================

bool PPTExporter::ToFile(const std::vector<PAGXDocument*>& documents, const std::string& filePath,
                         const Options& options) {
  auto normalized = NormalizePPTExportOptions(options);
  auto slides = BuildSlides(documents, normalized, nullptr);
  if (slides.empty()) {
    return false;
  }

  // Write ZIP via minizip
  zipFile zf = zipOpen(filePath.c_str(), APPEND_STATUS_CREATE);
  if (!zf) {
    return false;
  }

  bool ok = WriteZipEntries(zf, slides, documents.front()->width, documents.front()->height);

  if (!ok) {
    zipClose(zf, nullptr);
    // zipOpen(APPEND_STATUS_CREATE) created the file on disk before any entry
    // was written, so a mid-write failure leaves a partially built (invalid)
    // archive behind. Delete it so the caller doesn't see a corrupt PPTX.
    std::remove(filePath.c_str());
    return false;
  }
  if (zipClose(zf, nullptr) != ZIP_OK) {
    std::remove(filePath.c_str());
    return false;
  }
  return true;
}

//==============================================================================
// PPTExporter::ToData
//==============================================================================

std::shared_ptr<Data> PPTExporter::ToData(const std::vector<PAGXDocument*>& documents,
                                          const Options& options, std::string* errorMsg) {
  auto normalized = NormalizePPTExportOptions(options);
  std::string buildError;
  auto slides = BuildSlides(documents, normalized, &buildError);
  if (slides.empty()) {
    if (errorMsg) {
      *errorMsg = buildError.empty() ? "failed to build PPTX slides from the supplied documents."
                                     : buildError;
    }
    return nullptr;
  }

  // Assemble the archive into a growable RAM buffer instead of a file on disk.
  MemZipBuffer memBuffer;
  zlib_filefunc_def fileFunc = MakeMemZipFileFunc(&memBuffer);
  zipFile zf = zipOpen2("in-memory.pptx", APPEND_STATUS_CREATE, nullptr, &fileFunc);
  if (!zf) {
    if (errorMsg) {
      *errorMsg = "failed to create the in-memory PPTX archive.";
    }
    return nullptr;
  }

  bool ok = WriteZipEntries(zf, slides, documents.front()->width, documents.front()->height);
  bool closeOK = zipClose(zf, nullptr) == ZIP_OK;
  if (!ok) {
    if (errorMsg) {
      *errorMsg = "failed to write the in-memory PPTX archive.";
    }
    return nullptr;
  }
  if (!closeOK) {
    if (errorMsg) {
      *errorMsg = "failed to close the in-memory PPTX archive.";
    }
    return nullptr;
  }

  size_t size = memBuffer.size();
  return Data::MakeAdopt(memBuffer.release(), size);
}

}  // namespace pagx
