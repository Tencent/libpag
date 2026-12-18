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
#include <vector>
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/layers/VectorDraw.h"

namespace pagx {

/** One actual root or Composition slot, including its independently owned runtime actor state. */
struct SVGExportInstance {
  std::string instancePath = {};
  PAGXDocument* contextDoc = nullptr;
  const Composition* composition = nullptr;
  const Layer* slot = nullptr;
  size_t parentInstance = std::numeric_limits<size_t>::max();
  LayerBuildResult actors = {};
  std::vector<SVGAnimationDriver> drivers = {};
  std::unordered_map<const Node*, const void*> normalEndpoints = {};
  std::vector<RuntimeResourceEndpoint> resourceEndpoints = {};
};

/** Freezes one actual effect consumer without reading author parameters after frame preparation. */
struct SVGEffectSnapshot {
  const Node* source = nullptr;
  const void* runtimeEndpoint = nullptr;
  NodeType type = NodeType::Document;
  std::vector<std::pair<std::string, KeyValue>> parameters = {};
  std::vector<float> colorMatrix = {};
  tgfx::BlendMode blendMode = tgfx::BlendMode::SrcOver;
  tgfx::TileMode tileMode = tgfx::TileMode::Decal;
  bool above = false;
  bool excludeChildEffects = false;
  bool requiresBackground = false;
};

/** Captures real runtime layer attributes and final owned draws for one actual layer copy. */
struct SVGInstanceLayerSnapshot {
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
  const tgfx::Layer* runtimeParent = nullptr;
  std::vector<std::shared_ptr<tgfx::LayerFilter>> filters = {};
  std::vector<std::shared_ptr<tgfx::LayerStyle>> styles = {};
  std::vector<SVGEffectSnapshot> filterSnapshots = {};
  std::vector<SVGEffectSnapshot> styleSnapshots = {};
  tgfx::Matrix matrix = tgfx::Matrix::I();
  tgfx::Matrix3D matrix3D = {};
  tgfx::Rect scrollRect = tgfx::Rect::MakeEmpty();
  tgfx::BlendMode blendMode = tgfx::BlendMode::SrcOver;
  tgfx::LayerMaskType maskType = tgfx::LayerMaskType::Alpha;
  float alpha = 1;
  bool visible = true;
  bool preserve3D = false;
  bool groupOpacity = true;
  bool passThroughBackground = true;
  bool antiAlias = true;
  bool compositesAlpha = true;
  bool needsOffscreen = false;
  bool preserves3DContext = false;
  std::vector<tgfx::VectorDrawOp> draws = {};
  tgfx::VectorPrepareUsage prepareUsage = {};
  std::unordered_map<const void*, std::string> elementPaths = {};
};

/** One copy segment formatted as `/from<path>/copy[index]` or `/repeat<path>/copy[index]`. */
struct SVGProvenanceCopyRef {
  std::string path = {};
  size_t copyIndex = 0;
};

/** One source provenance segment: `/origin<path>` followed by its own copy segments. */
struct SVGProvenanceOriginRef {
  std::string path = {};
  std::vector<SVGProvenanceCopyRef> copies = {};
};

/** Stable identity segments of one prepared draw after element paths are resolved. */
struct SVGPreparedDrawIdentityParts {
  std::string layerPath = {};
  std::string sourcePath = {};
  std::string painterPath = {};
  std::vector<SVGProvenanceOriginRef> origins = {};
  std::vector<SVGProvenanceCopyRef> repeats = {};
  size_t glyphOrdinal = 0;
  bool overlay = false;
};

/** Formats the stable draw identity from already resolved provenance path segments. */
std::string FormatSVGPreparedDrawIdentity(const SVGPreparedDrawIdentityParts& parts);

/** Returns one stable source/consumer/copy/glyph identity shared by output and source witnesses. */
std::string SVGPreparedDrawIdentity(const SVGInstanceLayerSnapshot& layer,
                                    const tgfx::VectorDrawOp& draw, size_t glyphOrdinal,
                                    tgfx::VectorPaintSnapshot::Role role);

/** Retains a complete immutable-by-session frame; preparing another frame never rewrites its actors. */
struct SVGFrameSnapshot {
  int64_t elapsedUs = 0;
  std::shared_ptr<tgfx::Layer> root = nullptr;
  std::vector<std::unique_ptr<SVGExportInstance>> instances = {};
  std::vector<SVGInstanceLayerSnapshot> layers = {};

