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
//  license is distributed on an "as is" basis, without warranties or conditions of any
//  kind, either express or implied. see the license for the specific language governing
//  permissions and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/svg/SVGDocumentComposite.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Element.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LayerFilter.h"
#include "pagx/nodes/LayerStyle.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGDocumentSceneRuntime.h"
#include "pagx/utils/RasterUtils.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/layerstyles/BackgroundBlurStyle.h"
#include "tgfx/layers/layerstyles/LayerStyle.h"
#include "tgfx/layers/layerstyles/NoiseStyle.h"

namespace pagx {

namespace {

constexpr size_t NoCompositeIndex = std::numeric_limits<size_t>::max();

bool FiniteCompositeRect(const tgfx::Rect& rect) {
  return std::isfinite(rect.left) && std::isfinite(rect.top) && std::isfinite(rect.right) &&
         std::isfinite(rect.bottom) && std::isfinite(rect.width()) && std::isfinite(rect.height());
}

bool HasComposite3D(const tgfx::Layer& layer) {
  auto matrix = layer.matrix3D();
  return matrix.getRowColumn(3, 0) != 0 || matrix.getRowColumn(3, 1) != 0 ||
         matrix.getRowColumn(3, 2) != 0 || matrix.getRowColumn(3, 3) != 1 ||
         matrix.getRowColumn(0, 2) != 0 || matrix.getRowColumn(1, 2) != 0 ||
         matrix.getRowColumn(2, 0) != 0 || matrix.getRowColumn(2, 1) != 0 ||
         matrix.getRowColumn(2, 2) != 1 || matrix.getRowColumn(2, 3) != 0;
}

bool NoopCompositeStyle(const tgfx::LayerStyle& style) {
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

bool UsesBackdrop(const tgfx::Layer& layer) {
  if (layer.blendMode() != tgfx::BlendMode::SrcOver) {
    return true;
  }
  const bool isolated =
      !layer.passThroughBackground() || !layer.filters().empty() || HasComposite3D(layer);
  for (const auto& style : layer.layerStyles()) {
    if (style != nullptr && !NoopCompositeStyle(*style) &&
        ((style->extraSourceType() &
          static_cast<uint32_t>(tgfx::LayerStyleExtraSourceType::Background)) != 0 ||
         (!isolated && style->blendMode() != tgfx::BlendMode::SrcOver))) {
      return true;
    }
  }
  return false;
}

bool AddCompositeScope(SVGDocumentCompositePlan* plan, const std::shared_ptr<tgfx::Layer>& layer,
                       size_t parent, const std::string& structuralPath,
                       std::unordered_map<const tgfx::Layer*, size_t>* index,
                       const std::unordered_map<const tgfx::Layer*, size_t>& frameIndex,
                       size_t depth) {
  if (layer == nullptr || depth > plan->options.budget.maxReferenceDepth ||
      index->count(layer.get()) != 0 ||
      !plan->budget->consume(SVGBudgetKind::GeneratedElements, 1)) {
    return false;
  }
  if (!std::isfinite(layer->alpha())) {
    return false;
  }
  auto matrix = layer->matrix3D();
  for (int row = 0; row < 4; row++) {
    for (int column = 0; column < 4; column++) {
      if (!std::isfinite(matrix.getRowColumn(row, column))) {
        return false;
      }
    }
  }
  SVGDocumentCompositeScope scope = {};
  scope.runtimeLayer = layer;
  scope.parent = parent;
  scope.structuralPath = structuralPath;
  auto captured = frameIndex.find(layer.get());
  scope.frameLayer = captured == frameIndex.end() ? NoCompositeIndex : captured->second;
  bool ownContent = false;
  if (scope.frameLayer != NoCompositeIndex) {
    const auto& frameLayer = plan->ownedFrame->layers[scope.frameLayer];
    scope.layerPath = frameLayer.layerPath;
    scope.instancePath = frameLayer.instancePath;
    scope.source = frameLayer.source;
    if (scope.source != nullptr && scope.source->composition == nullptr &&
        !scope.source->contents.empty()) {
      ownContent = true;
    }
    if (layer->type() != tgfx::LayerType::Vector && layer->type() != tgfx::LayerType::Layer) {
      return false;
    }
  } else {
    scope.layerPath = structuralPath;
    if (parent != NoCompositeIndex && parent < plan->scopes.size()) {
      scope.instancePath = plan->scopes[parent].instancePath;
    }
    if (layer->type() != tgfx::LayerType::Layer) {
      return false;
    }
  }
  scope.active3D = layer->preserve3D() && layer->layerStyles().empty() &&
                   layer->filters().empty() && layer->mask() == nullptr;
  scope.requiresBackdrop = scope.active3D ? false : UsesBackdrop(*layer);
  scope.backdropIsolation = !layer->passThroughBackground() || !layer->filters().empty() ||
                            layer->blendMode() != tgfx::BlendMode::SrcOver || scope.active3D ||
                            HasComposite3D(*layer);
  bool hasStyles = false;
  for (const auto& style : layer->layerStyles()) {
    if (style == nullptr || NoopCompositeStyle(*style)) {
      continue;
    }
    hasStyles = true;
    if (style->contentSource() == tgfx::LayerStyleContentSource::All || !ownContent) {
      scope.fullStyleInput = true;
    }
  }
  const bool hasFilters = !layer->filters().empty();
  scope.closedBoundary = scope.backdropIsolation || layer->mask() != nullptr ||
                         !layer->scrollRect().isEmpty() ||
                         (layer->allowsGroupOpacity() && layer->alpha() < 1.0f) ||
                         scope.fullStyleInput || HasComposite3D(*layer);
  scope.pureContainer = !ownContent && !hasStyles && !hasFilters && layer->mask() == nullptr &&
                        layer->scrollRect().isEmpty() && !scope.active3D &&
                        !HasComposite3D(*layer) && layer->blendMode() == tgfx::BlendMode::SrcOver &&
                        layer->passThroughBackground() &&
                        !(layer->allowsGroupOpacity() && layer->alpha() < 1.0f);
  const auto current = plan->scopes.size();
  (*index)[layer.get()] = current;
  plan->scopes.push_back(std::move(scope));
  for (size_t child = 0; child < layer->children().size(); child++) {
    auto childIndex = plan->scopes.size();
    if (!AddCompositeScope(plan, layer->children()[child], current,
                           structuralPath + "/child[" + std::to_string(child) + "]", index,
                           frameIndex, depth + 1)) {
      return false;
    }
    plan->scopes[current].children.push_back(childIndex);
    if (!plan->scopes[current].backdropIsolation && plan->scopes[childIndex].requiresBackdrop) {
      plan->scopes[current].requiresBackdrop = true;
    }
  }
  return true;
}

bool MarkCompositeMaskInputs(SVGDocumentCompositePlan* plan, size_t scope, size_t depth) {
  if (scope >= plan->scopes.size() || depth > plan->options.budget.maxReferenceDepth) {
    return false;
  }
  plan->scopes[scope].inputOnly = true;
  for (auto child : plan->scopes[scope].children) {
    if (!MarkCompositeMaskInputs(plan, child, depth + 1)) {
      return false;
    }
  }
  return true;
}

bool AddCompositeEvent(SVGDocumentCompositePlan* plan, SVGDocumentCompositeEvent event) {
  if (!plan->budget->consume(SVGBudgetKind::GeneratedElements, 1)) {
    return false;
  }
  plan->events.push_back(std::move(event));
  return true;
}

bool AddStyleEvents(SVGDocumentCompositePlan* plan, size_t scope, tgfx::LayerStylePosition position,
                    bool inputOnly) {
  const auto& styles = plan->scopes[scope].runtimeLayer->layerStyles();
  for (size_t index = 0; index < styles.size(); index++) {
    if (styles[index] == nullptr || NoopCompositeStyle(*styles[index]) ||
        styles[index]->position() != position) {
      continue;
    }
    SVGDocumentCompositeEvent event = {};
    event.stage = position == tgfx::LayerStylePosition::Below ? SVGDocumentCompositeStage::Below
                                                              : SVGDocumentCompositeStage::Above;
    event.scope = scope;
    event.styleOrdinal = index;
    event.inputOnly = inputOnly;
    if (!AddCompositeEvent(plan, std::move(event))) {
      return false;
    }
  }
  return true;
}

bool BuildScopeEvents(SVGDocumentCompositePlan* plan, size_t scope, bool maskAncestor,
                      size_t depth) {
  if (scope >= plan->scopes.size() || depth > plan->options.budget.maxReferenceDepth) {
    return false;
  }
  const bool inputOnly = maskAncestor || plan->scopes[scope].inputOnly;
  plan->scopes[scope].firstEvent = plan->events.size();
  SVGDocumentCompositeEvent enter = {};
  enter.stage = SVGDocumentCompositeStage::Enter;
  enter.scope = scope;
  enter.inputOnly = inputOnly;
  if (!AddCompositeEvent(plan, enter) ||
      !AddStyleEvents(plan, scope, tgfx::LayerStylePosition::Below, inputOnly)) {
    return false;
  }
  bool ownContent = false;
  if (plan->scopes[scope].frameLayer != NoCompositeIndex) {
    const auto* source = plan->scopes[scope].source;
    ownContent = source != nullptr && source->composition == nullptr && !source->contents.empty();
  }
  if (ownContent) {
    SVGDocumentCompositeEvent content = {};
    content.stage = SVGDocumentCompositeStage::Content;
    content.scope = scope;
    content.inputOnly = inputOnly;
    if (!AddCompositeEvent(plan, content)) {
      return false;
    }
  }
  SVGDocumentCompositeEvent children = {};
  children.stage = SVGDocumentCompositeStage::Children;
  children.scope = scope;
  children.inputOnly = inputOnly;
  if (!AddCompositeEvent(plan, children)) {
    return false;
  }
  for (auto child : plan->scopes[scope].children) {
    if (!BuildScopeEvents(plan, child, inputOnly, depth + 1)) {
      return false;
    }
  }
  if (!AddStyleEvents(plan, scope, tgfx::LayerStylePosition::Above, inputOnly)) {
    return false;
  }
  const auto& filters = plan->scopes[scope].runtimeLayer->filters();
  for (size_t index = 0; index < filters.size(); index++) {
    if (filters[index] == nullptr) {
      continue;
    }
    SVGDocumentCompositeEvent filter = {};
    filter.stage = SVGDocumentCompositeStage::Filter;
    filter.scope = scope;
    filter.styleOrdinal = index;
    filter.inputOnly = inputOnly;
    if (!AddCompositeEvent(plan, filter)) {
      return false;
    }
  }
  SVGDocumentCompositeEvent close = {};
  close.stage = SVGDocumentCompositeStage::Close;
  close.scope = scope;
  close.inputOnly = inputOnly;
  if (!AddCompositeEvent(plan, close)) {
    return false;
  }
  plan->scopes[scope].endEvent = plan->events.size();
  return true;
}

size_t FindCompositeScope(const SVGDocumentCompositePlan& plan, const std::string& layerPath) {
  for (size_t index = 0; index < plan.scopes.size(); index++) {
    if (plan.scopes[index].frameLayer != NoCompositeIndex &&
        plan.scopes[index].layerPath == layerPath) {
      return index;
    }
  }
  return NoCompositeIndex;
}

size_t CommonCompositeScope(const SVGDocumentCompositePlan& plan, size_t first, size_t second) {
  for (auto current = first; current != NoCompositeIndex; current = plan.scopes[current].parent) {
    size_t depth = 0;
    for (auto other = second; other != NoCompositeIndex; other = plan.scopes[other].parent) {
      if (++depth > plan.scopes.size()) {
        return NoCompositeIndex;
      }
      if (current == other) {
        return current;
      }
    }
  }
  return NoCompositeIndex;
}

bool CloseCompositeRange(const SVGDocumentCompositePlan& plan,
                         SVGDocumentCompositeConsumption* range) {
  bool changed = true;
  size_t passes = 0;
  while (changed) {
    if (++passes > plan.scopes.size() + 1) {
      return false;
    }
    changed = false;
    for (size_t index = 0; index < plan.scopes.size(); index++) {
      const auto& scope = plan.scopes[index];
      if (scope.inputOnly || scope.firstEvent < range->firstEvent ||
          scope.firstEvent >= range->endEvent || scope.endEvent <= range->endEvent) {
        continue;
      }
      if (!scope.pureContainer || scope.closedBoundary) {
        range->endEvent = scope.endEvent;
        range->closedScope = CommonCompositeScope(plan, range->closedScope, index);
        if (range->closedScope == NoCompositeIndex) {
          return false;
        }
        changed = true;
      }
    }
  }
  return range->firstEvent < range->endEvent && range->endEvent <= plan.events.size();
}

bool CompositeMaskNeedsBackdrop(const SVGDocumentCompositePlan& plan, size_t mask) {
  std::vector<size_t> inputs = {mask};
  std::unordered_set<size_t> visited = {};
  for (size_t index = 0; index < inputs.size(); index++) {
    auto scopeIndex = inputs[index];
    if (scopeIndex >= plan.scopes.size() || !visited.insert(scopeIndex).second) {
      continue;
    }
    const auto& scope = plan.scopes[scopeIndex];
    for (const auto& style : scope.runtimeLayer->layerStyles()) {
      if (style != nullptr && !NoopCompositeStyle(*style) &&
          (style->extraSourceType() &
           static_cast<uint32_t>(tgfx::LayerStyleExtraSourceType::Background)) != 0) {
        return true;
      }
    }
    inputs.insert(inputs.end(), scope.children.begin(), scope.children.end());
    if (scope.mask != NoCompositeIndex) {
      inputs.push_back(scope.mask);
    }
    if (inputs.size() > plan.scopes.size() * 2) {
      return true;
    }
  }
  return false;
}

bool MakeCompositeConsumption(const SVGDocumentCompositePlan& plan,
                              const SVGDocumentCompositeRequest& request,
                              SVGDocumentCompositeConsumption* result) {
  auto target = FindCompositeScope(plan, request.layerPath);
  if (target == NoCompositeIndex || plan.scopes[target].inputOnly) {
    return false;
  }
  SVGDocumentCompositeConsumption range = {};
  range.firstEvent = plan.scopes[target].firstEvent;
  range.endEvent = plan.scopes[target].endEvent;
  range.closedScope = target;
  range.requestLayers.push_back(request.layerPath);
  bool backdrop = request.requiresBackdrop || plan.scopes[target].requiresBackdrop;
  range.requiresBackdrop = backdrop;
  if (backdrop) {
    auto boundary = plan.scopes[target].parent;
    while (boundary != NoCompositeIndex && !plan.scopes[boundary].backdropIsolation) {
      boundary = plan.scopes[boundary].parent;
    }
    if (boundary == NoCompositeIndex) {
      boundary = 0;
    }
    range.firstEvent = plan.scopes[boundary].firstEvent;
    range.prefix = true;
    range.closedScope = boundary;
  }
  for (auto ancestor = target; ancestor != NoCompositeIndex;
       ancestor = plan.scopes[ancestor].parent) {
    if (!plan.scopes[ancestor].active3D && !HasComposite3D(*plan.scopes[ancestor].runtimeLayer)) {
      continue;
    }
    range.firstEvent = std::min(range.firstEvent, plan.scopes[ancestor].firstEvent);
    range.endEvent = std::max(range.endEvent, plan.scopes[ancestor].endEvent);
    range.closedScope = CommonCompositeScope(plan, range.closedScope, ancestor);
    if (range.closedScope == NoCompositeIndex) {
      return false;
    }
  }
  for (size_t scopeIndex = 0; scopeIndex < plan.scopes.size(); scopeIndex++) {
    const auto& scope = plan.scopes[scopeIndex];
    if (scope.firstEvent < plan.scopes[target].firstEvent ||
        scope.endEvent > plan.scopes[target].endEvent || scope.mask == NoCompositeIndex ||
        !CompositeMaskNeedsBackdrop(plan, scope.mask)) {
      continue;
    }
    auto common = CommonCompositeScope(plan, target, scope.mask);
    if (common == NoCompositeIndex) {
      return false;
    }
    auto boundary = common;
    while (plan.scopes[boundary].parent != NoCompositeIndex &&
           !plan.scopes[boundary].backdropIsolation) {
      boundary = plan.scopes[boundary].parent;
    }
    range.firstEvent = std::min(range.firstEvent, plan.scopes[boundary].firstEvent);
    range.endEvent = std::max(range.endEvent, plan.scopes[scope.mask].endEvent);
    range.closedScope = CommonCompositeScope(plan, range.closedScope, boundary);
    if (range.closedScope == NoCompositeIndex) {
      return false;
    }
    range.prefix = true;
  }
  if (!CloseCompositeRange(plan, &range)) {
    return false;
  }
  *result = std::move(range);
  return true;
}

bool ConsumptionLess(const SVGDocumentCompositeConsumption& first,
                     const SVGDocumentCompositeConsumption& second) {
  return first.firstEvent < second.firstEvent ||
         (first.firstEvent == second.firstEvent && first.endEvent < second.endEvent);
}

bool MergeCompositeConsumptions(SVGDocumentCompositePlan* plan) {
  std::sort(plan->consumptions.begin(), plan->consumptions.end(), ConsumptionLess);
  std::vector<SVGDocumentCompositeConsumption> merged = {};
  for (const auto& current : plan->consumptions) {
    if (merged.empty() || merged.back().endEvent <= current.firstEvent) {
      merged.push_back(current);
      continue;
    }
    auto& previous = merged.back();
    previous.endEvent = std::max(previous.endEvent, current.endEvent);
    previous.firstEvent = std::min(previous.firstEvent, current.firstEvent);
    previous.closedScope = CommonCompositeScope(*plan, previous.closedScope, current.closedScope);
    if (previous.closedScope == NoCompositeIndex) {
      return false;
    }
    previous.prefix = previous.prefix || current.prefix;
    previous.requiresBackdrop = previous.requiresBackdrop || current.requiresBackdrop;
    for (const auto& request : current.requestLayers) {
      if (std::find(previous.requestLayers.begin(), previous.requestLayers.end(), request) ==
          previous.requestLayers.end()) {
        previous.requestLayers.push_back(request);
      }
    }
  }
  for (auto& consumption : merged) {
    if (!CloseCompositeRange(*plan, &consumption)) {
      return false;
    }
  }
  plan->consumptions = std::move(merged);
  return true;
}

bool ScopeRendered(const SVGDocumentCompositePlan& plan, size_t scopeIndex) {
  auto current = scopeIndex;
  size_t guard = 0;
  while (current != NoCompositeIndex) {
    if (++guard > plan.scopes.size()) {
      return false;
    }
    const auto& scope = plan.scopes[current];
    if (scope.runtimeLayer == nullptr || !scope.runtimeLayer->visible() ||
        !(scope.runtimeLayer->alpha() > 0.0f)) {
      return false;
    }
    current = scope.parent;
  }
  return true;
}

bool ScopeBoundsInSpace(const std::shared_ptr<tgfx::Layer>& layer, const tgfx::Layer* coordinate,
                        tgfx::Rect* result) {
  auto bounds = layer->getBounds(coordinate, true);
  if (!FiniteCompositeRect(bounds)) {
    return false;
  }
  auto scroll = layer->scrollRect();
  if (!scroll.isEmpty()) {
    auto matrix = layer->getRelativeMatrix(coordinate);
    if (!matrix.isFinite()) {
      return false;
    }
    auto window = matrix.mapRect(scroll);
    if (!FiniteCompositeRect(window)) {
      return false;
    }
    if (!bounds.intersect(window)) {
      bounds.setEmpty();
    }
  }
  *result = bounds;
  return true;
}

bool ComputeConsumptionRegions(const SVGDocumentCompositePlan& plan,
                               SVGDocumentCompositeConsumption* range) {
  if (range->coordinateScope >= plan.scopes.size()) {
    return false;
  }
  const auto* coordinateLayer = plan.scopes[range->coordinateScope].runtimeLayer.get();
  if (coordinateLayer == nullptr) {
    return false;
  }
  tgfx::Rect replacement = tgfx::Rect::MakeEmpty();
  tgfx::Rect sampling = tgfx::Rect::MakeEmpty();
  for (size_t index = 0; index < plan.scopes.size(); index++) {
    const auto& scope = plan.scopes[index];
    if (scope.inputOnly || scope.firstEvent < range->firstEvent ||
        scope.firstEvent >= range->endEvent) {
      continue;
    }
    if (scope.endEvent > range->endEvent) {
      if (!scope.pureContainer) {
        return false;
      }
      continue;
    }
    if (!ScopeRendered(plan, index)) {
      continue;
    }
    tgfx::Rect bounds = tgfx::Rect::MakeEmpty();
    if (!ScopeBoundsInSpace(scope.runtimeLayer, coordinateLayer, &bounds)) {
      return false;
    }
    replacement.join(bounds);
  }
  for (size_t index = 0; index < plan.scopes.size(); index++) {
    const auto& scope = plan.scopes[index];
    if (scope.inputOnly || scope.firstEvent < range->firstEvent ||
        scope.firstEvent >= range->endEvent) {
      continue;
    }
    bool hasBackdropStyle = false;
    for (const auto& style : scope.runtimeLayer->layerStyles()) {
      if (style != nullptr && !NoopCompositeStyle(*style) &&
          (style->extraSourceType() &
           static_cast<uint32_t>(tgfx::LayerStyleExtraSourceType::Background)) != 0) {
        hasBackdropStyle = true;
        break;
      }
    }
    if (!hasBackdropStyle) {
      continue;
    }
    auto localBounds = scope.runtimeLayer->getBounds(scope.runtimeLayer.get(), true);
    auto matrix = scope.runtimeLayer->getRelativeMatrix(coordinateLayer);
    if (!FiniteCompositeRect(localBounds) || !matrix.isFinite()) {
      return false;
    }
    for (const auto& style : scope.runtimeLayer->layerStyles()) {
      if (style == nullptr || NoopCompositeStyle(*style) ||
          (style->extraSourceType() &
           static_cast<uint32_t>(tgfx::LayerStyleExtraSourceType::Background)) == 0) {
        continue;
      }
      auto background = style->filterBackground(localBounds, 1.0f);
      if (!FiniteCompositeRect(background)) {
        return false;
      }
      auto mapped = matrix.mapRect(background);
      if (!FiniteCompositeRect(mapped)) {
        return false;
      }
      sampling.join(mapped);
    }
  }
  sampling.join(replacement);
  if (plan.hasSourceViewport && !plan.scopes.empty()) {
    auto matrix = plan.scopes.front().runtimeLayer->getRelativeMatrix(coordinateLayer);
    if (!matrix.isFinite()) {
      return false;
    }
    auto viewport = matrix.mapRect(plan.sourceViewport);
    if (!FiniteCompositeRect(viewport)) {
      return false;
    }
    if (!replacement.intersect(viewport)) {
      replacement.setEmpty();
    }
    if (!sampling.intersect(viewport)) {
      sampling.setEmpty();
    }
    sampling.join(replacement);
  }
  if (!FiniteCompositeRect(replacement) || !FiniteCompositeRect(sampling)) {
    return false;
  }
  range->replacementRegion = replacement;
  range->samplingRegion = sampling;
  range->samplingHalo = {};
  if (!replacement.isEmpty() && !sampling.isEmpty()) {
    range->samplingHalo.left = std::max(0.0f, replacement.left - sampling.left);
    range->samplingHalo.top = std::max(0.0f, replacement.top - sampling.top);
    range->samplingHalo.right = std::max(0.0f, sampling.right - replacement.right);
    range->samplingHalo.bottom = std::max(0.0f, sampling.bottom - replacement.bottom);
  }
  const auto* closedLayer = plan.scopes[range->closedScope].runtimeLayer.get();
  const auto& closedScope = plan.scopes[range->closedScope];
  const bool closedConsumed =
      closedScope.firstEvent >= range->firstEvent && closedScope.endEvent <= range->endEvent;
  range->externalBlend = closedConsumed && closedLayer != nullptr &&
                         closedLayer->blendMode() != tgfx::BlendMode::SrcOver;
  range->appliedScopes.clear();
  range->appliedStates.clear();
  range->dependencyScopes.clear();
  range->appliedAlphaMaskScrollEffects = true;
  std::unordered_set<size_t> dependencySet = {};
  for (size_t index = 0; index < plan.scopes.size(); index++) {
    const auto& scope = plan.scopes[index];
    if (scope.inputOnly || scope.firstEvent < range->firstEvent ||
        scope.firstEvent >= range->endEvent) {
      continue;
    }
    SVGDocumentCompositeAppliedState state = {};
    state.scope = index;
    state.matrix = index != range->coordinateScope;
    state.alpha = true;
    state.mask = true;
    state.scroll = true;
    state.effects = true;
    state.blend = !(index == range->closedScope && range->externalBlend);
    range->appliedScopes.push_back(index);
    range->appliedStates.push_back(state);
    if (index == range->closedScope) {
      range->appliedAlphaMaskScrollEffects =
          state.alpha && state.mask && state.scroll && state.effects;
    }
    if (dependencySet.insert(index).second) {
      range->dependencyScopes.push_back(index);
    }
    auto mask = scope.mask;
    size_t guard = 0;
    while (mask != NoCompositeIndex && ++guard <= plan.scopes.size()) {
      if (dependencySet.insert(mask).second) {
        range->dependencyScopes.push_back(mask);
      }
      mask = plan.scopes[mask].mask;
    }
  }
  return true;
}

template <typename T>
bool ChannelConstantValues(const Channel* channel) {
  const auto* typed = static_cast<const TypedChannel<T>*>(channel);
  if (typed->keyframes.empty()) {
    return true;
  }
  for (const auto& key : typed->keyframes) {
    if (key.value != typed->keyframes.front().value) {
      return false;
    }
  }
  return true;
}

bool ChannelConstant(const Channel* channel) {
  if (channel == nullptr) {
    return true;
  }
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      return ChannelConstantValues<float>(channel);
    case ChannelValueType::Bool:
      return ChannelConstantValues<bool>(channel);
    case ChannelValueType::Int:
      return ChannelConstantValues<int>(channel);
    case ChannelValueType::String:
      return ChannelConstantValues<std::string>(channel);
    case ChannelValueType::ImageRef:
      return ChannelConstantValues<ImageRef>(channel);
    case ChannelValueType::Color:
      return ChannelConstantValues<Color>(channel);
    case ChannelValueType::Matrix:
      return ChannelConstantValues<Matrix>(channel);
    case ChannelValueType::PAGImage:
      return false;
    case ChannelValueType::Matrix3D:
      return ChannelConstantValues<Matrix3D>(channel);
  }
  return false;
}

void CollectDependencyNodes(const Layer* layer, std::unordered_set<const Node*>* nodes,
                            std::unordered_set<const Layer*>* visitedLayers);

void CollectDependencyNode(const Node* node, std::unordered_set<const Node*>* nodes,
                           std::unordered_set<const Layer*>* visitedLayers) {
  if (node == nullptr || !nodes->insert(node).second) {
    return;
  }
  switch (node->nodeType()) {
    case NodeType::Layer:
      CollectDependencyNodes(static_cast<const Layer*>(node), nodes, visitedLayers);
      break;
    case NodeType::Group:
    case NodeType::TextBox: {
      const auto* group = static_cast<const Group*>(node);
      for (const auto* element : group->elements) {
        CollectDependencyNode(element, nodes, visitedLayers);
      }
      break;
    }
    case NodeType::Fill:
      CollectDependencyNode(static_cast<const Fill*>(node)->color, nodes, visitedLayers);
      break;
    case NodeType::Stroke:
      CollectDependencyNode(static_cast<const Stroke*>(node)->color, nodes, visitedLayers);
      break;
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient: {
      const auto* gradient = static_cast<const Gradient*>(node);
      for (const auto* stop : gradient->colorStops) {
        CollectDependencyNode(stop, nodes, visitedLayers);
      }
      break;
    }
    case NodeType::ImagePattern:
      CollectDependencyNode(static_cast<const ImagePattern*>(node)->image, nodes, visitedLayers);
      break;
    case NodeType::Text: {
      const auto* text = static_cast<const Text*>(node);
      for (const auto* run : text->glyphRuns) {
        CollectDependencyNode(run, nodes, visitedLayers);
      }
      break;
    }
    case NodeType::TextModifier: {
      const auto* modifier = static_cast<const TextModifier*>(node);
      for (const auto* selector : modifier->selectors) {
        CollectDependencyNode(selector, nodes, visitedLayers);
      }
      break;
    }
    case NodeType::TextPath:
      CollectDependencyNode(static_cast<const TextPath*>(node)->path, nodes, visitedLayers);
      break;
    default:
      break;
  }
}

void CollectDependencyNodes(const Layer* layer, std::unordered_set<const Node*>* nodes,
                            std::unordered_set<const Layer*>* visitedLayers) {
  if (layer == nullptr || !visitedLayers->insert(layer).second) {
    return;
  }
  nodes->insert(layer);
  for (const auto* style : layer->styles) {
    CollectDependencyNode(style, nodes, visitedLayers);
  }
  for (const auto* filter : layer->filters) {
    CollectDependencyNode(filter, nodes, visitedLayers);
  }
  for (const auto* element : layer->contents) {
    CollectDependencyNode(element, nodes, visitedLayers);
  }
  for (const auto* child : layer->children) {
    CollectDependencyNodes(child, nodes, visitedLayers);
  }
  if (layer->composition != nullptr) {
    for (const auto* compLayer : layer->composition->layers) {
      CollectDependencyNodes(compLayer, nodes, visitedLayers);
    }
  }
  CollectDependencyNodes(layer->mask, nodes, visitedLayers);
}

void FindConsumptionDynamics(const SVGDocumentCompositePlan& plan,
                             const SVGAnimationPlan* animation,
                             SVGDocumentCompositeConsumption* range) {
  if (animation == nullptr) {
    return;
  }
  const auto& instances = animation->InstanceBindings();
  for (auto scopeIndex : range->dependencyScopes) {
    if (scopeIndex >= plan.scopes.size()) {
      continue;
    }
    const auto& scope = plan.scopes[scopeIndex];
    if (scope.frameLayer == NoCompositeIndex || scope.source == nullptr) {
      continue;
    }
    auto instance = instances.find(scope.instancePath);
    if (instance == instances.end()) {
      continue;
    }
    std::unordered_set<const Node*> nodes = {};
    std::unordered_set<const Layer*> visitedLayers = {};
    CollectDependencyNodes(scope.source, &nodes, &visitedLayers);
    for (const auto& entry : instance->second) {
      if (entry.first == nullptr || nodes.count(entry.first) == 0) {
        continue;
      }
      for (const auto& binding : entry.second) {
        if (!binding.playing || ChannelConstant(binding.channel)) {
          continue;
        }
        range->needsAnimationCompilation = true;
        return;
      }
    }
  }
}

bool CompositeFailure(SVGDocumentCompositePlan* plan, std::vector<std::string>* warnings,
                      const std::string& reason) {
  if (plan != nullptr && plan->budget != nullptr) {
    plan->budget->reject(reason);
  }
  if (warnings != nullptr) {
    warnings->push_back(reason);
  }
  return false;
}

void CollectFreshLayers(const std::shared_ptr<tgfx::Layer>& layer,
                        std::vector<std::shared_ptr<tgfx::Layer>>* layers, size_t depth,
                        size_t maxDepth) {
  if (layer == nullptr || depth > maxDepth) {
    return;
  }
  layers->push_back(layer);
  for (const auto& child : layer->children()) {
    CollectFreshLayers(child, layers, depth + 1, maxDepth);
  }
}

void MarkMaskClosure(const SVGDocumentCompositePlan& plan, size_t scope,
                     std::vector<char>* keepMask) {
  if (scope >= plan.scopes.size() || (*keepMask)[scope]) {
    return;
  }
  (*keepMask)[scope] = 1;
  for (auto child : plan.scopes[scope].children) {
    MarkMaskClosure(plan, child, keepMask);
  }
  if (plan.scopes[scope].mask != NoCompositeIndex) {
    MarkMaskClosure(plan, plan.scopes[scope].mask, keepMask);
  }
}

void MarkAncestorsForNeutralize(const SVGDocumentCompositePlan& plan, size_t scope,
                                const std::vector<char>& keep, std::vector<char>* neutralize) {
  auto current = scope;
  while (current != NoCompositeIndex) {
    if (!keep[current]) {
      (*neutralize)[current] = 1;
    }
    current = plan.scopes[current].parent;
  }
}

void ClearLayerContentsForComposite(tgfx::Layer* layer) {
  if (layer == nullptr || layer->type() != tgfx::LayerType::Vector) {
    return;
  }
  static_cast<tgfx::VectorLayer*>(layer)->setContents({});
}

void NeutralizeCompositeLayer(tgfx::Layer* layer) {
  if (layer == nullptr) {
    return;
  }
  ClearLayerContentsForComposite(layer);
  layer->setLayerStyles({});
  layer->setFilters({});
  layer->setMask(nullptr);
  layer->setScrollRect(tgfx::Rect::MakeEmpty());
  layer->setAlpha(1.0f);
  layer->setBlendMode(tgfx::BlendMode::SrcOver);
  layer->setPassThroughBackground(true);
  layer->setAllowsGroupOpacity(false);
  layer->setPreserve3D(false);
  layer->setVisible(true);
}

SVGDocumentCompositeRaster CompositeRasterFailure(const std::shared_ptr<SVGExportBudget>& budget,
                                                  const std::string& reason) {
  SVGDocumentCompositeRaster result = {};
  result.resource.state = ResourceState::Failed;
  result.resource.reason = reason;
  if (budget != nullptr) {
    budget->reject(reason);
  }
  return result;
}

}  // namespace

bool BuildSVGDocumentCompositePlan(std::shared_ptr<const SVGDocumentSceneFrame> ownedFrame,
                                   const std::vector<SVGDocumentCompositeRequest>& requests,
                                   const SVGAnimationPlan* animation,
                                   const SVGExportOptions& options,
                                   std::shared_ptr<SVGExportBudget> budget,
                                   SVGDocumentCompositePlan* result,
                                   std::vector<std::string>* warnings) {
  if (result == nullptr || ownedFrame == nullptr || ownedFrame->root == nullptr ||
      budget == nullptr || budget->failed()) {
    return false;
  }
  SVGDocumentCompositePlan plan = {};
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
  std::unordered_map<const tgfx::Layer*, size_t> index = {};
  std::unordered_map<const tgfx::Layer*, size_t> frameIndex = {};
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
    if (mask == nullptr) {
      continue;
    }
    auto found = index.find(mask.get());
    if (found == index.end()) {
      return CompositeFailure(&plan, warnings,
                              "Actual composite mask is outside its owned actor tree.");
    }
    plan.scopes[scope].mask = found->second;
    if (!MarkCompositeMaskInputs(&plan, found->second, 0)) {
      return CompositeFailure(&plan, warnings,
                              "Actual composite mask subtree exceeds its depth limit.");
    }
  }
  if (!BuildScopeEvents(&plan, 0, false, 0)) {
    return CompositeFailure(&plan, warnings,
                            "Actual composite event or draw budget was exhausted.");
  }
  for (const auto& request : requests) {
    SVGDocumentCompositeConsumption consumption = {};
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
    if (consumption.closedScope >= plan.scopes.size()) {
      return CompositeFailure(&plan, warnings, "Composite closed scope is missing.");
    }
    if (plan.scopes[consumption.closedScope].runtimeLayer == nullptr) {
      return CompositeFailure(&plan, warnings, "Composite closed scope has no runtime layer.");
    }
    if (consumption.prefix) {
      consumption.coordinateScope = consumption.closedScope;
    } else {
      auto parent = plan.scopes[consumption.closedScope].parent;
      consumption.coordinateScope = parent == NoCompositeIndex ? 0 : parent;
    }
    consumption.closedCompositeScope = plan.scopes[consumption.closedScope].layerPath;
    consumption.coordinateSpace = plan.scopes[consumption.coordinateScope].layerPath;
    for (auto scope = plan.scopes[consumption.closedScope].parent; scope != NoCompositeIndex;
         scope = plan.scopes[scope].parent) {
      if (plan.scopes[scope].runtimeLayer->preserve3D() ||
          HasComposite3D(*plan.scopes[scope].runtimeLayer)) {
        return CompositeFailure(
            &plan, warnings,
            "A 3D context above the closed composite scope cannot be reproduced as a patch.");
      }
    }
    if (!ComputeConsumptionRegions(plan, &consumption)) {
      return CompositeFailure(&plan, warnings,
                              "Composite replacement or sampling region is invalid.");
    }
    FindConsumptionDynamics(plan, animation, &consumption);
  }
  *result = std::move(plan);
  return true;
}

