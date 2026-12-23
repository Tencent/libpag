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

#include "pagx/utils/ModifierResolver.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <vector>
#include "geometry_evaluation/PathAlgorithms.h"
#include "geometry_evaluation/RepeaterGeometry.h"
#include "geometry_evaluation/VectorScope.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/types/MergePathMode.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/NodeLimits.h"
#include "pagx/utils/PolystarPath.h"
#include "pagx/utils/TextSelectorUtils.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/PathEffect.h"
#include "tgfx/core/PathGeometry.h"
#include "tgfx/core/PathTypes.h"

namespace pagx {

bool ModifierResolver::consumeElements(size_t count) {
  if (count > _maxGeneratedElements - _generatedElements) {
    _status = ResolveStatus::Failed;
    return false;
  }
  _generatedElements += count;
  return true;
}

Element* ModifierResolver::makePathFromTGFX(const tgfx::Path& path) {
  if (!consumeElements(1)) {
    return nullptr;
  }
  auto* data = _storage->makeNode<PathData>();
  if (!TGFXPathToPathData(path, data, _maxGeneratedElements - _generatedSegments, 0.25f)) {
    _status = ResolveStatus::Failed;
    return nullptr;
  }
  _generatedSegments += data->verbs().size();
  auto* result = makePathFromData(data);
  pathSidecars[static_cast<const Path*>(result)] = path;
  return result;
}

Element* ModifierResolver::makePathFromData(PathData* data) {
  auto* p = _storage->makeNode<Path>();
  p->data = data;
  p->position = {0.0f, 0.0f};
  p->updateSize(nullptr);
  return p;
}

//==============================================================================
// Primitive -> tgfx::Path. We honour position offsets so the path lives in the
// same coordinate space the painter assumes.
//==============================================================================

// Returns the override recorded for `el`, or null when the element keeps its authored geometry.
static const ShapeGeometryOverride* FindShapeOverride(
    const std::vector<ShapeGeometryOverride>& overrides, const Element* el) {
  for (const auto& override : overrides) {
    if (override.target == el) {
      return &override;
    }
  }
  return nullptr;
}

static tgfx::Path PrimitiveToTGFXPath(const Element* el,
                                      const std::vector<ShapeGeometryOverride>& overrides,
                                      const std::unordered_map<const Path*, tgfx::Path>* sidecars) {
  auto type = el->nodeType();
  if (type == NodeType::Path) {
    auto* p = static_cast<const Path*>(el);
    auto* override = FindShapeOverride(overrides, el);
    if (sidecars != nullptr && (override == nullptr || !override->hasPoints)) {
      auto sidecar = sidecars->find(p);
      if (sidecar != sidecars->end()) {
        return sidecar->second;
      }
    }
    if (p->data == nullptr) {
      return tgfx::Path();
    }
    auto tp = tgfx::Path();
    if (override != nullptr && override->hasPoints) {
      tp = ToTGFX(*p->data, override->points);
    } else {
      tp = ToTGFX(*p->data);
    }
    auto scale = p->renderScale();
    if (scale != 1.0f) {
      tgfx::Matrix scaleM = tgfx::Matrix::MakeScale(scale, scale);
      tp.transform(scaleM);
    }
    auto renderPos = p->renderPosition();
    if (renderPos.x != 0.0f || renderPos.y != 0.0f) {
      tgfx::Matrix m = tgfx::Matrix::MakeTrans(renderPos.x, renderPos.y);
      tp.transform(m);
    }
    if (p->reversed) {
      tp.reverse();
    }
    return tp;
  }
  if (type == NodeType::Rectangle) {
    auto* r = static_cast<const Rectangle*>(el);
    auto renderSize = r->renderSize();
    auto renderPos = r->renderPosition();
    float roundness = r->roundness;
    if (auto* override = FindShapeOverride(overrides, el)) {
      if (override->hasPosition) {
        renderPos = override->position;
      }
      if (override->hasSize) {
        renderSize = override->size;
      }
      if (override->hasRoundness) {
        roundness = override->roundness;
      }
    }
    float halfW = renderSize.width * 0.5f;
    float halfH = renderSize.height * 0.5f;
    float rad = std::min({roundness, halfW, halfH});
    if (rad < 0.0f) {
      rad = 0.0f;
    }
    tgfx::Path tp = {};
    if (!tgfx::MakeRectangleOutline(tgfx::Point::Make(renderPos.x, renderPos.y),
                                    tgfx::Size::Make(renderSize.width, renderSize.height),
                                    {rad, rad, rad, rad}, r->reversed, &tp)) {
      // Non-finite input leaves no outline, matching tgfx's vector rectangle builder.
      return {};
    }
    return tp;
  }
  if (type == NodeType::Ellipse) {
    auto* e = static_cast<const Ellipse*>(el);
    auto renderSize = e->renderSize();
    auto renderPos = e->renderPosition();
    if (auto* override = FindShapeOverride(overrides, el)) {
      if (override->hasPosition) {
        renderPos = override->position;
      }
      if (override->hasSize) {
        renderSize = override->size;
      }
    }
    tgfx::Path tp = {};
    // Shared clamp, top-vertex start and direction match TGFX Ellipse::apply.
    if (!tgfx::MakeEllipseOutline(tgfx::Point::Make(renderPos.x, renderPos.y),
                                  tgfx::Size::Make(renderSize.width, renderSize.height),
                                  e->reversed, &tp)) {
      return {};
    }
    return tp;
  }
  if (type == NodeType::Polystar) {
    auto* ps = static_cast<const Polystar*>(el);
    return PolystarToTGFXPath(SamplePolystar(ps));
  }
  return tgfx::Path();
}

bool ShapeElementToTGFXPath(const Element* element,
                            const std::vector<ShapeGeometryOverride>& overrides,
                            tgfx::Path* result) {
  if (element == nullptr || result == nullptr) {
    return false;
  }
  auto type = element->nodeType();
  if (type != NodeType::Rectangle && type != NodeType::Ellipse && type != NodeType::Path &&
      type != NodeType::Polystar) {
    return false;
  }
  *result = PrimitiveToTGFXPath(element, overrides, nullptr);
  return true;
}

// Appends the pre-shaped glyph outlines of `text` to `combined`. Each glyph carries its own
// offset/rotation/faux transform, so that transform is applied first and `parent` last.
static void AppendGlyphGeometry(const Text* text, const tgfx::Matrix& parent, tgfx::Path* combined,
                                tgfx::PathOp op, bool* first) {
  if (text->glyphRuns.empty()) {
    return;
  }
  auto origin = text->renderPosition();
  auto items = ComputeGlyphDrawItems(*text, origin.x, origin.y);
  for (const auto& item : items) {
    if (item.pathData == nullptr) {
      continue;
    }
    auto path = ToTGFX(*item.pathData);
    path.transform(ToTGFX(item.transform));
    path.transform(parent);
    if (path.isEmpty()) {
      continue;
    }
    if (*first) {
      *combined = path;
      *first = false;
    } else {
      combined->addPath(path, op);
    }
  }
}

// Returns the actual geometry of `el` in its own coordinate space. A Text contributes its
// pre-shaped glyph outlines, matching how the renderer turns text into drawable shapes.
static tgfx::Path ElementToTGFXPath(const Element* el,
                                    const std::vector<ShapeGeometryOverride>& overrides,
                                    const std::unordered_map<const Path*, tgfx::Path>* sidecars) {
  if (el->nodeType() == NodeType::Text) {
    tgfx::Path path = {};
    bool first = true;
    AppendGlyphGeometry(static_cast<const Text*>(el), tgfx::Matrix::I(), &path,
                        tgfx::PathOp::Append, &first);
    return path;
  }
  return PrimitiveToTGFXPath(el, overrides, sidecars);
}

static bool SameTGFXPoint(const tgfx::Point& point, const tgfx::Point& other) {
  return point.x == other.x && point.y == other.y;
}

static bool IsFiniteTGFXPoint(const tgfx::Point& point) {
  return std::isfinite(point.x) && std::isfinite(point.y);
}

static bool TGFXFillTypeToPathGeometry(tgfx::PathFillType fillType,
                                       tgfx::evaluation::FillRule* outFillRule) {
  switch (fillType) {
    case tgfx::PathFillType::Winding:
      *outFillRule = tgfx::evaluation::FillRule::Winding;
      return true;
    case tgfx::PathFillType::EvenOdd:
      *outFillRule = tgfx::evaluation::FillRule::EvenOdd;
      return true;
    case tgfx::PathFillType::InverseWinding:
      *outFillRule = tgfx::evaluation::FillRule::InverseWinding;
      return true;
    case tgfx::PathFillType::InverseEvenOdd:
      *outFillRule = tgfx::evaluation::FillRule::InverseEvenOdd;
      return true;
  }
  return false;
}

static bool PathGeometryFillRuleToTGFX(tgfx::evaluation::FillRule fillRule,
                                       tgfx::PathFillType* outFillType) {
  switch (fillRule) {
    case tgfx::evaluation::FillRule::Winding:
      *outFillType = tgfx::PathFillType::Winding;
      return true;
    case tgfx::evaluation::FillRule::EvenOdd:
      *outFillType = tgfx::PathFillType::EvenOdd;
      return true;
    case tgfx::evaluation::FillRule::InverseWinding:
      *outFillType = tgfx::PathFillType::InverseWinding;
      return true;
    case tgfx::evaluation::FillRule::InverseEvenOdd:
      *outFillType = tgfx::PathFillType::InverseEvenOdd;
      return true;
  }
  return false;
}

static bool AppendPathGeometryPoints(tgfx::evaluation::PathGeometry* geometry,
                                     const tgfx::Point* points, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    if (!IsFiniteTGFXPoint(points[i])) {
      return false;
    }
  }
  for (size_t i = 0; i < count; ++i) {
    geometry->points.push_back({points[i].x, points[i].y});
  }
  return true;
}

