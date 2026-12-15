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
//  Unless required by applicable law or agreed to in writing, software distributed under the
//  License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/svg/SVGCompositePlan.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/LayerFilter.h"
#include "pagx/nodes/LayerStyle.h"
#include "pagx/svg/SVGExportSession.h"
#include "pagx/svg/SVGPreparedEmitter.h"
#include "pagx/utils/RasterUtils.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/LayerRecorder.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/layerstyles/BackgroundBlurStyle.h"
#include "tgfx/layers/layerstyles/NoiseStyle.h"

namespace pagx {

static constexpr size_t NoCompositeIndex = std::numeric_limits<size_t>::max();

static bool CompositeFailure(SVGCompositePlan* plan, std::vector<std::string>* warnings,
                             const std::string& reason) {
  if (plan != nullptr && plan->budget != nullptr) plan->budget->reject(reason);
  if (warnings != nullptr) warnings->push_back(reason);
  return false;
}

static bool FiniteCompositeRect(const tgfx::Rect& rect) {
  return std::isfinite(rect.left) && std::isfinite(rect.top) && std::isfinite(rect.right) &&
         std::isfinite(rect.bottom) && std::isfinite(rect.width()) && std::isfinite(rect.height());
}

static bool HasComposite3D(const tgfx::Layer& layer) {
  auto matrix = layer.matrix3D();
  return matrix.getRowColumn(3, 0) != 0 || matrix.getRowColumn(3, 1) != 0 ||
         matrix.getRowColumn(3, 2) != 0 || matrix.getRowColumn(3, 3) != 1 ||
         matrix.getRowColumn(0, 2) != 0 || matrix.getRowColumn(1, 2) != 0 ||
         matrix.getRowColumn(2, 0) != 0 || matrix.getRowColumn(2, 1) != 0 ||
         matrix.getRowColumn(2, 2) != 1 || matrix.getRowColumn(2, 3) != 0;
}

static bool NoopCompositeStyle(const tgfx::LayerStyle& style) {
  switch (style.Type()) {
    case tgfx::LayerStyleType::BackgroundBlur: {
      const auto& blur = static_cast<const tgfx::BackgroundBlurStyle&>(style);
      return blur.blurrinessX() == 0 && blur.blurrinessY() == 0;
    }
    case tgfx::LayerStyleType::MonoNoise:
    case tgfx::LayerStyleType::DuoNoise:
    case tgfx::LayerStyleType::MultiNoise:
      return static_cast<const tgfx::NoiseStyle&>(style).density() == 0;
    default:
      return false;
  }
}

static bool UsesBackdrop(const tgfx::Layer& layer) {
  if (layer.blendMode() != tgfx::BlendMode::SrcOver) return true;
  const bool isolated =
      !layer.passThroughBackground() || !layer.filters().empty() || HasComposite3D(layer);
  for (const auto& style : layer.layerStyles()) {
    if (style != nullptr && !NoopCompositeStyle(*style) &&
        ((style->extraSourceType() &
          static_cast<uint32_t>(tgfx::LayerStyleExtraSourceType::Background)) != 0 ||
         (!isolated && style->blendMode() != tgfx::BlendMode::SrcOver)))
      return true;
  }
  return false;
}

static bool AddCompositeScope(SVGCompositePlan* plan, const std::shared_ptr<tgfx::Layer>& layer,
                              size_t parent, const std::string& structuralPath,
                              std::unordered_map<const tgfx::Layer*, size_t>* index,
                              const std::unordered_map<const tgfx::Layer*, size_t>& frameIndex,
                              size_t depth) {
  if (layer == nullptr || depth > plan->options.budget.maxReferenceDepth ||
      index->count(layer.get()) != 0 || !plan->budget->consume(SVGBudgetKind::GeneratedElements, 1))
    return false;
  if (!std::isfinite(layer->alpha())) return false;
  auto matrix = layer->matrix3D();
  for (int row = 0; row < 4; row++) {
    for (int column = 0; column < 4; column++) {
      if (!std::isfinite(matrix.getRowColumn(row, column))) return false;
    }
  }
  SVGCompositeScope scope = {};
  scope.runtimeLayer = layer;
  scope.parent = parent;
  auto captured = frameIndex.find(layer.get());
  scope.frameLayer = captured == frameIndex.end() ? NoCompositeIndex : captured->second;
  scope.layerPath = scope.frameLayer == NoCompositeIndex
                        ? structuralPath
                        : plan->ownedFrame->layers[scope.frameLayer].layerPath;
  if ((scope.frameLayer == NoCompositeIndex && layer->type() != tgfx::LayerType::Layer) ||
      (scope.frameLayer != NoCompositeIndex && layer->type() != tgfx::LayerType::Vector &&
       layer->type() != tgfx::LayerType::Layer))
    return false;
  scope.active3D = layer->preserve3D() && layer->layerStyles().empty() &&
                   layer->filters().empty() && layer->mask() == nullptr;
  scope.requiresBackdrop = scope.active3D ? false : UsesBackdrop(*layer);
  scope.backdropIsolation = !layer->passThroughBackground() || !layer->filters().empty() ||
                            layer->blendMode() != tgfx::BlendMode::SrcOver || scope.active3D ||
                            HasComposite3D(*layer);
  bool hasOwnGeometry = false;
  if (scope.frameLayer != NoCompositeIndex) {
    for (const auto& op : plan->ownedFrame->layers[scope.frameLayer].draws) {
      if (op.paints.empty() && op.shape != nullptr && !op.shape->getPath().isEmpty())
        hasOwnGeometry = true;
      if (!scope.backdropIsolation) {
        for (const auto& paint : op.paints)
          if (paint.blendMode != tgfx::BlendMode::SrcOver) scope.requiresBackdrop = true;
      }
    }
  }
  for (const auto& style : layer->layerStyles()) {
    if (style != nullptr && !NoopCompositeStyle(*style) &&
        (style->contentSource() == tgfx::LayerStyleContentSource::All || !hasOwnGeometry)) {
      scope.fullStyleInput = true;
    }
  }
  scope.closedBoundary = scope.backdropIsolation || layer->mask() != nullptr ||
                         !layer->scrollRect().isEmpty() ||
                         (layer->allowsGroupOpacity() && layer->alpha() < 1) ||
                         scope.fullStyleInput || HasComposite3D(*layer);
  const auto current = plan->scopes.size();
  (*index)[layer.get()] = current;
  plan->scopes.push_back(std::move(scope));
  for (size_t child = 0; child < layer->children().size(); child++) {
    const auto childIndex = plan->scopes.size();
    if (!AddCompositeScope(plan, layer->children()[child], current,
                           structuralPath + "/child[" + std::to_string(child) + "]", index,
                           frameIndex, depth + 1))
      return false;
    plan->scopes[current].children.push_back(childIndex);
    if (!plan->scopes[current].backdropIsolation && plan->scopes[childIndex].requiresBackdrop) {
      plan->scopes[current].requiresBackdrop = true;
    }
  }
  return true;
}

static bool AddCompositeEvent(SVGCompositePlan* plan, SVGCompositeEvent event, size_t* drawCount) {
  if (!plan->budget->consume(SVGBudgetKind::GeneratedElements, 1)) return false;
  event.firstDraw = *drawCount;
  if (event.drawIds.size() > plan->options.budget.maxGeneratedElements -
                                 std::min(*drawCount, plan->options.budget.maxGeneratedElements))
    return false;
  if (!event.inputOnly) *drawCount += event.drawIds.size();
  event.endDraw = *drawCount;
  plan->events.push_back(std::move(event));
  return true;
}

static bool AddStyleEvents(SVGCompositePlan* plan, size_t scope, tgfx::LayerStylePosition position,
                           size_t* drawCount, bool inputOnly) {
  const auto& styles = plan->scopes[scope].runtimeLayer->layerStyles();
  for (size_t index = 0; index < styles.size(); index++) {
    if (styles[index] == nullptr || NoopCompositeStyle(*styles[index]) ||
        styles[index]->position() != position)
      continue;
    SVGCompositeEvent event = {};
    event.stage = position == tgfx::LayerStylePosition::Below ? SVGCompositeStage::Below
                                                              : SVGCompositeStage::Above;
    event.scope = scope;
    event.styleOrdinal = index;
    event.inputOnly = inputOnly;
    if (!AddCompositeEvent(plan, std::move(event), drawCount)) return false;
  }
  return true;
}

static bool AddPaintEvents(SVGCompositePlan* plan, size_t scope, tgfx::LayerPlacement placement,
                           size_t* drawCount, bool inputOnly) {
  const auto frameIndex = plan->scopes[scope].frameLayer;
  if (frameIndex == NoCompositeIndex) return true;
  const auto& layer = plan->ownedFrame->layers[frameIndex];
  SVGPreparedGlyphCursors cursors = {};
  for (size_t ordinal = 0; ordinal < layer.draws.size(); ordinal++) {
    const auto& op = layer.draws[ordinal];
    if (op.paints.size() != op.paintSnapshots.size()) return false;
    const auto glyphBase =
        op.textBlob == nullptr ? 0 : SVGPreparedEmitter::TakeGlyphOrdinal(op, &cursors);
    for (size_t paint = 0; paint < op.paints.size(); paint++) {
      if (op.paints[paint].placement != placement) continue;
      SVGCompositeEvent event = {};
      event.stage = placement == tgfx::LayerPlacement::Background ? SVGCompositeStage::Background
                                                                  : SVGCompositeStage::Foreground;
      event.scope = scope;
      event.drawOrdinal = ordinal;
      event.paintOrdinal = paint;
      event.inputOnly = inputOnly;
      if (op.textBlob == nullptr) {
        event.drawIds.push_back(
            SVGPreparedDrawIdentity(layer, op, 0, op.paintSnapshots[paint].role));
      } else {
        auto glyph = glyphBase;
        for (const auto& run : *op.textBlob) {
          if (run.glyphCount > plan->options.budget.maxGlyphs ||
              event.drawIds.size() > plan->options.budget.maxGlyphs - run.glyphCount)
            return false;
          for (size_t index = 0; index < run.glyphCount; index++, glyph++) {
            event.drawIds.push_back(
                SVGPreparedDrawIdentity(layer, op, glyph, op.paintSnapshots[paint].role));
          }
        }
      }
      if (!AddCompositeEvent(plan, std::move(event), drawCount)) return false;
    }
  }
  return true;
}

static bool BuildScopeEvents(SVGCompositePlan* plan, size_t scope, size_t* drawCount,
                             bool maskAncestor, size_t depth) {
  if (scope >= plan->scopes.size() || depth > plan->options.budget.maxReferenceDepth) return false;
  const auto inputOnly = maskAncestor || plan->scopes[scope].inputOnly;
  plan->scopes[scope].firstEvent = plan->events.size();
  SVGCompositeEvent enter = {};
  enter.stage = SVGCompositeStage::Enter;
  enter.scope = scope;
  enter.inputOnly = inputOnly;
  if (!AddCompositeEvent(plan, enter, drawCount) ||
      !AddStyleEvents(plan, scope, tgfx::LayerStylePosition::Below, drawCount, inputOnly) ||
      !AddPaintEvents(plan, scope, tgfx::LayerPlacement::Background, drawCount, inputOnly))
    return false;
  SVGCompositeEvent children = {};
  children.stage = SVGCompositeStage::Children;
  children.scope = scope;
  children.inputOnly = inputOnly;
  if (!AddCompositeEvent(plan, children, drawCount)) return false;
  for (auto child : plan->scopes[scope].children) {
    if (!BuildScopeEvents(plan, child, drawCount, inputOnly, depth + 1)) return false;
  }
  if (!AddStyleEvents(plan, scope, tgfx::LayerStylePosition::Above, drawCount, inputOnly) ||
      !AddPaintEvents(plan, scope, tgfx::LayerPlacement::Foreground, drawCount, inputOnly))
    return false;
  const auto& filters = plan->scopes[scope].runtimeLayer->filters();
  for (size_t index = 0; index < filters.size(); index++) {
    if (filters[index] == nullptr) continue;
    SVGCompositeEvent filter = {};
    filter.stage = SVGCompositeStage::Filter;
    filter.scope = scope;
    filter.styleOrdinal = index;
    filter.inputOnly = inputOnly;
    if (!AddCompositeEvent(plan, filter, drawCount)) return false;
  }
  SVGCompositeEvent close = {};
  close.stage = SVGCompositeStage::Close;
  close.scope = scope;
  close.inputOnly = inputOnly;
  if (!AddCompositeEvent(plan, close, drawCount)) return false;
  plan->scopes[scope].endEvent = plan->events.size();
  return true;
}

static size_t FindCompositeScope(const SVGCompositePlan& plan, const std::string& path) {
  for (size_t index = 0; index < plan.scopes.size(); index++) {
    if (plan.scopes[index].layerPath == path) return index;
  }
  return NoCompositeIndex;
}

static size_t CommonCompositeScope(const SVGCompositePlan& plan, size_t first, size_t second) {
  size_t depth = 0;
  for (auto current = first; current != NoCompositeIndex; current = plan.scopes[current].parent) {
    if (++depth > plan.scopes.size()) return NoCompositeIndex;
    size_t otherDepth = 0;
    for (auto other = second; other != NoCompositeIndex; other = plan.scopes[other].parent) {
      if (++otherDepth > plan.scopes.size()) return NoCompositeIndex;
      if (current == other) return current;
    }
  }
  return NoCompositeIndex;
}

static bool CloseCompositeRange(const SVGCompositePlan& plan, SVGCompositeConsumption* range) {
  bool changed = true;
  size_t passes = 0;
  while (changed) {
    if (++passes > plan.scopes.size() + 1) return false;
    changed = false;
    for (size_t index = 0; index < plan.scopes.size(); index++) {
      const auto& scope = plan.scopes[index];
      if (!scope.closedBoundary || scope.firstEvent < range->firstEvent ||
          scope.firstEvent >= range->endEvent || scope.endEvent <= range->endEvent)
        continue;
      range->endEvent = scope.endEvent;
      range->closedScope = CommonCompositeScope(plan, range->closedScope, index);
      if (range->closedScope == NoCompositeIndex) return false;
      changed = true;
    }
  }
  return range->firstEvent < range->endEvent && range->endEvent <= plan.events.size();
}

static bool CompositeMaskNeedsBackdrop(const SVGCompositePlan& plan, size_t mask) {
  std::vector<size_t> inputs = {mask};
  std::unordered_set<size_t> visited = {};
  for (size_t index = 0; index < inputs.size(); index++) {
    auto scopeIndex = inputs[index];
    if (scopeIndex >= plan.scopes.size() || !visited.insert(scopeIndex).second) continue;
    const auto& scope = plan.scopes[scopeIndex];
    for (const auto& style : scope.runtimeLayer->layerStyles()) {
      if (style != nullptr && !NoopCompositeStyle(*style) &&
          (style->extraSourceType() &
           static_cast<uint32_t>(tgfx::LayerStyleExtraSourceType::Background)) != 0)
        return true;
    }
    inputs.insert(inputs.end(), scope.children.begin(), scope.children.end());
    if (scope.mask != NoCompositeIndex) inputs.push_back(scope.mask);
    if (inputs.size() > plan.scopes.size() * 2) return true;
  }
  return false;
}

static bool MakeCompositeConsumption(const SVGCompositePlan& plan,
                                     const SVGCompositeRequest& request,
                                     SVGCompositeConsumption* result) {
  auto target = FindCompositeScope(plan, request.layerPath);
  if (target == NoCompositeIndex || plan.scopes[target].inputOnly) return false;
  SVGCompositeConsumption range = {};
  range.firstEvent = plan.scopes[target].firstEvent;
  range.endEvent = plan.scopes[target].endEvent;
  range.closedScope = target;
  range.purpose = request.purpose;
  range.requestLayers.push_back(request.layerPath);
  bool backdrop = request.requiresBackdrop || plan.scopes[target].requiresBackdrop;
  auto boundary = target;
  if (backdrop) {
    boundary = plan.scopes[target].parent;
    while (boundary != NoCompositeIndex && !plan.scopes[boundary].backdropIsolation) {
      boundary = plan.scopes[boundary].parent;
    }
    if (boundary == NoCompositeIndex) boundary = 0;
    range.firstEvent = plan.scopes[boundary].firstEvent;
    range.prefix = true;
    range.closedScope = boundary;
  }
  for (auto ancestor = target; ancestor != NoCompositeIndex;
       ancestor = plan.scopes[ancestor].parent) {
    if (!plan.scopes[ancestor].active3D && !HasComposite3D(*plan.scopes[ancestor].runtimeLayer))
      continue;
    range.firstEvent = std::min(range.firstEvent, plan.scopes[ancestor].firstEvent);
    range.endEvent = std::max(range.endEvent, plan.scopes[ancestor].endEvent);
    range.closedScope = CommonCompositeScope(plan, range.closedScope, ancestor);
    if (range.closedScope == NoCompositeIndex) return false;
  }
  for (size_t scopeIndex = 0; scopeIndex < plan.scopes.size(); scopeIndex++) {
    const auto& scope = plan.scopes[scopeIndex];
    if (scope.firstEvent < plan.scopes[target].firstEvent ||
        scope.endEvent > plan.scopes[target].endEvent || scope.mask == NoCompositeIndex ||
        !CompositeMaskNeedsBackdrop(plan, scope.mask))
      continue;
    auto common = CommonCompositeScope(plan, target, scope.mask);
    if (common == NoCompositeIndex) return false;
    auto boundary = common;
    while (plan.scopes[boundary].parent != NoCompositeIndex &&
           !plan.scopes[boundary].backdropIsolation) {
      boundary = plan.scopes[boundary].parent;
    }
    range.firstEvent = std::min(range.firstEvent, plan.scopes[boundary].firstEvent);
    range.endEvent = std::max(range.endEvent, plan.scopes[scope.mask].endEvent);
    range.closedScope = CommonCompositeScope(plan, range.closedScope, boundary);
    if (range.closedScope == NoCompositeIndex) return false;
    range.prefix = true;
  }
  if (!CloseCompositeRange(plan, &range)) return false;
  range.coordinateScope = range.prefix ? range.closedScope : plan.scopes[range.closedScope].parent;
  if (range.coordinateScope == NoCompositeIndex) range.coordinateScope = 0;
  const auto& root = plan.scopes[range.closedScope].runtimeLayer;
  const bool canFactor = !range.prefix && request.allowExternalTransformAlpha &&
                         root->mask() == nullptr && root->scrollRect().isEmpty() &&
                         !plan.scopes[range.closedScope].active3D && !HasComposite3D(*root) &&
                         !UsesBackdrop(*root);
  range.factorExternalTransformAlpha = canFactor;
  range.factorExternalAlpha =
      canFactor &&
      (root->allowsGroupOpacity() || !root->filters().empty() || !root->passThroughBackground());
  if (canFactor) range.coordinateScope = range.closedScope;
  range.coordinateSpace = plan.scopes[range.coordinateScope].layerPath;
  range.closedCompositeScope = plan.scopes[range.closedScope].layerPath;
  *result = std::move(range);
  return true;
}

static bool ConsumptionLess(const SVGCompositeConsumption& first,
                            const SVGCompositeConsumption& second) {
  return first.firstEvent < second.firstEvent ||
         (first.firstEvent == second.firstEvent && first.endEvent < second.endEvent);
}

static bool MergeCompositeConsumptions(SVGCompositePlan* plan) {
  std::sort(plan->consumptions.begin(), plan->consumptions.end(), ConsumptionLess);
  std::vector<SVGCompositeConsumption> merged = {};
  for (const auto& current : plan->consumptions) {
    if (merged.empty() || merged.back().endEvent <= current.firstEvent) {
      merged.push_back(current);
      continue;
    }
    auto& previous = merged.back();
    previous.endEvent = std::max(previous.endEvent, current.endEvent);
    previous.closedScope = CommonCompositeScope(*plan, previous.closedScope, current.closedScope);
    if (previous.closedScope == NoCompositeIndex) return false;
    previous.prefix = previous.prefix || current.prefix;
    previous.factorExternalTransformAlpha = false;
    previous.factorExternalAlpha = false;
    for (const auto& request : current.requestLayers) {
      if (std::find(previous.requestLayers.begin(), previous.requestLayers.end(), request) ==
          previous.requestLayers.end()) {
        previous.requestLayers.push_back(request);
      }
    }
    previous.purpose = previous.purpose == SVGCompositePurpose::StaticReplacement ||
                               current.purpose == SVGCompositePurpose::StaticReplacement
                           ? SVGCompositePurpose::StaticReplacement
                           : SVGCompositePurpose::SourceOracle;
    if (!CloseCompositeRange(*plan, &previous)) return false;
    previous.coordinateScope =
        previous.prefix ? previous.closedScope : plan->scopes[previous.closedScope].parent;
    if (previous.coordinateScope == NoCompositeIndex) previous.coordinateScope = 0;
    previous.coordinateSpace = plan->scopes[previous.coordinateScope].layerPath;
    previous.closedCompositeScope = plan->scopes[previous.closedScope].layerPath;
  }
  plan->consumptions = std::move(merged);
  return true;
}

static bool CompositePaintBounds(const tgfx::VectorDrawOp& op, const tgfx::LayerPaint& paint,
                                 tgfx::Rect* result) {
  tgfx::Rect bounds = tgfx::Rect::MakeEmpty();
  if (op.shape != nullptr) {
    auto path = op.shape->getPath();
    if (paint.style == tgfx::PaintStyle::Stroke) {
      if (paint.stroke.width <= 0) {
        *result = tgfx::Rect::MakeEmpty();
        return true;
      }
      if (paint.pathEffect != nullptr && !paint.pathEffect->filterPath(&path)) return false;
      auto original = path;
      auto stroke = paint.stroke;
      if (paint.strokeAlign != tgfx::StrokeAlign::Center) stroke.width *= 2;
      if (!stroke.applyToPath(&path, std::max(1.0f, op.matrix.getMaxScale()))) return false;
      if (paint.strokeAlign == tgfx::StrokeAlign::Inside)
        path.addPath(original, tgfx::PathOp::Intersect);
      else if (paint.strokeAlign == tgfx::StrokeAlign::Outside)
        path.addPath(original, tgfx::PathOp::Difference);
    }
    bounds = path.computeTightBounds();
  } else if (op.textBlob != nullptr) {
    bounds = op.textBlob->getBounds();
    if (paint.style == tgfx::PaintStyle::Stroke) {
      auto extent = paint.stroke.width * std::max(1.0f, paint.stroke.miterLimit);
      bounds.outset(extent, extent);
    }
  }
  if (!FiniteCompositeRect(bounds) || !op.matrix.isFinite()) return false;
  *result = op.matrix.mapRect(bounds);
  return FiniteCompositeRect(*result);
}

static bool CompositeOwnBounds(const SVGCompositePlan& plan, size_t scopeIndex,
                               tgfx::Rect* result) {
  tgfx::Rect bounds = tgfx::Rect::MakeEmpty();
  const auto frameIndex = plan.scopes[scopeIndex].frameLayer;
  if (frameIndex != NoCompositeIndex) {
    for (const auto& op : plan.ownedFrame->layers[frameIndex].draws) {
      if (op.shape != nullptr && op.paints.empty()) {
        if (!op.matrix.isFinite()) return false;
        bounds.join(op.matrix.mapRect(op.shape->getPath().computeTightBounds()));
      }
      for (const auto& paint : op.paints) {
        tgfx::Rect painted = tgfx::Rect::MakeEmpty();
        if (!CompositePaintBounds(op, paint, &painted)) return false;
        bounds.join(painted);
      }
    }
  }
  *result = bounds;
  return FiniteCompositeRect(bounds);
}

static bool CompositeLayerBounds(const std::shared_ptr<tgfx::Layer>& layer,
                                 const tgfx::Layer* coordinate, tgfx::Rect* result) {
  auto bounds = layer->getBounds(coordinate, true);
  if (!FiniteCompositeRect(bounds)) return false;
  auto scroll = layer->scrollRect();
  if (!scroll.isEmpty()) {
    auto matrix = layer->getRelativeMatrix(coordinate);
    if (!matrix.isFinite()) return false;
    auto window = matrix.mapRect(scroll);
    if (!FiniteCompositeRect(window)) return false;
    if (!bounds.intersect(window)) bounds.setEmpty();
  }
  *result = bounds;
  return true;
}

static bool CompositeEventBounds(const SVGCompositePlan& plan, const SVGCompositeConsumption& range,
                                 const SVGCompositeEvent& event, tgfx::Rect* result) {
  *result = tgfx::Rect::MakeEmpty();
  const auto& scope = plan.scopes[event.scope];
  if (scope.inputOnly) return true;
  const auto* coordinate = plan.scopes[range.coordinateScope].runtimeLayer.get();
  if (scope.firstEvent >= range.firstEvent && scope.endEvent <= range.endEvent) {
    if (event.stage == SVGCompositeStage::Enter)
      return CompositeLayerBounds(scope.runtimeLayer, coordinate, result);
    return true;
  }
  tgfx::Rect local = tgfx::Rect::MakeEmpty();
  if (event.drawOrdinal != NoCompositeIndex) {
    if (scope.frameLayer == NoCompositeIndex) return false;
    const auto& draws = plan.ownedFrame->layers[scope.frameLayer].draws;
    if (event.drawOrdinal >= draws.size() ||
        event.paintOrdinal >= draws[event.drawOrdinal].paints.size())
      return false;
    if (!CompositePaintBounds(draws[event.drawOrdinal],
                              draws[event.drawOrdinal].paints[event.paintOrdinal], &local))
      return false;
  } else if (event.stage == SVGCompositeStage::Below || event.stage == SVGCompositeStage::Above) {
    if (!CompositeOwnBounds(plan, event.scope, &local)) return false;
    const auto& styles = scope.runtimeLayer->layerStyles();
    if (event.styleOrdinal >= styles.size() || styles[event.styleOrdinal] == nullptr) return false;
    local = styles[event.styleOrdinal]->filterBounds(local, 1);
  } else
    return true;
  const auto matrix = scope.runtimeLayer->getRelativeMatrix(coordinate);
  if (!matrix.isFinite() || !FiniteCompositeRect(local)) return false;
  *result = matrix.mapRect(local);
  return FiniteCompositeRect(*result);
}

static bool ComputeConsumptionRegions(const SVGCompositePlan& plan,
                                      SVGCompositeConsumption* range) {
  const auto* coordinateSpace = plan.scopes[range->coordinateScope].runtimeLayer.get();
  tgfx::Rect replacement = tgfx::Rect::MakeEmpty(), sampling = tgfx::Rect::MakeEmpty();
  std::unordered_set<size_t> seen = {};
  std::unordered_set<std::string> identities = {};
  for (size_t index = range->firstEvent; index < range->endEvent; index++) {
    const auto& event = plan.events[index];
    if (!event.inputOnly) {
      for (const auto& identity : event.drawIds) {
        if (identity.empty() || !identities.insert(identity).second) return false;
        range->consumedDrawIds.push_back(identity);
      }
    }
    tgfx::Rect bounds = tgfx::Rect::MakeEmpty();
    if (!CompositeEventBounds(plan, *range, event, &bounds)) return false;
    replacement.join(bounds);
    const auto& scope = plan.scopes[event.scope];
    if (scope.inputOnly) continue;
    if (seen.insert(event.scope).second) range->appliedScopes.push_back(event.scope);
    if (event.stage != SVGCompositeStage::Below && event.stage != SVGCompositeStage::Above)
      continue;
    auto matrix = scope.runtimeLayer->getRelativeMatrix(coordinateSpace);
    if (!matrix.isFinite()) return false;
    tgfx::Rect localBounds = tgfx::Rect::MakeEmpty();
    if (scope.fullStyleInput)
      localBounds = scope.runtimeLayer->getBounds(scope.runtimeLayer.get(), true);
    else if (!CompositeOwnBounds(plan, event.scope, &localBounds))
      return false;
    if (!FiniteCompositeRect(localBounds)) return false;
    const auto& style = scope.runtimeLayer->layerStyles()[event.styleOrdinal];
    const auto background = style->filterBackground(localBounds, 1);
    if (!FiniteCompositeRect(background)) return false;
    sampling.join(matrix.mapRect(background));
  }
  if (range->firstEvent >= plan.events.size()) return false;
  range->firstDraw = plan.events[range->firstEvent].firstDraw;
  range->endDraw = plan.events[range->endEvent - 1].endDraw;
  sampling.join(replacement);
  if (plan.hasSourceViewport) {
    auto matrix = plan.scopes.front().runtimeLayer->getRelativeMatrix(coordinateSpace);
    if (!matrix.isFinite()) return false;
    auto viewport = matrix.mapRect(plan.sourceViewport);
    if (!FiniteCompositeRect(viewport)) return false;
    if (!replacement.intersect(viewport)) replacement.setEmpty();
    if (!sampling.intersect(viewport)) sampling.setEmpty();
    sampling.join(replacement);
  }
  range->replacementRegion = replacement;
  range->samplingRegion = sampling;
  for (auto scopeIndex : range->appliedScopes) {
    SVGCompositeAppliedState state = {};
    state.scope = scopeIndex;
    state.matrix = scopeIndex != range->coordinateScope &&
                   !(range->factorExternalTransformAlpha && scopeIndex == range->closedScope);
    state.alpha = !(range->factorExternalAlpha && scopeIndex == range->closedScope);
    const auto& scope = plan.scopes[scopeIndex];
    for (size_t index = scope.firstEvent; index < scope.endEvent; index++) {
      const auto& event = plan.events[index];
      if (event.scope == scopeIndex &&
          (event.stage == SVGCompositeStage::Below || event.stage == SVGCompositeStage::Above ||
           event.stage == SVGCompositeStage::Filter) &&
          (index < range->firstEvent || index >= range->endEvent))
        state.effects = false;
    }
    if (scopeIndex == range->closedScope) {
      range->appliedAlphaMaskScrollEffects =
          state.alpha && state.mask && state.scroll && state.effects;
    }
    range->appliedStates.push_back(state);
  }
  if (!replacement.isEmpty() && !sampling.isEmpty()) {
    range->samplingHalo.left = std::max(0.0f, replacement.left - sampling.left);
    range->samplingHalo.top = std::max(0.0f, replacement.top - sampling.top);
    range->samplingHalo.right = std::max(0.0f, sampling.right - replacement.right);
    range->samplingHalo.bottom = std::max(0.0f, sampling.bottom - replacement.bottom);
  }
  for (size_t scopeIndex = 0; scopeIndex < plan.scopes.size(); scopeIndex++) {
    const auto& scope = plan.scopes[scopeIndex];
    if (scope.firstEvent >= range->endEvent || scope.endEvent <= range->endEvent) continue;
    for (size_t index = range->endEvent; index < scope.endEvent; index++) {
      const auto& event = plan.events[index];
      if (event.scope == scopeIndex && (event.stage == SVGCompositeStage::Above ||
                                        event.stage == SVGCompositeStage::Foreground)) {
        range->remainingForeground.push_back(index);
      }
    }
  }
  return true;
}

template <typename T>
static bool CompositeChannelConstant(const Channel* channel) {
  const auto* typed = static_cast<const TypedChannel<T>*>(channel);
  if (typed->keyframes.empty()) return true;
  for (const auto& key : typed->keyframes) {
    if (key.value != typed->keyframes.front().value) return false;
  }
  return true;
}

static bool CompositeChannelConstant(const Channel* channel) {
  if (channel == nullptr) return true;
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      return CompositeChannelConstant<float>(channel);
    case ChannelValueType::Bool:
      return CompositeChannelConstant<bool>(channel);
    case ChannelValueType::Int:
      return CompositeChannelConstant<int>(channel);
    case ChannelValueType::String:
      return CompositeChannelConstant<std::string>(channel);
    case ChannelValueType::ImageRef:
      return CompositeChannelConstant<ImageRef>(channel);
    case ChannelValueType::Color:
      return CompositeChannelConstant<Color>(channel);
    case ChannelValueType::Matrix:
      return CompositeChannelConstant<Matrix>(channel);
    case ChannelValueType::PAGImage:
      return CompositeChannelConstant<std::shared_ptr<PAGImage>>(channel);
    case ChannelValueType::Matrix3D:
      return CompositeChannelConstant<Matrix3D>(channel);
  }
  return false;
}