SVGDocumentCompositeRaster RenderSVGDocumentComposite(SVGDocumentSceneRuntime* runtime,
                                                      GPUContext* gpu,
                                                      const SVGDocumentCompositePlan& plan,
                                                      size_t consumptionIndex, float pixelScale) {
  SVGDocumentCompositeRaster result = {};
  if (runtime == nullptr || gpu == nullptr || plan.ownedFrame == nullptr ||
      plan.budget == nullptr || plan.budget->failed() || plan.scopes.empty() ||
      consumptionIndex >= plan.consumptions.size()) {
    return CompositeRasterFailure(plan.budget, "Closed composite render input is unavailable.");
  }
  const auto& consumption = plan.consumptions[consumptionIndex];
  result.replacementRegion = consumption.replacementRegion;
  result.samplingRegion = consumption.samplingRegion;
  result.coordinateSpace = consumption.coordinateSpace;
  if (consumption.needsAnimationCompilation) {
    return CompositeRasterFailure(
        plan.budget,
        "Animated content in the closed composite range cannot be baked without freezing.");
  }
  auto freshFrame = runtime->PrepareFrame(0);
  if (freshFrame == nullptr || freshFrame->root == nullptr) {
    return CompositeRasterFailure(plan.budget,
                                  "Fresh source composite actors could not be prepared.");
  }
  std::vector<std::shared_ptr<tgfx::Layer>> freshLayers = {};
  CollectFreshLayers(freshFrame->root, &freshLayers, 0, plan.options.budget.maxReferenceDepth);
  if (freshLayers.size() != plan.scopes.size()) {
    return CompositeRasterFailure(plan.budget, "Fresh source composite tree changed shape.");
  }
  for (size_t index = 0; index < plan.scopes.size(); index++) {
    const auto& scope = plan.scopes[index];
    if (scope.frameLayer == NoCompositeIndex) {
      continue;
    }
    const auto* freshEntry = freshFrame->LookupLayer(scope.layerPath);
    if (freshEntry == nullptr || freshEntry->runtimeLayer != freshLayers[index]) {
      return CompositeRasterFailure(plan.budget, "Fresh source composite layer identity changed.");
    }
  }
  const size_t scopeCount = plan.scopes.size();
  std::vector<char> selectedFull(scopeCount, 0);
  std::vector<char> selectedPartial(scopeCount, 0);
  for (size_t index = 0; index < scopeCount; index++) {
    const auto& scope = plan.scopes[index];
    if (scope.inputOnly || scope.firstEvent < consumption.firstEvent ||
        scope.firstEvent >= consumption.endEvent) {
      continue;
    }
    if (scope.endEvent <= consumption.endEvent) {
      selectedFull[index] = 1;
    } else if (scope.pureContainer) {
      selectedPartial[index] = 1;
    } else {
      return CompositeRasterFailure(
          plan.budget, "A partially consumed composite scope cannot be replayed exactly.");
    }
  }
  std::vector<char> keepMask(scopeCount, 0);
  for (size_t index = 0; index < scopeCount; index++) {
    if ((selectedFull[index] || selectedPartial[index]) &&
        plan.scopes[index].mask != NoCompositeIndex) {
      MarkMaskClosure(plan, plan.scopes[index].mask, &keepMask);
    }
  }
  std::vector<char> keep = {};
  keep.resize(scopeCount, 0);
  for (size_t index = 0; index < scopeCount; index++) {
    if (selectedFull[index] || selectedPartial[index] || keepMask[index]) {
      keep[index] = 1;
    }
  }
  std::vector<char> neutralize(scopeCount, 0);
  for (size_t index = 0; index < scopeCount; index++) {
    if (keep[index]) {
      MarkAncestorsForNeutralize(plan, plan.scopes[index].parent, keep, &neutralize);
    }
  }
  for (size_t index = 0; index < scopeCount; index++) {
    if (keep[index] || !neutralize[index]) {
      continue;
    }
    NeutralizeCompositeLayer(freshLayers[index].get());
  }
  for (size_t index = 0; index < scopeCount; index++) {
    if (keep[index] || neutralize[index]) {
      continue;
    }
    auto* layer = freshLayers[index].get();
    layer->setMask(nullptr);
    layer->setVisible(false);
  }
  const auto closedIndex = consumption.closedScope;
  if (consumption.externalBlend && closedIndex < scopeCount) {
    auto* closedLayer = freshLayers[closedIndex].get();
    if (closedLayer->preserve3D()) {
      return CompositeRasterFailure(
          plan.budget, "A 3D closed composite scope cannot expose an external blend mode.");
    }
    closedLayer->setBlendMode(tgfx::BlendMode::SrcOver);
    closedLayer->setPassThroughBackground(false);
  }
  const auto* coordinateLayer = consumption.coordinateScope < scopeCount
                                    ? freshLayers[consumption.coordinateScope].get()
                                    : nullptr;
  if (coordinateLayer == nullptr) {
    return CompositeRasterFailure(plan.budget, "Closed composite coordinate space is missing.");
  }
  tgfx::Rect viewport = plan.hasSourceViewport ? plan.sourceViewport : tgfx::Rect::MakeEmpty();
  result.resource =
      RenderOwnedLayerRegion(gpu, freshFrame->root, coordinateLayer, consumption.replacementRegion,
                             consumption.samplingRegion, viewport, pixelScale, plan.budget);
  return result;
}

}  // namespace pagx
