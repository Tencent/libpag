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

#include "LayoutRuntime.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include "base/utils/Log.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Layer.h"
#include "pagx/runtime/MixUtils.h"
#include "renderer/LayerBuilder.h"

namespace pagx {

static bool SameInput(float a, float b) {
  return (std::isnan(a) && std::isnan(b)) || a == b;
}

LayoutRuntime::LayoutRuntime(RuntimeBinding* binding, PAGXDocument* document,
                             const Composition* composition)
    : binding(binding), document(document), composition(composition) {
}

static bool HasFlexParent(const std::vector<Layer*>& layers, const Layer* target) {
  for (auto* layer : layers) {
    if (layer == nullptr) {
      continue;
    }
    for (auto* child : layer->children) {
      if (child == target) {
        return layer->layout != LayoutMode::None;
      }
    }
    if (HasFlexParent(layer->children, target)) {
      return true;
    }
  }
  return false;
}

bool LayoutRuntime::CanAnimateLayerSize(const Layer* layer, bool widthAxis, bool inFlexFlow) {
  if (layer == nullptr) {
    return false;
  }
  float authored = widthAxis ? layer->width : layer->height;
  float percent = widthAxis ? layer->percentWidth : layer->percentHeight;
  if (!std::isfinite(authored) || authored < 0 || !std::isnan(percent)) {
    return false;
  }
  bool oppositeEdges = widthAxis ? (!std::isnan(layer->left) && !std::isnan(layer->right))
                                 : (!std::isnan(layer->top) && !std::isnan(layer->bottom));
  return !oppositeEdges || inFlexFlow;
}

void LayoutRuntime::logIgnoredWrite(const Layer* layer, const std::string& channel,
                                    const char* reason) {
  uint32_t bit = channel == "width" ? 1u : 2u;
  auto it = warned.find(layer);
  if (it != warned.end() && (it->second & bit) != 0) {
    return;
  }
  warned[layer] |= bit;
  LOGE("LayoutRuntime: ignored Layer.%s animation for '%s': %s", channel.c_str(), layer->id.c_str(),
       reason);
}

const std::vector<Layer*>* LayoutRuntime::sourceRoots() const {
  if (composition != nullptr) {
    return &composition->layers;
  }
  if (document != nullptr) {
    return &document->layers;
  }
  return nullptr;
}

bool LayoutRuntime::writeLayerSize(const Layer* layer, const std::string& channel,
                                   const KeyValue& value, float mix, const void* source) {
  if (mix <= 0.0f) {
    return true;
  }
  bool widthAxis = channel == "width";
  const auto* roots = sourceRoots();
  bool inFlexFlow = roots != nullptr && HasFlexParent(*roots, layer);
  if (!CanAnimateLayerSize(layer, widthAxis, inFlexFlow)) {
    logIgnoredWrite(layer, channel, "the axis is not an absolute authored dimension");
    return true;
  }
  const auto* sample = std::get_if<float>(&value);
  if (sample == nullptr || !std::isfinite(*sample)) {
    logIgnoredWrite(layer, channel, "the sample is not a finite float");
    return true;
  }
  float authored = widthAxis ? layer->width : layer->height;
  auto [it, inserted] = inputs.try_emplace(layer);
  auto& input = it->second;
  if (inserted) {
    input.solvedWidth = layer->width;
    input.solvedHeight = layer->height;
  }
  float& target = widthAxis ? input.width : input.height;
  float current = std::isnan(target) ? authored : target;
  float mixed = MixFloat(current, *sample, mix);
  if (!std::isfinite(mixed)) {
    logIgnoredWrite(layer, channel, "the mixed value is not finite");
    return true;
  }
  target = std::max(0.0f, mixed);
  if (widthAxis) {
    input.widthSources.insert(source);
  } else {
    input.heightSources.insert(source);
  }
  return true;
}

void LayoutRuntime::releaseSizeSource(const Layer* layer, const std::string& channel,
                                      const void* source) {
  if (layer == nullptr) {
    return;
  }
  auto it = inputs.find(layer);
  if (it == inputs.end()) {
    return;
  }
  bool widthAxis = channel == "width";
  auto& sources = widthAxis ? it->second.widthSources : it->second.heightSources;
  auto sourceIt = sources.find(source);
  if (sourceIt == sources.end()) {
    return;
  }
  sources.erase(sourceIt);
  if (!sources.empty()) {
    return;
  }
  if (widthAxis) {
    it->second.width = NAN;
  } else {
    it->second.height = NAN;
  }
  forceSolve = true;
}

bool LayoutRuntime::hasActiveLayoutDrivers() const {
  for (const auto& [layer, input] : inputs) {
    if (!input.widthSources.empty() || !input.heightSources.empty()) {
      return true;
    }
  }
  return false;
}

bool LayoutRuntime::hasPendingInput() const {
  for (const auto& [layer, input] : inputs) {
    float currentWidth = std::isnan(input.width) ? layer->width : input.width;
    float currentHeight = std::isnan(input.height) ? layer->height : input.height;
    if (!SameInput(currentWidth, input.solvedWidth) ||
        !SameInput(currentHeight, input.solvedHeight)) {
      return true;
    }
  }
  return false;
}

void LayoutRuntime::flush() {
  if (!hasPendingLayout() || binding == nullptr) {
    return;
  }
  const std::vector<Layer*>* roots = sourceRoots();
  if (roots == nullptr) {
    return;
  }
  float containerW =
      composition != nullptr ? composition->width : (document != nullptr ? document->width : 0.0f);
  float containerH = composition != nullptr ? composition->height
                                            : (document != nullptr ? document->height : 0.0f);
  results.clear();
  textResults.clear();
  FontConfig* fontConfig = document != nullptr ? &document->fontConfig() : nullptr;
  LayoutContext context(fontConfig);
  context.beginRuntime(&inputs, &results, &textResults, binding);
  context.layoutLayers(*roots, containerW, containerH);
  solveCount++;
  textLayoutCount += context.textLayoutCount;
  binding->commitLayout(context, results);
  binding->flushTextHolders(fontConfig, &context);
  for (auto& [layer, input] : inputs) {
    input.solvedWidth = std::isnan(input.width) ? layer->width : input.width;
    input.solvedHeight = std::isnan(input.height) ? layer->height : input.height;
  }
  context.endRuntime();
  forceSolve = false;
  // Once the last size driver is gone the solved layout is back to the authored geometry, so
  // text-only edits can return to local reshaping.
  published = hasActiveLayoutDrivers();
}

void LayoutRuntime::revalidateInputs() {
  const auto* roots = sourceRoots();
  for (auto& [layer, input] : inputs) {
    if (layer == nullptr) {
      continue;
    }
    bool inFlexFlow = roots != nullptr && HasFlexParent(*roots, layer);
    if (!CanAnimateLayerSize(layer, true, inFlexFlow)) {
      input.width = NAN;
      input.widthSources.clear();
    }
    if (!CanAnimateLayerSize(layer, false, inFlexFlow)) {
      input.height = NAN;
      input.heightSources.clear();
    }
  }
}

void LayoutRuntime::invalidate() {
  onTargetsRebuilt();
}

void LayoutRuntime::invalidateText() {
  if (published || hasActiveLayoutDrivers()) {
    forceSolve = true;
  }
}

void LayoutRuntime::invalidateGeometry() {
  forceSolve = true;
}

void LayoutRuntime::onTargetsRebuilt() {
  if (binding == nullptr) {
    return;
  }
  for (auto it = inputs.begin(); it != inputs.end();) {
    it = binding->contains(it->first) ? std::next(it) : inputs.erase(it);
  }
  for (auto it = warned.begin(); it != warned.end();) {
    it = binding->contains(it->first) ? std::next(it) : warned.erase(it);
  }
  revalidateInputs();
  if (published || hasActiveLayoutDrivers() || hasPendingInput()) {
    forceSolve = true;
  }
  published = false;
}

}  // namespace pagx
