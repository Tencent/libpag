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

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "pagx/SVGExporter.h"
#include "pagx/types/BlendMode.h"
#include "pagx/types/Color.h"
#include "pagx/types/NoiseMode.h"
#include "pagx/types/Rect.h"
#include "pagx/types/TileMode.h"

namespace pagx {

class Layer;
class LayerFilter;
class LayerStyle;
class Node;
class SVGAnimationWriter;
class SVGExportBudget;
class XMLBuilder;

enum class SVGDocumentEffectCapability : uint8_t {
  Native,
  Generated,
  Approximated,
  Baked,
  Unsupported,
};

enum class SVGDocumentEffectKind : uint8_t {
  BlurFilter,
  DropShadowFilter,
  InnerShadowFilter,
  BlendFilter,
  ColorMatrixFilter,
  NoiseFilter,
  DropShadowStyle,
  InnerShadowStyle,
  NoiseStyle,
  BackgroundBlurStyle,
  GlassStyle,
};

enum class SVGDocumentEffectAnimation : uint8_t {
  None,
  GaussianBlur,
  GaussianBlurX,
  GaussianBlurY,
  Offset,
  FloodColor,
  TurbulenceSize,
  TurbulenceSeed,
  MorphologyRadius,
  ShadowColor,
};

/** Document-level source channels available to effect and style planning. */
struct SVGDocumentEffectSourceInputs {
  std::string contentId = "SourceGraphic";
  std::string contourId = "SourceAlpha";
  std::string ownGeometryId = {};
  std::string contentWithoutChildEffectsId = {};
  std::string contourWithoutChildEffectsId = {};
  Rect contourWithoutChildEffectsBounds = {};
  std::string backgroundId = {};
  std::string spreadId = {};
  std::string spreadBaseId = {};
  const Node* spreadSource = nullptr;
  Rect spreadBounds = {};
  bool fullTimeComplete = false;
  bool viewportImages = false;
  bool spreadEquivalent = false;
  bool sourcePixelGrid = false;
  bool noDownsampling = false;
  bool runtimeColorConversionMatchesCompiler = false;
  double spreadResidual = 0;
  double channelResidual = 0;
};

/** SVG filter consumer guarantees used when proving per-channel residuals. */
struct SVGDocumentEffectTarget {
  bool srgb = true;
  bool straightColorMatrix = true;
  bool premultipliedPorterDuff = true;
  bool premultipliedConvolution = true;
  bool primitiveRegions = true;
  bool integerPixelOffsets = true;
  bool fractionalPixelOffsets = true;
  bool kernelUnitLength = false;
  size_t maxKernelOrder = 41;
  double arithmeticResidual = 8 * 1.1920928955078125e-7;
  double samplingResidual = 0;
};

/** Independent planning inputs captured from the document layer and export context. */
struct SVGDocumentEffectContext {
  std::string scope = {};
  std::string instancePath = {};
  std::string filterId = {};
  std::string sourceInputId = "SourceGraphic";
  Rect fullTimeBounds = {};
  float scale = 1;
  double maxDocumentScale = 1;
  double compiledGeometryMaxResidual = 0;
  double maxChannelResidual = 1.0 / 255;
  SVGStaticExportPolicy policy = SVGStaticExportPolicy::PreserveAppearance;
  const SVGAnimationWriter* animation = nullptr;
  SVGDocumentEffectSourceInputs inputs = {};
  SVGDocumentEffectTarget target = {};
  bool contentAnimated = false;
};

struct SVGDocumentBlurSpec {
  float blurX = 0;
  float blurY = 0;
  TileMode tileMode = TileMode::Decal;
};

struct SVGDocumentShadowSpec {
  float offsetX = 0;
  float offsetY = 0;
  float blurX = 0;
  float blurY = 0;
  float spread = 0;
  Color color = {};
  bool shadowOnly = false;
  bool showBehindLayer = true;
};

struct SVGDocumentBlendSpec {
  Color color = {};
  BlendMode blendMode = BlendMode::Normal;
};

struct SVGDocumentColorMatrixSpec {
  std::array<float, 20> matrix = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f,
                                  0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
};

struct SVGDocumentNoiseSpec {
  NoiseMode mode = NoiseMode::Mono;
  float size = 4.0f;
  float density = 0.5f;
  float seed = 0.0f;
  float opacity = 0.15f;
  BlendMode blendMode = BlendMode::Normal;
  Color color = {};
  Color firstColor = {};
  Color secondColor = {1.0f, 1.0f, 1.0f, 1.0f};
};

struct SVGDocumentBackdropSpec {
  float blurX = 0.0f;
  float blurY = 0.0f;
  float refraction = 80.0f;
  float depth = 20.0f;
  float frost = 5.0f;
  float dispersion = 50.0f;
  float splay = 0.0f;
  float lightAngle = 45.0f;
  float lightIntensity = 80.0f;
  TileMode tileMode = TileMode::Mirror;
};

/** Typed parameters of one authored filter or style consumer. */
struct SVGDocumentEffectSpec {
  SVGDocumentEffectKind kind = SVGDocumentEffectKind::BlurFilter;
  bool style = false;
  bool above = false;
  bool excludesChildEffects = false;
  BlendMode blendMode = BlendMode::Normal;
  const Node* source = nullptr;
  SVGDocumentBlurSpec blur = {};
  SVGDocumentShadowSpec shadow = {};
  SVGDocumentBlendSpec blend = {};
  SVGDocumentColorMatrixSpec colorMatrix = {};
  SVGDocumentNoiseSpec noise = {};
  SVGDocumentBackdropSpec backdrop = {};
};

struct SVGDocumentEffectChildElement {
  std::string tag = {};
  std::vector<std::pair<std::string, std::string>> attributes = {};
};

struct SVGDocumentEffectAnimationBinding {
  SVGDocumentEffectAnimation kind = SVGDocumentEffectAnimation::None;
  const Node* node = nullptr;
  std::string channel = {};
};

struct SVGDocumentEffectPrimitive {
  std::string tag = {};
  std::string id = {};
  std::vector<std::pair<std::string, std::string>> attributes = {};
  std::vector<SVGDocumentEffectChildElement> children = {};
  std::vector<SVGDocumentEffectAnimationBinding> animations = {};
  Rect bounds = {};
};

struct SVGDocumentEffectDiagnostic {
  std::string reasonCode = {};
  std::string message = {};
  SVGDiagnosticAction action = SVGDiagnosticAction::Dropped;
  const Node* source = nullptr;
};

/** One ordered SVG filter graph or an explicit non-native requirement. */
struct SVGDocumentEffectPlan {
  SVGDocumentEffectCapability capability = SVGDocumentEffectCapability::Unsupported;
  std::string reason = {};
  std::string filterId = {};
  std::string inputId = {};
  std::string outputId = {};
  Rect inputBounds = {};
  Rect outputBounds = {};
  std::vector<SVGDocumentEffectPrimitive> primitives = {};
  std::vector<SVGDocumentEffectDiagnostic> diagnostics = {};
  double maxChannelResidual = 0;
  bool replacesSource = true;
  bool above = false;
  bool noOp = false;
};

/** Captures one authored layer filter using finite typed document parameters. */
bool CaptureSVGDocumentFilter(const LayerFilter* filter, SVGDocumentEffectSpec* spec,
                              std::string* reason);

/** Captures one authored layer style using finite typed document parameters. */
bool CaptureSVGDocumentStyle(const LayerStyle* style, SVGDocumentEffectSpec* spec,
                             std::string* reason);

/** Resolves finite layer content bounds and whether the static source envelope is complete. */
bool ResolveSVGDocumentEffectBounds(const Layer& layer, Rect* bounds, bool* complete);

/** Resolves finite layer-local bounds of the rendered content with every effect suppressed. */
bool ResolveSVGDocumentContourBounds(const Layer& layer, Rect* bounds, bool* complete);

/** Builds the ordered filter chain, each stage consuming the previous stage's complete output. */
SVGDocumentEffectPlan BuildSVGDocumentFilterPlan(const Layer& layer,
                                                 const SVGDocumentEffectContext& context,
                                                 const std::shared_ptr<SVGExportBudget>& budget);

/** Builds one independent style branch with its source, contour and exclusion inputs. */
SVGDocumentEffectPlan BuildSVGDocumentStylePlan(const Layer& layer, size_t styleIndex,
                                                const SVGDocumentEffectContext& context,
                                                const std::shared_ptr<SVGExportBudget>& budget);

/** Builds the complete layer graph: styles around source content followed by ordered filters. */
SVGDocumentEffectPlan BuildSVGDocumentLayerEffectPlan(
    const Layer& layer, const SVGDocumentEffectContext& context,
    const std::shared_ptr<SVGExportBudget>& budget);

/** Emits a validated graph atomically and charges its generated-element quota before writing. */
bool EmitSVGDocumentEffectPlan(XMLBuilder& defs, const SVGDocumentEffectPlan& plan,
                               SVGAnimationWriter* writer,
                               const std::shared_ptr<SVGExportBudget>& budget);

}  // namespace pagx
