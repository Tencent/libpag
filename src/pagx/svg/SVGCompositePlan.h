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

#pragma once

#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "tgfx/core/Rect.h"

namespace tgfx {
class Layer;
}

namespace pagx {

class GPUContext;
class SVGExportSession;
struct SVGFrameSnapshot;

/** Rendering an oracle frame never authorizes freezing an animated replacement. */
enum class SVGCompositePurpose { StaticReplacement, SourceOracle };

/** Actual source drawing order, including the scopes that cannot be divided into separate patches. */
enum class SVGCompositeStage {
  Enter,
  Below,
  Background,
  Children,
  Above,
  Foreground,
  Filter,
  Close
};

/** Requests one source layer's complete result and, when necessary, its actual preceding backdrop. */
struct SVGCompositeRequest {
  std::string layerPath = {};
  bool requiresBackdrop = false;
  bool allowExternalTransformAlpha = false;
  SVGCompositePurpose purpose = SVGCompositePurpose::StaticReplacement;
};

/** A phase event identifies source-owned draw/paint/style positions without borrowing live callbacks. */
struct SVGCompositeEvent {
  SVGCompositeStage stage = SVGCompositeStage::Enter;
  size_t scope = 0;
  size_t drawOrdinal = std::numeric_limits<size_t>::max();
  size_t paintOrdinal = std::numeric_limits<size_t>::max();
  size_t styleOrdinal = std::numeric_limits<size_t>::max();
  size_t firstDraw = 0;
  size_t endDraw = 0;
  std::vector<std::string> drawIds = {};
  bool inputOnly = false;
};

/** One actual runtime layer, its structural relationships, and complete source event interval. */
struct SVGCompositeScope {
  std::string layerPath = {};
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
};

/** Sampling margins are distinct from the region whose consumed content the image replaces. */
struct SVGCompositeHalo {
  float left = 0;
  float top = 0;
  float right = 0;
  float bottom = 0;
};

/** Records which source operators are in pixels and which remain outside the coordinate space. */
struct SVGCompositeAppliedState {
  size_t scope = 0;
  bool matrix = true;
  bool alpha = true;
  bool mask = true;
  bool scroll = true;
  bool effects = true;
};

/** A complete, nonoverlapping replacement of source events in its declared compositing space. */
struct SVGCompositeConsumption {
  size_t firstEvent = 0;
  size_t endEvent = 0;
  size_t firstDraw = 0;
  size_t endDraw = 0;
  size_t closedScope = 0;
  size_t coordinateScope = 0;
  std::string closedCompositeScope = {};
  std::string coordinateSpace = {};
  tgfx::Rect replacementRegion = tgfx::Rect::MakeEmpty();
  tgfx::Rect samplingRegion = tgfx::Rect::MakeEmpty();
  SVGCompositeHalo samplingHalo = {};
  std::vector<size_t> remainingForeground = {};
  std::vector<size_t> appliedScopes = {};
  std::vector<SVGCompositeAppliedState> appliedStates = {};
  std::vector<std::string> consumedDrawIds = {};
  std::vector<std::string> requestLayers = {};
  std::vector<SVGAnimationBinding> internalBindings = {};
  std::vector<SVGAnimationBinding> externalTransformAlphaBindings = {};
  bool appliedAlphaMaskScrollEffects = true;
  bool prefix = false;
  bool factorExternalTransformAlpha = false;
  bool factorExternalAlpha = false;
  bool needsAnimationCompilation = false;
  bool needsExternalAnimationCompilation = false;
  SVGCompositePurpose purpose = SVGCompositePurpose::StaticReplacement;
};

/** Owns the source frame and its event/consumption ledger, never previously emitted raster patches. */
struct SVGCompositePlan {
  std::shared_ptr<const SVGFrameSnapshot> ownedFrame = nullptr;
  std::shared_ptr<SVGExportBudget> budget = nullptr;
  std::vector<SVGCompositeRequest> requests = {};
  std::vector<SVGCompositeScope> scopes = {};
  std::vector<SVGCompositeEvent> events = {};
  std::vector<SVGCompositeConsumption> consumptions = {};
  tgfx::Rect sourceViewport = tgfx::Rect::MakeEmpty();
  bool hasSourceViewport = false;
  SVGExportOptions options = {};
};

/** Encoded pixels and their logical placement retain explicit valid-empty and failed states. */
struct SVGCompositeRaster {
  ResourceResult resource = {};
  tgfx::Rect replacementRegion = tgfx::Rect::MakeEmpty();
  tgfx::Rect samplingRegion = tgfx::Rect::MakeEmpty();
  std::string coordinateSpace = {};
  std::vector<std::string> consumedDrawIds = {};
};

/** Builds minimal closed source ranges, merging overlap and exposing every effective dynamic input. */
bool BuildSVGCompositePlan(std::shared_ptr<const SVGFrameSnapshot> ownedFrame,
                           const std::vector<SVGCompositeRequest>& requests,
                           const SVGAnimationPlan* animation, const SVGExportOptions& options,
                           std::shared_ptr<SVGExportBudget> budget, SVGCompositePlan* result,
                           std::vector<std::string>* warnings);

/** Rebuilds source actors at elapsedUs and replays only the selected closed consumption. */
SVGCompositeRaster RenderSVGCompositeConsumption(GPUContext* gpu, SVGExportSession* session,
                                                 const SVGCompositePlan& plan,
                                                 size_t consumptionIndex, int64_t elapsedUs,
                                                 float pixelScale);

}  // namespace pagx