static const Node* CompositeSourceNode(const SVGInstanceLayerSnapshot& layer, const void* tag) {
  const auto* node = static_cast<const Node*>(tag);
  return layer.contextDoc != nullptr && layer.contextDoc->ownsNode(node) ? node : nullptr;
}

static bool ExternalCompositeChannel(const SVGAnimationBinding& binding, bool alpha) {
  if (binding.channel == nullptr) return false;
  if (binding.channel->name == "alpha") return alpha;
  return SVGAnimationPlan::IsTransformChannel(NodeType::Layer, binding.channel->name);
}

static bool BindingLess(const SVGAnimationBinding& first, const SVGAnimationBinding& second) {
  if (first.instancePath != second.instancePath) return first.instancePath < second.instancePath;
  if (first.driverOrdinal != second.driverOrdinal)
    return first.driverOrdinal < second.driverOrdinal;
  return first.writeOrdinal < second.writeOrdinal;
}

static void AddNodeDynamics(const SVGAnimationPlan& animation,
                            const SVGInstanceLayerSnapshot& layer, const Node* node, bool external,
                            SVGCompositeConsumption* range,
                            std::unordered_set<std::string>* visited) {
  if (node == nullptr) return;
  auto* bindings = animation.BindingsFor(layer.instancePath, node);
  if (bindings == nullptr) return;
  for (const auto& binding : *bindings) {
    auto key = binding.instancePath + "/driver[" + std::to_string(binding.driverOrdinal) +
               "]/write[" + std::to_string(binding.writeOrdinal) + "]";
    if (!binding.playing || CompositeChannelConstant(binding.channel) ||
        !visited->insert(key).second)
      continue;
    if (external && ExternalCompositeChannel(binding, range->factorExternalAlpha))
      range->externalTransformAlphaBindings.push_back(binding);
    else
      range->internalBindings.push_back(binding);
  }
}

