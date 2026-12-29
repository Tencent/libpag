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

#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "renderer/LayerBuilder.h"

namespace pagx {

/** One actual root or Composition slot, including its independently owned runtime actor state. */
struct SVGDocumentSceneInstance {
  std::string instancePath = {};
  PAGXDocument* contextDoc = nullptr;
  const Composition* composition = nullptr;
  const Layer* slot = nullptr;
  size_t parentInstance = std::numeric_limits<size_t>::max();
  LayerBuildResult actors = {};
  std::vector<SVGAnimationDriver> drivers = {};
};

/** Read-only identity and runtime layer binding of one actual layer slot. */
struct SVGDocumentSceneLayer {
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

/** One immutable frame of document-scoped runtime actor helpers. */
struct SVGDocumentSceneFrame {
  int64_t elapsedUs = 0;
  std::shared_ptr<tgfx::Layer> root = nullptr;
  std::vector<std::unique_ptr<SVGDocumentSceneInstance>> instances = {};
  std::vector<SVGDocumentSceneLayer> layers = {};

  /** Finds a specific authored layer in one actual scope, without collapsing reused compositions. */
  const SVGDocumentSceneLayer* LookupLayer(const std::string& instancePath,
                                           const Layer* layer) const;

  /** Finds the exact actual layer slot, including repeated authored nodes in the same scope. */
  const SVGDocumentSceneLayer* LookupLayer(const std::string& layerPath) const;
};

/** Builds read-only runtime actor frames for masks, raster bakes, text layout and animation validation. */
class SVGDocumentSceneRuntime {
 public:
  /** Builds the actual instance graph from a laid-out template and a shared export budget. The
   * borrowed document and its node graph must remain valid and unchanged during use.
   */
  static std::unique_ptr<SVGDocumentSceneRuntime> Make(
      PAGXDocument* document, const SVGExportOptions& options = {},
      std::vector<std::string>* warnings = nullptr,
      std::shared_ptr<SVGExportBudget> budget = nullptr);

  /** Rebuilds actors from the initial template, applies ordered clocks and flushes text. */
  std::shared_ptr<const SVGDocumentSceneFrame> PrepareFrame(int64_t elapsedUs, float mix = 1,
                                                            bool pinRepeaterCopies = false);

  /** Looks up a layer in the most recently prepared frame, or the initial actor graph. */
  const SVGDocumentSceneLayer* LookupLayer(const std::string& instancePath,
                                           const Layer* layer) const;

  /** Finds an exact actual layer slot in the most recent frame. */
  const SVGDocumentSceneLayer* LookupLayer(const std::string& layerPath) const;

  /** Returns the validated dependencies of the selected actual actors. */
  const SVGAnimationPlan* animationPlan() const {
    return plan.get();
  }

  /** Returns actual actor metadata in root-to-nested application order. */
  const std::vector<SVGAnimationDriver>& Drivers() const {
    return drivers;
  }

  /** Returns the one per-source cache that owns href bytes, dimensions and paint pixels. */
  const std::shared_ptr<ImageResourceCache>& imageResourceCache() const {
    return imageResources;
  }

  /** Resolves one actual image consumer; BestEffort drops a non-budget runtime source failure. */
  std::shared_ptr<const ResourceResult> resolveImage(const Image* image, ImageConsumer consumer,
                                                     const ImageResourceLimits& limits,
                                                     tgfx::Context* context,
                                                     const std::string& instancePath);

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

  SVGDocumentSceneRuntime(PAGXDocument* document, const SVGExportOptions& options,
                          std::vector<std::string>* warnings,
                          std::shared_ptr<SVGExportBudget> budget);

  bool initialize();
  bool collectLayers(const std::vector<Layer*>& layers, size_t instanceIndex, size_t parentLayer,
                     const std::string& parentPath, size_t depth,
                     std::vector<const Node*>* ancestors);
  bool collectElements(const std::vector<Element*>& elements, const std::string& path, size_t depth,
                       std::vector<const Node*>* ancestors);
  bool checkTemplateQuota(SVGBudgetKind kind, size_t amount, size_t* total, const std::string& path,
                          const Node* source);
  bool selectDrivers(SVGDocumentSceneFrame* frame);
  bool appendDriver(SVGDocumentSceneInstance* instance, Animation* animation,
                    const AnimationTimeline* timeline, size_t ordinal);
  bool report(const std::string& code, const std::string& path, const Node* source,
              const std::string& message, bool fatal = true);
  /** Reports one unresolved image that BestEffort keeps exporting without. */
  void reportDropped(const std::string& code, const std::string& path, const Node* source,
                     const std::string& message);
  std::shared_ptr<SVGDocumentSceneFrame> buildActors(bool pinRepeaterCopies = false);
  bool resolveMasks(SVGDocumentSceneFrame* frame);

  PAGXDocument* document = nullptr;
  SVGExportOptions options = {};
  std::vector<std::string>* warnings = nullptr;
  std::shared_ptr<SVGExportBudget> budget = nullptr;
  // Owns one resolve per image source so missing, invalid and failed resources cannot collapse into
  // a valid empty paint.
  std::shared_ptr<ImageResourceCache> imageResources = nullptr;
  std::vector<ScopeDefinition> scopes = {};
  std::vector<LayerDefinition> layerDefinitions = {};
  std::vector<SVGAnimationDriver> drivers = {};
  size_t templateGeometryPoints = 0;
  size_t templateGlyphs = 0;
  std::unique_ptr<SVGAnimationPlan> plan = nullptr;
  std::shared_ptr<SVGDocumentSceneFrame> latest = nullptr;
  std::unordered_set<std::string> reportedResourceDiagnostics = {};
  bool reportedBudgetDiagnostic = false;
};

}  // namespace pagx
