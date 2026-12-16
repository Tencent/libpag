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
#include "pagx/utils/StringParser.h"

namespace pagx {
namespace html_animation {

std::string RebuildAnimatedPathSVGString(const Path* pathNode,
                                         const std::unordered_map<size_t, const Channel*>& xChs,
                                         const std::unordered_map<size_t, const Channel*>& yChs,
                                         Frame frame, float frameRate, const Matrix& transform) {
  if (pathNode == nullptr || pathNode->data == nullptr || pathNode->data->isEmpty()) {
    return "";
  }
  const PathData& base = *pathNode->data;
  const auto& verbs = base.verbs();
  std::vector<Point> pts = base.points();
  for (const auto& kv : xChs) {
    if (kv.first < pts.size()) {
      pts[kv.first].x = EvalFloatChannel(kv.second, frame, pts[kv.first].x, frameRate);
    }
  }
  for (const auto& kv : yChs) {
    if (kv.first < pts.size()) {
      pts[kv.first].y = EvalFloatChannel(kv.second, frame, pts[kv.first].y, frameRate);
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
    pos.x += EvalFloatChannel(chSet.geometryPosXCh, t, rect->position.x, chSet.frameRate) -
             rect->position.x;
    pos.y += EvalFloatChannel(chSet.geometryPosYCh, t, rect->position.y, chSet.frameRate) -
             rect->position.y;
    overrides.hasPosition = true;
    overrides.position = pos;
    overrides.hasSize = true;
    overrides.width = EvalFloatChannel(chSet.geometryWidthCh, t, size.width, chSet.frameRate);
    overrides.height = EvalFloatChannel(chSet.geometryHeightCh, t, size.height, chSet.frameRate);
    overrides.hasRoundness = true;
    overrides.roundness = EvalFloatChannel(chSet.roundnessCh, t, rect->roundness, chSet.frameRate);
  }
  PathData raw = PathDataFromSVGString("");
  GeoToPathData(chSet.roundCornerShape, shapeType, raw, &overrides);
  float radius =
      EvalFloatChannel(chSet.roundCornerCh, t, chSet.roundCornerTarget->radius, chSet.frameRate);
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
  values.pointCount =
      EvalFloatChannel(chSet.starPointCountCh, t, values.pointCount, chSet.frameRate);
  if (star->type == PolystarType::Polygon) {
    values.pointCount = std::floor(values.pointCount);
  }
  values.outerRadius =
      EvalFloatChannel(chSet.starOuterRadiusCh, t, values.outerRadius, chSet.frameRate);
  values.innerRadius =
      EvalFloatChannel(chSet.starInnerRadiusCh, t, values.innerRadius, chSet.frameRate);
  values.outerRoundness =
      EvalFloatChannel(chSet.starOuterRoundnessCh, t, values.outerRoundness, chSet.frameRate);
  values.innerRoundness =
      EvalFloatChannel(chSet.starInnerRoundnessCh, t, values.innerRoundness, chSet.frameRate);
  values.rotation = EvalFloatChannel(chSet.starRotationCh, t, values.rotation, chSet.frameRate);
  // The position channel is authored in the element's own space, while the outline is built from
  // renderPosition() (which folds in the layout slot), so the frame applies the delta.
  values.centerX +=
      EvalFloatChannel(chSet.starPosXCh, t, star->position.x, chSet.frameRate) - star->position.x;
  values.centerY +=
      EvalFloatChannel(chSet.starPosYCh, t, star->position.y, chSet.frameRate) - star->position.y;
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
  float width = EvalFloatChannel(chSet.geometryWidthCh, t, size.width, chSet.frameRate);
  float height = EvalFloatChannel(chSet.geometryHeightCh, t, size.height, chSet.frameRate);
  float radius =
      EvalFloatChannel(chSet.roundCornerCh, t, chSet.roundCornerTarget->radius, chSet.frameRate);
  float roundness = EvalFloatChannel(chSet.roundnessCh, t, rect->roundness, chSet.frameRate);
  // The runtime's corner effect only rounds sharp (line-to-line) joins, so it does nothing once the
  // box already carries an authored roundness: the two lengths never add up.
  float corner = roundness > 0.0f ? roundness : radius;
  corner = std::min(corner, std::min(width, height) * 0.5f);
  AppendCssDecl(decls, "border-radius", CssFloatToString(corner) + "px");
  if (chSet.geometryWidthCh != nullptr || chSet.geometryHeightCh != nullptr ||
      chSet.geometryPosXCh != nullptr || chSet.geometryPosYCh != nullptr) {
    auto pos = rect->renderPosition();
    pos.x += EvalFloatChannel(chSet.geometryPosXCh, t, rect->position.x, chSet.frameRate) -
             rect->position.x;
    pos.y += EvalFloatChannel(chSet.geometryPosYCh, t, rect->position.y, chSet.frameRate) -
             rect->position.y;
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
    box.center.x += EvalFloatChannel(chSet.geometryPosXCh, t, rect->position.x, chSet.frameRate) -
                    rect->position.x;
    box.center.y += EvalFloatChannel(chSet.geometryPosYCh, t, rect->position.y, chSet.frameRate) -
                    rect->position.y;
  } else {
    auto* ellipse = static_cast<const Ellipse*>(host);
    box.center = ellipse->renderPosition();
    box.staticWidth = ellipse->renderSize().width;
    box.staticHeight = ellipse->renderSize().height;
    box.center.x +=
        EvalFloatChannel(chSet.geometryPosXCh, t, ellipse->position.x, chSet.frameRate) -
        ellipse->position.x;
    box.center.y +=
        EvalFloatChannel(chSet.geometryPosYCh, t, ellipse->position.y, chSet.frameRate) -
        ellipse->position.y;
  }
  return box;
}

// Everything below rebuilds a box shape; a modifier host (the RoundCorner above) or any other node
// type has nothing to emit here.
void EmitBoxCss(const Node* host, NodeType type, const BundleChannelSet& chSet,
                const std::string& tagName, Frame t, std::string& decls, bool& movesExtent) {
  if (type != NodeType::Rectangle && type != NodeType::Ellipse) {
    return;
  }
  BoxGeometry box = ResolveBoxGeometry(host, type, chSet, t);
  if (type == NodeType::Rectangle && chSet.roundnessCh != nullptr) {
    auto* rect = static_cast<const Rectangle*>(host);
    float roundness = EvalFloatChannel(chSet.roundnessCh, t, rect->roundness, chSet.frameRate);
    if (tagName == "rect") {
      AppendCssDecl(decls, "rx", CssFloatToString(roundness) + "px");
      AppendCssDecl(decls, "ry", CssFloatToString(roundness) + "px");
    } else {
      AppendCssDecl(decls, "border-radius", CssFloatToString(roundness) + "px");
    }
  }
  if (chSet.geometryWidthCh == nullptr && chSet.geometryHeightCh == nullptr &&
      chSet.geometryPosXCh == nullptr && chSet.geometryPosYCh == nullptr) {
    return;
  }
  float width = EvalFloatChannel(chSet.geometryWidthCh, t, box.staticWidth, chSet.frameRate);
  float height = EvalFloatChannel(chSet.geometryHeightCh, t, box.staticHeight, chSet.frameRate);
  if (tagName == "ellipse") {
    AppendCssDecl(decls, "cx", CssFloatToString(box.center.x) + "px");
    AppendCssDecl(decls, "cy", CssFloatToString(box.center.y) + "px");
    AppendCssDecl(decls, "rx", CssFloatToString(width * 0.5f) + "px");
    AppendCssDecl(decls, "ry", CssFloatToString(height * 0.5f) + "px");
    movesExtent = true;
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

}  // namespace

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