static bool CompositeStyleMayActivate(const SVGAnimationPlan& animation,
                                      const SVGInstanceLayerSnapshot& layer, const Node* node,
                                      const tgfx::LayerStyle& actual) {
  if (!NoopCompositeStyle(actual)) return true;
  const auto* bindings = animation.BindingsFor(layer.instancePath, node);
  if (bindings == nullptr) return false;
  for (const auto& binding : *bindings) {
    if (!binding.playing || binding.channel == nullptr || CompositeChannelConstant(binding.channel))
      continue;
    const auto& name = binding.channel->name;
    if (name == "density" || name == "blurX" || name == "blurY") return true;
  }
  return false;
}

static void FindConsumptionDynamics(const SVGCompositePlan& plan, const SVGAnimationPlan* animation,
                                    SVGCompositeConsumption* range) {
  if (animation == nullptr) return;
  std::unordered_set<std::string> visited = {};
  std::vector<size_t> inputs = range->appliedScopes;
  std::unordered_set<size_t> inputSet(inputs.begin(), inputs.end());
  for (size_t index = 0; index < inputs.size(); index++) {
    const auto& scope = plan.scopes[inputs[index]];
    if (scope.mask != NoCompositeIndex && inputSet.insert(scope.mask).second)
      inputs.push_back(scope.mask);
    if (scope.inputOnly) {
      for (auto child : scope.children)
        if (inputSet.insert(child).second) inputs.push_back(child);
    }
  }
  for (auto scopeIndex : inputs) {
    const auto& scope = plan.scopes[scopeIndex];
    if (scope.frameLayer == NoCompositeIndex) continue;
    const auto& layer = plan.ownedFrame->layers[scope.frameLayer];
    const auto external = range->factorExternalTransformAlpha && scopeIndex == range->closedScope;
    AddNodeDynamics(*animation, layer, layer.source, external, range, &visited);
    if (layer.source != nullptr) {
      for (const auto* style : layer.source->styles) {
        for (const auto& actual : layer.runtimeLayer->layerStyles()) {
          if (actual != nullptr &&
              plan.ownedFrame->IsBindingEndpoint(layer.instancePath, style, actual.get()) &&
              CompositeStyleMayActivate(*animation, layer, style, *actual)) {
            AddNodeDynamics(*animation, layer, style, false, range, &visited);
          }
        }
      }
      for (const auto* filter : layer.source->filters) {
        for (const auto& actual : layer.runtimeLayer->filters()) {
          if (plan.ownedFrame->IsBindingEndpoint(layer.instancePath, filter, actual.get())) {
            AddNodeDynamics(*animation, layer, filter, false, range, &visited);
          }
        }
      }
    }
    for (const auto& op : layer.draws) {
      AddNodeDynamics(*animation, layer, CompositeSourceNode(layer, op.sourceTag), false, range,
                      &visited);
      AddNodeDynamics(*animation, layer, CompositeSourceNode(layer, op.painterTag), false, range,
                      &visited);
      for (const auto& dependency : op.dependencies) {
        AddNodeDynamics(*animation, layer, CompositeSourceNode(layer, dependency.sourceTag), false,
                        range, &visited);
      }
      for (const auto& snapshot : op.paintSnapshots) {
        for (const auto& alpha : snapshot.alphaFactors) {
          AddNodeDynamics(*animation, layer, CompositeSourceNode(layer, alpha.sourceTag), false,
                          range, &visited);
        }
      }
    }
    if (layer.contextDoc != nullptr) {
      const auto& instances = animation->InstanceBindings();
      auto instance = instances.find(layer.instancePath);
      if (instance != instances.end()) {
        for (const auto& node : instance->second) {
          if (node.first == nullptr) continue;
          if (layer.instanceIndex >= plan.ownedFrame->instances.size()) continue;
          for (const auto& endpoint :
               plan.ownedFrame->instances[layer.instanceIndex]->resourceEndpoints) {
            if (endpoint.node != node.first) continue;
            for (const auto& op : layer.draws) {
              if (op.colorSource != nullptr && endpoint.identity == op.colorSource.get()) {
                AddNodeDynamics(*animation, layer, node.first, false, range, &visited);
                break;
              }
            }
          }
        }
      }
    }
  }
  std::sort(range->internalBindings.begin(), range->internalBindings.end(), BindingLess);
  std::sort(range->externalTransformAlphaBindings.begin(),
            range->externalTransformAlphaBindings.end(), BindingLess);
  range->needsAnimationCompilation = !range->internalBindings.empty();
  range->needsExternalAnimationCompilation = !range->externalTransformAlphaBindings.empty();
}

