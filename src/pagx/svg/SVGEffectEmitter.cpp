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

#include "pagx/svg/SVGEffectEmitter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <unordered_set>
#include "pagx/PAGXDocument.h"
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGBlendMode.h"
#include "pagx/xml/XMLBuilder.h"
#include "renderer/ToTGFX.h"
#include "tgfx/layers/filters/BlendFilter.h"
#include "tgfx/layers/filters/BlurFilter.h"
#include "tgfx/layers/filters/ColorMatrixFilter.h"
#include "tgfx/layers/filters/DropShadowFilter.h"
#include "tgfx/layers/filters/InnerShadowFilter.h"
#include "tgfx/layers/filters/NoiseFilter.h"
#include "tgfx/layers/layerstyles/BackgroundBlurStyle.h"
#include "tgfx/layers/layerstyles/DropShadowStyle.h"
#include "tgfx/layers/layerstyles/GlassStyle.h"
#include "tgfx/layers/layerstyles/InnerShadowStyle.h"
#include "tgfx/layers/layerstyles/NoiseStyle.h"

namespace pagx {

static bool EffectCaptureFailure(const std::shared_ptr<SVGExportBudget>& budget,
                                 std::vector<std::string>* warnings, const std::string& reason) {
  if (budget != nullptr) budget->reject(reason);
  if (warnings != nullptr) warnings->push_back(reason);
  return false;
}

static bool CaptureEffectParameter(SVGEffectSnapshot* snapshot, const char* name, KeyValue value,
                                   const std::shared_ptr<SVGExportBudget>& budget) {
  if (!budget->consume(SVGBudgetKind::GeneratedElements, 1)) return false;
  if (const auto* number = std::get_if<float>(&value)) {
    if (!std::isfinite(*number)) return false;
  }
  if (const auto* color = std::get_if<Color>(&value)) {
    if (!std::isfinite(color->red) || !std::isfinite(color->green) || !std::isfinite(color->blue) ||
        !std::isfinite(color->alpha))
      return false;
  }
  snapshot->parameters.emplace_back(name, std::move(value));
  return true;
}

static Color EffectRuntimeColor(const tgfx::Color& color) {
  return {color.red, color.green, color.blue, color.alpha, ColorSpace::SRGB};
}

static const Node* EffectSource(const SVGFrameSnapshot& frame,
                                const SVGInstanceLayerSnapshot& layer, const void* endpoint) {
  if (layer.instanceIndex >= frame.instances.size() || layer.contextDoc == nullptr) return nullptr;
  const auto& sources = frame.instances[layer.instanceIndex]->actors.effectSources;
  auto source = sources.find(endpoint);
  if (source == sources.end() || source->second == nullptr ||
      !layer.contextDoc->ownsNode(source->second))
    return nullptr;
  return source->second;
}

template <typename T>
static bool CaptureShadowParameters(const T& shadow, SVGEffectSnapshot* snapshot,
                                    const std::shared_ptr<SVGExportBudget>& budget) {
  return CaptureEffectParameter(snapshot, "offsetX", shadow.offsetX(), budget) &&
         CaptureEffectParameter(snapshot, "offsetY", shadow.offsetY(), budget) &&
         CaptureEffectParameter(snapshot, "blurX", shadow.blurrinessX(), budget) &&
         CaptureEffectParameter(snapshot, "blurY", shadow.blurrinessY(), budget) &&
         CaptureEffectParameter(snapshot, "color", EffectRuntimeColor(shadow.color()), budget);
}

static bool CaptureNoiseStyle(const tgfx::NoiseStyle& noise, SVGEffectSnapshot* snapshot,
                              const std::shared_ptr<SVGExportBudget>& budget) {
  if (!CaptureEffectParameter(snapshot, "size", noise.size(), budget) ||
      !CaptureEffectParameter(snapshot, "density", noise.density(), budget) ||
      !CaptureEffectParameter(snapshot, "seed", noise.seed(), budget))
    return false;
  switch (noise.Type()) {
    case tgfx::LayerStyleType::MonoNoise: {
      const auto& mono = static_cast<const tgfx::MonoNoiseStyle&>(noise);
      return CaptureEffectParameter(snapshot, "mode", 0, budget) &&
             CaptureEffectParameter(snapshot, "color", EffectRuntimeColor(mono.color()), budget);
    }
    case tgfx::LayerStyleType::DuoNoise: {
      const auto& duo = static_cast<const tgfx::DuoNoiseStyle&>(noise);
      return CaptureEffectParameter(snapshot, "mode", 1, budget) &&
             CaptureEffectParameter(snapshot, "firstColor", EffectRuntimeColor(duo.firstColor()),
                                    budget) &&
             CaptureEffectParameter(snapshot, "secondColor", EffectRuntimeColor(duo.secondColor()),
                                    budget);
    }
    case tgfx::LayerStyleType::MultiNoise: {
      const auto& multi = static_cast<const tgfx::MultiNoiseStyle&>(noise);
      return CaptureEffectParameter(snapshot, "mode", 2, budget) &&
             CaptureEffectParameter(snapshot, "opacity", multi.opacity(), budget);
    }
    default:
      return false;
  }
}

static bool CaptureStyle(const tgfx::LayerStyle& style, SVGEffectSnapshot* snapshot,
                         const std::shared_ptr<SVGExportBudget>& budget) {
  snapshot->above = style.position() == tgfx::LayerStylePosition::Above;
  snapshot->blendMode = style.blendMode();
  snapshot->excludeChildEffects = style.excludeChildEffects();
  snapshot->requiresBackground =
      (style.extraSourceType() &
       static_cast<uint32_t>(tgfx::LayerStyleExtraSourceType::Background)) != 0;
  if (!CaptureEffectParameter(snapshot, "contentSource", static_cast<int>(style.contentSource()),
                              budget))
    return false;
  switch (snapshot->type) {
    case NodeType::DropShadowStyle: {
      if (style.Type() != tgfx::LayerStyleType::DropShadow) return false;
      const auto& shadow = static_cast<const tgfx::DropShadowStyle&>(style);
      return CaptureShadowParameters(shadow, snapshot, budget) &&
             CaptureEffectParameter(snapshot, "spread", shadow.spread(), budget) &&
             CaptureEffectParameter(snapshot, "showBehindLayer", shadow.showBehindLayer(), budget);
    }
    case NodeType::InnerShadowStyle: {
      if (style.Type() != tgfx::LayerStyleType::InnerShadow) return false;
      const auto& shadow = static_cast<const tgfx::InnerShadowStyle&>(style);
      return CaptureShadowParameters(shadow, snapshot, budget) &&
             CaptureEffectParameter(snapshot, "spread", shadow.spread(), budget);
    }
    case NodeType::BackgroundBlurStyle: {
      if (style.Type() != tgfx::LayerStyleType::BackgroundBlur) return false;
      const auto& blur = static_cast<const tgfx::BackgroundBlurStyle&>(style);
      snapshot->tileMode = blur.tileMode();
      return CaptureEffectParameter(snapshot, "blurX", blur.blurrinessX(), budget) &&
             CaptureEffectParameter(snapshot, "blurY", blur.blurrinessY(), budget);
    }
    case NodeType::NoiseStyle:
      if (style.Type() != tgfx::LayerStyleType::MonoNoise &&
          style.Type() != tgfx::LayerStyleType::DuoNoise &&
          style.Type() != tgfx::LayerStyleType::MultiNoise)
        return false;
      return CaptureNoiseStyle(static_cast<const tgfx::NoiseStyle&>(style), snapshot, budget);
    case NodeType::GlassStyle: {
      if (style.Type() != tgfx::LayerStyleType::Glass) return false;
      const auto& glass = static_cast<const tgfx::GlassStyle&>(style);
      return CaptureEffectParameter(snapshot, "refraction", glass.refraction(), budget) &&
             CaptureEffectParameter(snapshot, "depth", glass.depth(), budget) &&
             CaptureEffectParameter(snapshot, "frost", glass.frost(), budget) &&
             CaptureEffectParameter(snapshot, "dispersion", glass.dispersion(), budget) &&
             CaptureEffectParameter(snapshot, "splay", glass.splay(), budget) &&
             CaptureEffectParameter(snapshot, "lightAngle", glass.lightAngle(), budget) &&
             CaptureEffectParameter(snapshot, "lightIntensity", glass.lightIntensity(), budget);
    }
    default:
      return false;
  }
}

static bool CaptureNoiseFilter(const tgfx::NoiseFilter& noise, int mode,
                               SVGEffectSnapshot* snapshot,
                               const std::shared_ptr<SVGExportBudget>& budget) {
  snapshot->blendMode = noise.blendMode();
  if (!CaptureEffectParameter(snapshot, "size", noise.size(), budget) ||
      !CaptureEffectParameter(snapshot, "density", noise.density(), budget) ||
      !CaptureEffectParameter(snapshot, "seed", noise.seed(), budget) ||
      !CaptureEffectParameter(snapshot, "mode", mode, budget))
    return false;
  switch (mode) {
    case 0:
      return CaptureEffectParameter(
          snapshot, "color",
          EffectRuntimeColor(static_cast<const tgfx::MonoNoiseFilter&>(noise).color()), budget);
    case 1: {
      const auto& duo = static_cast<const tgfx::DuoNoiseFilter&>(noise);
      return CaptureEffectParameter(snapshot, "firstColor", EffectRuntimeColor(duo.firstColor()),
                                    budget) &&
             CaptureEffectParameter(snapshot, "secondColor", EffectRuntimeColor(duo.secondColor()),
                                    budget);
    }
    case 2:
      return CaptureEffectParameter(
          snapshot, "opacity", static_cast<const tgfx::MultiNoiseFilter&>(noise).opacity(), budget);
    default:
      return false;
  }
}

static bool CaptureFilter(const tgfx::LayerFilter& filter, int noiseMode,
                          SVGEffectSnapshot* snapshot,
                          const std::shared_ptr<SVGExportBudget>& budget) {
  switch (snapshot->type) {
    case NodeType::BlurFilter: {
      const auto& blur = static_cast<const tgfx::BlurFilter&>(filter);
      snapshot->tileMode = blur.tileMode();
      return CaptureEffectParameter(snapshot, "blurX", blur.blurrinessX(), budget) &&
             CaptureEffectParameter(snapshot, "blurY", blur.blurrinessY(), budget);
    }
    case NodeType::DropShadowFilter: {
      const auto& shadow = static_cast<const tgfx::DropShadowFilter&>(filter);
      return CaptureShadowParameters(shadow, snapshot, budget) &&
             CaptureEffectParameter(snapshot, "shadowOnly", shadow.dropsShadowOnly(), budget);
    }
    case NodeType::InnerShadowFilter: {
      const auto& shadow = static_cast<const tgfx::InnerShadowFilter&>(filter);
      return CaptureShadowParameters(shadow, snapshot, budget) &&
             CaptureEffectParameter(snapshot, "shadowOnly", shadow.innerShadowOnly(), budget);
    }
    case NodeType::BlendFilter: {
      const auto& blend = static_cast<const tgfx::BlendFilter&>(filter);
      snapshot->blendMode = blend.blendMode();
      return CaptureEffectParameter(snapshot, "color", EffectRuntimeColor(blend.color()), budget);
    }
    case NodeType::ColorMatrixFilter: {
      const auto& matrix = static_cast<const tgfx::ColorMatrixFilter&>(filter);
      if (!budget->consume(SVGBudgetKind::GeometryPoints, 20)) return false;
      for (auto component : matrix.matrix()) {
        if (!std::isfinite(component)) return false;
        snapshot->colorMatrix.push_back(component);
      }
      return true;
    }
    case NodeType::NoiseFilter:
      return CaptureNoiseFilter(static_cast<const tgfx::NoiseFilter&>(filter), noiseMode, snapshot,
                                budget);
    default:
      return false;
  }
}

bool CaptureSVGEffectSnapshots(SVGFrameSnapshot* frame,
                               const std::shared_ptr<SVGExportBudget>& budget,
                               std::vector<std::string>* warnings) {
  if (frame == nullptr || budget == nullptr || budget->failed()) return false;
  if (!budget->consume(SVGBudgetKind::GeneratedElements, frame->layers.size())) return false;
  std::vector<std::vector<SVGEffectSnapshot>> filters(frame->layers.size()),
      styles(frame->layers.size());
  for (size_t index = 0; index < frame->layers.size(); index++) {
    const auto& layer = frame->layers[index];
    for (const auto& filter : layer.filters) {
      if (filter == nullptr)
        return EffectCaptureFailure(budget, warnings, "Actual effect filter is null.");
      SVGEffectSnapshot snapshot = {};
      snapshot.runtimeEndpoint = filter.get();
      snapshot.source = EffectSource(*frame, layer, filter.get());
      if (snapshot.source == nullptr)
        return EffectCaptureFailure(budget, warnings, "Actual filter has no producer identity.");
      snapshot.type = snapshot.source->nodeType();
      int noiseMode = -1;
      if (snapshot.type == NodeType::NoiseFilter) {
        const auto& modes = frame->instances[layer.instanceIndex]->actors.noiseKinds;
        auto mode = modes.find(filter.get());
        if (mode == modes.end())
          return EffectCaptureFailure(
              budget, warnings, "Actual noise filter subtype is missing its factory evidence.");
        noiseMode = static_cast<int>(mode->second);
      }
      if (!CaptureFilter(*filter, noiseMode, &snapshot, budget)) {
        return EffectCaptureFailure(
            budget, warnings,
            "Actual filter snapshot failed typed getter or finite budget validation.");
      }
      filters[index].push_back(std::move(snapshot));
    }
    for (const auto& style : layer.styles) {
      if (style == nullptr)
        return EffectCaptureFailure(budget, warnings, "Actual effect style is null.");
      SVGEffectSnapshot snapshot = {};
      snapshot.runtimeEndpoint = style.get();
      snapshot.source = EffectSource(*frame, layer, style.get());
      if (snapshot.source == nullptr)
        return EffectCaptureFailure(budget, warnings, "Actual style has no producer identity.");
      snapshot.type = snapshot.source->nodeType();
      if (!CaptureStyle(*style, &snapshot, budget)) {
        return EffectCaptureFailure(
            budget, warnings,
            "Actual style snapshot failed typed getter or finite budget validation.");
      }
      styles[index].push_back(std::move(snapshot));
    }
  }
  for (size_t index = 0; index < frame->layers.size(); index++) {
    frame->layers[index].filterSnapshots = std::move(filters[index]);
    frame->layers[index].styleSnapshots = std::move(styles[index]);
  }
  return true;
}

static const KeyValue* EffectParameter(const SVGEffectSnapshot& snapshot, const std::string& name) {
  for (const auto& value : snapshot.parameters)
    if (value.first == name) return &value.second;
  return nullptr;
}

template <typename T>
static const T* EffectParameter(const SVGEffectSnapshot& snapshot, const std::string& name) {
  const auto* value = EffectParameter(snapshot, name);
  return value == nullptr ? nullptr : std::get_if<T>(value);
}

static bool EffectFiniteRect(const tgfx::Rect& bounds) {
  return std::isfinite(bounds.left) && std::isfinite(bounds.top) && std::isfinite(bounds.right) &&
         std::isfinite(bounds.bottom) && std::isfinite(bounds.width()) &&
         std::isfinite(bounds.height());
}

static std::string EffectNumber(double value) {
  char buffer[32] = {};
  snprintf(buffer, sizeof(buffer), "%.17g", value);
  return buffer;
}

static std::string EffectNumbers(const std::vector<double>& values) {
  std::string result = {};
  for (auto value : values) {
    if (!result.empty()) result += ' ';
    result += EffectNumber(value);
  }
  return result;
}

static SVGNativeEffectPlan EffectFallback(SVGNativeEffectPlan plan, const std::string& reason) {
  plan.capability = SVGCapabilityClass::Baked;
  plan.reason = reason;
  plan.primitives.clear();
  plan.bindings.clear();
  plan.sourceInputBindings.clear();
  return plan;
}

static std::string EffectIdentifier(const std::string& scope, const std::string& suffix) {
  std::string result = "pagx-effect-";
  for (auto character : scope) {
    const bool safe = (character >= 'a' && character <= 'z') ||
                      (character >= 'A' && character <= 'Z') ||
                      (character >= '0' && character <= '9') || character == '-';
    if (safe) result += character;
    else {
      char escaped[5] = {};
      snprintf(escaped, sizeof(escaped), "_%02X", static_cast<unsigned char>(character));
      result += escaped;
    }
  }
  return result + '-' + suffix;
}

static bool StartEffectPlan(const SVGEffectNativeContext& context, const std::string& suffix,
                            const std::shared_ptr<SVGExportBudget>& budget,
                            SVGNativeEffectPlan* plan) {
  if (budget == nullptr || budget->failed() || !EffectFiniteRect(context.fullTimeBounds) ||
      !std::isfinite(context.scale) || context.scale <= 0 ||
      !std::isfinite(context.previousOutputOffset.x) ||
      !std::isfinite(context.previousOutputOffset.y) ||
      !std::isfinite(context.compiledGeometryMaxResidual) ||
      context.compiledGeometryMaxResidual < 0 || context.compiledGeometryMaxResidual > 0.25 ||
      !std::isfinite(context.maxChannelResidual) || context.maxChannelResidual < 0 ||
      context.maxChannelResidual > 1.0 / 255 || !std::isfinite(context.maxDocumentScale) ||
      context.maxDocumentScale <= 0 || !std::isfinite(context.inputs.channelResidual) ||
      context.inputs.channelResidual < 0 || !std::isfinite(context.targetCaps.arithmeticResidual) ||
      context.targetCaps.arithmeticResidual < 0 ||
      !std::isfinite(context.targetCaps.samplingResidual) ||
      context.targetCaps.samplingResidual < 0)
    return false;
  plan->filterId = EffectIdentifier(context.scope, suffix);
  plan->inputId = context.sourceInputId;
  plan->inputBounds = context.fullTimeBounds;
  plan->inputBounds.offset(context.previousOutputOffset.x, context.previousOutputOffset.y);
  plan->outputBounds = plan->inputBounds;
  plan->outputId = "SourceGraphic";
  plan->maxChannelResidual = context.inputs.channelResidual;
  plan->capability = SVGCapabilityClass::Native;
  return !plan->inputId.empty() && context.inputs.fullTimeComplete && context.targetCaps.srgb &&
         context.targetCaps.primitiveRegions &&
         (context.animation == nullptr || context.frame != nullptr);
}

static std::vector<SVGAnimationBinding> EffectBindings(const SVGInstanceLayerSnapshot& layer,
                                                       const SVGEffectSnapshot& snapshot,
                                                       const SVGEffectNativeContext& context,
                                                       const std::string& name) {
  std::vector<SVGAnimationBinding> result = {};
  if (context.animation == nullptr || context.frame == nullptr ||
      !context.frame->IsBindingEndpoint(layer.instancePath, snapshot.source,
                                        snapshot.runtimeEndpoint))
    return result;
  auto* bindings = context.animation->BindingsFor(layer.instancePath, snapshot.source);
  if (bindings == nullptr) return result;
  for (const auto& binding : *bindings) {
    if (binding.channel != nullptr && binding.channel->name == name) result.push_back(binding);
  }
  return result;
}

static bool EffectRange(const SVGInstanceLayerSnapshot& layer, const SVGEffectSnapshot& snapshot,
                        const SVGEffectNativeContext& context, const std::string& name,
                        SVGInterval* range) {
  const auto* value = EffectParameter<float>(snapshot, name);
  if (value == nullptr || !std::isfinite(*value)) return false;
  *range = {*value, *value};
  auto bindings = EffectBindings(layer, snapshot, context, name);
  for (const auto& binding : bindings) {
    if (!binding.playing) continue;
    std::vector<SVGInterval> values = {};
    if (binding.animation == nullptr ||
        !SVGTrackCompiler::Range(binding.channel, 0,
                                 static_cast<double>(binding.animation->duration), &values) ||
        values.size() != 1)
      return false;
    range->low = std::min(range->low, values.front().low);
    range->high = std::max(range->high, values.front().high);
  }
  return std::isfinite(range->low) && std::isfinite(range->high);
}

static size_t EffectExpressionValue(SVGEffectAttributeBinding* request,
                                    const SVGInstanceLayerSnapshot& layer,
                                    const SVGEffectSnapshot& snapshot,
                                    const SVGEffectNativeContext& context, const std::string& name,
                                    size_t component, double initial) {
  auto bindings = EffectBindings(layer, snapshot, context, name);
  for (const auto& binding : bindings) request->inputs.push_back(binding);
  if (bindings.empty()) return request->expression.Constant(initial);
  return request->expression.Keyframe(bindings.back(), component);
}

static bool AddEffectBinding(SVGNativeEffectPlan* plan, SVGEffectAttributeBinding binding,
                             const std::shared_ptr<SVGExportBudget>& budget) {
  if (binding.inputs.empty()) return true;
  for (const auto& input : binding.inputs) {
    if (input.channel == nullptr || binding.source == nullptr) return false;
    auto descriptor = DescribeSVGChannel(binding.source->nodeType(), input.channel->name);
    std::string reason = {};
    if (!ValidateSVGChannelOutput(descriptor, SVGChannelConsumer::Filter,
                                  SVGChannelRepresentation::Attribute, input.channel->valueType(),
                                  &reason)) {
      plan->reason = reason;
      return false;
    }
  }
  if (!budget->consume(SVGBudgetKind::GeneratedElements, 1)) return false;
  const auto channelAllowance = std::max(0.0, 1.0 / 255 - plan->maxChannelResidual);
  binding.residualAllowance = binding.residualAllowance > 0
                                  ? std::min(binding.residualAllowance, channelAllowance)
                                  : channelAllowance;
  plan->bindings.push_back(std::move(binding));
  return true;
}

static size_t AddEffectPrimitive(SVGNativeEffectPlan* plan, const char* tag,
                                 const tgfx::Rect& bounds,
                                 std::vector<std::pair<std::string, std::string>> attributes,
                                 const std::shared_ptr<SVGExportBudget>& budget) {
  if (!EffectFiniteRect(bounds) || !budget->consume(SVGBudgetKind::GeneratedElements, 1))
    return std::numeric_limits<size_t>::max();
  SVGEffectPrimitive primitive = {};
  primitive.tag = tag;
  primitive.bounds = bounds;
  primitive.id = plan->filterId + "-p" + std::to_string(plan->primitives.size());
  primitive.attributes = std::move(attributes);
  primitive.attributes.emplace_back("result", primitive.id);
  plan->primitives.push_back(std::move(primitive));
  plan->outputId = plan->primitives.back().id;
  return plan->primitives.size() - 1;
}

static bool AddEffectScalar(SVGNativeEffectPlan* plan, const SVGInstanceLayerSnapshot& layer,
                            const SVGEffectSnapshot& snapshot,
                            const SVGEffectNativeContext& context, const std::string& name,
                            const std::string& attribute, size_t primitive, double initial,
                            double multiplier, const std::shared_ptr<SVGExportBudget>& budget) {
  SVGEffectAttributeBinding request = {};
  request.source = snapshot.source;
  request.runtimeEndpoint = snapshot.runtimeEndpoint;
  request.targetId = plan->primitives[primitive].id;
  request.attribute = attribute;
  auto value = EffectExpressionValue(&request, layer, snapshot, context, name, 0, initial);
  if (multiplier != 1)
    value = request.expression.Binary(SVGExpressionOperator::Multiply, value,
                                      request.expression.Constant(multiplier));
  request.expression.Outputs({value});
  request.residualAllowance =
      name == "offsetX" || name == "offsetY" ? 0.25 / context.maxDocumentScale : 0;
  return AddEffectBinding(plan, std::move(request), budget);
}

static bool AddEffectBoolean(SVGNativeEffectPlan* plan, const SVGInstanceLayerSnapshot& layer,
                             const SVGEffectSnapshot& snapshot,
                             const SVGEffectNativeContext& context, const std::string& name,
                             size_t primitive, const std::string& attribute, bool invert,
                             const std::shared_ptr<SVGExportBudget>& budget) {
  SVGEffectAttributeBinding request = {};
  request.source = snapshot.source;
  request.runtimeEndpoint = snapshot.runtimeEndpoint;
  request.targetId = plan->primitives[primitive].id;
  request.attribute = attribute;
  request.inputs = EffectBindings(layer, snapshot, context, name);
  request.booleanGate = true;
  request.invertBoolean = invert;
  return AddEffectBinding(plan, std::move(request), budget);
}

// A finite normalized convolution is nonexpansive in channel error; kernel error uses its L1 norm.
static bool BuildEffectHalfKernel(float sigma, std::vector<double>* result) {
  if (!std::isfinite(sigma) || sigma < 0 || sigma > 10) return false;
  const auto radius = static_cast<size_t>(std::ceil(2.0f * sigma));
  std::vector<float> weights(radius + 1);
  const auto denominator = std::max(2.0f * sigma * sigma, std::numeric_limits<float>::min());
  float sum = 0;
  for (size_t index = 0; index <= radius; index++) {
    weights[index] = std::exp(-static_cast<float>(index * index) / denominator);
    sum += index == 0 ? weights[index] : 2.0f * weights[index];
  }
  result->clear();
  for (auto weight : weights) result->push_back(weight / sum);
  return true;
}

static double EffectKernelDistance(const SVGInterval& sigma,
                                   const std::vector<SVGInterval>& target) {
  if (sigma.low < 0 || sigma.high > 10 || sigma.low > sigma.high || !std::isfinite(sigma.low) ||
      !std::isfinite(sigma.high))
    return std::numeric_limits<double>::infinity();
  const auto maximumRadius = static_cast<size_t>(std::ceil(2 * sigma.high));
  if (target.empty() || target.size() % 2 == 0 || target.size() > 41)
    return std::numeric_limits<double>::infinity();
  const auto radius = (target.size() - 1) / 2;
  if (radius < maximumRadius) return std::numeric_limits<double>::infinity();
  const auto minimumRadius = static_cast<size_t>(std::ceil(2 * sigma.low));
  std::vector<double> rawLow(radius + 1), rawHigh(radius + 1);
  double totalLow = 0, totalHigh = 0;
  const auto denominatorLow =
      std::max(2 * sigma.low * sigma.low, static_cast<double>(std::numeric_limits<float>::min()));
  const auto denominatorHigh =
      std::max(2 * sigma.high * sigma.high, static_cast<double>(std::numeric_limits<float>::min()));
  for (size_t index = 0; index <= radius; index++) {
    rawLow[index] =
        index <= minimumRadius ? std::exp(-static_cast<double>(index * index) / denominatorLow) : 0;
    rawHigh[index] = index <= maximumRadius
                         ? std::exp(-static_cast<double>(index * index) / denominatorHigh)
                         : 0;
    totalLow += rawLow[index] * (index == 0 ? 1 : 2);
    totalHigh += rawHigh[index] * (index == 0 ? 1 : 2);
  }
  double error = 0, targetLow = 0, targetHigh = 0;
  for (size_t index = 0; index < target.size(); index++) {
    const auto distance = index > radius ? index - radius : radius - index;
    const auto sourceLow = rawLow[distance] / totalHigh;
    const auto sourceHigh = rawHigh[distance] / totalLow;
    if (!std::isfinite(target[index].low) || !std::isfinite(target[index].high) ||
        target[index].low < 0 || target[index].high > 1 || target[index].low > target[index].high)
      return std::numeric_limits<double>::infinity();
    error += std::max(std::fabs(sourceLow - target[index].high),
                      std::fabs(sourceHigh - target[index].low));
    targetLow += target[index].low;
    targetHigh += target[index].high;
  }
  if (targetLow > 1 + 1e-5 || targetHigh < 1 - 1e-5) return std::numeric_limits<double>::infinity();
  return error + 84 * std::numeric_limits<float>::epsilon();
}

static double NativeEffectGaussianResidual(const SVGEffectSnapshot& snapshot,
                                           const SVGEffectNativeContext& context,
                                           const SVGInterval& sigmaX, const SVGInterval& sigmaY) {
  for (const auto& certificate : context.targetCaps.gaussianCertificates) {
    if (certificate.runtimeEndpoint != snapshot.runtimeEndpoint ||
        certificate.sigmaX.low > sigmaX.low || certificate.sigmaX.high < sigmaX.high ||
        certificate.sigmaY.low > sigmaY.low || certificate.sigmaY.high < sigmaY.high ||
        !std::isfinite(certificate.targetTailL1) || certificate.targetTailL1 < 0 ||
        !std::isfinite(certificate.samplingResidual) || certificate.samplingResidual < 0)
      continue;
    const auto x = EffectKernelDistance(sigmaX, certificate.targetKernelX);
    const auto y = EffectKernelDistance(sigmaY, certificate.targetKernelY);
    return x + y + certificate.targetTailL1 + certificate.samplingResidual +
           context.targetCaps.arithmeticResidual;
  }
  return std::numeric_limits<double>::infinity();
}

static bool AddEffectKernel(SVGNativeEffectPlan* plan, const SVGInstanceLayerSnapshot& layer,
                            const SVGEffectSnapshot& snapshot,
                            const SVGEffectNativeContext& context, const std::string& input,
                            const tgfx::Rect& bounds, const char* channel, float sigma,
                            const SVGInterval& range, bool horizontal,
                            const std::shared_ptr<SVGExportBudget>& budget) {
  const auto maximum = static_cast<size_t>(std::ceil(2 * range.high * context.scale));
  const auto order = maximum * 2 + 1;
  if (order > context.targetCaps.maxKernelOrder || maximum > 20) return false;
  std::vector<double> half = {};
  if (!BuildEffectHalfKernel(sigma * context.scale, &half)) return false;
  std::vector<double> kernel(order, 0);
  for (size_t index = 0; index < order; index++) {
    const auto offset = index > maximum ? index - maximum : maximum - index;
    if (offset < half.size()) kernel[index] = half[offset];
  }
  const auto primitive = AddEffectPrimitive(
      plan, "feConvolveMatrix", bounds,
      {{"in", input},
       {"order", horizontal ? std::to_string(order) + " 1" : "1 " + std::to_string(order)},
       {"kernelMatrix", EffectNumbers(kernel)},
       {"divisor", "1"},
       {"bias", "0"},
       {"targetX", horizontal ? std::to_string(maximum) : "0"},
       {"targetY", horizontal ? "0" : std::to_string(maximum)},
       {"edgeMode", "none"},
       {"preserveAlpha", "false"},
       {"kernelUnitLength",
        EffectNumber(1.0 / context.scale) + " " + EffectNumber(1.0 / context.scale)}},
      budget);
  if (primitive == std::numeric_limits<size_t>::max()) return false;
  SVGEffectAttributeBinding request = {};
  request.source = snapshot.source;
  request.runtimeEndpoint = snapshot.runtimeEndpoint;
  request.targetId = plan->primitives[primitive].id;
  request.attribute = "kernelMatrix";
  request.componentCount = order;
  auto& expression = request.expression;
  auto sigmaValue = EffectExpressionValue(&request, layer, snapshot, context, channel, 0, sigma);
  sigmaValue = expression.Binary(SVGExpressionOperator::Multiply, sigmaValue,
                                 expression.Constant(context.scale));
  const auto two = expression.Constant(2), zero = expression.Constant(0);
  const auto radius =
      expression.Unary(SVGExpressionOperator::Ceil,
                       expression.Binary(SVGExpressionOperator::Multiply, two, sigmaValue));
  auto denominator =
      expression.Binary(SVGExpressionOperator::Multiply, two,
                        expression.Binary(SVGExpressionOperator::Multiply, sigmaValue, sigmaValue));
  denominator = expression.Binary(SVGExpressionOperator::Max, denominator,
                                  expression.Constant(std::numeric_limits<float>::min()));
  std::vector<size_t> weights = {};
  auto sum = zero;
  for (size_t index = 0; index <= maximum; index++) {
    auto exponent =
        expression.Binary(SVGExpressionOperator::Divide,
                          expression.Constant(-static_cast<double>(index * index)), denominator);
    auto weight = expression.Binary(SVGExpressionOperator::PositivePower,
                                    expression.Constant(std::exp(1.0)), exponent);
    weight = expression.Select(expression.Binary(SVGExpressionOperator::Subtract, radius,
                                                 expression.Constant(static_cast<double>(index))),
                               weight, zero);
    weights.push_back(weight);
    sum = expression.Binary(SVGExpressionOperator::Add, sum,
                            expression.Binary(SVGExpressionOperator::Multiply, weight,
                                              expression.Constant(index == 0 ? 1 : 2)));
  }
  std::vector<size_t> roots = {};
  for (size_t index = 0; index < order; index++) {
    auto offset = index > maximum ? index - maximum : maximum - index;
    roots.push_back(expression.Binary(SVGExpressionOperator::Divide, weights[offset], sum));
  }
  expression.Outputs(roots);
  return AddEffectBinding(plan, std::move(request), budget);
}

static bool AddEffectBlur(SVGNativeEffectPlan* plan, const SVGInstanceLayerSnapshot& layer,
                          const SVGEffectSnapshot& snapshot, const SVGEffectNativeContext& context,
                          const std::string& input, const tgfx::Rect& bounds,
                          const std::shared_ptr<SVGExportBudget>& budget) {
  const auto* x = EffectParameter<float>(snapshot, "blurX");
  const auto* y = EffectParameter<float>(snapshot, "blurY");
  SVGInterval rangeX = {}, rangeY = {};
  if (x == nullptr || y == nullptr || !EffectRange(layer, snapshot, context, "blurX", &rangeX) ||
      !EffectRange(layer, snapshot, context, "blurY", &rangeY) || rangeX.low < 0 || rangeY.low < 0)
    return false;
  if (rangeX.high == 0 && rangeY.high == 0) {
    plan->outputId = input;
    return true;
  }
  if (!context.inputs.sourcePixelGrid || !context.inputs.noDownsampling ||
      !context.targetCaps.premultipliedConvolution || snapshot.tileMode != tgfx::TileMode::Decal ||
      (context.scale != 1 && !context.targetCaps.kernelUnitLength))
    return false;
  SVGInterval pixelX = {rangeX.low * context.scale, rangeX.high * context.scale};
  SVGInterval pixelY = {rangeY.low * context.scale, rangeY.high * context.scale};
  if (pixelX.high > 10 || pixelY.high > 10) return false;
  const auto nativeResidual = NativeEffectGaussianResidual(snapshot, context, pixelX, pixelY);
  if (plan->maxChannelResidual + nativeResidual <= context.maxChannelResidual) {
    auto primitive =
        AddEffectPrimitive(plan, "feGaussianBlur", bounds,
                           {{"in", input},
                            {"stdDeviation", EffectNumber(*x) + " " + EffectNumber(*y)},
                            {"edgeMode", "none"}},
                           budget);
    if (primitive == std::numeric_limits<size_t>::max()) return false;
    SVGEffectAttributeBinding request = {};
    request.source = snapshot.source;
    request.runtimeEndpoint = snapshot.runtimeEndpoint;
    request.targetId = plan->primitives[primitive].id;
    request.attribute = "stdDeviation";
    request.componentCount = 2;
    auto first = EffectExpressionValue(&request, layer, snapshot, context, "blurX", 0, *x);
    auto second = EffectExpressionValue(&request, layer, snapshot, context, "blurY", 0, *y);
    request.expression.Outputs({first, second});
    plan->maxChannelResidual += nativeResidual;
    return AddEffectBinding(plan, std::move(request), budget);
  }
  const auto generatedResidual =
      context.targetCaps.arithmeticResidual * 84 + context.targetCaps.samplingResidual;
  if (plan->maxChannelResidual + generatedResidual > context.maxChannelResidual) return false;
  if (rangeX.high > 0 && !AddEffectKernel(plan, layer, snapshot, context, input, bounds, "blurX",
                                          *x, rangeX, true, budget))
    return false;
  const auto middle = rangeX.high > 0 ? plan->outputId : input;
  if (rangeY.high > 0 && !AddEffectKernel(plan, layer, snapshot, context, middle, bounds, "blurY",
                                          *y, rangeY, false, budget))
    return false;
  plan->maxChannelResidual += generatedResidual;
  plan->capability = SVGCapabilityClass::Generated;
  return true;
}

static bool EffectColorRange(const SVGInstanceLayerSnapshot& layer,
                             const SVGEffectSnapshot& snapshot,
                             const SVGEffectNativeContext& context,
                             std::vector<SVGInterval>* result) {
  const auto* color = EffectParameter<Color>(snapshot, "color");
  if (color == nullptr || color->colorSpace != ColorSpace::SRGB) return false;
  *result = {{color->red, color->red},
             {color->green, color->green},
             {color->blue, color->blue},
             {color->alpha, color->alpha}};
  for (const auto& binding : EffectBindings(layer, snapshot, context, "color")) {
    if (!binding.playing) continue;
    if (binding.channel == nullptr || binding.channel->valueType() != ChannelValueType::Color)
      return false;
    if (!context.inputs.runtimeColorConversionMatchesCompiler) {
      const auto* typed = static_cast<const TypedChannel<Color>*>(binding.channel);
      for (const auto& key : typed->keyframes)
        if (key.value.colorSpace != ColorSpace::SRGB) return false;
    }
    std::vector<SVGInterval> range = {};
    if (binding.animation == nullptr ||
        !SVGTrackCompiler::Range(binding.channel, 0,
                                 static_cast<double>(binding.animation->duration), &range) ||
        range.size() != 4)
      return false;
    for (size_t index = 0; index < 4; index++) {
      (*result)[index].low = std::min((*result)[index].low, range[index].low);
      (*result)[index].high = std::max((*result)[index].high, range[index].high);
    }
  }
  for (const auto& range : *result) {
    if (!std::isfinite(range.low) || !std::isfinite(range.high) || range.low < 0 || range.high > 1)
      return false;
  }
  return true;
}

static bool AddEffectFlood(SVGNativeEffectPlan* plan, const SVGInstanceLayerSnapshot& layer,
                           const SVGEffectSnapshot& snapshot, const SVGEffectNativeContext& context,
                           const tgfx::Rect& bounds,
                           const std::shared_ptr<SVGExportBudget>& budget) {
  std::vector<SVGInterval> colors = {};
  if (!EffectColorRange(layer, snapshot, context, &colors)) return false;
  const auto* color = EffectParameter<Color>(snapshot, "color");
  const auto primitive =
      AddEffectPrimitive(plan, "feFlood", bounds,
                         {{"flood-color", "rgb(" + EffectNumber(color->red * 100) + "% " +
                                              EffectNumber(color->green * 100) + "% " +
                                              EffectNumber(color->blue * 100) + "%)"},
                          {"flood-opacity", EffectNumber(color->alpha)}},
                         budget);
  if (primitive == std::numeric_limits<size_t>::max()) return false;
  SVGEffectAttributeBinding rgb = {}, alpha = {};
  rgb.source = alpha.source = snapshot.source;
  rgb.runtimeEndpoint = alpha.runtimeEndpoint = snapshot.runtimeEndpoint;
  rgb.targetId = alpha.targetId = plan->primitives[primitive].id;
  rgb.attribute = "flood-color";
  rgb.componentCount = 3;
  alpha.attribute = "flood-opacity";
  std::vector<size_t> roots = {};
  const double values[] = {color->red, color->green, color->blue};
  for (size_t index = 0; index < 3; index++) {
    roots.push_back(
        EffectExpressionValue(&rgb, layer, snapshot, context, "color", index, values[index]));
  }
  rgb.expression.Outputs(roots);
  alpha.expression.Outputs(
      {EffectExpressionValue(&alpha, layer, snapshot, context, "color", 3, color->alpha)});
  rgb.expression.setErrorMetric(SVGErrorMetric::Color);
  alpha.expression.setErrorMetric(SVGErrorMetric::Alpha);
  return AddEffectBinding(plan, std::move(rgb), budget) &&
         AddEffectBinding(plan, std::move(alpha), budget);
}

static bool AddEffectComposite(SVGNativeEffectPlan* plan, const std::string& first,
                               const std::string& second, const char* operation,
                               const tgfx::Rect& bounds,
                               const std::shared_ptr<SVGExportBudget>& budget) {
  return AddEffectPrimitive(plan, "feComposite", bounds,
                            {{"in", first}, {"in2", second}, {"operator", operation}},
                            budget) != std::numeric_limits<size_t>::max();
}

static bool AddEffectInputImage(SVGNativeEffectPlan* plan, const std::string& id,
                                const tgfx::Rect& bounds,
                                const std::shared_ptr<SVGExportBudget>& budget) {
  return !id.empty() && AddEffectPrimitive(plan, "feImage", bounds,
                                           {{"href", "#" + id}, {"preserveAspectRatio", "none"}},
                                           budget) != std::numeric_limits<size_t>::max();
}

static bool AddEffectAlpha(SVGNativeEffectPlan* plan, const std::string& input,
                           const tgfx::Rect& bounds,
                           const std::shared_ptr<SVGExportBudget>& budget) {
  return AddEffectPrimitive(plan, "feColorMatrix", bounds,
                            {{"in", input},
                             {"type", "matrix"},
                             {"values", "0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0"}},
                            budget) != std::numeric_limits<size_t>::max();
}

static bool EffectOffsetsEquivalent(const SVGInstanceLayerSnapshot& layer,
                                    const SVGEffectSnapshot& snapshot,
                                    const SVGEffectNativeContext& context) {
  for (const auto* name : {"offsetX", "offsetY"}) {
    const auto* value = EffectParameter<float>(snapshot, name);
    if (value == nullptr || !std::isfinite(*value)) return false;
    const auto pixel = *value * context.scale;
    if (context.targetCaps.fractionalPixelOffsets) continue;
    if (!context.targetCaps.integerPixelOffsets || std::round(pixel) != pixel) return false;
    for (const auto& binding : EffectBindings(layer, snapshot, context, name)) {
      if (!binding.playing) continue;
      if (binding.channel->valueType() != ChannelValueType::Float) return false;
      const auto* typed = static_cast<const TypedChannel<float>*>(binding.channel);
      for (const auto& key : typed->keyframes) {
        const auto offset = key.value * context.scale;
        if (!std::isfinite(offset) || std::round(offset) != offset ||
            (key.interpolation != KeyframeInterpolationType::None &&
             key.interpolation != KeyframeInterpolationType::Hold))
          return false;
      }
    }
  }
  return true;
}

static bool AddEffectOffset(SVGNativeEffectPlan* plan, const SVGInstanceLayerSnapshot& layer,
                            const SVGEffectSnapshot& snapshot,
                            const SVGEffectNativeContext& context, const std::string& input,
                            const tgfx::Rect& bounds,
                            const std::shared_ptr<SVGExportBudget>& budget) {
  if (!EffectOffsetsEquivalent(layer, snapshot, context)) return false;
  const auto x = *EffectParameter<float>(snapshot, "offsetX");
  const auto y = *EffectParameter<float>(snapshot, "offsetY");
  const auto primitive =
      AddEffectPrimitive(plan, "feOffset", bounds,
                         {{"in", input}, {"dx", EffectNumber(x)}, {"dy", EffectNumber(y)}}, budget);
  return primitive != std::numeric_limits<size_t>::max() &&
         AddEffectScalar(plan, layer, snapshot, context, "offsetX", "dx", primitive, x, 1,
                         budget) &&
         AddEffectScalar(plan, layer, snapshot, context, "offsetY", "dy", primitive, y, 1, budget);
}

static bool ShadowOutputBounds(const SVGInstanceLayerSnapshot& layer,
                               const SVGEffectSnapshot& snapshot,
                               const SVGEffectNativeContext& context, const tgfx::Rect& input,
                               tgfx::Rect* shadow) {
  SVGInterval x = {}, y = {}, blurX = {}, blurY = {};
  if (!EffectRange(layer, snapshot, context, "offsetX", &x) ||
      !EffectRange(layer, snapshot, context, "offsetY", &y) ||
      !EffectRange(layer, snapshot, context, "blurX", &blurX) ||
      !EffectRange(layer, snapshot, context, "blurY", &blurY) || blurX.low < 0 || blurY.low < 0)
    return false;
  const auto haloX = std::ceil(2 * blurX.high * context.scale) / context.scale;
  const auto haloY = std::ceil(2 * blurY.high * context.scale) / context.scale;
  *shadow = tgfx::Rect::MakeLTRB(static_cast<float>(input.left + x.low - haloX),
                                 static_cast<float>(input.top + y.low - haloY),
                                 static_cast<float>(input.right + x.high + haloX),
                                 static_cast<float>(input.bottom + y.high + haloY));
  return EffectFiniteRect(*shadow);
}

static bool AddEffectPresenceGate(SVGNativeEffectPlan* plan, const SVGInstanceLayerSnapshot& layer,
                                  const SVGEffectSnapshot& snapshot,
                                  const SVGEffectNativeContext& context, const std::string& input,
                                  const std::string& name, bool invert, const tgfx::Rect& bounds,
                                  const std::shared_ptr<SVGExportBudget>& budget) {
  const auto* value = EffectParameter<bool>(snapshot, name);
  if (value == nullptr) return false;
  const auto coefficient = invert ? !*value : *value;
  const auto primitive = AddEffectPrimitive(plan, "feComposite", bounds,
                                            {{"in", input},
                                             {"in2", input},
                                             {"operator", "arithmetic"},
                                             {"k1", "0"},
                                             {"k2", coefficient ? "1" : "0"},
                                             {"k3", "0"},
                                             {"k4", "0"}},
                                            budget);
  return primitive != std::numeric_limits<size_t>::max() &&
         AddEffectBoolean(plan, layer, snapshot, context, name, primitive, "k2", invert, budget);
}

static bool AddEffectShadow(SVGNativeEffectPlan* plan, const SVGInstanceLayerSnapshot& layer,
                            const SVGEffectSnapshot& snapshot,
                            const SVGEffectNativeContext& context, const std::string& input,
                            const std::string& shadowInput, const tgfx::Rect& shadowInputBounds,
                            bool inner, bool style,
                            const std::shared_ptr<SVGExportBudget>& budget) {
  if (!context.targetCaps.premultipliedPorterDuff) return false;
  tgfx::Rect shadowBounds = tgfx::Rect::MakeEmpty();
  if (!ShadowOutputBounds(layer, snapshot, context, shadowInputBounds, &shadowBounds)) return false;
  auto region = plan->outputBounds;
  region.join(shadowBounds);
  if (!AddEffectAlpha(plan, shadowInput, region, budget)) return false;
  auto alpha = plan->outputId;
  if (!AddEffectBlur(plan, layer, snapshot, context, alpha, region, budget)) return false;
  auto blurred = plan->outputId;
  if (!AddEffectOffset(plan, layer, snapshot, context, blurred, region, budget)) return false;
  auto offset = plan->outputId;
  if (!AddEffectFlood(plan, layer, snapshot, context, region, budget)) return false;
  auto flood = plan->outputId;
  if (!AddEffectComposite(plan, flood, offset, inner ? "out" : "in", region, budget)) return false;
  auto colored = plan->outputId;
  if (inner) {
    if (!AddEffectComposite(plan, colored, input, "in", plan->outputBounds, budget)) return false;
    auto inside = plan->outputId;
    if (!style) {
      if (!AddEffectComposite(plan, input, colored, "out", plan->outputBounds, budget))
        return false;
      auto outside = plan->outputId;
      if (!AddEffectPresenceGate(plan, layer, snapshot, context, outside, "shadowOnly", true,
                                 plan->outputBounds, budget))
        return false;
      auto gated = plan->outputId;
      if (AddEffectPrimitive(plan, "feComposite", plan->outputBounds,
                             {{"in", inside},
                              {"in2", gated},
                              {"operator", "arithmetic"},
                              {"k1", "0"},
                              {"k2", "1"},
                              {"k3", "1"},
                              {"k4", "0"}},
                             budget) == std::numeric_limits<size_t>::max())
        return false;
    }
  } else if (!style) {
    if (!AddEffectPresenceGate(plan, layer, snapshot, context, input, "shadowOnly", true, region,
                               budget))
      return false;
    auto source = plan->outputId;
    if (!AddEffectComposite(plan, source, colored, "over", region, budget)) return false;
    const auto* only = EffectParameter<bool>(snapshot, "shadowOnly");
    if (only != nullptr && *only && EffectBindings(layer, snapshot, context, "shadowOnly").empty())
      plan->outputBounds = shadowBounds;
    else
      plan->outputBounds = region;
  } else {
    const auto* behind = EffectParameter<bool>(snapshot, "showBehindLayer");
    const auto changing = EffectBindings(layer, snapshot, context, "showBehindLayer");
    if (behind == nullptr) return false;
    if (!*behind || !changing.empty()) {
      auto contourId = snapshot.excludeChildEffects ? context.inputs.contourWithoutChildEffectsId
                                                    : context.inputs.contourId;
      if (!context.inputs.viewportImages || !AddEffectInputImage(plan, contourId, region, budget))
        return false;
      auto contour = plan->outputId;
      if (!AddEffectComposite(plan, colored, contour, "out", region, budget)) return false;
      auto knocked = plan->outputId;
      if (!changing.empty()) {
        if (!AddEffectPresenceGate(plan, layer, snapshot, context, knocked, "showBehindLayer", true,
                                   region, budget))
          return false;
        auto first = plan->outputId;
        if (!AddEffectPresenceGate(plan, layer, snapshot, context, colored, "showBehindLayer",
                                   false, region, budget))
          return false;
        auto second = plan->outputId;
        if (AddEffectPrimitive(plan, "feComposite", region,
                               {{"in", first},
                                {"in2", second},
                                {"operator", "arithmetic"},
                                {"k1", "0"},
                                {"k2", "1"},
                                {"k3", "1"},
                                {"k4", "0"}},
                               budget) == std::numeric_limits<size_t>::max())
          return false;
      }
    }
    plan->outputBounds = shadowBounds;
  }
  plan->maxChannelResidual +=
      context.targetCaps.arithmeticResidual * 8 + context.targetCaps.samplingResidual;
  return plan->maxChannelResidual <= context.maxChannelResidual;
}

// BlendFilter is a constant-color ColorFilter over the current input. feBlend supplies the
// per-pixel source/destination operation, and the source-alpha mask keeps transparent holes
// transparent exactly like ColorImageFilter's SrcIn gate.
static bool AddEffectBlend(SVGNativeEffectPlan* plan, const SVGInstanceLayerSnapshot& layer,
                           const SVGEffectSnapshot& snapshot, const SVGEffectNativeContext& context,
                           const std::string& input, const tgfx::Rect& bounds,
                           const std::shared_ptr<SVGExportBudget>& budget) {
  const auto* mode = BlendModeToFEBlendString(FromTGFX(snapshot.blendMode));
  if (mode == nullptr) return false;
  if (!AddEffectFlood(plan, layer, snapshot, context, bounds, budget)) return false;
  auto flood = plan->outputId;
  if (AddEffectPrimitive(plan, "feBlend", bounds, {{"in", flood}, {"in2", input}, {"mode", mode}},
                         budget) == std::numeric_limits<size_t>::max())
    return false;
  auto blended = plan->outputId;
  if (!AddEffectAlpha(plan, input, bounds, budget)) return false;
  auto sourceAlpha = plan->outputId;
  if (!AddEffectComposite(plan, blended, sourceAlpha, "in", bounds, budget)) return false;
  plan->maxChannelResidual += context.targetCaps.arithmeticResidual * 8;
  return plan->maxChannelResidual <= context.maxChannelResidual;
}

static bool EffectFloatNoOp(const SVGInstanceLayerSnapshot& layer,
                            const SVGEffectSnapshot& snapshot,
                            const SVGEffectNativeContext& context, const char* name) {
  const auto* value = EffectParameter<float>(snapshot, name);
  if (value == nullptr || *value != 0) return false;
  for (const auto& binding : EffectBindings(layer, snapshot, context, name)) {
    if (!binding.playing) continue;
    if (binding.channel == nullptr || binding.channel->valueType() != ChannelValueType::Float)
      return false;
    const auto* typed = static_cast<const TypedChannel<float>*>(binding.channel);
    for (const auto& key : typed->keyframes)
      if (key.value != 0) return false;
  }
  return true;
}

SVGNativeEffectPlan BuildSVGNativeFilterPlan(const SVGInstanceLayerSnapshot& layer,
                                             const SVGEffectNativeContext& context,
                                             const std::shared_ptr<SVGExportBudget>& budget) {
  SVGNativeEffectPlan plan = {};
  if (!StartEffectPlan(context, "filters", budget, &plan))
    return EffectFallback(
        std::move(plan),
        "Filter input lacks complete source bounds, color space or target arithmetic evidence.");
  if (layer.filterSnapshots.size() != layer.filters.size())
    return EffectFallback(std::move(plan), "Actual ordered filter snapshots are incomplete.");
  for (size_t filterIndex = 0; filterIndex < layer.filterSnapshots.size(); filterIndex++) {
    const auto& snapshot = layer.filterSnapshots[filterIndex];
    if (snapshot.source == nullptr || snapshot.runtimeEndpoint == nullptr ||
        layer.filters[filterIndex].get() != snapshot.runtimeEndpoint ||
        snapshot.source->nodeType() != snapshot.type) {
      return EffectFallback(
          std::move(plan),
          "Filter consumer identity is missing or differs from its actual prepared operator.");
    }
    const auto input = plan.outputId;
    switch (snapshot.type) {
      case NodeType::BlurFilter: {
        SVGInterval x = {}, y = {};
        if (!EffectRange(layer, snapshot, context, "blurX", &x) ||
            !EffectRange(layer, snapshot, context, "blurY", &y))
          return EffectFallback(std::move(plan), "Blur lacks a full-interval numeric range.");
        auto bounds = plan.outputBounds;
        bounds.outset(static_cast<float>(std::ceil(2 * std::max(0.0, x.high) * context.scale) /
                                         context.scale),
                      static_cast<float>(std::ceil(2 * std::max(0.0, y.high) * context.scale) /
                                         context.scale));
        if (!AddEffectBlur(&plan, layer, snapshot, context, input, bounds, budget))
          return EffectFallback(
              std::move(plan),
              "Blur kernel, tile, source sampling or full-time output is not source-equivalent.");
        plan.outputBounds = bounds;
        break;
      }
      case NodeType::DropShadowFilter:
      case NodeType::InnerShadowFilter:
        if (!AddEffectShadow(&plan, layer, snapshot, context, input, input, plan.outputBounds,
                             snapshot.type == NodeType::InnerShadowFilter, false, budget))
          return EffectFallback(
              std::move(plan),
              "Shadow ordered input, sampling or complete kernel proof is unavailable.");
        break;
      case NodeType::BlendFilter:
        if (BlendModeToFEBlendString(FromTGFX(snapshot.blendMode)) == nullptr)
          return EffectFallback(
              std::move(plan),
              "BlendFilter mode has no equivalent feBlend operation; Plus is kept B.");
        if (!AddEffectBlend(&plan, layer, snapshot, context, input, plan.outputBounds, budget))
          return EffectFallback(
              std::move(plan),
              "BlendFilter constant color, source alpha or fixed mode is not source-equivalent.");
        break;
      case NodeType::ColorMatrixFilter:
        return EffectFallback(
            std::move(plan),
            "ColorMatrix operator awaits its actual transparent-black source condition.");
      case NodeType::NoiseFilter:
        if (!EffectFloatNoOp(layer, snapshot, context, "density"))
          return EffectFallback(std::move(plan),
                                "Active source Perlin noise requires a closed composite bake; SVG "
                                "turbulence is not equivalent.");
        break;
      default:
        return EffectFallback(std::move(plan),
                              "Actual filter type has no source-equivalent primitive graph.");
    }
  }
  plan.noOp = plan.primitives.empty();
  return plan;
}

SVGNativeEffectPlan BuildSVGNativeStylePlan(const SVGInstanceLayerSnapshot& layer,
                                            size_t styleIndex,
                                            const SVGEffectNativeContext& context,
                                            const std::shared_ptr<SVGExportBudget>& budget) {
  SVGNativeEffectPlan plan = {};
  plan.replacesSource = false;
  if (!StartEffectPlan(context, "style-" + std::to_string(styleIndex), budget, &plan) ||
      styleIndex >= layer.styleSnapshots.size() ||
      layer.styleSnapshots.size() != layer.styles.size()) {
    return EffectFallback(
        std::move(plan), "Style source/contour/exclude inputs or actual snapshots are incomplete.");
  }
  const auto& snapshot = layer.styleSnapshots[styleIndex];
  if (snapshot.source == nullptr || snapshot.runtimeEndpoint != layer.styles[styleIndex].get() ||
      snapshot.source->nodeType() != snapshot.type)
    return EffectFallback(std::move(plan),
                          "Style identity differs from its actual prepared operator.");
  if (snapshot.type == NodeType::NoiseStyle &&
      EffectFloatNoOp(layer, snapshot, context, "density")) {
    plan.noOp = true;
    return plan;
  }
  if (snapshot.type == NodeType::BackgroundBlurStyle &&
      EffectFloatNoOp(layer, snapshot, context, "blurX") &&
      EffectFloatNoOp(layer, snapshot, context, "blurY")) {
    plan.noOp = true;
    return plan;
  }
  if (snapshot.type != NodeType::DropShadowStyle && snapshot.type != NodeType::InnerShadowStyle)
    return EffectFallback(
        std::move(plan),
        "Active source noise, glass or backdrop style requires complete composite context.");
  if (snapshot.blendMode != tgfx::BlendMode::SrcOver)
    return EffectFallback(std::move(plan),
                          "Style blend requires its actual backdrop and source isolation, not a "
                          "type-aggregated filter.");
  auto input = snapshot.excludeChildEffects ? context.inputs.contentWithoutChildEffectsId
                                            : context.inputs.contentId;
  const auto* contentSource = EffectParameter<int>(snapshot, "contentSource");
  if (contentSource != nullptr &&
      *contentSource == static_cast<int>(tgfx::LayerStyleContentSource::Geometry)) {
    input = context.inputs.ownGeometryId.empty()
                ? (snapshot.excludeChildEffects ? context.inputs.contourWithoutChildEffectsId
                                                : context.inputs.contourId)
                : context.inputs.ownGeometryId;
  }
  if (!context.inputs.viewportImages ||
      !AddEffectInputImage(&plan, input, plan.inputBounds, budget))
    return EffectFallback(std::move(plan), "Style input is not a source-produced viewport image.");
  auto base = plan.outputId;
  auto shadow = base;
  auto shadowBounds = plan.inputBounds;
  SVGInterval spread = {};
  if (!EffectRange(layer, snapshot, context, "spread", &spread))
    return EffectFallback(std::move(plan), "Style spread lacks a full-time source range.");
  if (spread.low != 0 || spread.high != 0) {
    SVGInterval blurX = {}, blurY = {};
    if (!EffectRange(layer, snapshot, context, "blurX", &blurX) ||
        !EffectRange(layer, snapshot, context, "blurY", &blurY) ||
        (blurX.high > 0 && blurY.high > 0) || !context.inputs.spreadEquivalent ||
        context.inputs.spreadEndpoint != snapshot.runtimeEndpoint ||
        context.inputs.spreadId.empty() || !EffectFiniteRect(context.inputs.spreadBounds) ||
        context.inputs.spreadBounds.isEmpty() || !std::isfinite(context.inputs.spreadResidual) ||
        context.inputs.spreadResidual < 0 ||
        context.inputs.spreadResidual + context.compiledGeometryMaxResidual > 0.25)
      return EffectFallback(
          std::move(plan),
          "Source analytic spread or generated coverage cannot be substituted by morphology.");
    if (snapshot.type == NodeType::InnerShadowStyle) {
      if (context.inputs.spreadBaseId.empty() ||
          !AddEffectInputImage(&plan, context.inputs.spreadBaseId, plan.inputBounds, budget)) {
        return EffectFallback(
            std::move(plan),
            "Inner spread requires the source's zero-spread shape, not its content raster.");
      }
      base = plan.outputId;
    }
    shadowBounds = context.inputs.spreadBounds;
    if (!AddEffectInputImage(&plan, context.inputs.spreadId, shadowBounds, budget))
      return EffectFallback(std::move(plan), "Source spread coverage definition is unavailable.");
    shadow = plan.outputId;
    plan.sourceInputBindings = EffectBindings(layer, snapshot, context, "spread");
    plan.capability = SVGCapabilityClass::Generated;
  }
  if (!AddEffectShadow(&plan, layer, snapshot, context, base, shadow, shadowBounds,
                       snapshot.type == NodeType::InnerShadowStyle, true, budget))
    return EffectFallback(
        std::move(plan),
        "Style source/contour alpha or shadow sampling fails the source operator contract.");
  return plan;
}

static bool EffectBooleanNumber(const KeyValue& value, bool invert, std::vector<double>* result) {
  const auto* boolean = std::get_if<bool>(&value);
  if (boolean == nullptr) return false;
  *result = {invert ? (*boolean ? 0.0 : 1.0) : (*boolean ? 1.0 : 0.0)};
  return true;
}

static bool CompileEffectBoolean(const SVGEffectAttributeBinding& binding, SVGTrackBudget* budget,
                                 SVGCompiledNumericTrack* result) {
  if (binding.inputs.empty()) return false;
  const auto& input = binding.inputs.back();
  SVGCompiledTrack typed = {};
  if (!SVGTrackCompiler::CompileForTarget(binding.source, input.channel,
                                          SVGTrackCompiler::Clock(input), budget, &typed))
    return false;
  result->clock = typed.clock;
  result->metric = SVGErrorMetric::Alpha;
  result->certificates = typed.certificates;
  if (!EffectBooleanNumber(typed.initialValue, binding.invertBoolean, &result->initialValue))
    return false;
  result->finalValue = result->initialValue;
  for (const auto& value : typed.segments) {
    SVGNumericSegment segment = {};
    segment.startFrame = value.startFrame;
    segment.endFrame = value.endFrame;
    if (value.kind != SVGCompiledSegmentKind::Hold ||
        !EffectBooleanNumber(value.startValue, binding.invertBoolean, &segment.startValue) ||
        !EffectBooleanNumber(value.endValue, binding.invertBoolean, &segment.endValue))
      return false;
    result->finalValue = segment.endValue;
    result->segments.push_back(std::move(segment));
  }
  for (const auto& value : typed.events) {
    SVGNumericTrackEvent event = {};
    event.frame = value.frame;
    if (!EffectBooleanNumber(value.value, binding.invertBoolean, &event.value) ||
        !EffectBooleanNumber(value.leftValue, binding.invertBoolean, &event.leftValue))
      return false;
    result->events.push_back(std::move(event));
  }
  return true;
}

bool CompileSVGEffectAttributes(const SVGNativeEffectPlan& plan, SVGTrackBudget* budget,
                                std::vector<SVGEffectCompiledAttribute>* result) {
  if (budget == nullptr || result == nullptr || budget->failed ||
      !std::isfinite(plan.maxChannelResidual) || plan.maxChannelResidual < 0 ||
      plan.maxChannelResidual >= 1.0 / 255 ||
      (plan.capability != SVGCapabilityClass::Native &&
       plan.capability != SVGCapabilityClass::Generated))
    return false;
  std::vector<SVGEffectCompiledAttribute> attributes = {};
  const auto tolerance = budget->tolerance, colorTolerance = budget->colorTolerance,
             alphaTolerance = budget->alphaTolerance;
  for (const auto& binding : plan.bindings) {
    if (!std::isfinite(binding.residualAllowance) || binding.residualAllowance <= 0 ||
        binding.componentCount == 0) {
      budget->reject("Effect attribute '" + binding.attribute +
                     "' lacks a positive full-output residual allowance.");
      return false;
    }
    const auto remaining = 1.0 / 255 - plan.maxChannelResidual;
    auto allowance = std::min(binding.residualAllowance, remaining) /
                     static_cast<double>(binding.componentCount) /
                     static_cast<double>(std::max(size_t{1}, plan.bindings.size()));
    budget->tolerance = std::min(tolerance, allowance);
    budget->colorTolerance = std::min(colorTolerance, allowance);
    budget->alphaTolerance = std::min(alphaTolerance, allowance);
    SVGEffectCompiledAttribute attribute = {};
    attribute.attributeName = binding.attribute;
    attribute.outputIdentity = binding.targetId;
    attribute.context = std::make_shared<SVGPreparedAttributeContext>();
    attribute.context->count = binding.componentCount;
    attribute.serializer = binding.attribute == "flood-color" ? SerializeSVGPreparedColor
                                                              : SerializeSVGPreparedNumbers;
    attribute.parser =
        binding.attribute == "flood-color" ? ParseSVGPreparedColor : ParseSVGPreparedNumbers;
    const bool passed =
        binding.booleanGate
            ? CompileEffectBoolean(binding, budget, &attribute.track)
            : SVGTrackCompiler::CompileExpression(binding.expression, budget, &attribute.track);
    budget->tolerance = tolerance;
    budget->colorTolerance = colorTolerance;
    budget->alphaTolerance = alphaTolerance;
    if (!passed) {
      budget->reject("Effect attribute '" + binding.attribute +
                     "' failed its shared whole-interval or serialized reconstruction proof.");
      return false;
    }
    attributes.push_back(std::move(attribute));
  }
  *result = std::move(attributes);
  return true;
}

static bool ValidEffectTrackTargets(const SVGNativeEffectPlan& plan,
                                    const std::vector<SVGEffectCompiledAttribute>& tracks) {
  if (tracks.size() != plan.bindings.size()) return false;
  std::unordered_set<std::string> seen = {};
  for (const auto& track : tracks) {
    if (track.context == nullptr || track.serializer == nullptr || track.parser == nullptr ||
        !seen.insert(track.outputIdentity + "/" + track.attributeName).second)
      return false;
    bool matched = false;
    for (const auto& binding : plan.bindings) {
      if (binding.targetId != track.outputIdentity || binding.attribute != track.attributeName ||
          binding.componentCount != track.context->count)
        continue;
      for (const auto& primitive : plan.primitives) {
        if (primitive.id != track.outputIdentity) continue;
        for (const auto& attribute : primitive.attributes) {
          if (attribute.first == track.attributeName) matched = true;
        }
        break;
      }
    }
    if (!matched) return false;
  }
  return true;
}

bool EmitSVGNativeEffectPlan(XMLBuilder& defs, const SVGNativeEffectPlan& plan,
                             const std::vector<SVGEffectCompiledAttribute>& tracks,
                             SVGAnimationWriter* writer,
                             const std::shared_ptr<SVGExportBudget>& budget) {
  if (budget == nullptr || budget->failed() || defs.failed() ||
      (plan.capability != SVGCapabilityClass::Native &&
       plan.capability != SVGCapabilityClass::Generated))
    return false;
  if (!ValidEffectTrackTargets(plan, tracks) || (!tracks.empty() && writer == nullptr)) {
    budget->reject(
        "Native effect graph is missing compiled attributes on its actual primitive targets.");
    return false;
  }
  if (plan.noOp) return tracks.empty();
  if (plan.filterId.empty() || !EffectFiniteRect(plan.outputBounds) ||
      plan.outputBounds.isEmpty() || !std::isfinite(plan.maxChannelResidual) ||
      plan.maxChannelResidual < 0 || plan.maxChannelResidual > 1.0 / 255) {
    budget->reject("Native effect output region or residual certificate is invalid.");
    return false;
  }
  auto filterBounds = plan.inputBounds;
  filterBounds.join(plan.outputBounds);
  for (const auto& primitive : plan.primitives) filterBounds.join(primitive.bounds);
  if (!EffectFiniteRect(filterBounds)) {
    budget->reject("Native effect intermediate region is non-finite.");
    return false;
  }
  defs.openElement("filter");
  defs.addRequiredAttribute("id", plan.filterId);
  defs.addRequiredAttribute("filterUnits", "userSpaceOnUse");
  defs.addRequiredAttribute("primitiveUnits", "userSpaceOnUse");
  defs.addRequiredAttribute("color-interpolation-filters", "sRGB");
  defs.addRequiredAttribute("x", filterBounds.left);
  defs.addRequiredAttribute("y", filterBounds.top);
  defs.addRequiredAttribute("width", filterBounds.width());
  defs.addRequiredAttribute("height", filterBounds.height());
  defs.closeElementStart();
  for (const auto& primitive : plan.primitives) {
    if (!EffectFiniteRect(primitive.bounds) || primitive.id.empty()) {
      budget->reject("Native effect primitive lacks finite source output coverage.");
      return false;
    }
    defs.openElement(primitive.tag.c_str());
    defs.addRequiredAttribute("id", primitive.id);
    defs.addRequiredAttribute("x", primitive.bounds.left);
    defs.addRequiredAttribute("y", primitive.bounds.top);
    defs.addRequiredAttribute("width", primitive.bounds.width());
    defs.addRequiredAttribute("height", primitive.bounds.height());
    for (const auto& attribute : primitive.attributes)
      defs.addRequiredAttribute(attribute.first.c_str(), attribute.second);
    defs.closeElementSelfClosing();
  }
  defs.closeElement();
  for (const auto& track : tracks) {
    if (!writer->WriteCompiledNumericTrack(
            defs, track.track, track.attributeName.c_str(), track.outputIdentity, track.serializer,
            track.parser, track.context.get(),
            track.transformType.empty() ? nullptr : track.transformType.c_str(),
            track.additiveReplace)) {
      budget->reject("Native effect compiled attribute emission failed.");
      return false;
    }
  }
  if (defs.failed()) {
    budget->reject("Native effect XML exceeds its output quota.");
    return false;
  }
  return true;
}

}  // namespace pagx