// The public tgfx::Path iterator emits an explicit closing Line before Close when a closed contour
// ends away from its start point. Keeping both verbs preserves the contour order and direction.
static bool TGFXPathToPathGeometry(const tgfx::Path& path,
                                   tgfx::evaluation::PathGeometry* outGeometry) {
  if (outGeometry == nullptr) {
    return false;
  }
  tgfx::evaluation::PathGeometry geometry;
  if (!TGFXFillTypeToPathGeometry(path.getFillType(), &geometry.fillRule)) {
    return false;
  }
  bool hasCurrentPoint = false;
  tgfx::Point currentPoint = {};
  for (const auto& segment : path) {
    switch (segment.verb) {
      case tgfx::PathVerb::Move:
        if (!AppendPathGeometryPoints(&geometry, segment.points, 1)) {
          return false;
        }
        geometry.verbs.push_back(tgfx::evaluation::PathVerb::Move);
        currentPoint = segment.points[0];
        hasCurrentPoint = true;
        break;
      case tgfx::PathVerb::Line:
        if (!hasCurrentPoint || !SameTGFXPoint(segment.points[0], currentPoint) ||
            !AppendPathGeometryPoints(&geometry, segment.points, 2)) {
          return false;
        }
        geometry.verbs.push_back(tgfx::evaluation::PathVerb::Line);
        currentPoint = segment.points[1];
        break;
      case tgfx::PathVerb::Quad:
        if (!hasCurrentPoint || !SameTGFXPoint(segment.points[0], currentPoint) ||
            !AppendPathGeometryPoints(&geometry, segment.points, 3)) {
          return false;
        }
        geometry.verbs.push_back(tgfx::evaluation::PathVerb::Quad);
        currentPoint = segment.points[2];
        break;
      case tgfx::PathVerb::Conic:
        if (!hasCurrentPoint || !SameTGFXPoint(segment.points[0], currentPoint) ||
            !std::isfinite(segment.conicWeight) ||
            !AppendPathGeometryPoints(&geometry, segment.points, 3)) {
          return false;
        }
        geometry.verbs.push_back(tgfx::evaluation::PathVerb::Conic);
        geometry.conicWeights.push_back(segment.conicWeight);
        currentPoint = segment.points[2];
        break;
      case tgfx::PathVerb::Cubic:
        if (!hasCurrentPoint || !SameTGFXPoint(segment.points[0], currentPoint) ||
            !AppendPathGeometryPoints(&geometry, segment.points, 4)) {
          return false;
        }
        geometry.verbs.push_back(tgfx::evaluation::PathVerb::Cubic);
        currentPoint = segment.points[3];
        break;
      case tgfx::PathVerb::Close:
        if (!hasCurrentPoint) {
          return false;
        }
        geometry.verbs.push_back(tgfx::evaluation::PathVerb::Close);
        hasCurrentPoint = false;
        break;
      default:
        return false;
    }
  }
  *outGeometry = std::move(geometry);
  return true;
}

static bool ReadPathGeometryPoint(const tgfx::evaluation::PathGeometry& geometry,
                                  size_t* pointIndex, tgfx::Point* outPoint) {
  if (pointIndex == nullptr || outPoint == nullptr || *pointIndex >= geometry.points.size()) {
    return false;
  }
  const auto& point = geometry.points[*pointIndex];
  if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
    return false;
  }
  outPoint->x = point.x;
  outPoint->y = point.y;
  ++(*pointIndex);
  return true;
}

static bool PathGeometryToTGFXPath(const tgfx::evaluation::PathGeometry& geometry,
                                   tgfx::Path* outPath) {
  if (outPath == nullptr) {
    return false;
  }
  tgfx::PathFillType fillType = tgfx::PathFillType::Winding;
  if (!PathGeometryFillRuleToTGFX(geometry.fillRule, &fillType)) {
    return false;
  }
  tgfx::Path path = {};
  path.setFillType(fillType);
  size_t pointIndex = 0;
  size_t weightIndex = 0;
  bool hasCurrentPoint = false;
  tgfx::Point currentPoint = {};
  for (const auto verb : geometry.verbs) {
    tgfx::Point p0 = {};
    tgfx::Point p1 = {};
    tgfx::Point p2 = {};
    tgfx::Point p3 = {};
    switch (verb) {
      case tgfx::evaluation::PathVerb::Move:
        if (!ReadPathGeometryPoint(geometry, &pointIndex, &p0)) {
          return false;
        }
        path.moveTo(p0);
        currentPoint = p0;
        hasCurrentPoint = true;
        break;
      case tgfx::evaluation::PathVerb::Line:
        if (!hasCurrentPoint || !ReadPathGeometryPoint(geometry, &pointIndex, &p0) ||
            !ReadPathGeometryPoint(geometry, &pointIndex, &p1) ||
            !SameTGFXPoint(p0, currentPoint)) {
          return false;
        }
        path.lineTo(p1);
        currentPoint = p1;
        break;
      case tgfx::evaluation::PathVerb::Quad:
        if (!hasCurrentPoint || !ReadPathGeometryPoint(geometry, &pointIndex, &p0) ||
            !ReadPathGeometryPoint(geometry, &pointIndex, &p1) ||
            !ReadPathGeometryPoint(geometry, &pointIndex, &p2) ||
            !SameTGFXPoint(p0, currentPoint)) {
          return false;
        }
        path.quadTo(p1, p2);
        currentPoint = p2;
        break;
      case tgfx::evaluation::PathVerb::Conic:
        if (!hasCurrentPoint || weightIndex >= geometry.conicWeights.size() ||
            !ReadPathGeometryPoint(geometry, &pointIndex, &p0) ||
            !ReadPathGeometryPoint(geometry, &pointIndex, &p1) ||
            !ReadPathGeometryPoint(geometry, &pointIndex, &p2) ||
            !SameTGFXPoint(p0, currentPoint)) {
          return false;
        }
        if (!std::isfinite(geometry.conicWeights[weightIndex])) {
          return false;
        }
        path.conicTo(p1, p2, geometry.conicWeights[weightIndex]);
        ++weightIndex;
        currentPoint = p2;
        break;
      case tgfx::evaluation::PathVerb::Cubic:
        if (!hasCurrentPoint || !ReadPathGeometryPoint(geometry, &pointIndex, &p0) ||
            !ReadPathGeometryPoint(geometry, &pointIndex, &p1) ||
            !ReadPathGeometryPoint(geometry, &pointIndex, &p2) ||
            !ReadPathGeometryPoint(geometry, &pointIndex, &p3) ||
            !SameTGFXPoint(p0, currentPoint)) {
          return false;
        }
        path.cubicTo(p1, p2, p3);
        currentPoint = p3;
        break;
      case tgfx::evaluation::PathVerb::Close:
        if (!hasCurrentPoint) {
          return false;
        }
        path.close();
        hasCurrentPoint = false;
        break;
      default:
        return false;
    }
  }
  if (pointIndex != geometry.points.size() || weightIndex != geometry.conicWeights.size()) {
    return false;
  }
  *outPath = std::move(path);
  return true;
}