static bool MarkCompositeMaskInputs(SVGCompositePlan* plan, size_t scope, size_t depth) {
  if (scope >= plan->scopes.size() || depth > plan->options.budget.maxReferenceDepth) return false;
  plan->scopes[scope].inputOnly = true;
  for (auto child : plan->scopes[scope].children) {
    if (!MarkCompositeMaskInputs(plan, child, depth + 1)) return false;
  }
  return true;
}

bool BuildSVGCompositePlan(std::shared_ptr<const SVGFrameSnapshot> ownedFrame,
                           const std::vector<SVGCompositeRequest>& requests,
                           const SVGAnimationPlan* animation, const SVGExportOptions& options,
                           std::shared_ptr<SVGExportBudget> budget, SVGCompositePlan* result,
                           std::vector<std::string>* warnings) {
  if (result == nullptr || ownedFrame == nullptr || ownedFrame->root == nullptr ||
      budget == nullptr || budget->failed())
    return false;
  SVGCompositePlan plan = {};
  plan.ownedFrame = std::move(ownedFrame);
  plan.options = options;
  plan.requests = requests;
  plan.budget = std::move(budget);
  if (!plan.ownedFrame->instances.empty() &&
      plan.ownedFrame->instances.front()->contextDoc != nullptr) {
    const auto* document = plan.ownedFrame->instances.front()->contextDoc;
    if (!std::isfinite(document->width) || !std::isfinite(document->height) ||
        document->width < 0 || document->height < 0) {
      return CompositeFailure(&plan, warnings, "Composite source canvas is invalid.");
    }
    plan.hasSourceViewport = true;
    plan.sourceViewport = tgfx::Rect::MakeWH(document->width, document->height);
  }
  std::unordered_map<const tgfx::Layer*, size_t> index = {}, frameIndex = {};
  for (size_t layer = 0; layer < plan.ownedFrame->layers.size(); layer++) {
    auto* runtime = plan.ownedFrame->layers[layer].runtimeLayer.get();
    if (runtime == nullptr || !frameIndex.emplace(runtime, layer).second) {
      return CompositeFailure(&plan, warnings,
                              "Composite source layer identity is missing or ambiguous.");
    }
  }
  if (!AddCompositeScope(&plan, plan.ownedFrame->root, NoCompositeIndex, "root", &index, frameIndex,
                         0)) {
    return CompositeFailure(&plan, warnings,
                            "Actual composite source tree exceeds its scope budget.");
  }
  for (size_t scope = 0; scope < plan.scopes.size(); scope++) {
    auto mask = plan.scopes[scope].runtimeLayer->mask();
    if (mask == nullptr) continue;
    auto found = index.find(mask.get());
    if (found == index.end())
      return CompositeFailure(&plan, warnings,
                              "Actual composite mask is outside its owned actor tree.");
    plan.scopes[scope].mask = found->second;
    if (!MarkCompositeMaskInputs(&plan, found->second, 0)) {
      return CompositeFailure(&plan, warnings,
                              "Actual composite mask subtree exceeds its depth limit.");
    }
  }
  size_t drawCount = 0;
  if (!BuildScopeEvents(&plan, 0, &drawCount, false, 0)) {
    return CompositeFailure(&plan, warnings,
                            "Actual composite event or draw budget was exhausted.");
  }
  for (const auto& request : requests) {
    SVGCompositeConsumption consumption = {};
    if (!MakeCompositeConsumption(plan, request, &consumption)) {
      return CompositeFailure(&plan, warnings,
                              "Requested composite scope is missing or cannot be closed.");
    }
    plan.consumptions.push_back(std::move(consumption));
  }
  if (!MergeCompositeConsumptions(&plan)) {
    return CompositeFailure(&plan, warnings,
                            "Overlapping composite consumptions cannot be closed.");
  }
  for (auto& consumption : plan.consumptions) {
    if (!ComputeConsumptionRegions(plan, &consumption)) {
      return CompositeFailure(&plan, warnings,
                              "Composite replacement or sampling region is invalid.");
    }
    FindConsumptionDynamics(plan, animation, &consumption);
  }
  *result = std::move(plan);
  return true;
}

