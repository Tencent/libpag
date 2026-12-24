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

#pragma once

#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "pagx/SVGExporter.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "tgfx/core/Rect.h"

namespace tgfx {
class Layer;
}

namespace pagx {

class GPUContext;
class Layer;
class PAGXDocument;
class SVGAnimationPlan;
class SVGDocumentSceneRuntime;
struct SVGDocumentSceneFrame;

/** Source order stages of one actual scope in the closed composite event model. */
enum class SVGDocumentCompositeStage { Enter, Below, Content, Children, Above, Filter, Close };

/** Requests the closed replacement scope of one actual layer. */
struct SVGDocumentCompositeRequest {
  std::string layerPath = {};
  bool requiresBackdrop = false;
};

/** One source-ordered boundary event inside an actual runtime scope. */
struct SVGDocumentCompositeEvent {
  SVGDocumentCompositeStage stage = SVGDocumentCompositeStage::Enter;
  size_t scope = 0;
  size_t styleOrdinal = std::numeric_limits<size_t>::max();
  bool inputOnly = false;
};

/** One actual runtime layer, its structural links and its complete source event interval. */
struct SVGDocumentCompositeScope {
  std::string layerPath = {};
  std::string structuralPath = {};
  std::string instancePath = {};
  const Layer* source = nullptr;
  size_t frameLayer = std::numeric_limits<size_t>::max();
  size_t parent = std::numeric_limits<size_t>::max();
  size_t mask = std::numeric_limits<size_t>::max();
  size_t firstEvent = 0;
  size_t endEvent = 0;
  std::vector<size_t> children = {};
  std::shared_ptr<tgfx::Layer> runtimeLayer = nullptr;
  bool closedBoundary = false;
  bool backdropIsolation = false;
  bool requiresBackdrop = false;
  bool active3D = false;
  bool inputOnly = false;
  bool fullStyleInput = false;
  bool pureContainer = false;
};

/** Sampling margins beyond the replacement region consumed by the rendered patch. */
struct SVGDocumentCompositeHalo {
  float left = 0;
  float top = 0;
  float right = 0;
  float bottom = 0;
};

/** Which operators of one scope are applied inside the replacement pixels or outside. */
struct SVGDocumentCompositeAppliedState {
  size_t scope = 0;
  bool matrix = true;
  bool alpha = true;
  bool mask = true;
  bool scroll = true;
  bool effects = true;
  bool blend = true;
};

/** One provable discrete visibility window rendered at its fixed replacement region. */
struct SVGDocumentCompositeSample {
  int64_t elapsedUs = 0;
  int64_t startUs = 0;
  int64_t endUs = 0;
};

/** One complete nonoverlapping replacement of a closed source event interval. */
struct SVGDocumentCompositeConsumption {
  size_t firstEvent = 0;
  size_t endEvent = 0;
  size_t closedScope = 0;
  size_t coordinateScope = 0;
  std::string closedCompositeScope = {};
  std::string coordinateSpace = {};
  tgfx::Rect replacementRegion = tgfx::Rect::MakeEmpty();
  tgfx::Rect samplingRegion = tgfx::Rect::MakeEmpty();
  SVGDocumentCompositeHalo samplingHalo = {};
  std::vector<size_t> appliedScopes = {};
  std::vector<SVGDocumentCompositeAppliedState> appliedStates = {};
  std::vector<size_t> dependencyScopes = {};
  std::vector<std::string> requestLayers = {};
  bool prefix = false;
  bool requiresBackdrop = false;
  bool externalBlend = false;
  bool appliedAlphaMaskScrollEffects = true;
  bool needsAnimationCompilation = false;
  bool needsExternalAnimationCompilation = false;
  bool discreteDynamic = false;
  bool dynamicRepeats = false;
  int64_t dynamicPeriodUs = 0;
  std::vector<SVGDocumentCompositeSample> samples = {};
};

/** Document-level composite ledger over one read-only runtime scene frame. */
struct SVGDocumentCompositePlan {
  std::shared_ptr<const SVGDocumentSceneFrame> ownedFrame = nullptr;
  std::shared_ptr<SVGExportBudget> budget = nullptr;
  std::vector<SVGDocumentCompositeRequest> requests = {};
  std::vector<SVGDocumentCompositeScope> scopes = {};
  std::vector<SVGDocumentCompositeEvent> events = {};
  std::vector<SVGDocumentCompositeConsumption> consumptions = {};
  tgfx::Rect sourceViewport = tgfx::Rect::MakeEmpty();
  bool hasSourceViewport = false;
  SVGExportOptions options = {};
};

/** Encoded replacement pixels together with the regions they cover. */
struct SVGDocumentCompositeRaster {
  ResourceResult resource = {};
  tgfx::Rect replacementRegion = tgfx::Rect::MakeEmpty();
  tgfx::Rect samplingRegion = tgfx::Rect::MakeEmpty();
  std::string coordinateSpace = {};
};

/** Builds minimal closed source ranges, merging overlap and recording dynamic dependencies. */
bool BuildSVGDocumentCompositePlan(std::shared_ptr<const SVGDocumentSceneFrame> ownedFrame,
                                   const std::vector<SVGDocumentCompositeRequest>& requests,
                                   const SVGAnimationPlan* animation,
                                   const SVGExportOptions& options,
                                   std::shared_ptr<SVGExportBudget> budget,
                                   SVGDocumentCompositePlan* result,
                                   std::vector<std::string>* warnings);

/** Renders one closed consumption from a fresh runtime actor tree through its selected scopes. */
SVGDocumentCompositeRaster RenderSVGDocumentComposite(SVGDocumentSceneRuntime* runtime,
                                                      GPUContext* gpu,
                                                      const SVGDocumentCompositePlan& plan,
                                                      size_t consumptionIndex, float pixelScale,
                                                      size_t sampleIndex = 0);

}  // namespace pagx