//==============================================================================
// Modifier appliers. Each returns the new pagx::Path replacement(s).
//==============================================================================

Element* ModifierResolver::applyTrimToElement(Element* shape, const TrimPath* trim) {
  auto tp = ElementToTGFXPath(shape, shapeOverrides, &pathSidecars);
  if (tp.isEmpty()) {
    return shape;
  }
  float startValue = 0;
  float endValue = 0;
  float offsetValue = 0;
  trimValues(trim, &startValue, &endValue, &offsetValue);
  float offset = offsetValue / 360.0f;
  float start = startValue + offset;
  float end = endValue + offset;
  if (!std::isfinite(start) || !std::isfinite(end)) {
    _status = ResolveStatus::Failed;
    return nullptr;
  }
  tgfx::evaluation::PathGeometry geometry;
  if (!TGFXPathToPathGeometry(tp, &geometry)) {
    _status = ResolveStatus::Failed;
    return nullptr;
  }
  tgfx::evaluation::PathGeometry trimmed;
  const auto trimResult = tgfx::evaluation::TrimPathByLength(geometry, start, end, &trimmed);
  switch (trimResult) {
    case tgfx::evaluation::TrimPathResult::Invalid:
      _status = ResolveStatus::Failed;
      return nullptr;
    case tgfx::evaluation::TrimPathResult::Unchanged:
      return shape;
    case tgfx::evaluation::TrimPathResult::Empty:
      tp.reset();
      break;
    case tgfx::evaluation::TrimPathResult::Path:
      if (!PathGeometryToTGFXPath(trimmed, &tp)) {
        _status = ResolveStatus::Failed;
        return nullptr;
      }
      break;
  }
  auto* result = makePathFromTGFX(tp);
  RecordBake(shape, result);
  return result;
}

void ModifierResolver::applyContinuousTrim(const std::vector<GeometrySlot>& shapeSlots,
                                           const TrimPath* trim) {
  float startValue = 0;
  float endValue = 0;
  float offsetValue = 0;
  trimValues(trim, &startValue, &endValue, &offsetValue);
  float offset = offsetValue / 360.0f;
  float start = startValue + offset;
  float end = endValue + offset;
  if (!std::isfinite(start) || !std::isfinite(end)) {
    _status = ResolveStatus::Failed;
    return;
  }

  struct ContinuousTrimHost {
    ModifierResolver* resolver = nullptr;
    const std::vector<GeometrySlot>* shapeSlots = nullptr;
    std::vector<tgfx::Path> paths = {};

    size_t slotCount() const {
      return shapeSlots->size();
    }

    bool measure(size_t index, float* outLength) {
      const auto& slot = (*shapeSlots)[index];
      auto path = ElementToTGFXPath((*slot.elements)[slot.index], resolver->shapeOverrides,
                                    &resolver->pathSidecars);
      tgfx::evaluation::PathGeometry geometry;
      if (!TGFXPathToPathGeometry(path, &geometry)) {
        return false;
      }
      float length = 0.0f;
      if (!tgfx::evaluation::MeasureTrimLength(geometry, &length) || !std::isfinite(length) ||
          length < 0.0f) {
        return false;
      }
      paths[index] = std::move(path);
      *outLength = length;
      return true;
    }

    bool materialize(size_t index) {
      const auto& slot = (*shapeSlots)[index];
      auto*& element = (*slot.elements)[slot.index];
      auto* after = resolver->makePathFromTGFX(paths[index]);
      resolver->RecordBake(element, after);
      element = after;
      return resolver->_status != ResolveStatus::Failed;
    }

    bool drop(size_t index) {
      paths[index].reset();
      return materialize(index);
    }

    bool reverse(size_t index) {
      paths[index].reverse();
      return true;
    }

    bool apply(size_t index, float localStart, float localEnd) {
      auto& path = paths[index];
      tgfx::evaluation::PathGeometry geometry;
      if (!TGFXPathToPathGeometry(path, &geometry)) {
        return false;
      }
      tgfx::evaluation::PathGeometry trimmed;
      const auto trimResult =
          tgfx::evaluation::TrimPathByLength(geometry, localStart, localEnd, &trimmed);
      switch (trimResult) {
        case tgfx::evaluation::TrimPathResult::Invalid:
          return false;
        case tgfx::evaluation::TrimPathResult::Unchanged:
          break;
        case tgfx::evaluation::TrimPathResult::Empty:
          path.reset();
          break;
        case tgfx::evaluation::TrimPathResult::Path:
          if (!PathGeometryToTGFXPath(trimmed, &path)) {
            return false;
          }
          break;
      }
      return materialize(index);
    }
  };

  ContinuousTrimHost host = {};
  host.resolver = this;
  host.shapeSlots = &shapeSlots;
  host.paths.resize(shapeSlots.size());
  if (!tgfx::evaluation::ApplyContinuousTrim(&host, start, end)) {
    _status = ResolveStatus::Failed;
    return;
  }
}

Element* ModifierResolver::applyRoundCornerToElement(Element* shape, const RoundCorner* corner) {
  auto radius = cornerRadius(corner);
  if (radius <= 0.0f) {
    return shape;
  }
  auto tp = ElementToTGFXPath(shape, shapeOverrides, &pathSidecars);
  if (tp.isEmpty()) {
    return shape;
  }
  auto effect = tgfx::PathEffect::MakeCorner(radius);
  if (effect == nullptr) {
    return shape;
  }
  if (!effect->filterPath(&tp)) {
    _status = ResolveStatus::Failed;
    return nullptr;
  }
  auto* result = makePathFromTGFX(tp);
  RecordBake(shape, result);
  return result;
}

static tgfx::PathOp MergeModeToPathOp(MergePathMode mode) {
  switch (mode) {
    case MergePathMode::Union:
      return tgfx::PathOp::Union;
    case MergePathMode::Difference:
      return tgfx::PathOp::Difference;
    case MergePathMode::Intersect:
      return tgfx::PathOp::Intersect;
    case MergePathMode::Xor:
      return tgfx::PathOp::XOR;
    case MergePathMode::Append:
    default:
      return tgfx::PathOp::Append;
  }
}

