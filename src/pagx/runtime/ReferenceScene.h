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

#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "pagx/utils/AllocationBudget.h"
#include "renderer/LayerBuilder.h"

namespace pagx {

class Animation;
class AnimationTimeline;
class Composition;
class FontConfig;
class Layer;
class PAGXDocument;

/** Root animation selection used by an independent reference frame. */
enum class ReferenceAnimationSelection {
  Default,
  All,
  Named,
};

/** Options for an independent reference runtime frame. */
struct ReferenceFrameOptions {
  bool exportAnimation = true;
  ReferenceAnimationSelection selection = ReferenceAnimationSelection::Default;
  std::string animationId = {};
  FontConfig* fontConfig = nullptr;
  std::shared_ptr<AllocationBudget> budget = nullptr;
};

/** One actual animation driver selected from the document and its mounted timelines. */
struct ReferenceDriver {
  Animation* animation = nullptr;
  const AnimationTimeline* timeline = nullptr;
  PAGXDocument* contextDoc = nullptr;
  RuntimeBinding* runtimeBinding = nullptr;
  const LayerBuildResult* actors = nullptr;
  std::string instancePath = {};
  size_t driverOrdinal = 0;
  int64_t offsetUs = 0;
  bool playing = true;
};

/** One actual root or Composition slot with independently owned runtime actors. */
struct ReferenceSceneInstance {
  std::string instancePath = {};
  PAGXDocument* contextDoc = nullptr;
  const Composition* composition = nullptr;
  const Layer* slot = nullptr;
  size_t parentInstance = std::numeric_limits<size_t>::max();
  LayerBuildResult actors = {};
  std::vector<ReferenceDriver> drivers = {};
};

/** Read-only identity and runtime binding of one actual layer slot. */
struct ReferenceLayerInstance {
  std::string instancePath = {};
  std::string layerPath = {};
  const PAGXDocument* contextDoc = nullptr;
  const Layer* source = nullptr;
  size_t instanceIndex = 0;
  size_t copyOrdinal = 0;
  bool isBindingTarget = false;
  size_t parentLayer = std::numeric_limits<size_t>::max();
  size_t maskLayer = std::numeric_limits<size_t>::max();
  std::shared_ptr<tgfx::Layer> runtimeLayer = nullptr;
};

/** Immutable snapshot of one independent reference runtime frame. */
struct ReferenceSceneFrame {
  int64_t elapsedUs = 0;
  std::shared_ptr<tgfx::Layer> root = nullptr;
  std::vector<std::unique_ptr<ReferenceSceneInstance>> instances = {};
  std::vector<ReferenceLayerInstance> layers = {};

  /** Finds a specific authored layer in one actual scope, without collapsing reused compositions. */
  const ReferenceLayerInstance* LookupLayer(const std::string& instancePath,
                                            const Layer* layer) const;

  /** Finds the exact actual layer slot, including repeated authored nodes in the same scope. */
  const ReferenceLayerInstance* LookupLayer(const std::string& layerPath) const;
};

/** Builds independent reference runtime frames from a laid-out PAGX document. */
class ReferenceScene {
 public:
  static std::unique_ptr<ReferenceScene> Make(PAGXDocument* document,
                                              const ReferenceFrameOptions& options = {},
                                              std::string* failure = nullptr);

  /** Rebuilds actors from the template, applies selected clocks and flushes text. */
  std::shared_ptr<const ReferenceSceneFrame> PrepareFrame(int64_t elapsedUs, float mix = 1);

  /** Returns selected drivers in root-to-nested application order. */
  const std::vector<ReferenceDriver>& drivers() const {
    return selectedDrivers;
  }

  /** Returns the first failure reason reported by Make or PrepareFrame. */
  const std::string& failureReason() const {
    return firstFailureReason;
  }

 private:
  struct ScopeDefinition {
    std::string instancePath = {};
    PAGXDocument* contextDoc = nullptr;
    const Composition* composition = nullptr;
    const Layer* slot = nullptr;
    size_t parentInstance = std::numeric_limits<size_t>::max();
    size_t slotLayer = std::numeric_limits<size_t>::max();
  };

  struct LayerDefinition {
    const Layer* source = nullptr;
    std::string layerPath = {};
    size_t instanceIndex = 0;
    size_t parentLayer = std::numeric_limits<size_t>::max();
  };

  ReferenceScene(PAGXDocument* document, const ReferenceFrameOptions& options);

  bool initialize();
  bool collectLayers(const std::vector<Layer*>& layers, size_t instanceIndex, size_t parentLayer,
                     const std::string& parentPath, size_t depth,
                     std::vector<const Node*>* ancestors);
  bool selectDrivers(ReferenceSceneFrame* frame);
  bool appendDriver(ReferenceSceneInstance* instance, Animation* animation,
                    const AnimationTimeline* timeline, size_t ordinal);
  bool fail(const std::string& reason);
  std::shared_ptr<ReferenceSceneFrame> buildActors();
  bool resolveMasks(ReferenceSceneFrame* frame);

  PAGXDocument* document = nullptr;
  ReferenceFrameOptions options = {};
  std::shared_ptr<AllocationBudget> budget = nullptr;
  std::shared_ptr<ImageResourceCache> imageResources = nullptr;
  std::vector<ScopeDefinition> scopes = {};
  std::vector<LayerDefinition> layerDefinitions = {};
  std::vector<ReferenceDriver> selectedDrivers = {};
  std::shared_ptr<ReferenceSceneFrame> latest = nullptr;
  std::string firstFailureReason = {};
};

}  // namespace pagx