/** Records the source-owned prepared operations through the same public recorder used by VectorLayer. */
class PreparedCompositeLayer : public tgfx::VectorLayer {
 public:
  PreparedCompositeLayer(std::vector<tgfx::VectorDrawOp> draws,
                         const std::shared_ptr<tgfx::Layer>& source,
                         const tgfx::VectorPrepareUsage& usage,
                         std::shared_ptr<SVGExportBudget> budget)
      : draws(std::move(draws)), usage(usage), budget(std::move(budget)) {
    if (source->type() == tgfx::LayerType::Vector) {
      const auto* vector = static_cast<const tgfx::VectorLayer*>(source.get());
      setContents(vector->contents());
    }
  }

 protected:
  void onUpdateContent(tgfx::LayerRecorder* recorder) override {
    for (const auto& op : draws) {
      recorder->setMatrix(op.matrix);
      if (op.paints.empty() && op.shape != nullptr) recorder->addShape(op.shape, nullptr);
      for (const auto& paint : op.paints) {
        if (op.shape != nullptr) recorder->addShape(op.shape, &paint);
        else if (op.textBlob != nullptr)
          recorder->addTextBlob(op.textBlob, &paint);
      }
      recorder->resetMatrix();
    }
  }

  std::optional<tgfx::StyledShape> onGetContentShape() override {
    if (shapeQueried) return contentShape;
    shapeQueried = true;
    size_t entries = 0;
    const size_t counts[] = {usage.geometries, usage.painters, usage.captures,
                             usage.draws,      usage.copies,   usage.metadataEntries};
    for (auto count : counts) {
      if (count > std::numeric_limits<size_t>::max() - entries) {
        budget->reject("Source content-shape query metadata overflows its quota.");
        return std::nullopt;
      }
      entries += count;
    }
    if (!budget->consume(SVGBudgetKind::GeometryPoints, usage.geometryPoints) ||
        !budget->consume(SVGBudgetKind::Glyphs, usage.glyphs) ||
        !budget->consume(SVGBudgetKind::GeneratedElements, entries))
      return std::nullopt;
    contentShape = tgfx::VectorLayer::onGetContentShape();
    return contentShape;
  }