//==============================================================================
// Repeater expansion. Each generated copy reuses the source element pointer; the
// transform is folded into a fresh wrapping Group.
//==============================================================================

static Group* MakeCopyGroup(PAGXDocument* doc, const std::vector<Element*>& body,
                            float translationX, float translationY, float rotation, float sx,
                            float sy, float anchorX, float anchorY, float alpha) {
  auto* g = doc->makeNode<Group>();
  g->elements = body;
  g->anchor = {anchorX, anchorY};
  g->position = {translationX, translationY};
  g->rotation = rotation;
  g->scale = {sx, sy};
  g->alpha = alpha;
  // Prime the wrapper's preferred layout from `position` so that
  // BuildGroupMatrix's read of renderPosition() returns the per-copy offset.
  // Without this, layoutBounds() falls back to preferredX/Y == 0 (these
  // synthetic groups never participate in the document layout pass) and every
  // copy collapses onto the origin, hiding all repeater offsets in the output.
  // Skip Group::updateSize's child recursion — body children were already
  // measured by the document's layout pass — and call the base directly so
  // virtual dispatch invokes Group::onMeasure to seed preferredX/Y.
  g->LayoutNode::updateSize(nullptr);
  return g;
}

struct ResolverRepeaterCopyHost {
  PAGXDocument* storage = nullptr;
  const std::vector<Element*>* body = nullptr;
  const Repeater* repeater = nullptr;
  std::unordered_map<const Element*, RepeaterIdentity>* identities = nullptr;
  std::vector<Element*>* generated = nullptr;

  void visitCopy(const tgfx::evaluation::RepeaterCopyResult& copy, size_t copyIndex) {
    auto* g = MakeCopyGroup(storage, *body, copy.pose.translationX, copy.pose.translationY,
                            copy.pose.rotation, copy.pose.scaleX, copy.pose.scaleY,
                            copy.pose.anchorX, copy.pose.anchorY, copy.alpha);
    auto matrix = BuildGroupMatrix(g);
    if (!std::isfinite(matrix.a) || !std::isfinite(matrix.b) || !std::isfinite(matrix.c) ||
        !std::isfinite(matrix.d) || !std::isfinite(matrix.tx) || !std::isfinite(matrix.ty)) {
      return;
    }
    (*identities)[g] = {repeater, copyIndex};
    generated->push_back(g);
  }
};

//==============================================================================
// resolve()
//==============================================================================

//==============================================================================
// TextModifier -> per-glyph channels.
//
// A TextModifier transforms every glyph accumulated before it in the scope. GlyphRun already
// carries positions / rotations / scales / skews / anchors per glyph, so a modifier whose only
// channels are geometric maps onto a cloned Text without losing anything. Per-character alpha and
// paint overrides have no GlyphRun channel, so those modifiers are left in place for the caller's
// bake path.
//==============================================================================

static size_t GlyphCount(const Text* text) {
  return TextGlyphCount(*text);
}

// True when any element in the list (recursively) is a Text. An outer TextModifier cannot reach
// such glyphs through the element list alone, so a scope containing one is never fully bakeable.
static bool ContainsText(const std::vector<Element*>& elements) {
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::Text) {
      return true;
    }
    if (element->nodeType() == NodeType::Group &&
        ContainsText(static_cast<const Group*>(element)->elements)) {
      return true;
    }
    if (element->nodeType() == NodeType::TextBox &&
        !static_cast<const TextBox*>(element)->elements.empty()) {
      return true;
    }
  }
  return false;
}

static bool HasPaintChannels(const TextModifier* modifier) {
  return modifier->fillColor.has_value() || modifier->strokeColor.has_value() ||
         modifier->strokeWidth.has_value() || modifier->alpha < 1.0f;
}

static bool CanBakeText(const Text* text) {
  if (text->glyphRuns.empty() || GlyphCount(text) == 0) {
    return false;
  }
  // The clone writes per-glyph offsets, so every run needs an explicit position for each glyph;
  // otherwise adding one entry would shift the advance-fallback glyphs onto the wrong pen.
  for (const auto* run : text->glyphRuns) {
    if (run->positions.size() != run->glyphs.size()) {
      return false;
    }
  }
  return true;
}

static bool HasGeometryChannels(const TextModifier* modifier) {
  return modifier->position.x != 0.0f || modifier->position.y != 0.0f ||
         modifier->rotation != 0.0f || modifier->scale.x != 1.0f || modifier->scale.y != 1.0f ||
         modifier->skew != 0.0f || modifier->anchor.x != 0.0f || modifier->anchor.y != 0.0f;
}

static bool CanBakeTextModifier(const Text* text, const TextModifier* modifier) {
  return modifier->skewAxis == 0.0f && CanBakeText(text);
}

static bool IsIdentityModifier(const TextModifier* modifier) {
  return modifier->position.x == 0.0f && modifier->position.y == 0.0f &&
         modifier->rotation == 0.0f && modifier->scale.x == 1.0f && modifier->scale.y == 1.0f &&
         modifier->skew == 0.0f && modifier->anchor.x == 0.0f && modifier->anchor.y == 0.0f &&
         !HasPaintChannels(modifier);
}

Text* ModifierResolver::bakeTextModifier(const Text* text, const TextModifier* modifier,
                                         size_t baseIndex, size_t totalCount) {
  if (!CanBakeTextModifier(text, modifier)) {
    return nullptr;
  }
  if (!consumeElements(1)) {
    return nullptr;
  }
  auto* clone = _storage->makeNode<Text>();
  *clone = *text;
  clone->glyphData() = nullptr;
  clone->id.clear();
  clone->glyphRuns.clear();
  TextSelectorEvaluator evaluator(modifier->selectors, totalCount);
  bool touchesRotation = modifier->rotation != 0.0f;
  bool touchesSkew = modifier->skew != 0.0f;
  bool touchesScale = modifier->scale.x != 1.0f || modifier->scale.y != 1.0f;
  bool touchesAnchor = modifier->anchor.x != 0.0f || modifier->anchor.y != 0.0f;
  size_t index = baseIndex;
  for (const auto* run : text->glyphRuns) {
    if (!consumeElements(1)) {
      return nullptr;
    }
    auto* runClone = _storage->makeNode<GlyphRun>();
    *runClone = *run;
    auto glyphCount = runClone->glyphs.size();
    if (touchesRotation) {
      runClone->rotations.resize(glyphCount, 0.0f);
    }
    if (touchesSkew) {
      runClone->skews.resize(glyphCount, 0.0f);
    }
    if (touchesScale) {
      runClone->scales.resize(glyphCount, Point{1.0f, 1.0f});
    }
    if (touchesAnchor) {
      runClone->anchors.resize(glyphCount, Point{0.0f, 0.0f});
    }
    for (size_t i = 0; i < glyphCount; ++i) {
      auto weight = evaluator.weight(index++);
      if (weight == 0.0f) {
        continue;
      }
      runClone->positions[i].x += modifier->position.x * weight;
      runClone->positions[i].y += modifier->position.y * weight;
      if (touchesRotation) {
        runClone->rotations[i] += modifier->rotation * weight;
      }
      if (touchesScale) {
        runClone->scales[i].x *= 1.0f + (modifier->scale.x - 1.0f) * weight;
        runClone->scales[i].y *= 1.0f + (modifier->scale.y - 1.0f) * weight;
      }
      if (touchesSkew) {
        runClone->skews[i] += modifier->skew * weight;
      }
      if (touchesAnchor) {
        runClone->anchors[i].x += modifier->anchor.x * weight;
        runClone->anchors[i].y += modifier->anchor.y * weight;
      }
    }
    clone->glyphRuns.push_back(runClone);
  }
  RecordBake(text, clone);
  return clone;
}

