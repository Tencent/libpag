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
#include "pagx/utils/PolystarPath.h"
#include "pagx/utils/TextSelectorUtils.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/PathEffect.h"
#include "tgfx/core/PathMeasure.h"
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
  return makePathFromData(data);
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
                                      const std::vector<ShapeGeometryOverride>& overrides) {
  auto type = el->nodeType();
  if (type == NodeType::Path) {
    auto* p = static_cast<const Path*>(el);
    if (p->data == nullptr) {
      return tgfx::Path();
    }
    auto tp = tgfx::Path();
    if (auto* override = FindShapeOverride(overrides, el);
        override != nullptr && override->hasPoints) {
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
    tgfx::Path tp = {};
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
    tgfx::Rect rect = tgfx::Rect::MakeLTRB(renderPos.x - halfW, renderPos.y - halfH,
                                           renderPos.x + halfW, renderPos.y + halfH);
    float rad = std::min({roundness, halfW, halfH});
    if (rad < 0.0f) {
      rad = 0.0f;
    }
    // Mirror the tgfx renderer (Rectangle::apply): always go through
    // addRoundRect with startIndex=2 so a TrimPath / RoundCorner downstream
    // sees the same vertex order. Using addRect (default startIndex=0) starts
    // the contour at the top-left corner instead of mid-right, which made
    // trimmed rectangles render at a different position than the tgfx
    // baseline.
    tp.addRoundRect(rect, rad, rad, r->reversed, 2);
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
    float halfW = renderSize.width * 0.5f;
    float halfH = renderSize.height * 0.5f;
    tgfx::Rect rect = tgfx::Rect::MakeLTRB(renderPos.x - halfW, renderPos.y - halfH,
                                           renderPos.x + halfW, renderPos.y + halfH);
    tgfx::Path tp = {};
    // Mirrors tgfx Ellipse::apply: addOval with default startIndex=0 (top
    // centre point), so the trim's start anchor matches the renderer.
    tp.addOval(rect, e->reversed);
    return tp;
  }
  if (type == NodeType::Polystar) {
    auto* ps = static_cast<const Polystar*>(el);
    return PolystarToTGFXPath(SamplePolystar(ps));
  }
  return tgfx::Path();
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
                                    const std::vector<ShapeGeometryOverride>& overrides) {
  if (el->nodeType() == NodeType::Text) {
    tgfx::Path path = {};
    bool first = true;
    AppendGlyphGeometry(static_cast<const Text*>(el), tgfx::Matrix::I(), &path,
                        tgfx::PathOp::Append, &first);
    return path;
  }
  return PrimitiveToTGFXPath(el, overrides);
}

// Appends every shape accumulated by `el` to `combined`, applying the parent matrix. Groups are
// traversed so a MergePath can consume geometry nested under earlier Groups, matching tgfx's
// context-wide clear/merge. Painters and non-shape content are ignored.
static void AppendGeometryToPath(const Element* el, const tgfx::Matrix& parent,
                                 tgfx::Path* combined, tgfx::PathOp op, bool* first,
                                 const std::vector<ShapeGeometryOverride>& overrides) {
  if (el == nullptr) {
    return;
  }
  if (el->nodeType() == NodeType::Group || el->nodeType() == NodeType::TextBox) {
    auto* group = static_cast<const Group*>(el);
    auto matrix = parent;
    matrix.postConcat(ToTGFX(BuildGroupMatrix(group)));
    for (const auto* child : group->elements) {
      AppendGeometryToPath(child, matrix, combined, op, first, overrides);
    }
    return;
  }
  if (el->nodeType() == NodeType::Text) {
    AppendGlyphGeometry(static_cast<const Text*>(el), parent, combined, op, first);
    return;
  }
  auto type = el->nodeType();
  if (type != NodeType::Rectangle && type != NodeType::Ellipse && type != NodeType::Path &&
      type != NodeType::Polystar) {
    return;
  }
  auto path = PrimitiveToTGFXPath(el, overrides);
  if (path.isEmpty()) {
    return;
  }
  path.transform(parent);
  if (*first) {
    *combined = path;
    *first = false;
  } else {
    combined->addPath(path, op);
  }
}

//==============================================================================
// Modifier appliers. Each returns the new pagx::Path replacement(s).
//==============================================================================

Element* ModifierResolver::applyTrimToElement(Element* shape, const TrimPath* trim) {
  auto tp = ElementToTGFXPath(shape, shapeOverrides);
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
  auto effect = tgfx::PathEffect::MakeTrim(start, end);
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
  bool reversed = end < start;
  if (reversed) {
    start = 1.0f - start;
    end = 1.0f - end;
  }
  float shift = std::floor(start);
  start -= shift;
  end -= shift;

  size_t shapeCount = shapeSlots.size();
  std::vector<tgfx::Path> paths(shapeCount);
  std::vector<float> lengths(shapeCount, 0.0f);
  float totalLength = 0.0f;
  for (size_t i = 0; i < shapeCount; ++i) {
    size_t order = reversed ? (shapeCount - 1 - i) : i;
    const auto& slot = shapeSlots[order];
    auto path = ElementToTGFXPath((*slot.elements)[slot.index], shapeOverrides);
    if (reversed) {
      path.reverse();
    }
    auto pathMeasure = tgfx::PathMeasure::MakeFrom(path);
    float length = 0.0f;
    if (pathMeasure != nullptr) {
      do {
        length += pathMeasure->getLength();
      } while (pathMeasure->nextContour());
    }
    lengths[order] = length;
    totalLength += length;
    if (!std::isfinite(totalLength)) {
      _status = ResolveStatus::Failed;
      return;
    }
    paths[order] = std::move(path);
  }
  if (totalLength <= 0.0f) {
    return;
  }

  float trimStart = start * totalLength;
  float trimEnd = end * totalLength;
  if (!std::isfinite(trimStart) || !std::isfinite(trimEnd)) {
    _status = ResolveStatus::Failed;
    return;
  }
  float addedLength = 0.0f;
  for (size_t i = 0; i < shapeCount; ++i) {
    size_t order = reversed ? (shapeCount - 1 - i) : i;
    float shapeLength = lengths[order];
    if (shapeLength <= 0.0f) {
      continue;
    }
    float shapeStart = addedLength;
    float shapeEnd = addedLength + shapeLength;
    float localStart = 0.0f;
    float localEnd = 0.0f;
    bool hasSegment = false;
    if (trimEnd <= totalLength) {
      if (trimStart < shapeEnd && trimEnd > shapeStart) {
        localStart = std::max(0.0f, trimStart - shapeStart) / shapeLength;
        localEnd = std::min(shapeLength, trimEnd - shapeStart) / shapeLength;
        hasSegment = true;
      }
    } else {
      float seg1Start = trimStart;
      float seg1End = totalLength;
      float seg2Start = 0.0f;
      float seg2End = trimEnd - totalLength;
      bool hasSeg1 = seg1Start < shapeEnd && seg1End > shapeStart;
      bool hasSeg2 = seg2Start < shapeEnd && seg2End > shapeStart;
      if (hasSeg1 && hasSeg2) {
        localStart = std::max(0.0f, seg1Start - shapeStart) / shapeLength;
        localEnd = std::min(shapeLength, seg2End - shapeStart) / shapeLength + 1.0f;
        hasSegment = true;
      } else if (hasSeg1) {
        localStart = std::max(0.0f, seg1Start - shapeStart) / shapeLength;
        localEnd = std::min(shapeLength, seg1End - shapeStart) / shapeLength;
        hasSegment = true;
      } else if (hasSeg2) {
        localStart = std::max(0.0f, seg2Start - shapeStart) / shapeLength;
        localEnd = std::min(shapeLength, seg2End - shapeStart) / shapeLength;
        hasSegment = true;
      }
    }
    addedLength += shapeLength;
    auto& path = paths[order];
    if (!hasSegment) {
      path.reset();
    } else {
      auto effect = tgfx::PathEffect::MakeTrim(localStart, localEnd);
      if (effect != nullptr && !effect->filterPath(&path)) {
        _status = ResolveStatus::Failed;
        return;
      }
    }
    const auto& slot = shapeSlots[order];
    auto*& element = (*slot.elements)[slot.index];
    auto* after = makePathFromTGFX(path);
    RecordBake(element, after);
    element = after;
    if (_status == ResolveStatus::Failed) {
      return;
    }
  }
}

Element* ModifierResolver::applyRoundCornerToElement(Element* shape, const RoundCorner* corner) {
  auto radius = cornerRadius(corner);
  if (radius <= 0.0f) {
    return shape;
  }
  auto tp = ElementToTGFXPath(shape, shapeOverrides);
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

static Group* MakeCopyGroup(PAGXDocument* doc, const std::vector<Element*>& body, float tx,
                            float ty, float rotation, float sx, float sy, float anchorX,
                            float anchorY, float alpha) {
  auto* g = doc->makeNode<Group>();
  g->elements = body;
  g->anchor = {anchorX, anchorY};
  g->position = {tx + anchorX, ty + anchorY};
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

void ModifierResolver::collectGeometrySlots(std::vector<Element*>& elements,
                                            std::vector<GeometrySlot>& slots) {
  for (size_t i = 0; i < elements.size(); ++i) {
    auto* element = elements[i];
    if (element->nodeType() == NodeType::Group || element->nodeType() == NodeType::TextBox) {
      if (!consumeElements(1)) {
        return;
      }
      Group* clone = nullptr;
      if (element->nodeType() == NodeType::TextBox) {
        auto* box = _storage->makeNode<TextBox>();
        *box = *static_cast<const TextBox*>(element);
        clone = box;
      } else {
        clone = _storage->makeNode<Group>();
        *clone = *static_cast<const Group*>(element);
      }
      clone->id.clear();
      RecordBake(element, clone);
      elements[i] = clone;
      collectGeometrySlots(clone->elements, slots);
    } else if (element->nodeType() == NodeType::Rectangle ||
               element->nodeType() == NodeType::Ellipse || element->nodeType() == NodeType::Path ||
               element->nodeType() == NodeType::Polystar || element->nodeType() == NodeType::Text) {
      slots.push_back({&elements, i});
    }
    if (_status == ResolveStatus::Failed) {
      return;
    }
  }
}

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
          auto tp = PrimitiveToTGFXPath(element, shapeOverrides);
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
        std::vector<GeometrySlot> shapeSlots;
        collectGeometrySlots(output, shapeSlots);
        if (_status == ResolveStatus::Failed) {
          return {};
        }
        if (trim->type == TrimType::Separate) {
          for (const auto& slot : shapeSlots) {
            auto*& shape = (*slot.elements)[slot.index];
            shape = applyTrimToElement(shape, trim);
            if (_status == ResolveStatus::Failed) {
              return {};
            }
          }
        } else {
          applyContinuousTrim(shapeSlots, trim);
        }
        break;
      }
      case NodeType::RoundCorner: {
        auto* rc = static_cast<const RoundCorner*>(element);
        if (!std::isfinite(cornerRadius(rc))) {
          _status = ResolveStatus::Failed;
          return {};
        }
        std::vector<GeometrySlot> shapeSlots;
        collectGeometrySlots(output, shapeSlots);
        if (_status == ResolveStatus::Failed) {
          return {};
        }
        for (const auto& slot : shapeSlots) {
          auto*& shape = (*slot.elements)[slot.index];
          shape = applyRoundCornerToElement(shape, rc);
          if (_status == ResolveStatus::Failed) {
            return {};
          }
        }
        break;
      }
      case NodeType::MergePath: {
        auto* mp = static_cast<const MergePath*>(element);
        if (output.empty()) {
          break;
        }
        tgfx::Path combined = {};
        auto op = MergeModeToPathOp(mp->mode);
        bool firstPath = true;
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
          AppendGeometryToPath(prior, tgfx::Matrix::I(), &combined, op, &firstPath, shapeOverrides);
          for (auto* source : sourcesOf(prior)) {
            if (std::find(sources.begin(), sources.end(), source) == sources.end()) {
              sources.push_back(source);
            }
          }
          for (auto entry : provenanceOf(prior)) {
            provenance.push_back(std::move(entry));
          }
        }
        output.clear();
        auto* path = makePathFromTGFX(combined);
        if (path == nullptr) {
          return {};
        }
        bakedSources[path] = std::move(sources);
        bakedProvenance[path] = std::move(provenance);
        output.push_back(path);
        if (combined.getFillType() == tgfx::PathFillType::EvenOdd ||
            combined.getFillType() == tgfx::PathFillType::InverseEvenOdd) {
          scopeNeedsEvenOddFill = true;
        }
        break;
      }
      case NodeType::Repeater: {
        auto* rep = static_cast<const Repeater*>(element);
        float copiesF = rep->copies;
        if (auto override = repeaterCopiesOverrides.find(rep);
            override != repeaterCopiesOverrides.end()) {
          copiesF = override->second;
        }
        if (!std::isfinite(copiesF) || !std::isfinite(rep->offset) ||
            !std::isfinite(rep->position.x) || !std::isfinite(rep->position.y) ||
            !std::isfinite(rep->rotation) || !std::isfinite(rep->scale.x) ||
            !std::isfinite(rep->scale.y) || !std::isfinite(rep->anchor.x) ||
            !std::isfinite(rep->anchor.y) || !std::isfinite(rep->startAlpha) ||
            !std::isfinite(rep->endAlpha)) {
          _status = ResolveStatus::Failed;
          return {};
        }
        if (copiesF < 0.0f) {
          break;
        }
        if (copiesF == 0.0f) {
          output.clear();
          break;
        }
        if (output.empty()) {
          break;
        }
        size_t bodySize = CountElements(output, _maxGeneratedElements);
        size_t remaining = _maxGeneratedElements - _generatedElements;
        double count = std::ceil(static_cast<double>(copiesF));
        if (remaining <= bodySize || count > std::numeric_limits<int>::max() ||
            count > static_cast<double>(remaining / (bodySize + 1))) {
          _status = ResolveStatus::Failed;
          return {};
        }
        int maxCount = static_cast<int>(count);
        if (!consumeElements((bodySize + 1) * static_cast<size_t>(maxCount))) {
          return {};
        }
        std::vector<Element*> body = output;
        std::vector<Element*> generated;
        generated.reserve(static_cast<size_t>(maxCount));
        for (int i = 0; i < maxCount; ++i) {
          float progress = static_cast<float>(i) + rep->offset;
          float sx = std::pow(rep->scale.x, progress);
          float sy = std::pow(rep->scale.y, progress);
          float rotation = rep->rotation * progress;
          float tx = rep->position.x * progress;
          float ty = rep->position.y * progress;
          float frac = progress / static_cast<float>(maxCount);
          float copyAlpha = rep->startAlpha + (rep->endAlpha - rep->startAlpha) * frac;
          if (i == maxCount - 1 && static_cast<float>(maxCount) != copiesF) {
            copyAlpha *= (copiesF - static_cast<float>(i));
          }
          // A negative scale raised to a fractional progress has no real power, so the copy has
          // no finite matrix and renders nothing. Drop it like the renderer instead of failing
          // the whole scope.
          if (!std::isfinite(progress) || !std::isfinite(sx) || !std::isfinite(sy) ||
              !std::isfinite(rotation) || !std::isfinite(tx) || !std::isfinite(ty) ||
              !std::isfinite(copyAlpha)) {
            continue;
          }
          auto* g = MakeCopyGroup(_storage.get(), body, tx, ty, rotation, sx, sy, rep->anchor.x,
                                  rep->anchor.y, copyAlpha);
          auto matrix = BuildGroupMatrix(g);
          if (!std::isfinite(matrix.a) || !std::isfinite(matrix.b) || !std::isfinite(matrix.c) ||
              !std::isfinite(matrix.d) || !std::isfinite(matrix.tx) || !std::isfinite(matrix.ty)) {
            continue;
          }
          repeaterIdentities[g] = {rep, static_cast<size_t>(i)};
          generated.push_back(g);
        }

        if (rep->order == RepeaterOrder::BelowOriginal) {
          std::reverse(generated.begin(), generated.end());
        }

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
        bool bakeGeometry = HasGeometryChannels(modifier);
        if (bakedAll && bakeGeometry) {
          for (const auto* prior : output) {
            if (prior->nodeType() == NodeType::Text &&
                !CanBakeTextModifier(static_cast<const Text*>(prior), modifier)) {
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
          for (const auto* prior : output) {
            if (prior->nodeType() == NodeType::Text) {
              totalGlyphs += GlyphCount(static_cast<const Text*>(prior));
            }
          }
        }
        size_t baseIndex = 0;
        bool geometryBaked = true;
        if (bakeGeometry) {
          for (auto*& slot : output) {
            if (slot->nodeType() != NodeType::Text) {
              continue;
            }
            auto* text = static_cast<const Text*>(slot);
            auto count = GlyphCount(text);
            auto* baked = bakeTextModifier(text, modifier, baseIndex, totalGlyphs);
            if (baked == nullptr) {
              geometryBaked = false;
              break;
            }
            slot = baked;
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