 private:
  std::vector<tgfx::VectorDrawOp> draws = {};
  tgfx::VectorPrepareUsage usage = {};
  std::shared_ptr<SVGExportBudget> budget = nullptr;
  std::optional<tgfx::StyledShape> contentShape = std::nullopt;
  bool shapeQueried = false;
};

static ResourceResult CompositeRasterFailure(const std::shared_ptr<SVGExportBudget>& budget,
                                             const std::string& reason) {
  ResourceResult result = {};
  result.state = ResourceState::Failed;
  result.reason = reason;
  if (budget != nullptr) budget->reject(reason);
  return result;
}

static bool SameCompositeEvent(const SVGCompositeEvent& first, const SVGCompositeEvent& second,
                               const SVGCompositePlan& initial, const SVGCompositePlan& fresh) {
  return first.stage == second.stage && first.drawOrdinal == second.drawOrdinal &&
         first.paintOrdinal == second.paintOrdinal && first.styleOrdinal == second.styleOrdinal &&
         initial.scopes[first.scope].layerPath == fresh.scopes[second.scope].layerPath &&
         first.drawIds == second.drawIds;
}

static void CopyCompositeProperties(const tgfx::Layer& source, tgfx::Layer* target) {
  target->setName(source.name());
  target->setMatrix3D(source.matrix3D());
  target->setAlpha(source.alpha());
  target->setBlendMode(source.blendMode());
  target->setPassThroughBackground(source.passThroughBackground());
  target->setPreserve3D(source.preserve3D());
  target->setVisible(source.visible());
  target->setAllowsGroupOpacity(source.allowsGroupOpacity());
  target->setAllowsEdgeAntialiasing(source.allowsEdgeAntialiasing());
  target->setScrollRect(source.scrollRect());
  target->setMaskType(source.maskType());
}