TextModifier* ModifierResolver::makePaintOnlyModifier(const TextModifier* modifier) {
  if (!consumeElements(1)) {
    return nullptr;
  }
  auto* clone = _storage->makeNode<TextModifier>();
  *clone = *modifier;
  clone->anchor = {};
  clone->position = {};
  clone->rotation = 0.0f;
  clone->scale = {1.0f, 1.0f};
  clone->skew = 0.0f;
  clone->skewAxis = 0.0f;
  clone->id.clear();
  RecordBake(modifier, clone);
  return clone;
}

void ModifierResolver::RecordBake(const Element* before, const Element* after) {
  if (before == nullptr || after == nullptr) {
    return;
  }
  if (before->nodeType() == NodeType::Group || before->nodeType() == NodeType::TextBox) {
    auto* source = sourceOf(before);
    if (source != nullptr || !_storage->ownsNode(before)) {
      bakedSources[after] = {source == nullptr ? before : source};
    }
    auto identity = repeaterIdentities.find(before);
    if (identity != repeaterIdentities.end()) {
      repeaterIdentities[after] = identity->second;
    }
  } else {
    bakedSources[after] = sourcesOf(before);
    auto provenance = provenanceOf(before);
    for (auto& entry : provenance) {
      if (entry.geometry == before) {
        entry.geometry = after;
      }
    }
    bakedProvenance[after] = std::move(provenance);
  }
}

const Element* ModifierResolver::sourceOf(const Element* baked) const {
  auto provenance = bakedProvenance.find(baked);
  if (provenance != bakedProvenance.end() && provenance->second.size() != 1) {
    return nullptr;
  }
  auto iter = bakedSources.find(baked);
  if (iter == bakedSources.end() || iter->second.size() != 1) {
    return nullptr;
  }
  return iter->second.front();
}

void ModifierResolver::setRepeaterCopiesOverride(const Repeater* repeater, float copies) {
  if (repeater == nullptr) {
    return;
  }
  repeaterCopiesOverrides[repeater] = copies;
}

void ModifierResolver::setTrimOverride(const TrimPath* trim, float start, float end, float offset) {
  if (trim == nullptr) {
    return;
  }
  trimOverrides[trim] = {start, end, offset};
}

void ModifierResolver::setCornerRadiusOverride(const RoundCorner* corner, float radius) {
  if (corner == nullptr) {
    return;
  }
  cornerRadiusOverrides[corner] = radius;
}

void ModifierResolver::clearModifierOverrides() {
  trimOverrides.clear();
  cornerRadiusOverrides.clear();
}

void ModifierResolver::trimValues(const TrimPath* trim, float* start, float* end,
                                  float* offset) const {
  auto iter = trimOverrides.find(trim);
  if (iter == trimOverrides.end()) {
    *start = trim->start;
    *end = trim->end;
    *offset = trim->offset;
    return;
  }
  *start = iter->second[0];
  *end = iter->second[1];
  *offset = iter->second[2];
}

float ModifierResolver::cornerRadius(const RoundCorner* corner) const {
  auto iter = cornerRadiusOverrides.find(corner);
  return iter == cornerRadiusOverrides.end() ? corner->radius : iter->second;
}

bool ModifierResolver::repeaterCopyOf(const Element* element, const Repeater** repeater,
                                      size_t* copyIndex) const {
  if (element == nullptr || repeater == nullptr || copyIndex == nullptr) {
    return false;
  }
  auto identity = repeaterIdentities.find(element);
  if (identity == repeaterIdentities.end()) {
    return false;
  }
  *repeater = static_cast<const Repeater*>(identity->second.repeater);
  *copyIndex = identity->second.copyIndex;
  return *repeater != nullptr;
}

std::vector<const Element*> ModifierResolver::sourcesOf(const Element* baked) const {
  std::vector<const Element*> sources;
  for (const auto& provenance : provenanceOf(baked)) {
    if (std::find(sources.begin(), sources.end(), provenance.source) == sources.end()) {
      sources.push_back(provenance.source);
    }
  }
  return sources;
}

std::vector<ShapeProvenance> ModifierResolver::provenanceOf(const Element* baked) const {
  if (baked == nullptr) {
    return {};
  }
  if (baked->nodeType() == NodeType::Path) {
    auto* data = static_cast<const Path*>(baked)->data;
    if (data == nullptr || data->isEmpty()) {
      return {};
    }
  }
  if (baked->nodeType() != NodeType::Group && baked->nodeType() != NodeType::TextBox) {
    auto iter = bakedProvenance.find(baked);
    if (iter != bakedProvenance.end()) {
      return iter->second;
    }
    return {{baked, baked, {}, {}}};
  }
  auto* group = static_cast<const Group*>(baked);
  auto matrix = BuildGroupMatrix(group);
  auto identity = repeaterIdentities.find(baked);
  std::vector<ShapeProvenance> result;
  for (auto* element : group->elements) {
    auto type = element->nodeType();
    if (type != NodeType::Rectangle && type != NodeType::Ellipse && type != NodeType::Polystar &&
        type != NodeType::Path && type != NodeType::Group && type != NodeType::TextBox &&
        type != NodeType::Text) {
      continue;
    }
    auto entries = provenanceOf(element);
    for (auto& entry : entries) {
      entry.transform = matrix * entry.transform;
      if (identity != repeaterIdentities.end()) {
        entry.copies.push_back(identity->second);
      }
      result.push_back(std::move(entry));
    }
  }
  return result;
}

bool ModifierResolver::CanBakeTextModifiers(const std::vector<Element*>& elements) const {
  std::vector<const Text*> texts = {};
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    switch (element->nodeType()) {
      case NodeType::Text:
        texts.push_back(static_cast<const Text*>(element));
        break;
      case NodeType::TextModifier: {
        auto* modifier = static_cast<const TextModifier*>(element);
        if (IsIdentityModifier(modifier)) {
          break;
        }
        if (HasGeometryChannels(modifier)) {
          if (modifier->skewAxis != 0.0f) {
            return false;
          }
          for (const auto* text : texts) {
            if (!CanBakeText(text)) {
              return false;
            }
          }
        }
        break;
      }
      case NodeType::Group:
        if (ContainsText(static_cast<const Group*>(element)->elements)) {
          return false;
        }
        break;
      case NodeType::TextBox: {
        auto* textBox = static_cast<const TextBox*>(element);
        if (textBox->elements.empty()) {
          break;
        }
        bool hasPaintModifier = false;
        for (auto* child : textBox->elements) {
          if (child != nullptr && child->nodeType() == NodeType::TextModifier &&
              HasPaintChannels(static_cast<const TextModifier*>(child))) {
            hasPaintModifier = true;
            break;
          }
        }
        if (hasPaintModifier) {
          for (auto* child : textBox->elements) {
            if (child != nullptr && child->nodeType() == NodeType::Text &&
                static_cast<const Text*>(child)->glyphRuns.empty()) {
              return false;
            }
          }
        }
        if (!CanBakeTextModifiers(textBox->elements)) {
          return false;
        }
        break;
      }
      default:
        break;
    }
  }
  return true;
}

std::vector<Element*> ModifierResolver::resolveWithOverride(const std::vector<Element*>& elements,
                                                            const ShapeGeometryOverride& override) {
  return resolveWithOverrides(elements, {override});
}

std::vector<Element*> ModifierResolver::resolveWithOverrides(
    const std::vector<Element*>& elements, const std::vector<ShapeGeometryOverride>& overrides) {
  shapeOverrides = overrides;
  auto result = resolve(elements);
  shapeOverrides = {};
  return result;
}