  /** Finds a specific authored layer in one actual scope, without collapsing reused compositions. */
  const SVGInstanceLayerSnapshot* LookupLayer(const std::string& instancePath,
                                              const Layer* layer) const;

  /** Finds the exact actual layer slot, including repeated authored nodes in the same scope. */
  const SVGInstanceLayerSnapshot* LookupLayer(const std::string& layerPath) const;

  /** Tests the frozen normal-target identity from this frame, never a later probe's binding. */
  bool IsBindingEndpoint(const std::string& instancePath, const Node* source,
                         const void* runtimeEndpoint) const;

  /** Tests frozen resource fanout membership, including a ColorStop's gradient and stop index. */
  bool IsResourceEndpoint(const std::string& instancePath, const Node* source, const void* identity,
                          size_t index = 0) const;

  /** Returns the independently owned runtime binding for a concrete scope. */
  const RuntimeBinding* Bindings(const std::string& instancePath) const;
};

/** Owns export-only actors and evaluates random-access frames without touching authored fields. */
class SVGExportSession {
 public:
  /** Builds the actual instance graph using an already laid-out template and a shared export quota.
   * The borrowed document and its node graph must remain valid and unchanged during session use.
   */
  static std::unique_ptr<SVGExportSession> Make(PAGXDocument* document,
                                                const SVGExportOptions& options = {},
                                                std::vector<std::string>* warnings = nullptr,
                                                std::shared_ptr<SVGExportBudget> budget = nullptr);

  /** Rebuilds actors from the initial template, applies ordered clocks, flushes text and owns draws. */
  std::shared_ptr<const SVGFrameSnapshot> PrepareFrame(int64_t elapsedUs, float mix = 1,
                                                       bool pinRepeaterCopies = false);

  /** Prepares a sampling frame against a fresh quota so repeated probes cannot starve output. */
  std::shared_ptr<const SVGFrameSnapshot> PrepareProbeFrame(int64_t elapsedUs,
                                                            bool pinRepeaterCopies = false);

  /** Looks up a layer in the most recently prepared frame, or the initial actor graph. */
  const SVGInstanceLayerSnapshot* LookupLayer(const std::string& instancePath,
                                              const Layer* layer) const;

  /** Finds an exact actual layer slot in the most recent frame. */
  const SVGInstanceLayerSnapshot* LookupLayer(const std::string& layerPath) const;

  /** Returns the most recent frame's binding for a concrete root or Composition scope. */
  const RuntimeBinding* Bindings(const std::string& instancePath) const;

  /** Returns the validated dependencies of the selected actual actors. */
  const SVGAnimationPlan* animationPlan() const {
    return plan.get();
  }

  /** Returns actual actor metadata in root-to-nested application order. */
  const std::vector<SVGAnimationDriver>& Drivers() const {
    return drivers;
  }

  /** Returns the allocation quota shared by every export consumer. */
  const std::shared_ptr<SVGExportBudget>& sharedBudget() const {
    return budget;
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

  SVGExportSession(PAGXDocument* document, const SVGExportOptions& options,
                   std::vector<std::string>* warnings, std::shared_ptr<SVGExportBudget> budget);

  bool initialize();
  bool collectLayers(const std::vector<Layer*>& layers, size_t instanceIndex, size_t parentLayer,
                     const std::string& parentPath, size_t depth,
                     std::vector<const Node*>* ancestors);
  bool collectElements(const std::vector<Element*>& elements, const std::string& path, size_t depth,
                       std::vector<const Node*>* ancestors);
  bool checkTemplateQuota(SVGBudgetKind kind, size_t amount, size_t* total, const std::string& path,
                          const Node* source);
  bool selectDrivers(SVGFrameSnapshot* frame);
  bool appendDriver(SVGExportInstance* instance, Animation* animation,
                    const AnimationTimeline* timeline, size_t ordinal);
  bool report(const std::string& code, const std::string& path, const Node* source,
              const std::string& message, bool fatal = true);
  /** Reports one unresolved image that BestEffort keeps exporting without. */
  void reportDropped(const std::string& code, const std::string& path, const Node* source,
                     const std::string& message);
  std::shared_ptr<SVGFrameSnapshot> buildActors(bool pinRepeaterCopies = false);
  bool resolveMasks(SVGFrameSnapshot* frame);
  bool captureLayers(SVGFrameSnapshot* frame);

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
  std::shared_ptr<SVGFrameSnapshot> latest = nullptr;
};

}  // namespace pagx