static bool BuildCompositeReplay(const SVGCompositePlan& plan, const SVGCompositeConsumption& range,
                                 std::shared_ptr<tgfx::Layer>* root,
                                 std::shared_ptr<tgfx::Layer>* coordinateSpace) {
  std::vector<std::shared_ptr<tgfx::Layer>> layers(plan.scopes.size());
  std::vector<std::vector<std::pair<size_t, size_t>>> selectedPaints(plan.scopes.size());
  std::vector<std::vector<size_t>> selectedStyles(plan.scopes.size());
  std::vector<bool> selectedFilters(plan.scopes.size(), false),
      selectedScopes(plan.scopes.size(), false);
  for (size_t index = range.firstEvent; index < range.endEvent; index++) {
    const auto& event = plan.events[index];
    selectedScopes[event.scope] = true;
    if (event.drawOrdinal != NoCompositeIndex)
      selectedPaints[event.scope].push_back({event.drawOrdinal, event.paintOrdinal});
    if (event.stage == SVGCompositeStage::Below || event.stage == SVGCompositeStage::Above)
      selectedStyles[event.scope].push_back(event.styleOrdinal);
    if (event.stage == SVGCompositeStage::Filter) selectedFilters[event.scope] = true;
  }
  for (size_t index = 0; index < plan.scopes.size(); index++) {
    const auto& scope = plan.scopes[index];
    const auto& source = scope.runtimeLayer;
    const auto fullMask = scope.inputOnly;
    std::vector<tgfx::VectorDrawOp> draws = {};
    if (scope.frameLayer != NoCompositeIndex) {
      draws = plan.ownedFrame->layers[scope.frameLayer].draws;
      for (size_t ordinal = 0; ordinal < draws.size(); ordinal++) {
        if (fullMask) continue;
        for (size_t paint = 0; paint < draws[ordinal].paints.size(); paint++) {
          const auto selected =
              std::find(selectedPaints[index].begin(), selectedPaints[index].end(),
                        std::make_pair(ordinal, paint));
          if (selected == selectedPaints[index].end()) draws[ordinal].paints[paint].color.alpha = 0;
        }
      }
    }
    auto usage = scope.frameLayer == NoCompositeIndex
                     ? tgfx::VectorPrepareUsage{}
                     : plan.ownedFrame->layers[scope.frameLayer].prepareUsage;
    auto layer =
        std::make_shared<PreparedCompositeLayer>(std::move(draws), source, usage, plan.budget);
    CopyCompositeProperties(*source, layer.get());
    std::vector<std::shared_ptr<tgfx::LayerStyle>> styles = {};
    for (size_t style = 0; style < source->layerStyles().size(); style++) {
      if (fullMask || std::find(selectedStyles[index].begin(), selectedStyles[index].end(),
                                style) != selectedStyles[index].end())
        styles.push_back(source->layerStyles()[style]);
    }
    layer->setLayerStyles(styles);
    if (fullMask || selectedFilters[index]) layer->setFilters(source->filters());
    if (source->preserve3D() && !scope.active3D) layer->setPreserve3D(false);
    if (!selectedScopes[index] && !fullMask) {
      layer->setAlpha(1);
      layer->setBlendMode(tgfx::BlendMode::SrcOver);
      layer->setPassThroughBackground(true);
      layer->setAllowsGroupOpacity(false);
    }
    if (range.factorExternalTransformAlpha && index == range.closedScope) {
      if (range.factorExternalAlpha) layer->setAlpha(1);
      layer->setMatrix(tgfx::Matrix::I());
    }
    layers[index] = std::move(layer);
  }
  for (size_t index = 0; index < plan.scopes.size(); index++) {
    for (auto child : plan.scopes[index].children) layers[index]->addChild(layers[child]);
  }
  for (size_t index = 0; index < plan.scopes.size(); index++) {
    auto mask = plan.scopes[index].mask;
    if (mask != NoCompositeIndex && (selectedScopes[index] || plan.scopes[index].inputOnly))
      layers[index]->setMask(layers[mask]);
  }
  *root = layers.front();
  *coordinateSpace = layers[range.coordinateScope];
  return true;
}