static tgfx::evaluation::VectorScopeRole ResolverElementRole(const Element* element) {
  if (element == nullptr) {
    return tgfx::evaluation::VectorScopeRole::Other;
  }
  switch (element->nodeType()) {
    case NodeType::Rectangle:
    case NodeType::Ellipse:
    case NodeType::Path:
    case NodeType::Polystar:
      return tgfx::evaluation::VectorScopeRole::Shape;
    case NodeType::Text:
      return tgfx::evaluation::VectorScopeRole::Text;
    case NodeType::Fill:
    case NodeType::Stroke:
      return tgfx::evaluation::VectorScopeRole::Paint;
    case NodeType::Group:
    case NodeType::TextBox:
      return tgfx::evaluation::VectorScopeRole::Group;
    default:
      return tgfx::evaluation::VectorScopeRole::Other;
  }
}

struct ResolverScopeRoleHost {
  tgfx::evaluation::VectorScopeRole scopeRole(Element* element) const {
    return ResolverElementRole(element);
  }
};

struct ResolverScopeTextCollector {
  std::vector<size_t> indices = {};

  bool visit(size_t index, Element* const&) {
    indices.push_back(index);
    return true;
  }
};

struct ResolverScopeSlotHost {
  using Entries = std::vector<Element*>;
  enum class Mode { TrimSeparate, RoundCorner, CollectSlots };

  ModifierResolver* resolver = nullptr;
  const TrimPath* trim = nullptr;
  const RoundCorner* corner = nullptr;
  Mode mode = Mode::CollectSlots;
  std::vector<ModifierResolver::GeometrySlot> slots = {};

  tgfx::evaluation::VectorScopeRole scopeRole(Element* element) const {
    return ResolverElementRole(element);
  }

  bool scopePrepareGroup(Entries* entries, size_t index) {
    if (resolver == nullptr || entries == nullptr || index >= entries->size()) {
      return false;
    }
    auto* element = (*entries)[index];
    if (element == nullptr) {
      return false;
    }
    auto type = element->nodeType();
    if (type != NodeType::Group && type != NodeType::TextBox) {
      return true;
    }
    if (!resolver->consumeElements(1)) {
      return false;
    }
    Group* clone = nullptr;
    if (type == NodeType::TextBox) {
      auto* box = resolver->_storage->makeNode<TextBox>();
      *box = *static_cast<const TextBox*>(element);
      clone = box;
    } else {
      clone = resolver->_storage->makeNode<Group>();
      *clone = *static_cast<const Group*>(element);
    }
    clone->id.clear();
    resolver->RecordBake(element, clone);
    (*entries)[index] = clone;
    return true;
  }

  Entries* scopeMutableGroupEntries(Element* element) {
    if (element == nullptr) {
      return nullptr;
    }
    auto type = element->nodeType();
    if (type != NodeType::Group && type != NodeType::TextBox) {
      return nullptr;
    }
    return &static_cast<Group*>(element)->elements;
  }

  bool scopeVisitSlot(Entries* entries, size_t index) {
    if (resolver == nullptr || entries == nullptr || index >= entries->size()) {
      return false;
    }
    if (mode == Mode::CollectSlots) {
      slots.push_back({entries, index});
      return true;
    }
    Element*& element = (*entries)[index];
    Element* result = nullptr;
    if (mode == Mode::TrimSeparate) {
      result = resolver->applyTrimToElement(element, trim);
    } else {
      result = resolver->applyRoundCornerToElement(element, corner);
    }
    if (result == nullptr || resolver->_status == ResolveStatus::Failed) {
      return false;
    }
    element = result;
    return true;
  }
};

struct ResolverScopeMergeHost {
  using Entries = std::vector<Element*>;
  using Matrix = tgfx::Matrix;

  ModifierResolver* resolver = nullptr;
  Entries* output = nullptr;
  const std::vector<ShapeGeometryOverride>* overrides = nullptr;
  tgfx::PathOp op = tgfx::PathOp::Append;
  tgfx::Path combined = {};
  bool firstPath = true;
  Element* mergedPath = nullptr;

  tgfx::evaluation::VectorScopeRole scopeRole(Element* element) const {
    return ResolverElementRole(element);
  }

  void scopePrepareEntry(Element*) const {
  }

  const Entries* scopeGroupEntries(Element* element) const {
    if (element == nullptr) {
      return nullptr;
    }
    auto type = element->nodeType();
    if (type != NodeType::Group && type != NodeType::TextBox) {
      return nullptr;
    }
    return &static_cast<const Group*>(element)->elements;
  }

  Matrix scopeIdentityMatrix() const {
    return Matrix::I();
  }

  Matrix scopeComposeMatrix(const Matrix& outer, const Matrix& inner) const {
    return outer * inner;
  }

  Matrix scopeGroupMatrix(Element* element) const {
    return ToTGFX(BuildGroupMatrix(static_cast<const Group*>(element)));
  }

  Matrix scopeEntryMatrix(Element*) const {
    return Matrix::I();
  }

  bool addPath(const tgfx::Path& path) {
    if (firstPath) {
      combined = path;
      firstPath = false;
      return true;
    }
    return combined.addPath(path, op);
  }

  tgfx::evaluation::VectorScopeSlotMerge scopeMergeSlot(Element* element, const Matrix& transform) {
    if (resolver == nullptr || element == nullptr || overrides == nullptr) {
      return tgfx::evaluation::VectorScopeSlotMerge::Empty;
    }
    if (element->nodeType() == NodeType::Text) {
      auto* text = static_cast<const Text*>(element);
      if (text->glyphRuns.empty()) {
        return tgfx::evaluation::VectorScopeSlotMerge::Empty;
      }
      auto origin = text->renderPosition();
      auto items = ComputeGlyphDrawItems(*text, origin.x, origin.y);
      bool mergedAny = false;
      for (const auto& item : items) {
        if (item.pathData == nullptr) {
          continue;
        }
        auto path = ToTGFX(*item.pathData);
        path.transform(ToTGFX(item.transform));
        path.transform(transform);
        if (path.isEmpty()) {
          continue;
        }
        if (!addPath(path)) {
          return tgfx::evaluation::VectorScopeSlotMerge::Failed;
        }
        mergedAny = true;
      }
      return mergedAny ? tgfx::evaluation::VectorScopeSlotMerge::Merged
                       : tgfx::evaluation::VectorScopeSlotMerge::Empty;
    }
    auto path = PrimitiveToTGFXPath(element, *overrides, &resolver->pathSidecars);
    if (path.isEmpty()) {
      return tgfx::evaluation::VectorScopeSlotMerge::Empty;
    }
    path.transform(transform);
    if (!addPath(path)) {
      return tgfx::evaluation::VectorScopeSlotMerge::Failed;
    }
    return tgfx::evaluation::VectorScopeSlotMerge::Merged;
  }

  void scopeClearScope(size_t begin) {
    if (output == nullptr) {
      return;
    }
    if (begin < output->size()) {
      output->resize(begin);
    }
  }

  bool scopePrepareMerged(bool) {
    if (resolver == nullptr || output == nullptr) {
      return false;
    }
    mergedPath = resolver->makePathFromTGFX(combined);
    return mergedPath != nullptr;
  }

  void scopeAppendMerged(bool) {
    if (output != nullptr && mergedPath != nullptr) {
      output->push_back(mergedPath);
    }
  }
};

static bool HasRenderableElements(const std::vector<Element*>& elements) {
  for (auto* element : elements) {
    switch (element->nodeType()) {
      case NodeType::Path: {
        auto* data = static_cast<const Path*>(element)->data;
        if (data != nullptr && !data->isEmpty()) {
          return true;
        }
        break;
      }
      case NodeType::Group:
      case NodeType::TextBox:
        if (HasRenderableElements(static_cast<const Group*>(element)->elements)) {
          return true;
        }
        break;
      case NodeType::Rectangle:
      case NodeType::Ellipse:
      case NodeType::Polystar:
      case NodeType::Text:
        return true;
      default:
        break;
    }
  }
  return false;
}

