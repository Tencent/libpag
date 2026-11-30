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

#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "pagx/svg/SVGCoverageLedger.h"
#include "pagx/svg/SVGExportSession.h"
#include "pagx/svg/SVGPreparedTrackCompiler.h"
#include "pagx/svg/SVGTrackCompiler.h"
#include "tgfx/core/Point.h"
#include "tgfx/core/Rect.h"

namespace pagx {

class SVGAnimationWriter;
class XMLBuilder;

/** A bounded source/target kernel enclosure, not a claim based on the primitive's name. */
struct SVGEffectGaussianCertificate {
  const void* runtimeEndpoint = nullptr;
  SVGInterval sigmaX = {};
  SVGInterval sigmaY = {};
  std::vector<SVGInterval> targetKernelX = {};
  std::vector<SVGInterval> targetKernelY = {};
  double targetTailL1 = 0;
  double samplingResidual = 0;
};

/** Declares the SVG operator arithmetic and sampling actually provided by the output consumer. */
struct SVGEffectTargetCapabilities {
  bool srgb = true;
  bool straightColorMatrix = true;
  bool premultipliedPorterDuff = true;
  bool premultipliedConvolution = true;
  bool primitiveRegions = true;
  bool integerPixelOffsets = true;
  bool fractionalPixelOffsets = false;
  bool kernelUnitLength = false;
  size_t maxKernelOrder = 41;
  double arithmeticResidual = 8 * 1.1920928955078125e-7;
  double samplingResidual = 0;
  std::vector<SVGEffectGaussianCertificate> gaussianCertificates = {};
};

/** Independent source-produced effect inputs in the owning layer's coordinate system. */
struct SVGEffectSourceInputs {
  std::string contentId = {};
  std::string contourId = {};
  std::string ownGeometryId = {};
  std::string contentWithoutChildEffectsId = {};
  std::string contourWithoutChildEffectsId = {};
  std::string backgroundId = {};
  std::string spreadId = {};
  std::string spreadBaseId = {};
  tgfx::Rect spreadBounds = tgfx::Rect::MakeEmpty();
  const void* spreadEndpoint = nullptr;
  bool fullTimeComplete = false;
  bool viewportImages = false;
  bool spreadEquivalent = false;
  bool sourcePixelGrid = false;
  bool noDownsampling = false;
  bool runtimeColorConversionMatchesCompiler = false;
  double spreadResidual = 0;
  double channelResidual = 0;
};

/** Bounds and source evidence are supplied by the scene compiler, never inferred from output SVG. */
struct SVGEffectNativeContext {
  std::string scope = {};
  std::string sourceInputId = {};
  tgfx::Rect fullTimeBounds = tgfx::Rect::MakeEmpty();
  tgfx::Point previousOutputOffset = tgfx::Point::Zero();
  float scale = 1;
  double compiledGeometryMaxResidual = 0;
  double maxChannelResidual = 1.0 / 255;
  double maxDocumentScale = 1;
  const SVGFrameSnapshot* frame = nullptr;
  const SVGAnimationPlan* animation = nullptr;
  SVGEffectSourceInputs inputs = {};
  SVGEffectTargetCapabilities targetCaps = {};
};

/** Primitive identities and ordered attributes are retained for actual compiled-track attachment. */
struct SVGEffectPrimitive {
  std::string tag = {};
  std::string id = {};
  std::vector<std::pair<std::string, std::string>> attributes = {};
  tgfx::Rect bounds = tgfx::Rect::MakeEmpty();
};

/** One derived attribute with its real source consumers and continuously bounded expression. */
struct SVGEffectAttributeBinding {
  const Node* source = nullptr;
  const void* runtimeEndpoint = nullptr;
  std::string targetId = {};
  std::string attribute = {};
  std::vector<SVGAnimationBinding> inputs = {};
  SVGExpressionEvaluator expression = {};
  size_t componentCount = 1;
  double residualAllowance = 0;
  bool booleanGate = false;
  bool invertBoolean = false;
};

/** An ordered source-equivalent effect graph, or an explicit complete-context bake requirement. */
struct SVGNativeEffectPlan {
  SVGCapabilityClass capability = SVGCapabilityClass::Unsupported;
  std::string reason = {};
  std::string filterId = {};
  std::string inputId = {};
  std::string outputId = {};
  tgfx::Rect inputBounds = tgfx::Rect::MakeEmpty();
  tgfx::Rect outputBounds = tgfx::Rect::MakeEmpty();
  std::vector<SVGEffectPrimitive> primitives = {};
  std::vector<SVGEffectAttributeBinding> bindings = {};
  std::vector<SVGAnimationBinding> sourceInputBindings = {};
  double maxChannelResidual = 0;
  bool replacesSource = true;
  bool noOp = false;
};

/** Effects share the prepared writer's exact attribute identity and reconstruction context. */
using SVGEffectCompiledAttribute = SVGPreparedAttributeTrack;

/** Freezes every actual style/filter through its producer identity and public runtime getters. */
bool CaptureSVGEffectSnapshots(SVGFrameSnapshot* frame,
                               const std::shared_ptr<SVGExportBudget>& budget,
                               std::vector<std::string>* warnings);

/** Keeps each filter's ordered complete input, including the prior filter's offset and alpha. */
SVGNativeEffectPlan BuildSVGNativeFilterPlan(const SVGInstanceLayerSnapshot& layer,
                                             const SVGEffectNativeContext& context,
                                             const std::shared_ptr<SVGExportBudget>& budget);

/** Builds only one actual Below/Above style, with distinct content/contour/exclude inputs. */
SVGNativeEffectPlan BuildSVGNativeStylePlan(const SVGInstanceLayerSnapshot& layer,
                                            size_t styleIndex,
                                            const SVGEffectNativeContext& context,
                                            const std::shared_ptr<SVGExportBudget>& budget);

/** Uses the existing expression/typed compiler rather than inventing an effect sampling grid. */
bool CompileSVGEffectAttributes(const SVGNativeEffectPlan& plan, SVGTrackBudget* budget,
                                std::vector<SVGEffectCompiledAttribute>* result);

/** Emits the proved graph and then attaches validated common-writer tracks to their exact targets. */
bool EmitSVGNativeEffectPlan(XMLBuilder& defs, const SVGNativeEffectPlan& plan,
                             const std::vector<SVGEffectCompiledAttribute>& tracks,
                             SVGAnimationWriter* writer,
                             const std::shared_ptr<SVGExportBudget>& budget);

}  // namespace pagx