SVGCompositeRaster RenderSVGCompositeConsumption(GPUContext* gpu, SVGExportSession* session,
                                                 const SVGCompositePlan& plan,
                                                 size_t consumptionIndex, int64_t elapsedUs,
                                                 float pixelScale) {
  SVGCompositeRaster result = {};
  if (session == nullptr || plan.ownedFrame == nullptr ||
      consumptionIndex >= plan.consumptions.size() || plan.budget == nullptr ||
      plan.budget->failed()) {
    result.resource =
        CompositeRasterFailure(plan.budget, "Closed composite render input is unavailable.");
    return result;
  }
  const auto& initial = plan.consumptions[consumptionIndex];
  result.coordinateSpace = initial.coordinateSpace;
  result.consumedDrawIds = initial.consumedDrawIds;
  if (initial.needsAnimationCompilation && initial.purpose != SVGCompositePurpose::SourceOracle) {
    result.resource =
        CompositeRasterFailure(plan.budget,
                               "Active internal composite dependencies need N/G compilation or B/U "
                               "rejection; static freezing is forbidden.");
    return result;
  }
  auto frame = session->PrepareFrame(elapsedUs);
  if (frame == nullptr) {
    result.resource =
        CompositeRasterFailure(plan.budget, "Fresh source composite actors could not be prepared.");
    return result;
  }
  SVGCompositePlan fresh = {};
  if (!BuildSVGCompositePlan(frame, plan.requests, session->animationPlan(), plan.options,
                             plan.budget, &fresh, nullptr)) {
    result.resource =
        CompositeRasterFailure(plan.budget, "Fresh source composite coverage could not be closed.");
    return result;
  }
  const SVGCompositeConsumption* selected = nullptr;
  for (const auto& candidate : fresh.consumptions) {
    bool containsRequests = true;
    for (const auto& request : initial.requestLayers) {
      if (std::find(candidate.requestLayers.begin(), candidate.requestLayers.end(), request) ==
          candidate.requestLayers.end()) {
        containsRequests = false;
        break;
      }
    }
    if (containsRequests) {
      selected = &candidate;
      break;
    }
  }
  if (selected == nullptr) {
    result.resource =
        CompositeRasterFailure(plan.budget, "Fresh source composite request scope changed.");
    return result;
  }
  const auto& range = *selected;
  if (initial.purpose != SVGCompositePurpose::SourceOracle) {
    if (range.needsAnimationCompilation || range.coordinateSpace != initial.coordinateSpace ||
        range.consumedDrawIds != initial.consumedDrawIds ||
        range.endEvent - range.firstEvent != initial.endEvent - initial.firstEvent) {
      result.resource = CompositeRasterFailure(
          plan.budget, "Static composite consumption acquired dynamic or changed source inputs.");
      return result;
    }
    for (size_t offset = 0; offset < initial.endEvent - initial.firstEvent; offset++) {
      if (!SameCompositeEvent(plan.events[initial.firstEvent + offset],
                              fresh.events[range.firstEvent + offset], plan, fresh)) {
        result.resource =
            CompositeRasterFailure(plan.budget, "Static composite source event identity changed.");
        return result;
      }
    }
  }
  std::shared_ptr<tgfx::Layer> root = nullptr, coordinate = nullptr;
  if (!BuildCompositeReplay(fresh, range, &root, &coordinate)) {
    result.resource =
        CompositeRasterFailure(plan.budget, "Fresh source composite replay could not be built.");
    return result;
  }
  result.replacementRegion = range.replacementRegion;
  result.samplingRegion = range.samplingRegion;
  result.coordinateSpace = range.coordinateSpace;
  result.consumedDrawIds = range.consumedDrawIds;
  result.resource =
      RenderOwnedLayerRegion(gpu, root, coordinate.get(), range.replacementRegion,
                             range.samplingRegion, fresh.sourceViewport, pixelScale, plan.budget);
  return result;
}

}  // namespace pagx