std::vector<Element*> ModifierResolver::resolve(const std::vector<Element*>& elements) {
  bool outer = _resolveDepth == 0;
  if (outer) {
    _generatedElements = 0;
    _generatedSegments = 0;
    _status = ResolveStatus::Valid;
  }
  if (_resolveDepth >= 256) {
    _status = ResolveStatus::Failed;
    return {};
  }
  ++_resolveDepth;
  auto output = resolveElements(elements);
  --_resolveDepth;
  if (_status == ResolveStatus::Failed) {
    return {};
  }
  if (outer) {
    _status = HasRenderableElements(output) ? ResolveStatus::Valid : ResolveStatus::ValidEmpty;
  }
  return output;
}

static size_t CountElements(const std::vector<Element*>& elements, size_t limit) {
  size_t count = 0;
  for (const auto* element : elements) {
    if (count >= limit) {
      return limit;
    }
    ++count;
    if (element->nodeType() == NodeType::Group || element->nodeType() == NodeType::TextBox) {
      count += CountElements(static_cast<const Group*>(element)->elements, limit - count);
    }
  }
  return count;
}

std::vector<Element*> ModifierResolver::resolveElements(const std::vector<Element*>& elements) {
  std::vector<Element*> output;
  output.reserve(elements.size());
  bool scopeNeedsEvenOddFill = false;

  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    auto type = element->nodeType();
    switch (type) {
      case NodeType::Polystar: {
        auto* ps = static_cast<const Polystar*>(element);
        auto* polystarOverride = FindShapeOverride(shapeOverrides, element);
        bool overridden = polystarOverride != nullptr && polystarOverride->hasPolystar;
        float pointCount = overridden ? polystarOverride->polystar.pointCount : ps->pointCount;
        double vertices = ps->type == PolystarType::Polygon
                              ? std::floor(static_cast<double>(pointCount))
                              : std::ceil(static_cast<double>(pointCount)) * 2;
        vertices = std::max(0.0, vertices);
        if (!std::isfinite(pointCount) || vertices > std::numeric_limits<int>::max() ||
            vertices + 2 > static_cast<double>(_maxGeneratedElements - _generatedSegments) ||
            _generatedElements == _maxGeneratedElements) {
          _status = ResolveStatus::Failed;
          return {};
        }
        if (pointCount <= 0) {
          auto* path = makePathFromTGFX(tgfx::Path());
          RecordBake(element, path);
          output.push_back(path);
          break;
        }
        auto sample = SamplePolystar(ps);
        if (overridden) {
          sample.pointCount = pointCount;
          sample.outerRadius = polystarOverride->polystar.outerRadius;
          sample.innerRadius = polystarOverride->polystar.innerRadius;
          sample.rotation = polystarOverride->polystar.rotation;
          sample.outerRoundness = polystarOverride->polystar.outerRoundness;
          sample.innerRoundness = polystarOverride->polystar.innerRoundness;
        }
        if (polystarOverride != nullptr && polystarOverride->hasPosition) {
          sample.center = polystarOverride->position;
        }
        if (!std::isfinite(sample.pointCount) || !std::isfinite(sample.center.x) ||
            !std::isfinite(sample.center.y) || !std::isfinite(sample.innerRadius) ||
            !std::isfinite(sample.outerRadius) || !std::isfinite(sample.innerRoundness) ||
            !std::isfinite(sample.outerRoundness) || !std::isfinite(sample.rotation) ||
            !std::isfinite(sample.scale)) {
          _status = ResolveStatus::Failed;
          return {};
        }
        auto tp = PolystarToTGFXPath(sample);
        auto* path = makePathFromTGFX(tp);
        RecordBake(element, path);
        output.push_back(path);
        break;
      }
      case NodeType::Rectangle:
      case NodeType::Ellipse:
      case NodeType::Path: {
        bool reversed = false;
        if (type == NodeType::Rectangle) {
          reversed = static_cast<const Rectangle*>(element)->reversed;
        } else if (type == NodeType::Ellipse) {
          reversed = static_cast<const Ellipse*>(element)->reversed;
        } else {
          reversed = static_cast<const Path*>(element)->reversed;
        }
        if (reversed) {
          auto tp = PrimitiveToTGFXPath(element, shapeOverrides, &pathSidecars);
          auto* path = makePathFromTGFX(tp);
          RecordBake(element, path);
          output.push_back(path);
          break;
        }
        output.push_back(element);
        break;
      }
      case NodeType::Group:
      case NodeType::TextBox: {
        if (type == NodeType::TextBox && static_cast<const TextBox*>(element)->elements.empty()) {
          output.push_back(element);
          break;
        }
        if (!consumeElements(1)) {
          return {};
        }
        Group* clone = nullptr;
        if (type == NodeType::TextBox) {
          auto* box = _storage->makeNode<TextBox>();
          *box = *static_cast<const TextBox*>(element);
          clone = box;
        } else {
          clone = _storage->makeNode<Group>();
          *clone = *static_cast<const Group*>(element);
        }
        clone->id.clear();
        clone->elements = resolve(clone->elements);
        RecordBake(element, clone);
        output.push_back(clone);
        break;
      }
      case NodeType::TrimPath: {
        auto* trim = static_cast<const TrimPath*>(element);
        float trimStart = 0;
        float trimEnd = 0;
        float trimOffset = 0;
        trimValues(trim, &trimStart, &trimEnd, &trimOffset);
        if (!std::isfinite(trimStart) || !std::isfinite(trimEnd) || !std::isfinite(trimOffset)) {
          _status = ResolveStatus::Failed;
          return {};
        }
        if (trim->type == TrimType::Separate) {
          ResolverScopeSlotHost slotHost = {};
          slotHost.resolver = this;
          slotHost.trim = trim;
          slotHost.mode = ResolverScopeSlotHost::Mode::TrimSeparate;
          if (!tgfx::evaluation::VisitMutableVectorScopeSlots<ResolverScopeSlotHost>(
                  &output, 0, tgfx::evaluation::VectorScopeSelection::LiveGeometry, &slotHost)) {
            _status = ResolveStatus::Failed;
            return {};
          }
        } else {
          ResolverScopeSlotHost slotHost = {};
          slotHost.resolver = this;
          slotHost.mode = ResolverScopeSlotHost::Mode::CollectSlots;
          if (!tgfx::evaluation::VisitMutableVectorScopeSlots<ResolverScopeSlotHost>(
                  &output, 0, tgfx::evaluation::VectorScopeSelection::LiveGeometry, &slotHost)) {
            _status = ResolveStatus::Failed;
            return {};
          }
          applyContinuousTrim(slotHost.slots, trim);
        }
        if (_status == ResolveStatus::Failed) {
          return {};
        }
        break;
      }
      case NodeType::RoundCorner: {
        auto* rc = static_cast<const RoundCorner*>(element);
        if (!std::isfinite(cornerRadius(rc))) {
          _status = ResolveStatus::Failed;
          return {};
        }
        ResolverScopeSlotHost slotHost = {};
        slotHost.resolver = this;
        slotHost.corner = rc;
        slotHost.mode = ResolverScopeSlotHost::Mode::RoundCorner;
        if (!tgfx::evaluation::VisitMutableVectorScopeSlots<ResolverScopeSlotHost>(
                &output, 0, tgfx::evaluation::VectorScopeSelection::LiveGeometry, &slotHost)) {
          _status = ResolveStatus::Failed;
          return {};
        }
        if (_status == ResolveStatus::Failed) {
          return {};
        }
        break;
      }
      case NodeType::MergePath: {
        auto* mp = static_cast<const MergePath*>(element);
        std::vector<const Element*> sources;
        std::vector<ShapeProvenance> provenance;
        for (const auto* prior : output) {
          auto priorType = prior->nodeType();
          if (priorType != NodeType::Rectangle && priorType != NodeType::Ellipse &&
              priorType != NodeType::Path && priorType != NodeType::Polystar &&
              priorType != NodeType::Group && priorType != NodeType::TextBox &&
              priorType != NodeType::Text) {
            continue;
          }
          for (auto* source : sourcesOf(prior)) {
            if (std::find(sources.begin(), sources.end(), source) == sources.end()) {
              sources.push_back(source);
            }
          }
          for (auto entry : provenanceOf(prior)) {
            provenance.push_back(std::move(entry));
          }
        }
        ResolverScopeMergeHost mergeHost = {};
        mergeHost.resolver = this;
        mergeHost.output = &output;
        mergeHost.overrides = &shapeOverrides;
        mergeHost.op = MergeModeToPathOp(mp->mode);
        const auto mergeStatus =
            tgfx::evaluation::MergeVectorScope<ResolverScopeMergeHost>(&mergeHost, &output, 0);
        if (mergeStatus == tgfx::evaluation::VectorScopeMergeStatus::Failed) {
          _status = ResolveStatus::Failed;
          return {};
        }
        if (mergeStatus == tgfx::evaluation::VectorScopeMergeStatus::NoGeometry) {
          break;
        }
        auto* path = mergeHost.mergedPath;
        if (path == nullptr) {
          _status = ResolveStatus::Failed;
          return {};
        }
        bakedSources[path] = std::move(sources);
        bakedProvenance[path] = std::move(provenance);
        if (mergeHost.combined.getFillType() == tgfx::PathFillType::EvenOdd ||
            mergeHost.combined.getFillType() == tgfx::PathFillType::InverseEvenOdd) {
          scopeNeedsEvenOddFill = true;
        }
        break;
      }
      case NodeType::Repeater: {
        auto* rep = static_cast<const Repeater*>(element);
        tgfx::evaluation::RepeaterCopyValues values = {};
        values.copies = rep->copies;
        if (auto override = repeaterCopiesOverrides.find(rep);
            override != repeaterCopiesOverrides.end()) {
          values.copies = override->second;
        }
        values.offset = rep->offset;
        values.anchorX = rep->anchor.x;
        values.anchorY = rep->anchor.y;
        values.positionX = rep->position.x;
        values.positionY = rep->position.y;
        values.rotation = rep->rotation;
        values.scaleX = rep->scale.x;
        values.scaleY = rep->scale.y;
        values.startAlpha = rep->startAlpha;
        values.endAlpha = rep->endAlpha;
        if (!tgfx::evaluation::RepeaterCopyValuesAreFinite(values)) {
          _status = ResolveStatus::Failed;
          return {};
        }
        const auto copies =
            tgfx::evaluation::ResolveRepeaterCopies(static_cast<double>(values.copies));
        if (copies.kind == tgfx::evaluation::RepeaterCopiesKind::Negative) {
          break;
        }
        if (copies.kind == tgfx::evaluation::RepeaterCopiesKind::Zero) {
          output.clear();
          break;
        }
        if (output.empty()) {
          break;
        }
        if (copies.kind != tgfx::evaluation::RepeaterCopiesKind::Positive) {
          _status = ResolveStatus::Failed;
          return {};
        }
        size_t bodySize = CountElements(output, _maxGeneratedElements);
        size_t remaining = _maxGeneratedElements - _generatedElements;
        // Clamp positive copies to the shared upper bound before reserve and expansion.
        const int maxCount = std::min(copies.count, static_cast<int>(detail::MAX_REPEATER_COPIES));
        // Budget validation uses the authored copy count so oversized repeats fail the export
        // budget instead of being silently truncated.
        if (remaining <= bodySize ||
            static_cast<size_t>(copies.count) > remaining / (bodySize + 1)) {
          _status = ResolveStatus::Failed;
          return {};
        }
        values.copies = std::min(values.copies, detail::MAX_REPEATER_COPIES);
        if (!consumeElements((bodySize + 1) * static_cast<size_t>(maxCount))) {
          return {};
        }
        std::vector<Element*> body = output;
        std::vector<Element*> generated;
        generated.reserve(static_cast<size_t>(maxCount));
        const tgfx::evaluation::RepeaterOrder order =
            rep->order == RepeaterOrder::BelowOriginal
                ? tgfx::evaluation::RepeaterOrder::BelowOriginal
                : tgfx::evaluation::RepeaterOrder::AboveOriginal;
        ResolverRepeaterCopyHost copyHost = {};
        copyHost.storage = _storage.get();
        copyHost.body = &body;
        copyHost.repeater = rep;
        copyHost.identities = &repeaterIdentities;
        copyHost.generated = &generated;
        tgfx::evaluation::VisitRepeaterCopies(values, order, maxCount, &copyHost);
        output = std::move(generated);
        break;
      }
      case NodeType::TextModifier: {
        auto* modifier = static_cast<const TextModifier*>(element);
        if (IsIdentityModifier(modifier)) {
          break;
        }
        bool bakedAll = true;
        for (const auto* prior : output) {
          if ((prior->nodeType() == NodeType::Group &&
               ContainsText(static_cast<const Group*>(prior)->elements)) ||
              (prior->nodeType() == NodeType::TextBox &&
               !static_cast<const TextBox*>(prior)->elements.empty())) {
            bakedAll = false;
            break;
          }
        }
        ResolverScopeRoleHost scopeHost = {};
        ResolverScopeTextCollector collector = {};
        tgfx::evaluation::VisitVectorScopeSlots(
            output, 0, tgfx::evaluation::VectorScopeSelection::TextOnly, &scopeHost, &collector);
        bool bakeGeometry = HasGeometryChannels(modifier);
        if (bakedAll && bakeGeometry) {
          for (const auto index : collector.indices) {
            auto* prior = output[index];
            if (!CanBakeTextModifier(static_cast<const Text*>(prior), modifier)) {
              bakedAll = false;
              break;
            }
          }
        }
        if (!bakedAll) {
          output.push_back(element);
          break;
        }
        size_t totalGlyphs = 0;
        if (bakeGeometry) {
          for (const auto index : collector.indices) {
            totalGlyphs += GlyphCount(static_cast<const Text*>(output[index]));
          }
        }
        size_t baseIndex = 0;
        bool geometryBaked = true;
        if (bakeGeometry) {
          for (const auto index : collector.indices) {
            auto* text = static_cast<const Text*>(output[index]);
            auto count = GlyphCount(text);
            auto* baked = bakeTextModifier(text, modifier, baseIndex, totalGlyphs);
            if (baked == nullptr) {
              geometryBaked = false;
              break;
            }
            output[index] = baked;
            baseIndex += count;
          }
        }
        if (!geometryBaked) {
          output.push_back(element);
          break;
        }
        if (HasPaintChannels(modifier)) {
          output.push_back(makePaintOnlyModifier(modifier));
        }
        break;
      }
      default:
        output.push_back(element);
        break;
    }
    if (_status == ResolveStatus::Failed) {
      return {};
    }
  }

  if (scopeNeedsEvenOddFill) {
    for (auto*& el : output) {
      if (el->nodeType() != NodeType::Fill) {
        continue;
      }
      if (!consumeElements(1)) {
        return {};
      }
      auto* clone = _storage->makeNode<Fill>();
      *clone = *static_cast<const Fill*>(el);
      clone->id.clear();
      clone->fillRule = FillRule::EvenOdd;
      RecordBake(el, clone);
      el = clone;
    }
  }

  return output;
}

}  // namespace pagx
