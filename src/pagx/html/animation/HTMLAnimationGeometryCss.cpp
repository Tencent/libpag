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

#include "pagx/html/animation/HTMLAnimationGeometryCss.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <unordered_map>
#include <vector>
#include "base/utils/MathUtil.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/StringParser.h"

namespace pagx {
namespace html_animation {

std::string RebuildAnimatedPathSVGString(const Path* pathNode,
                                         const std::unordered_map<size_t, const Channel*>& xChs,
                                         const std::unordered_map<size_t, const Channel*>& yChs,
                                         Frame frame, const BundleChannelSet& chSet,
                                         const Matrix& transform) {
  if (pathNode == nullptr || pathNode->data == nullptr || pathNode->data->isEmpty()) {
    return "";
  }
  const PathData& base = *pathNode->data;
  const auto& verbs = base.verbs();
  std::vector<Point> pts = base.points();
  for (const auto& kv : xChs) {
    if (kv.first < pts.size()) {
      pts[kv.first].x = EvalFloatChannel(chSet, kv.second, frame, pts[kv.first].x);
    }
  }
  for (const auto& kv : yChs) {
    if (kv.first < pts.size()) {
      pts[kv.first].y = EvalFloatChannel(chSet, kv.second, frame, pts[kv.first].y);
    }
  }
  // The path's own placement applies inside the mask subtree, so it must be composed before the
  // mask transform: maskMatrix * pathLocal. Applying them one after another in the wrong order
  // offsets the geometry whenever both are non-identity.
  auto pathPos = pathNode->renderPosition();
  float pathScale = pathNode->renderScale();
  Matrix pathLocal = Matrix::Translate(pathPos.x, pathPos.y) * Matrix::Scale(pathScale, pathScale);
  Matrix combined = transform * pathLocal;
  if (!combined.isIdentity()) {
    for (auto& pt : pts) {
      pt = combined.mapPoint(pt);
    }
  }
  PathData rebuilt = PathDataFromSVGString("");
  size_t ptIdx = 0;
  for (auto verb : verbs) {
    switch (verb) {
      case PathVerb::Move:
        if (ptIdx < pts.size()) {
          rebuilt.moveTo(pts[ptIdx].x, pts[ptIdx].y);
          ptIdx += 1;
        }
        break;
      case PathVerb::Line:
        if (ptIdx < pts.size()) {
          rebuilt.lineTo(pts[ptIdx].x, pts[ptIdx].y);
          ptIdx += 1;
        }
        break;
      case PathVerb::Quad:
        if (ptIdx + 1 < pts.size()) {
          rebuilt.quadTo(pts[ptIdx].x, pts[ptIdx].y, pts[ptIdx + 1].x, pts[ptIdx + 1].y);
          ptIdx += 2;
        }
        break;
      case PathVerb::Cubic:
        if (ptIdx + 2 < pts.size()) {
          rebuilt.cubicTo(pts[ptIdx].x, pts[ptIdx].y, pts[ptIdx + 1].x, pts[ptIdx + 1].y,
                          pts[ptIdx + 2].x, pts[ptIdx + 2].y);
          ptIdx += 3;
        }
        break;
      case PathVerb::Close:
        rebuilt.close();
        break;
    }
  }
  // Reversed paths wind the other way; the mask fill rule depends on it, and the static path string
  // (GetPathSVGString) applies the same reversal.
  if (pathNode->reversed) {
    PathData reversedData = PathDataFromSVGString("");
    ReversePathData(rebuilt, reversedData);
    return PathDataToSVGString(reversedData);
  }
  return PathDataToSVGString(rebuilt);
}

// The transform a rebuilt path carries: the mask's own matrix, then the flattened Group's. A
// clip-path has no matrix of its own, so both have to be baked into the generated coordinates.
Matrix PathRebuildMatrix(const BundleChannelSet& chSet) {
  return chSet.hasShapeMatrix ? chSet.maskMatrix * chSet.shapeMatrix : chSet.maskMatrix;
}

namespace {

// The rectangle's per-frame corner radii in [top-left, top-right, bottom-right, bottom-left]
// order. Missing channels fall back to the authored resolved radii so partial corner animations
// keep the remaining corners at their static values.
std::array<float, 4> ResolveRectangleRadii(const Rectangle* rect, const BundleChannelSet& chSet,
                                           Frame t) {
  std::array<float, 4> radii = rect->resolvedRoundness();
  if (chSet.roundnessCh != nullptr) {
    float roundness = EvalFloatChannel(chSet, chSet.roundnessCh, t, rect->roundness);
    return NormalizedRectangleRadii({roundness, roundness, roundness, roundness});
  }
  radii[0] = EvalFloatChannel(chSet, chSet.topLeftRadiusCh, t, radii[0]);
  radii[1] = EvalFloatChannel(chSet, chSet.topRightRadiusCh, t, radii[1]);
  radii[2] = EvalFloatChannel(chSet, chSet.bottomRightRadiusCh, t, radii[2]);
  radii[3] = EvalFloatChannel(chSet, chSet.bottomLeftRadiusCh, t, radii[3]);
  return NormalizedRectangleRadii(radii);
}

bool HasCornerRadiusChannels(const BundleChannelSet& chSet) {
  return chSet.topLeftRadiusCh != nullptr || chSet.topRightRadiusCh != nullptr ||
         chSet.bottomRightRadiusCh != nullptr || chSet.bottomLeftRadiusCh != nullptr;
}

// The outer contour of an outside-stroke clip: the shape's current bounds grown by the stroke
// padding, so the evenodd contour keeps covering the stroke as the shape moves or resizes.
std::string StrokeClipOuterPath(const Point& center, float width, float height, float pad) {
  float left = center.x - width * 0.5f - pad;
  float top = center.y - height * 0.5f - pad;
  float right = center.x + width * 0.5f + pad;
  float bottom = center.y + height * 0.5f + pad;
  return "M" + CssFloatToString(left) + "," + CssFloatToString(top) + "H" +
         CssFloatToString(right) + "V" + CssFloatToString(bottom) + "H" + CssFloatToString(left) +
         "Z";
}

// The `d` route of a RoundCorner: the radius reshapes the outline, so every stop rewrites the path
// with that frame's radius. Geometry channels on the same shape feed the same rewrite.
void EmitRoundCornerPathCss(const BundleChannelSet& chSet, Frame t, std::string& decls,
                            bool& movesExtent) {
  GeometryOverrides overrides = {};
  NodeType shapeType = chSet.roundCornerShape->nodeType();
  if (shapeType == NodeType::Rectangle) {
    auto* rect = static_cast<const Rectangle*>(chSet.roundCornerShape);
    auto size = rect->renderSize();
    auto pos = rect->renderPosition();
    // A position channel is authored in the node's own space while renderPosition() folds in the
    // layout slot, so the frame applies the delta.
    pos.x += EvalFloatChannel(chSet, chSet.geometryPosXCh, t, rect->position.x) - rect->position.x;
    pos.y += EvalFloatChannel(chSet, chSet.geometryPosYCh, t, rect->position.y) - rect->position.y;
    overrides.hasPosition = true;
    overrides.position = pos;
    overrides.hasSize = true;
    overrides.width = EvalFloatChannel(chSet, chSet.geometryWidthCh, t, size.width);
    overrides.height = EvalFloatChannel(chSet, chSet.geometryHeightCh, t, size.height);
    overrides.hasRoundness = true;
    overrides.roundness = ResolveRectangleRadii(rect, chSet, t);
  }
  PathData raw = PathDataFromSVGString("");
  bool forceSmoothCurves =
      shapeType == NodeType::Rectangle &&
      static_cast<const Rectangle*>(chSet.roundCornerShape)->resolvedSmoothness() > 0.0f;
  GeoToPathData(chSet.roundCornerShape, shapeType, raw, &overrides, forceSmoothCurves);
  float radius = EvalFloatChannel(chSet, chSet.roundCornerCh, t, chSet.roundCornerTarget->radius);
  // A zero radius keeps the sharp outline - all line segments - while a rounded one emits cubics,
  // and CSS only interpolates `d` between paths of the same segment structure. A radius animation
  // starting at 0 therefore stepped from sharp to fully rounded instead of easing; a sub-pixel
  // radius is the same outline to the eye and keeps the structure.
  constexpr float MIN_INTERPOLABLE_RADIUS = 0.01f;
  PathData rounded = PathDataFromSVGString("");
  ApplyRoundCorner(raw, std::max(radius, MIN_INTERPOLABLE_RADIUS), rounded);
  // A flattened Group leaves its matrix in the static path data instead of on the tag.
  std::string d = chSet.hasShapeMatrix ? TransformPathDataToSVG(rounded, chSet.shapeMatrix)
                                       : PathDataToSVGString(rounded);
  if (chSet.strokeClipOutside) {
    d = StrokeClipOuterPath(overrides.position, overrides.width, overrides.height,
                            chSet.strokeClipPad) +
        d;
  }
  AppendCssDecl(decls, "d", "path(\"" + d + "\")");
  movesExtent = true;
}

// Every Polystar channel of this frame, on top of the authored pose.
PolystarValues ResolvePolystarValues(const Polystar* star, const BundleChannelSet& chSet, Frame t) {
  PolystarValues values = PolystarValuesFrom(star);
  // A Polygon quantises its point count (5.1 and 5.9 draw the same polygon), but a Star keeps the
  // fraction: `BuildPolystarPath` turns the decimal part into a shortened last vertex and the
  // runtime passes the float through, so flooring here changed a star's outline even when only its
  // radius was animated.
  values.pointCount = EvalFloatChannel(chSet, chSet.starPointCountCh, t, values.pointCount);
  if (star->type == PolystarType::Polygon) {
    values.pointCount = std::floor(values.pointCount);
  }
  values.outerRadius = EvalFloatChannel(chSet, chSet.starOuterRadiusCh, t, values.outerRadius);
  values.innerRadius = EvalFloatChannel(chSet, chSet.starInnerRadiusCh, t, values.innerRadius);
  values.outerRoundness =
      EvalFloatChannel(chSet, chSet.starOuterRoundnessCh, t, values.outerRoundness);
  values.innerRoundness =
      EvalFloatChannel(chSet, chSet.starInnerRoundnessCh, t, values.innerRoundness);
  values.rotation = EvalFloatChannel(chSet, chSet.starRotationCh, t, values.rotation);
  // The position channel is authored in the element's own space, while the outline is built from
  // renderPosition() (which folds in the layout slot), so the frame applies the delta.
  values.centerX +=
      EvalFloatChannel(chSet, chSet.starPosXCh, t, star->position.x) - star->position.x;
  values.centerY +=
      EvalFloatChannel(chSet, chSet.starPosYCh, t, star->position.y) - star->position.y;
  return values;
}

// Position and rotation are a rigid move of the whole outline, so they ride on `transform` and leave
// `d` untouched: two stops then describe a linear slide exactly, instead of the sampled per-point
// path rewrite a baked outline would need. A flattened Group's matrix is baked into the static `d`,
// so there the outline has to be rebuilt in that space instead: a group-local translate would no
// longer land the shape where the static outline put it.
void AppendPolystarRigidMove(const BundleChannelSet& chSet, PolystarValues& values,
                             std::string& decls, bool& needsZeroOrigin) {
  if (chSet.hasShapeMatrix) {
    return;
  }
  std::string transform;
  double centerX = values.centerX;
  double centerY = values.centerY;
  double rotation = values.rotation;
  values.centerX = 0.0f;
  values.centerY = 0.0f;
  values.rotation = 0.0f;
  if (!FloatNearlyZero(static_cast<float>(centerX)) ||
      !FloatNearlyZero(static_cast<float>(centerY))) {
    transform = "translate(" + CssFloatToString(static_cast<float>(centerX)) + "px, " +
                CssFloatToString(static_cast<float>(centerY)) + "px)";
  }
  if (!FloatNearlyZero(static_cast<float>(rotation))) {
    if (!transform.empty()) {
      transform += ' ';
    }
    transform += "rotate(" + CssFloatToString(static_cast<float>(rotation)) + "deg)";
  }
  if (!transform.empty()) {
    AppendCssDecl(decls, "transform", transform);
    needsZeroOrigin = true;
  }
}

void EmitPolystarCss(const BundleChannelSet& chSet, const Polystar* star, Frame t,
                     std::string& decls, bool& needsZeroOrigin, bool& movesExtent) {
  if (!chSet.hasPolystarGeometry) {
    return;
  }
  PolystarValues values = ResolvePolystarValues(star, chSet, t);
  AppendPolystarRigidMove(chSet, values, decls, needsZeroOrigin);
  // An animated roundness keeps the curve structure at every stop, so two keys describe the whole
  // bend: the handles are affine in the roundness, and a zero-roundness cubic collapses onto the
  // straight edge it would draw otherwise.
  const bool forceCurves =
      chSet.starOuterRoundnessCh != nullptr || chSet.starInnerRoundnessCh != nullptr;
  std::string d = BuildPolystarPath(star, values, forceCurves);
  if (!d.empty() && chSet.hasShapeMatrix) {
    // The flattened Group's matrix sits in the static `d`, so the rebuilt outline carries it too.
    d = TransformPathDataToSVG(PathDataFromSVGString(d), chSet.shapeMatrix);
  }
  if (!d.empty()) {
    AppendCssDecl(decls, "d", "path(\"" + d + "\")");
    movesExtent = true;
  }
}

// A RoundCorner on a Rectangle that still paints as a div costs one CSS length, so it runs on the
// same div as the box's own geometry channels. An animated corner always emits the shape as a
// <path> - `d` and `rx` are not interchangeable once the corner geometry moves - so that case is
// handled by the `d` route above, and a div is the only tag left here.
void EmitRoundCornerBoxCss(const BundleChannelSet& chSet, const Rectangle* rect, Frame t,
                           std::string& decls, bool& movesExtent) {
  auto size = rect->renderSize();
  float width = EvalFloatChannel(chSet, chSet.geometryWidthCh, t, size.width);
  float height = EvalFloatChannel(chSet, chSet.geometryHeightCh, t, size.height);
  float radius = EvalFloatChannel(chSet, chSet.roundCornerCh, t, chSet.roundCornerTarget->radius);
  auto radii = ResolveRectangleRadii(rect, chSet, t);
  // The runtime's corner effect only rounds sharp (line-to-line) joins, so it does nothing once a
  // corner already carries an authored radius.
  for (auto& corner : radii) {
    corner = std::max(0.0f, corner > 0.0f ? corner : radius);
  }
  if (IsUniformRoundness(radii)) {
    radii = {std::min(radii[0], std::min(width, height) * 0.5f),
             std::min(radii[1], std::min(width, height) * 0.5f),
             std::min(radii[2], std::min(width, height) * 0.5f),
             std::min(radii[3], std::min(width, height) * 0.5f)};
  }
  AppendCssDecl(decls, "border-radius", RectangleRadiiToCss(radii));
  if (chSet.geometryWidthCh != nullptr || chSet.geometryHeightCh != nullptr ||
      chSet.geometryPosXCh != nullptr || chSet.geometryPosYCh != nullptr) {
    auto pos = rect->renderPosition();
    pos.x += EvalFloatChannel(chSet, chSet.geometryPosXCh, t, rect->position.x) - rect->position.x;
    pos.y += EvalFloatChannel(chSet, chSet.geometryPosYCh, t, rect->position.y) - rect->position.y;
    AppendCssDecl(decls, "left", CssFloatToString(pos.x - width * 0.5f) + "px");
    AppendCssDecl(decls, "top", CssFloatToString(pos.y - height * 0.5f) + "px");
    AppendCssDecl(decls, "width", CssFloatToString(width) + "px");
    AppendCssDecl(decls, "height", CssFloatToString(height) + "px");
    movesExtent = true;
  }
}

// The static centre and extent of a box shape, with the position channels applied as a delta.
struct BoxGeometry {
  Point center = {};
  float staticWidth = 0.0f;
  float staticHeight = 0.0f;
};

BoxGeometry ResolveBoxGeometry(const Node* host, NodeType type, const BundleChannelSet& chSet,
                               Frame t) {
  BoxGeometry box = {};
  if (type == NodeType::Rectangle) {
    auto* rect = static_cast<const Rectangle*>(host);
    box.center = rect->renderPosition();
    box.staticWidth = rect->renderSize().width;
    box.staticHeight = rect->renderSize().height;
    // A position channel is authored in the node's own space while renderPosition() folds in the
    // layout slot, so the frame applies the delta.
    if (chSet.geometryPosXCh != nullptr) {
      float x = std::isnan(rect->position.x) ? box.center.x : rect->position.x;
      box.center.x += EvalFloatChannel(chSet, chSet.geometryPosXCh, t, x) - x;
    }
    if (chSet.geometryPosYCh != nullptr) {
      float y = std::isnan(rect->position.y) ? box.center.y : rect->position.y;
      box.center.y += EvalFloatChannel(chSet, chSet.geometryPosYCh, t, y) - y;
    }
  } else {
    auto* ellipse = static_cast<const Ellipse*>(host);
    box.center = ellipse->renderPosition();
    box.staticWidth = ellipse->renderSize().width;
    box.staticHeight = ellipse->renderSize().height;
    box.center.x +=
        EvalFloatChannel(chSet, chSet.geometryPosXCh, t, ellipse->position.x) - ellipse->position.x;
    box.center.y +=
        EvalFloatChannel(chSet, chSet.geometryPosYCh, t, ellipse->position.y) - ellipse->position.y;
  }
  return box;
}

bool HasBoxGeometryChannels(const BundleChannelSet& chSet) {
  return chSet.geometryWidthCh != nullptr || chSet.geometryHeightCh != nullptr ||
         chSet.geometryPosXCh != nullptr || chSet.geometryPosYCh != nullptr;
}

void EmitRectangleBoxCss(const Rectangle* rect, const std::string& tagName,
                         const BundleChannelSet& chSet, const BoxGeometry& box, Frame t,
                         std::string& decls, bool& movesExtent) {
  const bool hasGeometryChannels = HasBoxGeometryChannels(chSet);
  const bool hasCornerChannels = HasCornerRadiusChannels(chSet);
  const bool hasRoundnessChannel = chSet.roundnessCh != nullptr || hasCornerChannels;
  if (tagName == "path") {
    if (!hasGeometryChannels && !hasRoundnessChannel) {
      return;
    }
    GeometryOverrides overrides = {};
    overrides.hasPosition = true;
    overrides.position = box.center;
    overrides.hasSize = true;
    overrides.width = EvalFloatChannel(chSet, chSet.geometryWidthCh, t, box.staticWidth);
    overrides.height = EvalFloatChannel(chSet, chSet.geometryHeightCh, t, box.staticHeight);
    overrides.hasRoundness = true;
    overrides.roundness = ResolveRectangleRadii(rect, chSet, t);
    PathData pathData = PathDataFromSVGString("");
    GeoToPathData(rect, NodeType::Rectangle, pathData, &overrides, true);
    std::string d = chSet.hasShapeMatrix ? TransformPathDataToSVG(pathData, chSet.shapeMatrix)
                                         : PathDataToSVGString(pathData);
    if (chSet.strokeClipOutside) {
      d = StrokeClipOuterPath(box.center, overrides.width, overrides.height, chSet.strokeClipPad) +
          d;
    }
    AppendCssDecl(decls, "d", "path(\"" + d + "\")");
    movesExtent = true;
    return;
  }
  float width = EvalFloatChannel(chSet, chSet.geometryWidthCh, t, box.staticWidth);
  float height = EvalFloatChannel(chSet, chSet.geometryHeightCh, t, box.staticHeight);
  if (tagName == "div" && rect->resolvedSmoothness() > 0.0f &&
      (hasRoundnessChannel || chSet.geometryWidthCh || chSet.geometryHeightCh)) {
    AppendCssDecl(decls, "clip-path",
                  RectangleClipPath(rect, width, height, ResolveRectangleRadii(rect, chSet, t)));
  } else if (hasRoundnessChannel) {
    auto radii = ResolveRectangleRadii(rect, chSet, t);
    if (tagName == "rect") {
      if (chSet.roundnessCh != nullptr) {
        auto scaled = ScaledRectangleRadii(radii, width, height);
        AppendCssDecl(decls, "rx", CssFloatToString(scaled[0]) + "px");
        AppendCssDecl(decls, "ry", CssFloatToString(scaled[0]) + "px");
      }
    } else {
      AppendCssDecl(decls, "border-radius", RectangleRadiiToCss(radii));
    }
  }
  if (!hasGeometryChannels) {
    return;
  }
  // PAGX sizes shapes around their center. The CSS div/rect has a top-left origin, so the left/x
  // coordinate must move by half of the width delta to keep that center fixed.
  AppendCssDecl(decls, tagName == "rect" ? "x" : "left",
                CssFloatToString(box.center.x - width * 0.5f) + "px");
  AppendCssDecl(decls, tagName == "rect" ? "y" : "top",
                CssFloatToString(box.center.y - height * 0.5f) + "px");
  AppendCssDecl(decls, "width", CssFloatToString(width) + "px");
  AppendCssDecl(decls, "height", CssFloatToString(height) + "px");
  movesExtent = true;
}

void EmitEllipseBoxCss(const std::string& tagName, const BundleChannelSet& chSet,
                       const BoxGeometry& box, Frame t, std::string& decls, bool& movesExtent) {
  if (!HasBoxGeometryChannels(chSet)) {
    return;
  }
  float width = EvalFloatChannel(chSet, chSet.geometryWidthCh, t, box.staticWidth);
  float height = EvalFloatChannel(chSet, chSet.geometryHeightCh, t, box.staticHeight);
  if (tagName == "ellipse") {
    AppendCssDecl(decls, "cx", CssFloatToString(box.center.x) + "px");
    AppendCssDecl(decls, "cy", CssFloatToString(box.center.y) + "px");
    AppendCssDecl(decls, "rx", CssFloatToString(width * 0.5f) + "px");
    AppendCssDecl(decls, "ry", CssFloatToString(height * 0.5f) + "px");
    movesExtent = true;
    return;
  }
  AppendCssDecl(decls, tagName == "rect" ? "x" : "left",
                CssFloatToString(box.center.x - width * 0.5f) + "px");
  AppendCssDecl(decls, tagName == "rect" ? "y" : "top",
                CssFloatToString(box.center.y - height * 0.5f) + "px");
  AppendCssDecl(decls, "width", CssFloatToString(width) + "px");
  AppendCssDecl(decls, "height", CssFloatToString(height) + "px");
  movesExtent = true;
}

// Everything below rebuilds a box shape; a modifier host (the RoundCorner above) or any other node
// type has nothing to emit here.
void EmitBoxCss(const Node* host, NodeType type, const BundleChannelSet& chSet,
                const std::string& tagName, Frame t, std::string& decls, bool& movesExtent) {
  if (type != NodeType::Rectangle && type != NodeType::Ellipse) {
    return;
  }
  BoxGeometry box = ResolveBoxGeometry(host, type, chSet, t);
  if (type == NodeType::Rectangle) {
    EmitRectangleBoxCss(static_cast<const Rectangle*>(host), tagName, chSet, box, t, decls,
                        movesExtent);
    return;
  }
  EmitEllipseBoxCss(tagName, chSet, box, t, decls, movesExtent);
}

}  // namespace

static std::array<float, 4> EvaluateRectangleStopRadii(const Rectangle* rect,
                                                       const BundleChannelSet& channels, Frame t,
                                                       const Size& size, float smoothness,
                                                       bool* constrained) {
  auto radii = ResolveRectangleRadii(rect, channels, t);
  float width = EvalFloatChannel(channels, channels.geometryWidthCh, t, size.width);
  float height = EvalFloatChannel(channels, channels.geometryHeightCh, t, size.height);
  auto metrics = ResolveRectangleCorners(radii, smoothness, width, height);
  if (metrics.radii != radii) {
    *constrained = true;
  }
  if (smoothness > 0.0f && metrics.smoothness < smoothness) {
    *constrained = true;
  }
  return metrics.radii;
}

static void EvaluateRectangleStopOutline(const Rectangle* rect, const BundleChannelSet& channels,
                                         Frame t, const Size& size, PathData* path) {
  GeometryOverrides overrides = {};
  overrides.hasPosition = true;
  overrides.position = rect->renderPosition();
  overrides.hasSize = true;
  overrides.width = EvalFloatChannel(channels, channels.geometryWidthCh, t, size.width);
  overrides.height = EvalFloatChannel(channels, channels.geometryHeightCh, t, size.height);
  overrides.hasRoundness = true;
  overrides.roundness = ResolveRectangleRadii(rect, channels, t);
  GeoToPathData(rect, NodeType::Rectangle, *path, &overrides, true);
}

static bool RectangleOutlineDepartsFromChord(const PathData& first, const PathData& middle,
                                             const PathData& last, double fraction) {
  const auto& a = first.points();
  const auto& b = middle.points();
  const auto& c = last.points();
  if (a.size() != b.size() || a.size() != c.size()) {
    return true;
  }
  constexpr float OUTLINE_TOLERANCE = 0.01f;
  for (size_t i = 0; i < b.size(); i++) {
    float expectedX = static_cast<float>(a[i].x + (c[i].x - a[i].x) * fraction);
    float expectedY = static_cast<float>(a[i].y + (c[i].y - a[i].y) * fraction);
    if (std::abs(expectedX - b[i].x) > OUTLINE_TOLERANCE ||
        std::abs(expectedY - b[i].y) > OUTLINE_TOLERANCE) {
      return true;
    }
  }
  return false;
}

void PlanRectanglePathStops(const DomTargetBundle& bundle, const BundleTimingInfo& timing,
                            BundleChannelSet& channels) {
  if (bundle.primaryHost == nullptr || bundle.primaryHost->nodeType() != NodeType::Rectangle ||
      channels.pausedFrame >= 0 || (channels.propertyGroups & 2) == 0 ||
      (!HasCornerRadiusChannels(channels) && channels.roundnessCh == nullptr &&
       channels.geometryWidthCh == nullptr && channels.geometryHeightCh == nullptr)) {
    return;
  }
  auto* rect = static_cast<const Rectangle*>(bundle.primaryHost);
  auto size = rect->renderSize();
  const float smoothness = rect->resolvedSmoothness();
  const Frame start = timing.bundleShiftFrames;
  const Frame end = start + timing.effectiveDuration;
  auto& stops = channels.keyTimes;
  stops.insert(start);
  stops.insert(end);
  for (auto it = stops.find(start); *it < end;) {
    Frame left = *it;
    Frame right = *std::next(it);
    if (right - left <= 1) {
      ++it;
      continue;
    }
    auto easing = channels.stopEasings.find(left);
    auto type = easing == channels.stopEasings.end() ? KeyframeInterpolationType::Linear
                                                     : easing->second.type;
    if (type == KeyframeInterpolationType::Hold || type == KeyframeInterpolationType::None) {
      ++it;
      continue;
    }
    bool constrained = false;
    auto first = EvaluateRectangleStopRadii(rect, channels, left, size, smoothness, &constrained);
    auto last = EvaluateRectangleStopRadii(rect, channels, right, size, smoothness, &constrained);
    Frame mid = left + (right - left) / 2;
    auto middle = EvaluateRectangleStopRadii(rect, channels, mid, size, smoothness, &constrained);
    const double fraction = static_cast<double>(mid - left) / (right - left);
    bool outlineNonlinear = false;
    if (smoothness > 0.0f) {
      PathData firstOutline = PathDataFromSVGString("");
      PathData middleOutline = PathDataFromSVGString("");
      PathData lastOutline = PathDataFromSVGString("");
      EvaluateRectangleStopOutline(rect, channels, left, size, &firstOutline);
      EvaluateRectangleStopOutline(rect, channels, mid, size, &middleOutline);
      EvaluateRectangleStopOutline(rect, channels, right, size, &lastOutline);
      outlineNonlinear =
          RectangleOutlineDepartsFromChord(firstOutline, middleOutline, lastOutline, fraction);
    }
    if (type == KeyframeInterpolationType::Bezier) {
      if (!constrained && !outlineNonlinear) {
        ++it;
        continue;
      }
      // Subdividing an eased segment must not replay its full curve on the first piece.
      constexpr Frame MAX_PIECES = 64;
      Frame pieces = std::min(right - left, MAX_PIECES);
      for (Frame i = 1; i < pieces; ++i) {
        AddBoundedSample(
            stops,
            left + static_cast<Frame>(std::llround(static_cast<double>(right - left) * i / pieces)),
            end);
      }
      if (*std::next(it) != right) {
        channels.stopEasings.erase(easing);
      }
      it = stops.find(right);
      continue;
    }
    // A linear radius can hit an edge partway through the interval. Split only where the
    // constrained outline departs from the chord, then check both halves against the same bound.
    constexpr double RADIUS_TOLERANCE = 0.01;
    bool radiusDeparts = false;
    for (size_t i = 0; i < middle.size(); ++i) {
      if (std::abs(first[i] + (last[i] - first[i]) * fraction - middle[i]) > RADIUS_TOLERANCE) {
        radiusDeparts = true;
        break;
      }
    }
    if (radiusDeparts || outlineNonlinear) {
      AddBoundedSample(stops, mid, end);
    }
    if (*std::next(it) != mid) {
      ++it;
    }
  }
}

void EmitGeometryCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                            const std::string& tagName, Frame t, std::string& decls,
                            bool& needsZeroOrigin, bool& movesExtent) {
  if (bundle.primaryHost == nullptr) {
    return;
  }
  if (chSet.roundCornerCh != nullptr && chSet.roundCornerTarget != nullptr &&
      chSet.roundCornerShape != nullptr && tagName == "path") {
    EmitRoundCornerPathCss(chSet, t, decls, movesExtent);
    return;
  }
  auto type = bundle.primaryHost->nodeType();
  if (type == NodeType::Polystar) {
    EmitPolystarCss(chSet, static_cast<const Polystar*>(bundle.primaryHost), t, decls,
                    needsZeroOrigin, movesExtent);
    return;
  }
  if (chSet.roundCornerCh != nullptr && chSet.roundCornerTarget != nullptr &&
      chSet.roundCornerShape != nullptr &&
      chSet.roundCornerShape->nodeType() == NodeType::Rectangle && tagName == "div") {
    EmitRoundCornerBoxCss(chSet, static_cast<const Rectangle*>(chSet.roundCornerShape), t, decls,
                          movesExtent);
    return;
  }
  EmitBoxCss(bundle.primaryHost, type, chSet, tagName, t, decls, movesExtent);
}

}  // namespace html_animation
}  // namespace pagx
