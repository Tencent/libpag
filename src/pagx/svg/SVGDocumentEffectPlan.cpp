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

#include "pagx/svg/SVGDocumentEffectPlan.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <unordered_set>
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/ColorMatrixFilter.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Element.h"
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGBlendMode.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/svg/SVGNoiseUtils.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/StringParser.h"
#include "pagx/xml/XMLBuilder.h"

namespace pagx {

namespace {

struct EffectPlanState {
  SVGDocumentEffectContext context = {};
  std::shared_ptr<SVGExportBudget> budget = nullptr;
  SVGDocumentEffectPlan plan = {};
  const SVGAnimationWriter* animation = nullptr;
  const Layer* layer = nullptr;
  bool approximate = false;
  bool generated = false;
  bool failed = false;
};

enum class StyleBranchStatus { NoOp, Valid, Failed };

bool FiniteFloat(float value) {
  return std::isfinite(value);
}

bool FiniteDouble(double value) {
  return std::isfinite(value);
}

bool FiniteColor(const Color& color) {
  return FiniteFloat(color.red) && FiniteFloat(color.green) && FiniteFloat(color.blue) &&
         FiniteFloat(color.alpha);
}

bool FiniteRect(const Rect& rect) {
  return FiniteFloat(rect.x) && FiniteFloat(rect.y) && FiniteFloat(rect.width) &&
         FiniteFloat(rect.height);
}

void JoinRect(Rect* target, const Rect& rect) {
  if (target == nullptr || !FiniteRect(rect) || rect.width <= 0 || rect.height <= 0) {
    return;
  }
  if (target->width <= 0 || target->height <= 0) {
    *target = rect;
    return;
  }
  const float left = std::min(target->x, rect.x);
  const float top = std::min(target->y, rect.y);
  const float right = std::max(target->x + target->width, rect.x + rect.width);
  const float bottom = std::max(target->y + target->height, rect.y + rect.height);
  *target = Rect::MakeLTRB(left, top, right, bottom);
}

void OutsetRect(Rect* rect, float dx, float dy) {
  rect->x -= dx;
  rect->y -= dy;
  rect->width += 2.0f * dx;
  rect->height += 2.0f * dy;
}

void MapRect(const Rect& rect, const Matrix& matrix, Rect* result) {
  const float xs[4] = {rect.x, rect.x + rect.width, rect.x + rect.width, rect.x};
  const float ys[4] = {rect.y, rect.y, rect.y + rect.height, rect.y + rect.height};
  float minX = std::numeric_limits<float>::infinity();
  float minY = std::numeric_limits<float>::infinity();
  float maxX = -std::numeric_limits<float>::infinity();
  float maxY = -std::numeric_limits<float>::infinity();
  for (size_t i = 0; i < 4; ++i) {
    const float x = matrix.a * xs[i] + matrix.c * ys[i] + matrix.tx;
    const float y = matrix.b * xs[i] + matrix.d * ys[i] + matrix.ty;
    minX = std::min(minX, x);
    minY = std::min(minY, y);
    maxX = std::max(maxX, x);
    maxY = std::max(maxY, y);
  }
  *result = Rect::MakeLTRB(minX, minY, maxX, maxY);
}

bool FiniteMatrix(const Matrix& matrix) {
  return FiniteFloat(matrix.a) && FiniteFloat(matrix.b) && FiniteFloat(matrix.c) &&
         FiniteFloat(matrix.d) && FiniteFloat(matrix.tx) && FiniteFloat(matrix.ty);
}

std::string EffectNumber(double value) {
  char buffer[32] = {};
  snprintf(buffer, sizeof(buffer), "%.17g", value);
  return buffer;
}

std::string EffectNumbers(const std::vector<double>& values) {
  std::string result = {};
  for (const auto value : values) {
    if (!result.empty()) {
      result += ' ';
    }
    result += EffectNumber(value);
  }
  return result;
}

std::string ColorToSVGHex(const Color& color) {
  const int red = std::clamp(static_cast<int>(std::round(color.red * 255.0f)), 0, 255);
  const int green = std::clamp(static_cast<int>(std::round(color.green * 255.0f)), 0, 255);
  const int blue = std::clamp(static_cast<int>(std::round(color.blue * 255.0f)), 0, 255);
  char buffer[8] = {};
  snprintf(buffer, sizeof(buffer), "#%02X%02X%02X", red, green, blue);
  return buffer;
}

std::string ColorToDisplayP3(const Color& color) {
  return "color(display-p3 " + EffectNumber(color.red) + " " + EffectNumber(color.green) + " " +
         EffectNumber(color.blue) + ")";
}

bool IsBuiltinInputId(const std::string& id) {
  return id == "SourceGraphic" || id == "SourceAlpha" || id == "BackgroundImage" ||
         id == "BackgroundAlpha" || id == "FillPaint" || id == "StrokePaint";
}

bool LayerHasOwnEffects(const Layer* layer) {
  return layer != nullptr && (!layer->filters.empty() || !layer->styles.empty());
}

bool LayerSubtreeHasEffects(const Layer& layer) {
  for (const auto* child : layer.children) {
    if (child == nullptr) {
      continue;
    }
    if (LayerHasOwnEffects(child) || LayerSubtreeHasEffects(*child)) {
      return true;
    }
  }
  if (layer.composition != nullptr) {
    for (const auto* compositionLayer : layer.composition->layers) {
      if (compositionLayer == nullptr) {
        continue;
      }
      if (LayerHasOwnEffects(compositionLayer) || LayerSubtreeHasEffects(*compositionLayer)) {
        return true;
      }
    }
  }
  return false;
}

bool LayerHasChildEffects(const Layer& layer) {
  return LayerSubtreeHasEffects(layer);
}

bool CollectStrokeExtent(const std::vector<Element*>& elements, float* extent);

bool CollectElementStrokeExtent(const Element* element, float* extent) {
  if (element == nullptr) {
    return true;
  }
  if (element->nodeType() == NodeType::Stroke) {
    const auto* stroke = static_cast<const Stroke*>(element);
    if (!FiniteFloat(stroke->width) || stroke->width < 0.0f) {
      return false;
    }
    const float limit = FiniteFloat(stroke->miterLimit) ? std::max(1.0f, stroke->miterLimit) : 1.0f;
    *extent = std::max(*extent, stroke->width * limit * 0.5f);
    return true;
  }
  if (element->nodeType() == NodeType::Group || element->nodeType() == NodeType::TextBox) {
    const auto* group = static_cast<const Group*>(element);
    return CollectStrokeExtent(group->elements, extent);
  }
  return true;
}

bool CollectStrokeExtent(const std::vector<Element*>& elements, float* extent) {
  for (const auto* element : elements) {
    if (!CollectElementStrokeExtent(element, extent)) {
      return false;
    }
  }
  return true;
}

bool CollectElementBounds(const std::vector<Element*>& elements, Rect* bounds, bool* complete) {
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    const auto type = element->nodeType();
    if (type == NodeType::Rectangle || type == NodeType::Ellipse || type == NodeType::Path ||
        type == NodeType::Polystar || type == NodeType::Text || type == NodeType::Group ||
        type == NodeType::TextBox) {
      auto* node = LayoutNode::AsLayoutNode(element);
      if (node == nullptr) {
        *complete = false;
        continue;
      }
      const Rect elementBounds = node->layoutBounds();
      if (FiniteRect(elementBounds) && elementBounds.width > 0 && elementBounds.height > 0) {
        JoinRect(bounds, elementBounds);
      }
      continue;
    }
    if (type == NodeType::Repeater || type == NodeType::MergePath) {
      *complete = false;
      continue;
    }
    if (type == NodeType::Fill || type == NodeType::Stroke || type == NodeType::SolidColor ||
        type == NodeType::LinearGradient || type == NodeType::RadialGradient ||
        type == NodeType::ConicGradient || type == NodeType::DiamondGradient ||
        type == NodeType::ImagePattern || type == NodeType::TrimPath ||
        type == NodeType::RoundCorner || type == NodeType::TextModifier ||
        type == NodeType::TextPath || type == NodeType::ColorStop || type == NodeType::Image) {
      continue;
    }
    *complete = false;
  }
  return bounds != nullptr;
}

void AddDiagnostic(EffectPlanState* state, const Node* source, const char* reasonCode,
                   SVGDiagnosticAction action, const std::string& message) {
  if (state == nullptr || reasonCode == nullptr) {
    return;
  }
  SVGDocumentEffectDiagnostic diagnostic = {};
  diagnostic.reasonCode = reasonCode;
  diagnostic.message = message;
  diagnostic.action = action;
  diagnostic.source = source;
  state->plan.diagnostics.push_back(std::move(diagnostic));
}

bool HasDiagnostic(const EffectPlanState& state, const Node* source, const char* reasonCode) {
  if (reasonCode == nullptr) {
    return false;
  }
  for (const auto& diagnostic : state.plan.diagnostics) {
    if (diagnostic.source == source && diagnostic.reasonCode == reasonCode) {
      return true;
    }
  }
  return false;
}

SVGDiagnosticAction FallbackAction(const SVGDocumentEffectContext& context) {
  return context.policy == SVGStaticExportPolicy::BestEffort ? SVGDiagnosticAction::Approximated
                                                             : SVGDiagnosticAction::Rejected;
}

void SetFallbackWithAction(EffectPlanState* state, SVGDocumentEffectCapability capability,
                           const std::string& reason, const char* reasonCode, const Node* source,
                           SVGDiagnosticAction action) {
  if (state == nullptr) {
    return;
  }
  if (state->failed) {
    return;
  }
  state->failed = true;
  state->plan.capability = capability;
  state->plan.reason = reason;
  state->plan.primitives.clear();
  state->plan.outputId.clear();
  state->plan.noOp = false;
  if (!HasDiagnostic(*state, source, reasonCode)) {
    AddDiagnostic(state, source, reasonCode, action, reason);
  }
}

void SetFallback(EffectPlanState* state, SVGDocumentEffectCapability capability,
                 const std::string& reason, const char* reasonCode, const Node* source) {
  SetFallbackWithAction(state, capability, reason, reasonCode, source,
                        FallbackAction(state->context));
}

bool FailEffect(EffectPlanState* state, const std::string& reason, const char* reasonCode,
                const Node* source) {
  SetFallback(state, SVGDocumentEffectCapability::Baked, reason, reasonCode, source);
  return false;
}

bool AddPrimitive(EffectPlanState* state, const char* tag, const Rect& bounds,
                  std::vector<std::pair<std::string, std::string>> attributes,
                  std::vector<SVGDocumentEffectChildElement> children,
                  std::vector<SVGDocumentEffectAnimationBinding> animations,
                  std::string* outputId) {
  if (state == nullptr || tag == nullptr || tag[0] == '\0' || !FiniteRect(bounds)) {
    return false;
  }
  SVGDocumentEffectPrimitive primitive = {};
  primitive.tag = tag;
  primitive.id = state->plan.filterId + "-p" + std::to_string(state->plan.primitives.size());
  primitive.bounds = bounds;
  primitive.attributes = std::move(attributes);
  primitive.attributes.emplace_back("result", primitive.id);
  primitive.children = std::move(children);
  primitive.animations = std::move(animations);
  if (outputId != nullptr) {
    *outputId = primitive.id;
  }
  state->plan.primitives.push_back(std::move(primitive));
  state->plan.outputId = state->plan.primitives.back().id;
  return true;
}

bool AddInputImage(EffectPlanState* state, const std::string& id, const Rect& bounds,
                   std::string* outputId) {
  if (id.empty()) {
    return false;
  }
  std::vector<std::pair<std::string, std::string>> attributes = {{"href", "#" + id},
                                                                 {"preserveAspectRatio", "none"}};
  return AddPrimitive(state, "feImage", bounds, std::move(attributes), {}, {}, outputId);
}

bool AddAlphaPrimitive(EffectPlanState* state, const std::string& input, const Rect& bounds,
                       std::string* outputId) {
  std::vector<std::pair<std::string, std::string>> attributes = {
      {"in", input},
      {"type", "matrix"},
      {"values", "0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0"}};
  return AddPrimitive(state, "feColorMatrix", bounds, std::move(attributes), {}, {}, outputId);
}

bool AddCompositePrimitive(EffectPlanState* state, const std::string& first,
                           const std::string& second, const char* operation, const Rect& bounds,
                           std::string* outputId) {
  std::vector<std::pair<std::string, std::string>> attributes = {{"in", first},
                                                                 {"in2", second},
                                                                 {"operator", operation}};
  return AddPrimitive(state, "feComposite", bounds, std::move(attributes), {}, {}, outputId);
}

bool AddArithmeticComposite(EffectPlanState* state, const std::string& first,
                            const std::string& second, const char* k1, const char* k2,
                            const char* k3, const char* k4, const Rect& bounds,
                            std::string* outputId) {
  std::vector<std::pair<std::string, std::string>> attributes = {
      {"in", first}, {"in2", second}, {"operator", "arithmetic"}, {"k1", k1}, {"k2", k2},
      {"k3", k3},    {"k4", k4}};
  return AddPrimitive(state, "feComposite", bounds, std::move(attributes), {}, {}, outputId);
}

bool HasAnimationBinding(const EffectPlanState& state, const Node* node, const char* channel) {
  return state.animation != nullptr && node != nullptr && channel != nullptr &&
         state.animation->FindBinding(node, channel) != nullptr;
}

bool AddFloodPrimitive(EffectPlanState* state, const Color& color, const Node* owner,
                       const std::string& channel, const Rect& bounds, std::string* outputId) {
  if (!FiniteColor(color)) {
    return false;
  }
  std::vector<std::pair<std::string, std::string>> attributes = {
      {"flood-color", ColorToSVGHex(color)}};
  if (color.alpha < 1.0f) {
    attributes.emplace_back("flood-opacity", CssFloatToString(color.alpha));
  }
  std::vector<SVGDocumentEffectAnimationBinding> animations = {};
  const bool animated = state->animation != nullptr && owner != nullptr &&
                        state->animation->HasFloodColorAnimates(owner, channel.c_str());
  if (animated) {
    SVGDocumentEffectAnimationBinding binding = {};
    binding.kind = SVGDocumentEffectAnimation::FloodColor;
    binding.node = owner;
    binding.channel = channel;
    animations.push_back(std::move(binding));
    if (color.colorSpace == ColorSpace::DisplayP3) {
      AddDiagnostic(
          state, owner, "effect-plan-approximated", SVGDiagnosticAction::Approximated,
          "Animated flood color is emitted as an sRGB track; Display P3 is not preserved.");
      state->approximate = true;
    }
  } else if (color.colorSpace == ColorSpace::DisplayP3) {
    std::string style = "flood-color:" + ColorToSVGHex(color) +
                        ";flood-color:" + ColorToDisplayP3(color) +
                        ";flood-opacity:" + CssFloatToString(color.alpha) + ";";
    attributes.emplace_back("style", style);
  }
  return AddPrimitive(state, "feFlood", bounds, std::move(attributes), {}, std::move(animations),
                      outputId);
}

bool ResolveStyleInput(EffectPlanState* state, const SVGDocumentEffectSpec& spec, bool contour,
                       std::string* id, std::string* reason) {
  const auto& inputs = state->context.inputs;
  if (spec.excludesChildEffects && state->layer != nullptr && LayerHasChildEffects(*state->layer)) {
    *id = contour ? inputs.contourWithoutChildEffectsId : inputs.contentWithoutChildEffectsId;
    if (id->empty()) {
      *reason = "Style excludeChildEffects input is not a source-produced viewport image.";
      return false;
    }
  } else {
    *id = contour ? inputs.contourId : inputs.contentId;
  }
  if (id->empty()) {
    *id = contour ? "SourceAlpha" : "SourceGraphic";
    return true;
  }
  if (IsBuiltinInputId(*id)) {
    return true;
  }
  if (!inputs.viewportImages) {
    *reason = "Style input is not a source-produced viewport image.";
    return false;
  }
  return true;
}

bool ResolveStyleImage(EffectPlanState* state, const SVGDocumentEffectSpec& spec, bool contour,
                       const Rect& bounds, std::string* id, std::string* reason) {
  std::string inputId = {};
  if (!ResolveStyleInput(state, spec, contour, &inputId, reason)) {
    return false;
  }
  if (IsBuiltinInputId(inputId)) {
    *id = inputId;
    return true;
  }
  Rect imageBounds = bounds;
  const Rect& excludedBounds = state->context.inputs.contourWithoutChildEffectsBounds;
  if (spec.excludesChildEffects && state->layer != nullptr &&
      LayerHasChildEffects(*state->layer) && FiniteRect(excludedBounds) &&
      excludedBounds.width > 0 && excludedBounds.height > 0) {
    imageBounds = excludedBounds;
  }
  std::string imageId = {};
  if (!AddInputImage(state, inputId, imageBounds, &imageId)) {
    *reason = "Style input image cannot be emitted inside the effect graph.";
    return false;
  }
  *id = imageId;
  return true;
}

bool BuildHalfKernel(float sigma, std::vector<double>* result) {
  if (!std::isfinite(sigma) || sigma < 0.0f || sigma > 10.0f) {
    return false;
  }
  const auto radius = static_cast<size_t>(std::ceil(2.0f * sigma));
  std::vector<float> weights(radius + 1);
  const float denominator = std::max(2.0f * sigma * sigma, std::numeric_limits<float>::min());
  float sum = 0.0f;
  for (size_t index = 0; index <= radius; ++index) {
    weights[index] = std::exp(-static_cast<float>(index * index) / denominator);
    sum += index == 0 ? weights[index] : 2.0f * weights[index];
  }
  result->clear();
  for (const auto weight : weights) {
    result->push_back(weight / sum);
  }
  return true;
}

bool AddConvolutionPass(EffectPlanState* state, const std::string& input, const Rect& bounds,
                        float sigma, float maxSigma, bool horizontal, std::string* outputId) {
  const float scale = state->context.scale;
  const auto maximum = static_cast<size_t>(std::ceil(2.0 * static_cast<double>(maxSigma) * scale));
  if (maximum > 20) {
    return false;
  }
  const size_t order = maximum * 2 + 1;
  if (order > state->context.target.maxKernelOrder) {
    return false;
  }
  std::vector<double> half = {};
  if (!BuildHalfKernel(sigma * scale, &half)) {
    return false;
  }
  std::vector<double> kernel(order, 0);
  for (size_t index = 0; index < order; ++index) {
    const size_t offset = index > maximum ? index - maximum : maximum - index;
    if (offset < half.size()) {
      kernel[index] = half[offset];
    }
  }
  const std::string unit = EffectNumber(1.0 / scale) + " " + EffectNumber(1.0 / scale);
  std::vector<std::pair<std::string, std::string>> attributes = {
      {"in", input},
      {"order", horizontal ? std::to_string(order) + " 1" : "1 " + std::to_string(order)},
      {"kernelMatrix", EffectNumbers(kernel)},
      {"divisor", "1"},
      {"bias", "0"},
      {"targetX", horizontal ? std::to_string(maximum) : "0"},
      {"targetY", horizontal ? "0" : std::to_string(maximum)},
      {"edgeMode", "none"},
      {"preserveAlpha", "false"},
      {"kernelUnitLength", unit}};
  return AddPrimitive(state, "feConvolveMatrix", bounds, std::move(attributes), {}, {}, outputId);
}

// Same key times, clock and effective easing keep one coupled stdDeviation track even when the
// two key values differ; only genuinely different tracks prove that separate axis blur is needed.
bool BlurChannelKeyframesEqual(const Channel* left, const Channel* right) {
  if (left == right) {
    return true;
  }
  if (left == nullptr || right == nullptr || left->valueType() != ChannelValueType::Float ||
      right->valueType() != ChannelValueType::Float) {
    return false;
  }
  const auto* first = static_cast<const TypedChannel<float>*>(left);
  const auto* second = static_cast<const TypedChannel<float>*>(right);
  if (first->keyframes.size() != second->keyframes.size()) {
    return false;
  }
  for (size_t index = 0; index < first->keyframes.size(); index++) {
    const auto& a = first->keyframes[index];
    const auto& b = second->keyframes[index];
    if (static_cast<double>(a.time) != static_cast<double>(b.time) ||
        a.interpolation != b.interpolation || a.bezierOut.x != b.bezierOut.x ||
        a.bezierOut.y != b.bezierOut.y || a.bezierIn.x != b.bezierIn.x ||
        a.bezierIn.y != b.bezierIn.y) {
      return false;
    }
  }
  return true;
}

bool BlurAxesShareTrack(const SVGAnimationWriter* writer, const Node* node) {
  if (writer == nullptr || node == nullptr) {
    return false;
  }
  const auto* xBinding = writer->FindBinding(node, "blurX");
  const auto* yBinding = writer->FindBinding(node, "blurY");
  if (xBinding == nullptr && yBinding == nullptr) {
    return true;
  }
  if (xBinding == nullptr || yBinding == nullptr || xBinding->playing != yBinding->playing ||
      xBinding->offsetUs != yBinding->offsetUs) {
    return false;
  }
  if (xBinding->timeline != yBinding->timeline) {
    return false;
  }
  const auto* xAnimation = xBinding->animation;
  const auto* yAnimation = yBinding->animation;
  if (xAnimation == nullptr || yAnimation == nullptr) {
    return false;
  }
  if (xAnimation != yAnimation &&
      (xAnimation->duration != yAnimation->duration ||
       xAnimation->frameRate != yAnimation->frameRate || xAnimation->loop != yAnimation->loop)) {
    return false;
  }
  return BlurChannelKeyframesEqual(xBinding->channel, yBinding->channel);
}

void AddGaussianBlurDiagnostics(EffectPlanState* state, const Node* node, TileMode tileMode) {
  if (!HasDiagnostic(*state, node, "effect-plan-approximated")) {
    AddDiagnostic(state, node, "effect-plan-approximated", SVGDiagnosticAction::Approximated,
                  "Gaussian blur uses the SVG Gaussian primitive without a document-level kernel "
                  "certificate.");
  }
  state->approximate = true;
  if (tileMode != TileMode::Decal && !HasDiagnostic(*state, node, "effect-plan-tile-mode")) {
    AddDiagnostic(state, node, "effect-plan-tile-mode", SVGDiagnosticAction::Approximated,
                  "Blur tile mode is not Decal; SVG edgeMode=none approximates the edge rule.");
  }
}

// Independent axes are emitted as two one-dimensional Gaussian primitives only when the SVG
// consumer proves decal sRGB premultiplied separability and the two source tracks really differ.
bool CanSplitBlurAxes(const EffectPlanState& state, const Node* node, TileMode tileMode,
                      float highX, float highY) {
  const auto* writer = state.animation;
  if (writer == nullptr || node == nullptr || highX <= 0.0f || highY <= 0.0f ||
      tileMode != TileMode::Decal) {
    return false;
  }
  if (writer->FindBinding(node, "blurX") == nullptr ||
      writer->FindBinding(node, "blurY") == nullptr ||
      !writer->HasFilterBlurAxisAnimates(node, false) ||
      !writer->HasFilterBlurAxisAnimates(node, true)) {
    return false;
  }
  const auto& target = state.context.target;
  if (!target.srgb || !target.premultipliedConvolution || !target.primitiveRegions) {
    return false;
  }
  return !BlurAxesShareTrack(writer, node);
}

bool AddBlurGraph(EffectPlanState* state, const Node* node, const std::string& input,
                  const Rect& inputBounds, float blurX, float blurY, TileMode tileMode,
                  std::string* outputId, Rect* outputBounds) {
  if (!FiniteFloat(blurX) || !FiniteFloat(blurY) || blurX < 0.0f || blurY < 0.0f) {
    return false;
  }
  float highX = blurX;
  float highY = blurY;
  const bool animated = state->animation != nullptr && node != nullptr &&
                        state->animation->HasFilterBlurAnimates(node);
  if (animated) {
    highX = std::max(highX, state->animation->MaxChannelValue(node, "blurX", blurX));
    highY = std::max(highY, state->animation->MaxChannelValue(node, "blurY", blurY));
  }
  if (!FiniteFloat(highX) || !FiniteFloat(highY) || highX < 0.0f || highY < 0.0f) {
    return false;
  }
  if (highX == 0.0f && highY == 0.0f) {
    if (outputId != nullptr) {
      *outputId = input;
    }
    if (outputBounds != nullptr) {
      *outputBounds = inputBounds;
    }
    return true;
  }
  const float scale = state->context.scale;
  const float haloX = std::ceil(3.0f * highX * scale) / scale;
  const float haloY = std::ceil(3.0f * highY * scale) / scale;
  Rect bounds = inputBounds;
  OutsetRect(&bounds, haloX, haloY);
  if (outputBounds != nullptr) {
    *outputBounds = bounds;
  }
  const bool canKernel =
      !animated && state->context.inputs.sourcePixelGrid && state->context.inputs.noDownsampling &&
      state->context.target.premultipliedConvolution && tileMode == TileMode::Decal &&
      (scale == 1.0f || state->context.target.kernelUnitLength) && highX * scale <= 10.0f &&
      highY * scale <= 10.0f;
  const double generatedResidual =
      state->context.target.arithmeticResidual * 84 + state->context.target.samplingResidual;
  if (canKernel) {
    const size_t maxOrderX = static_cast<size_t>(std::ceil(2.0f * highX * scale)) * 2 + 1;
    const size_t maxOrderY = static_cast<size_t>(std::ceil(2.0f * highY * scale)) * 2 + 1;
    if (maxOrderX <= state->context.target.maxKernelOrder &&
        maxOrderY <= state->context.target.maxKernelOrder &&
        state->plan.maxChannelResidual + generatedResidual <= state->context.maxChannelResidual) {
      std::string current = input;
      bool built = true;
      if (highX > 0.0f) {
        built = AddConvolutionPass(state, current, bounds, blurX, highX, true, &current);
      }
      if (built && highY > 0.0f) {
        built = AddConvolutionPass(state, current, bounds, blurY, highY, false, &current);
      }
      if (built) {
        state->plan.maxChannelResidual += generatedResidual;
        state->generated = true;
        if (outputId != nullptr) {
          *outputId = current;
        }
        return true;
      }
    }
  }
  if (CanSplitBlurAxes(*state, node, tileMode, highX, highY)) {
    std::string xResult = {};
    std::vector<std::pair<std::string, std::string>> xAttributes = {
        {"in", input},
        {"stdDeviation", EffectNumber(blurX) + " 0"},
        {"edgeMode", "none"}};
    std::vector<SVGDocumentEffectAnimationBinding> xAnimations = {};
    SVGDocumentEffectAnimationBinding xBinding = {};
    xBinding.kind = SVGDocumentEffectAnimation::GaussianBlurX;
    xBinding.node = node;
    xAnimations.push_back(std::move(xBinding));
    if (!AddPrimitive(state, "feGaussianBlur", bounds, std::move(xAttributes), {},
                      std::move(xAnimations), &xResult)) {
      return false;
    }
    std::string yResult = {};
    std::vector<std::pair<std::string, std::string>> yAttributes = {
        {"in", xResult},
        {"stdDeviation", "0 " + EffectNumber(blurY)},
        {"edgeMode", "none"}};
    std::vector<SVGDocumentEffectAnimationBinding> yAnimations = {};
    SVGDocumentEffectAnimationBinding yBinding = {};
    yBinding.kind = SVGDocumentEffectAnimation::GaussianBlurY;
    yBinding.node = node;
    yAnimations.push_back(std::move(yBinding));
    if (!AddPrimitive(state, "feGaussianBlur", bounds, std::move(yAttributes), {},
                      std::move(yAnimations), &yResult)) {
      return false;
    }
    AddGaussianBlurDiagnostics(state, node, tileMode);
    if (outputId != nullptr) {
      *outputId = yResult;
    }
    return true;
  }
  std::vector<std::pair<std::string, std::string>> attributes = {
      {"in", input},
      {"stdDeviation", EffectNumber(blurX) + " " + EffectNumber(blurY)},
      {"edgeMode", "none"}};
  std::vector<SVGDocumentEffectAnimationBinding> animations = {};
  if (animated) {
    SVGDocumentEffectAnimationBinding binding = {};
    binding.kind = SVGDocumentEffectAnimation::GaussianBlur;
    binding.node = node;
    animations.push_back(std::move(binding));
  }
  std::string result = {};
  if (!AddPrimitive(state, "feGaussianBlur", bounds, std::move(attributes), {},
                    std::move(animations), &result)) {
    return false;
  }
  AddGaussianBlurDiagnostics(state, node, tileMode);
  if (outputId != nullptr) {
    *outputId = result;
  }
  return true;
}

bool OffsetsEquivalent(const EffectPlanState& state, const Node* node, float x, float y) {
  if (!FiniteFloat(x) || !FiniteFloat(y)) {
    return false;
  }
  const auto& target = state.context.target;
  if (target.fractionalPixelOffsets) {
    return true;
  }
  const float scale = state.context.scale;
  if (std::round(x * scale) != x * scale || std::round(y * scale) != y * scale) {
    return false;
  }
  if (!target.integerPixelOffsets || state.animation == nullptr || node == nullptr) {
    return true;
  }
  const char* names[] = {"offsetX", "offsetY"};
  for (const auto* name : names) {
    const auto* binding = state.animation->FindBinding(node, name);
    if (binding == nullptr || !binding->playing || binding->channel == nullptr) {
      continue;
    }
    if (binding->channel->valueType() != ChannelValueType::Float) {
      return false;
    }
    const auto* typed = static_cast<const TypedChannel<float>*>(binding->channel);
    for (const auto& key : typed->keyframes) {
      const double offset = static_cast<double>(key.value) * scale;
      if (!std::isfinite(offset) || std::round(offset) != offset ||
          (key.interpolation != KeyframeInterpolationType::None &&
           key.interpolation != KeyframeInterpolationType::Hold)) {
        return false;
      }
    }
  }
  return true;
}

bool AddOffsetPrimitive(EffectPlanState* state, const Node* node, const std::string& input,
                        float offsetX, float offsetY, const Rect& bounds, std::string* outputId) {
  if (!OffsetsEquivalent(*state, node, offsetX, offsetY)) {
    return false;
  }
  std::vector<std::pair<std::string, std::string>> attributes = {{"in", input},
                                                                 {"dx", EffectNumber(offsetX)},
                                                                 {"dy", EffectNumber(offsetY)}};
  std::vector<SVGDocumentEffectAnimationBinding> animations = {};
  if (state->animation != nullptr && node != nullptr &&
      state->animation->HasFilterOffsetAnimates(node)) {
    SVGDocumentEffectAnimationBinding binding = {};
    binding.kind = SVGDocumentEffectAnimation::Offset;
    binding.node = node;
    animations.push_back(std::move(binding));
  }
  return AddPrimitive(state, "feOffset", bounds, std::move(attributes), {}, std::move(animations),
                      outputId);
}

bool AddPresenceGate(EffectPlanState* state, const Node* node, bool value, const char* name,
                     bool invert, const std::string& input, const Rect& bounds,
                     std::string* outputId) {
  if (HasAnimationBinding(*state, node, name)) {
    return FailEffect(state, std::string("Animated ") + name + " requires a boolean gate track.",
                      "effect-plan-unsupported", node);
  }
  const bool coefficient = invert ? !value : value;
  return AddArithmeticComposite(state, input, input, "0", coefficient ? "1" : "0", "0", "0", bounds,
                                outputId);
}

bool ComputeShadowBounds(const EffectPlanState& state, const SVGDocumentEffectSpec& spec,
                         const Rect& input, Rect* output) {
  const auto& shadow = spec.shadow;
  if (!FiniteFloat(shadow.offsetX) || !FiniteFloat(shadow.offsetY) || !FiniteFloat(shadow.blurX) ||
      !FiniteFloat(shadow.blurY) || !FiniteFloat(shadow.spread)) {
    return false;
  }
  const Node* node = spec.source;
  float blurX = shadow.blurX;
  float blurY = shadow.blurY;
  float offsetX = std::fabs(shadow.offsetX);
  float offsetY = std::fabs(shadow.offsetY);
  if (state.animation != nullptr && node != nullptr) {
    blurX = std::max(blurX, state.animation->MaxChannelValue(node, "blurX", shadow.blurX));
    blurY = std::max(blurY, state.animation->MaxChannelValue(node, "blurY", shadow.blurY));
    offsetX =
        std::max(offsetX, state.animation->MaxChannelMagnitude(node, "offsetX", shadow.offsetX));
    offsetY =
        std::max(offsetY, state.animation->MaxChannelMagnitude(node, "offsetY", shadow.offsetY));
  }
  if (blurX < 0.0f || blurY < 0.0f) {
    return false;
  }
  float spread = std::fabs(shadow.spread);
  if (spec.style && state.animation != nullptr && node != nullptr) {
    spread = std::max(spread, state.animation->MaxChannelMagnitude(node, "spread", shadow.spread));
  }
  const float scale = state.context.scale;
  const float haloX = std::ceil(3.0f * blurX * scale) / scale + spread;
  const float haloY = std::ceil(3.0f * blurY * scale) / scale + spread;
  *output = Rect::MakeLTRB(input.x - haloX - offsetX, input.y - haloY - offsetY,
                           input.x + input.width + haloX + offsetX,
                           input.y + input.height + haloY + offsetY);
  return FiniteRect(*output);
}

bool AddShadowGraph(EffectPlanState* state, const SVGDocumentEffectSpec& spec,
                    const std::string& input, const std::string& shadowInput,
                    const Rect& shadowInputBounds, const Rect& baseBounds, bool inner, bool style,
                    bool spreadHandledByInput, bool spreadAnimated, int spreadDirection,
                    Rect* outputBounds, std::string* outputId) {
  const Node* node = spec.source;
  Rect shadowBounds = {};
  if (!ComputeShadowBounds(*state, spec, shadowInputBounds, &shadowBounds)) {
    return FailEffect(state, "Shadow bounds are not finite.", "effect-plan-unsupported", node);
  }
  Rect region = baseBounds;
  JoinRect(&region, shadowBounds);
  std::string alpha = {};
  if (!AddAlphaPrimitive(state, shadowInput, region, &alpha)) {
    return FailEffect(state, "Shadow alpha extraction cannot be emitted.",
                      "effect-plan-unsupported", node);
  }
  if (style && !spreadHandledByInput && (spec.shadow.spread != 0.0f || spreadAnimated)) {
    const int direction =
        spreadDirection != 0 ? spreadDirection : (spec.shadow.spread >= 0.0f ? 1 : -1);
    std::vector<std::pair<std::string, std::string>> attributes = {
        {"in", alpha},
        {"operator", direction > 0 ? "dilate" : "erode"},
        {"radius", EffectNumber(std::fabs(spec.shadow.spread))}};
    std::vector<SVGDocumentEffectAnimationBinding> animations = {};
    if (spreadAnimated && state->animation != nullptr &&
        state->animation->HasSpreadAnimates(node)) {
      SVGDocumentEffectAnimationBinding binding = {};
      binding.kind = SVGDocumentEffectAnimation::MorphologyRadius;
      binding.node = node;
      animations.push_back(std::move(binding));
    }
    std::string morphology = {};
    if (!AddPrimitive(state, "feMorphology", region, std::move(attributes), {},
                      std::move(animations), &morphology)) {
      return FailEffect(state, "Shadow spread morphology cannot be emitted.",
                        "effect-plan-unsupported", node);
    }
    alpha = morphology;
    if (!HasDiagnostic(*state, node, "effect-plan-approximated")) {
      const bool innerStyle = spec.kind == SVGDocumentEffectKind::InnerShadowStyle;
      const std::string styleType = innerStyle ? "InnerShadowStyle" : "DropShadowStyle";
      const std::string styleId = node != nullptr ? node->id : std::string();
      AddDiagnostic(
          state, node, "effect-plan-approximated", SVGDiagnosticAction::Approximated,
          styleType + " spread on '" + styleId + "' is approximated with SVG feMorphology.");
    }
    state->approximate = true;
  }
  std::string blurred = {};
  Rect blurredBounds = {};
  if (!AddBlurGraph(state, node, alpha, region, spec.shadow.blurX, spec.shadow.blurY,
                    TileMode::Decal, &blurred, &blurredBounds)) {
    return FailEffect(state, "Shadow blur cannot be represented with finite parameters.",
                      "effect-plan-unsupported", node);
  }
  JoinRect(&region, blurredBounds);
  std::string offset = {};
  if (!AddOffsetPrimitive(state, node, blurred, spec.shadow.offsetX, spec.shadow.offsetY, region,
                          &offset)) {
    return FailEffect(state, "Shadow offsets are not equivalent under the declared SVG consumer.",
                      "effect-plan-unsupported", node);
  }
  std::string flood = {};
  if (!AddFloodPrimitive(state, spec.shadow.color, node, "color", region, &flood)) {
    return FailEffect(state, "Shadow color is not finite.", "effect-plan-unsupported", node);
  }
  std::string colored = {};
  if (!AddCompositePrimitive(state, flood, offset, inner ? "out" : "in", region, &colored)) {
    return FailEffect(state, "Shadow color mask cannot be emitted.", "effect-plan-unsupported",
                      node);
  }
  std::string result = {};
  Rect resultBounds = region;
  if (inner) {
    std::string inside = {};
    if (!AddCompositePrimitive(state, colored, input, "in", baseBounds, &inside)) {
      return FailEffect(state, "Inner shadow clip cannot be emitted.", "effect-plan-unsupported",
                        node);
    }
    if (!style) {
      std::string outside = {};
      if (!AddCompositePrimitive(state, input, colored, "out", baseBounds, &outside)) {
        return FailEffect(state, "Inner shadow outer mask cannot be emitted.",
                          "effect-plan-unsupported", node);
      }
      std::string gated = {};
      if (!AddPresenceGate(state, node, spec.shadow.shadowOnly, "shadowOnly", true, outside,
                           baseBounds, &gated)) {
        return false;
      }
      if (!AddArithmeticComposite(state, inside, gated, "0", "1", "1", "0", baseBounds, &result)) {
        return FailEffect(state, "Inner shadow merge cannot be emitted.", "effect-plan-unsupported",
                          node);
      }
    } else {
      result = inside;
    }
    resultBounds = region;
  } else if (!style) {
    std::string gatedSource = {};
    if (!AddPresenceGate(state, node, spec.shadow.shadowOnly, "shadowOnly", true, input, region,
                         &gatedSource)) {
      return false;
    }
    if (!AddCompositePrimitive(state, gatedSource, colored, "over", region, &result)) {
      return FailEffect(state, "Drop shadow merge cannot be emitted.", "effect-plan-unsupported",
                        node);
    }
    const bool shadowOnlyStatic =
        spec.shadow.shadowOnly && !HasAnimationBinding(*state, node, "shadowOnly");
    resultBounds = shadowOnlyStatic ? shadowBounds : region;
  } else {
    result = colored;
    if (spec.kind == SVGDocumentEffectKind::DropShadowStyle &&
        HasAnimationBinding(*state, node, "showBehindLayer")) {
      return FailEffect(state, "Animated showBehindLayer requires a boolean gate track.",
                        "effect-plan-unsupported", node);
    }
    if (!spec.shadow.showBehindLayer) {
      std::string contourId = {};
      std::string reason = {};
      if (!ResolveStyleImage(state, spec, true, region, &contourId, &reason)) {
        return FailEffect(
            state, reason,
            spec.excludesChildEffects ? "style-exclude-child-effects" : "effect-plan-unsupported",
            node);
      }
      std::string knocked = {};
      if (!AddCompositePrimitive(state, result, contourId, "out", region, &knocked)) {
        return FailEffect(state, "Drop shadow contour knockout cannot be emitted.",
                          "effect-plan-unsupported", node);
      }
      result = knocked;
    }
    resultBounds = shadowBounds;
  }
  state->plan.maxChannelResidual +=
      state->context.target.arithmeticResidual * 8 + state->context.target.samplingResidual;
  if (state->plan.maxChannelResidual > state->context.maxChannelResidual) {
    return FailEffect(state, "Shadow channel residual exceeds the declared SVG consumer tolerance.",
                      "effect-plan-unsupported", node);
  }
  if (outputBounds != nullptr) {
    *outputBounds = resultBounds;
  }
  if (outputId != nullptr) {
    *outputId = result;
  }
  return true;
}

std::string NoiseBandTable(float density, bool dark) {
  const NoiseBand band = dark ? MakeDarkNoiseBand(density) : MakeBrightNoiseBand(density);
  std::string table = {};
  table.reserve(300);
  for (int i = 0; i < 100; ++i) {
    if (i > 0) {
      table += ' ';
    }
    table += (i >= band.lower && i <= band.upper) ? '1' : '0';
  }
  return table;
}

bool AddTurbulencePrimitive(EffectPlanState* state, const Node* node, float size, float seed,
                            const Rect& bounds, std::string* outputId) {
  if (!FiniteFloat(size) || !FiniteFloat(seed) || size <= 0.0f) {
    return false;
  }
  const float frequency = 1.0f / size;
  std::vector<std::pair<std::string, std::string>> attributes = {
      {"type", "fractalNoise"},
      {"baseFrequency", EffectNumber(frequency)},
      {"stitchTiles", "stitch"},
      {"numOctaves", "3"},
      {"seed", EffectNumber(seed)}};
  std::vector<SVGDocumentEffectAnimationBinding> animations = {};
  if (state->animation != nullptr && node != nullptr) {
    if (state->animation->HasNoiseSizeAnimates(node)) {
      SVGDocumentEffectAnimationBinding binding = {};
      binding.kind = SVGDocumentEffectAnimation::TurbulenceSize;
      binding.node = node;
      animations.push_back(std::move(binding));
    }
    if (state->animation->HasNoiseSeedAnimates(node)) {
      SVGDocumentEffectAnimationBinding binding = {};
      binding.kind = SVGDocumentEffectAnimation::TurbulenceSeed;
      binding.node = node;
      animations.push_back(std::move(binding));
    }
  }
  return AddPrimitive(state, "feTurbulence", bounds, std::move(attributes), {},
                      std::move(animations), outputId);
}

bool AddNoiseBand(EffectPlanState* state, const Node* node, float size, float density, float seed,
                  bool dark, const Rect& bounds, std::string* outputId) {
  std::string turbulence = {};
  if (!AddTurbulencePrimitive(state, node, size, seed, bounds, &turbulence)) {
    return false;
  }
  std::vector<std::pair<std::string, std::string>> lumaAttributes = {{"in", turbulence},
                                                                     {"type", "luminanceToAlpha"}};
  std::string luma = {};
  if (!AddPrimitive(state, "feColorMatrix", bounds, std::move(lumaAttributes), {}, {}, &luma)) {
    return false;
  }
  SVGDocumentEffectChildElement function = {};
  function.tag = "feFuncA";
  function.attributes = {{"type", "discrete"}, {"tableValues", NoiseBandTable(density, dark)}};
  std::vector<SVGDocumentEffectChildElement> children = {};
  children.push_back(std::move(function));
  std::vector<std::pair<std::string, std::string>> bandAttributes = {{"in", luma}};
  return AddPrimitive(state, "feComponentTransfer", bounds, std::move(bandAttributes),
                      std::move(children), {}, outputId);
}

bool AddNoiseCore(EffectPlanState* state, const SVGDocumentEffectSpec& spec, const Rect& bounds,
                  std::string* outputId) {
  const Node* node = spec.source;
  const auto& noise = spec.noise;
  if (!FiniteFloat(noise.size) || !FiniteFloat(noise.density) || !FiniteFloat(noise.seed) ||
      !FiniteFloat(noise.opacity) || noise.size <= 0.0f) {
    return false;
  }
  switch (noise.mode) {
    case NoiseMode::Mono: {
      std::string band = {};
      if (!AddNoiseBand(state, node, noise.size, noise.density, noise.seed, true, bounds, &band)) {
        return false;
      }
      std::string flood = {};
      if (!AddFloodPrimitive(state, noise.color, node, "color", bounds, &flood)) {
        return false;
      }
      return AddCompositePrimitive(state, flood, band, "in", bounds, outputId);
    }
    case NoiseMode::Duo: {
      std::string dark = {};
      std::string bright = {};
      if (!AddNoiseBand(state, node, noise.size, noise.density, noise.seed, true, bounds, &dark) ||
          !AddNoiseBand(state, node, noise.size, noise.density, noise.seed, false, bounds,
                        &bright)) {
        return false;
      }
      std::string duoDark = {};
      if (!AddCompositePrimitive(state, dark, bright, "out", bounds, &duoDark)) {
        return false;
      }
      std::string floodDark = {};
      if (!AddFloodPrimitive(state, noise.firstColor, node, "firstColor", bounds, &floodDark)) {
        return false;
      }
      std::string darkColored = {};
      if (!AddCompositePrimitive(state, floodDark, duoDark, "in", bounds, &darkColored)) {
        return false;
      }
      std::string floodBright = {};
      if (!AddFloodPrimitive(state, noise.secondColor, node, "secondColor", bounds, &floodBright)) {
        return false;
      }
      std::string brightColored = {};
      if (!AddCompositePrimitive(state, floodBright, bright, "in", bounds, &brightColored)) {
        return false;
      }
      std::vector<std::pair<std::string, std::string>> blendAttributes = {{"in", darkColored},
                                                                          {"in2", brightColored},
                                                                          {"mode", "screen"}};
      return AddPrimitive(state, "feBlend", bounds, std::move(blendAttributes), {}, {}, outputId);
    }
    case NoiseMode::Multi: {
      std::string turbulence = {};
      if (!AddTurbulencePrimitive(state, node, noise.size, noise.seed, bounds, &turbulence)) {
        return false;
      }
      std::vector<SVGDocumentEffectChildElement> contrastChildren = {};
      static const char* const channels[] = {"R", "G", "B"};
      for (const auto* channel : channels) {
        SVGDocumentEffectChildElement function = {};
        function.tag = std::string("feFunc") + channel;
        function.attributes = {{"type", "linear"}, {"slope", "2"}, {"intercept", "-0.5"}};
        contrastChildren.push_back(std::move(function));
      }
      std::vector<std::pair<std::string, std::string>> contrastAttributes = {{"in", turbulence}};
      std::string contrast = {};
      if (!AddPrimitive(state, "feComponentTransfer", bounds, std::move(contrastAttributes),
                        std::move(contrastChildren), {}, &contrast)) {
        return false;
      }
      std::vector<std::pair<std::string, std::string>> lumaAttributes = {
          {"in", turbulence},
          {"type", "luminanceToAlpha"}};
      std::string luma = {};
      if (!AddPrimitive(state, "feColorMatrix", bounds, std::move(lumaAttributes), {}, {}, &luma)) {
        return false;
      }
      SVGDocumentEffectChildElement bandFunction = {};
      bandFunction.tag = "feFuncA";
      bandFunction.attributes = {{"type", "discrete"},
                                 {"tableValues", NoiseBandTable(noise.density, true)}};
      std::vector<SVGDocumentEffectChildElement> bandChildren = {};
      bandChildren.push_back(std::move(bandFunction));
      std::vector<std::pair<std::string, std::string>> bandAttributes = {{"in", luma}};
      std::string band = {};
      if (!AddPrimitive(state, "feComponentTransfer", bounds, std::move(bandAttributes),
                        std::move(bandChildren), {}, &band)) {
        return false;
      }
      std::string masked = {};
      if (!AddCompositePrimitive(state, contrast, band, "in", bounds, &masked)) {
        return false;
      }
      const float opacity = std::clamp(noise.opacity, 0.0f, 1.0f);
      const std::string values =
          "1 0 0 0 0 0 1 0 0 0 0 0 1 0 0 0 0 0 " + EffectNumber(opacity) + " 0";
      std::vector<std::pair<std::string, std::string>> opacityAttributes = {{"in", masked},
                                                                            {"type", "matrix"},
                                                                            {"values", values}};
      return AddPrimitive(state, "feColorMatrix", bounds, std::move(opacityAttributes), {}, {},
                          outputId);
    }
  }
  return false;
}

bool AddNoiseFilterGraph(EffectPlanState* state, const SVGDocumentEffectSpec& spec,
                         const std::string& input, const Rect& bounds, std::string* outputId) {
  const Node* node = spec.source;
  const auto& noise = spec.noise;
  if (!FiniteFloat(noise.size) || !FiniteFloat(noise.density) || !FiniteFloat(noise.seed) ||
      !FiniteFloat(noise.opacity)) {
    return false;
  }
  if (noise.size <= 0.0f) {
    AddDiagnostic(state, node, "effect-plan-dropped", SVGDiagnosticAction::Dropped,
                  "NoiseFilter size must be positive; the noise stage is dropped.");
    if (outputId != nullptr) {
      *outputId = input;
    }
    return true;
  }
  std::string core = {};
  if (!AddNoiseCore(state, spec, bounds, &core)) {
    return false;
  }
  std::string clipped = {};
  if (!AddCompositePrimitive(state, core, input, "in", bounds, &clipped)) {
    return false;
  }
  const char* mode = BlendModeToFEBlendString(noise.blendMode);
  std::vector<std::pair<std::string, std::string>> blendAttributes = {{"in", clipped},
                                                                      {"in2", input}};
  if (mode != nullptr) {
    blendAttributes.emplace_back("mode", mode);
  } else {
    AddDiagnostic(state, node, "effect-plan-approximated", SVGDiagnosticAction::Approximated,
                  "NoiseFilter blend mode has no feBlend equivalent; the noise result is "
                  "composited with normal blending.");
  }
  std::string result = {};
  if (!AddPrimitive(state, "feBlend", bounds, std::move(blendAttributes), {}, {}, &result)) {
    return false;
  }
  if (!HasDiagnostic(*state, node, "effect-plan-approximated")) {
    AddDiagnostic(state, node, "effect-plan-approximated", SVGDiagnosticAction::Approximated,
                  "SVG fractal turbulence is not equivalent to the source Perlin noise.");
  }
  state->approximate = true;
  if (outputId != nullptr) {
    *outputId = result;
  }
  return true;
}

bool AddNoiseStyleGraph(EffectPlanState* state, const SVGDocumentEffectSpec& spec,
                        const std::string& input, const Rect& bounds, bool* noOp,
                        std::string* outputId) {
  if (noOp != nullptr) {
    *noOp = false;
  }
  const Node* node = spec.source;
  const auto& noise = spec.noise;
  if (!FiniteFloat(noise.size) || !FiniteFloat(noise.density) || !FiniteFloat(noise.seed) ||
      !FiniteFloat(noise.opacity)) {
    return false;
  }
  if (noise.size <= 0.0f) {
    AddDiagnostic(state, node, "effect-plan-dropped", SVGDiagnosticAction::Dropped,
                  "NoiseStyle size must be positive; the noise style is dropped.");
    if (noOp != nullptr) {
      *noOp = true;
    }
    return true;
  }
  std::string core = {};
  if (!AddNoiseCore(state, spec, bounds, &core)) {
    return false;
  }
  std::string clipped = {};
  if (!AddCompositePrimitive(state, core, input, "in", bounds, &clipped)) {
    return false;
  }
  std::string result = clipped;
  if (noise.blendMode != BlendMode::Normal) {
    const char* mode = BlendModeToFEBlendString(noise.blendMode);
    if (mode != nullptr) {
      std::vector<std::pair<std::string, std::string>> blendAttributes = {{"in", clipped},
                                                                          {"in2", input},
                                                                          {"mode", mode}};
      std::string blended = {};
      if (!AddPrimitive(state, "feBlend", bounds, std::move(blendAttributes), {}, {}, &blended)) {
        return false;
      }
      result = blended;
    } else {
      AddDiagnostic(state, node, "effect-plan-approximated", SVGDiagnosticAction::Approximated,
                    "NoiseStyle blend mode has no feBlend equivalent; the noise result is "
                    "composited with normal blending.");
    }
  }
  if (!HasDiagnostic(*state, node, "effect-plan-approximated")) {
    AddDiagnostic(state, node, "effect-plan-approximated", SVGDiagnosticAction::Approximated,
                  "SVG fractal turbulence is not equivalent to the source Perlin noise.");
  }
  state->approximate = true;
  if (outputId != nullptr) {
    *outputId = result;
  }
  return true;
}

bool AddBlendGraph(EffectPlanState* state, const SVGDocumentEffectSpec& spec,
                   const std::string& input, const Rect& bounds, std::string* outputId) {
  const Node* node = spec.source;
  const char* mode = BlendModeToFEBlendString(spec.blend.blendMode);
  if (mode == nullptr) {
    return FailEffect(state,
                      "BlendFilter mode has no equivalent feBlend operation; Plus is kept B.",
                      "effect-plan-unsupported", node);
  }
  if (!FiniteColor(spec.blend.color)) {
    return FailEffect(state, "BlendFilter color is not finite.", "effect-plan-unsupported", node);
  }
  std::string flood = {};
  if (!AddFloodPrimitive(state, spec.blend.color, node, "color", bounds, &flood)) {
    return FailEffect(state, "BlendFilter flood cannot be emitted.", "effect-plan-unsupported",
                      node);
  }
  std::vector<std::pair<std::string, std::string>> blendAttributes = {{"in", flood},
                                                                      {"in2", input},
                                                                      {"mode", mode}};
  std::string blended = {};
  if (!AddPrimitive(state, "feBlend", bounds, std::move(blendAttributes), {}, {}, &blended)) {
    return FailEffect(state, "BlendFilter blend cannot be emitted.", "effect-plan-unsupported",
                      node);
  }
  std::string alpha = {};
  if (!AddAlphaPrimitive(state, input, bounds, &alpha)) {
    return FailEffect(state, "BlendFilter alpha mask cannot be emitted.", "effect-plan-unsupported",
                      node);
  }
  std::string result = {};
  if (!AddCompositePrimitive(state, blended, alpha, "in", bounds, &result)) {
    return FailEffect(state, "BlendFilter alpha clip cannot be emitted.", "effect-plan-unsupported",
                      node);
  }
  state->plan.maxChannelResidual += state->context.target.arithmeticResidual * 8;
  if (state->plan.maxChannelResidual > state->context.maxChannelResidual) {
    return FailEffect(state,
                      "BlendFilter channel residual exceeds the declared SVG consumer tolerance.",
                      "effect-plan-unsupported", node);
  }
  if (outputId != nullptr) {
    *outputId = result;
  }
  return true;
}

bool AddColorMatrixGraph(EffectPlanState* state, const SVGDocumentEffectSpec& spec,
                         const std::string& input, const Rect& bounds, std::string* outputId) {
  const Node* node = spec.source;
  std::vector<double> values = {};
  for (const auto value : spec.colorMatrix.matrix) {
    if (!FiniteFloat(value)) {
      return FailEffect(state, "ColorMatrixFilter contains a non-finite matrix entry.",
                        "effect-plan-unsupported", node);
    }
    values.push_back(value);
  }
  std::vector<std::pair<std::string, std::string>> attributes = {{"in", input},
                                                                 {"type", "matrix"},
                                                                 {"values", EffectNumbers(values)}};
  std::string result = {};
  if (!AddPrimitive(state, "feColorMatrix", bounds, std::move(attributes), {}, {}, &result)) {
    return FailEffect(state, "ColorMatrixFilter matrix cannot be emitted.",
                      "effect-plan-unsupported", node);
  }
  if (!HasDiagnostic(*state, node, "effect-plan-approximated")) {
    AddDiagnostic(state, node, "effect-plan-approximated", SVGDiagnosticAction::Approximated,
                  "ColorMatrixFilter applies through SVG feColorMatrix without a certified "
                  "transparent-black source condition.");
  }
  state->approximate = true;
  if (outputId != nullptr) {
    *outputId = result;
  }
  return true;
}

bool CollectLayerContentLocalBounds(const Layer& layer, bool includeChildEffects,
                                    const SVGAnimationWriter* animation, float scale,
                                    Rect* bounds, bool* complete, size_t depth);

bool StartEffectPlan(EffectPlanState* state, const std::string& suffix) {
  auto& context = state->context;
  auto& plan = state->plan;
  if (context.filterId.empty()) {
    SetFallbackWithAction(state, SVGDocumentEffectCapability::Unsupported,
                          "Effect plan lacks a deterministic filter id.", "effect-plan-unsupported",
                          nullptr, FallbackAction(context));
    return false;
  }
  plan.filterId = suffix.empty() ? context.filterId : context.filterId + suffix;
  if (context.sourceInputId.empty()) {
    context.sourceInputId = "SourceGraphic";
  }
  plan.inputId = context.sourceInputId;
  if (state->budget == nullptr) {
    SetFallbackWithAction(state, SVGDocumentEffectCapability::Unsupported,
                          "Effect planning requires an active export budget.", "budget-exceeded",
                          nullptr, SVGDiagnosticAction::Rejected);
    return false;
  }
  if (state->budget->failed()) {
    const std::string failure = state->budget->failureReason().empty()
                                    ? std::string("Export budget is exhausted.")
                                    : state->budget->failureReason();
    SetFallbackWithAction(state, SVGDocumentEffectCapability::Unsupported, failure,
                          "budget-exceeded", nullptr, SVGDiagnosticAction::Rejected);
    return false;
  }
  const bool inputsValid =
      FiniteRect(context.fullTimeBounds) && context.fullTimeBounds.width > 0 &&
      context.fullTimeBounds.height > 0 && FiniteFloat(context.scale) && context.scale > 0 &&
      FiniteDouble(context.maxDocumentScale) && context.maxDocumentScale > 0 &&
      FiniteDouble(context.compiledGeometryMaxResidual) &&
      context.compiledGeometryMaxResidual >= 0 && context.compiledGeometryMaxResidual <= 0.25 &&
      FiniteDouble(context.maxChannelResidual) && context.maxChannelResidual >= 0 &&
      context.maxChannelResidual <= 1.0 / 255.0 && FiniteDouble(context.inputs.channelResidual) &&
      context.inputs.channelResidual >= 0 && FiniteDouble(context.inputs.spreadResidual) &&
      context.inputs.spreadResidual >= 0 && FiniteDouble(context.target.arithmeticResidual) &&
      context.target.arithmeticResidual >= 0 && FiniteDouble(context.target.samplingResidual) &&
      context.target.samplingResidual >= 0 && context.target.srgb &&
      context.target.primitiveRegions;
  if (!inputsValid || !context.inputs.fullTimeComplete) {
    SetFallback(state, SVGDocumentEffectCapability::Baked,
                "Effect input lacks complete source bounds, color space or target arithmetic "
                "evidence.",
                "effect-plan-unsupported", nullptr);
    return false;
  }
  if (state->layer != nullptr &&
      (!state->layer->children.empty() || state->layer->composition != nullptr)) {
    Rect subtree = {};
    bool subtreeComplete = false;
    if (!CollectLayerContentLocalBounds(*state->layer, true, state->animation, context.scale,
                                        &subtree, &subtreeComplete, 0) ||
        !subtreeComplete) {
      SetFallback(state, SVGDocumentEffectCapability::Baked,
                  "Effect source subtree bounds are incomplete or non-finite for full-time "
                  "filter coverage.",
                  "effect-plan-unsupported", nullptr);
      return false;
    }
    context.fullTimeBounds = subtree;
  }
  plan.inputBounds = context.fullTimeBounds;
  plan.outputBounds = plan.inputBounds;
  plan.outputId = plan.inputId;
  plan.maxChannelResidual = context.inputs.channelResidual;
  plan.capability = SVGDocumentEffectCapability::Native;
  plan.replacesSource = true;
  plan.above = false;
  plan.noOp = false;
  plan.reason.clear();
  return true;
}

void FinishEffectPlan(EffectPlanState* state) {
  auto& plan = state->plan;
  if (plan.capability == SVGDocumentEffectCapability::Baked ||
      plan.capability == SVGDocumentEffectCapability::Unsupported) {
    return;
  }
  if (plan.primitives.empty()) {
    plan.noOp = true;
    plan.outputId = plan.inputId;
    plan.outputBounds = plan.inputBounds;
    plan.capability = SVGDocumentEffectCapability::Native;
    return;
  }
  plan.noOp = false;
  if (state->approximate) {
    plan.capability = SVGDocumentEffectCapability::Approximated;
  } else if (state->generated) {
    plan.capability = SVGDocumentEffectCapability::Generated;
  } else {
    plan.capability = SVGDocumentEffectCapability::Native;
  }
}

bool BuildFilterChain(EffectPlanState* state, const std::vector<LayerFilter*>& filters,
                      std::string* currentSource) {
  for (auto* filter : filters) {
    if (filter == nullptr) {
      return FailEffect(state, "Layer filter is null.", "effect-plan-unsupported", nullptr);
    }
    SVGDocumentEffectSpec spec = {};
    std::string reason = {};
    if (!CaptureSVGDocumentFilter(filter, &spec, &reason)) {
      return FailEffect(state, reason, "effect-plan-unsupported", filter);
    }
    const Node* node = spec.source;
    const std::string input = *currentSource;
    const Rect bounds = state->plan.outputBounds;
    std::string output = {};
    switch (spec.kind) {
      case SVGDocumentEffectKind::BlurFilter: {
        Rect outBounds = {};
        if (!AddBlurGraph(state, node, input, bounds, spec.blur.blurX, spec.blur.blurY,
                          spec.blur.tileMode, &output, &outBounds)) {
          return FailEffect(state, "Blur parameters or source evidence cannot be represented.",
                            "effect-plan-unsupported", node);
        }
        state->plan.outputBounds = outBounds;
        *currentSource = output;
        break;
      }
      case SVGDocumentEffectKind::DropShadowFilter:
      case SVGDocumentEffectKind::InnerShadowFilter: {
        const bool inner = spec.kind == SVGDocumentEffectKind::InnerShadowFilter;
        Rect outBounds = {};
        if (!AddShadowGraph(state, spec, input, input, bounds, bounds, inner, false, false, false,
                            0, &outBounds, &output)) {
          if (state->plan.capability != SVGDocumentEffectCapability::Baked &&
              state->plan.capability != SVGDocumentEffectCapability::Unsupported) {
            return FailEffect(state, "Shadow filter graph cannot be represented.",
                              "effect-plan-unsupported", node);
          }
          return false;
        }
        state->plan.outputBounds = outBounds;
        *currentSource = output;
        break;
      }
      case SVGDocumentEffectKind::BlendFilter: {
        if (!AddBlendGraph(state, spec, input, bounds, &output)) {
          return false;
        }
        *currentSource = output;
        break;
      }
      case SVGDocumentEffectKind::ColorMatrixFilter: {
        if (!AddColorMatrixGraph(state, spec, input, bounds, &output)) {
          return false;
        }
        *currentSource = output;
        break;
      }
      case SVGDocumentEffectKind::NoiseFilter: {
        if (!AddNoiseFilterGraph(state, spec, input, bounds, &output)) {
          return FailEffect(state, "NoiseFilter graph cannot be represented.",
                            "effect-plan-unsupported", node);
        }
        *currentSource = output;
        break;
      }
      default:
        return FailEffect(state, "Filter node type has no document-level effect plan.",
                          "effect-plan-unsupported", node);
    }
  }
  state->plan.outputId = *currentSource;
  return true;
}

StyleBranchStatus BuildStyleBranch(EffectPlanState* state, const Layer& layer,
                                   const SVGDocumentEffectSpec& spec, Rect* branchBounds,
                                   std::string* branchResult) {
  (void)layer;
  const Node* node = spec.source;
  switch (spec.kind) {
    case SVGDocumentEffectKind::BackgroundBlurStyle:
    case SVGDocumentEffectKind::GlassStyle:
      SetFallback(state, SVGDocumentEffectCapability::Baked,
                  "Backdrop-dependent style requires a closed replacement composite.",
                  "backdrop-composite", node);
      return StyleBranchStatus::Failed;
    case SVGDocumentEffectKind::DropShadowStyle:
    case SVGDocumentEffectKind::InnerShadowStyle: {
      if (spec.blendMode != BlendMode::Normal) {
        SetFallback(state, SVGDocumentEffectCapability::Baked,
                    "Style blend requires its actual backdrop and source isolation, not a "
                    "type-aggregated filter.",
                    "effect-plan-unsupported", node);
        return StyleBranchStatus::Failed;
      }
      const bool inner = spec.kind == SVGDocumentEffectKind::InnerShadowStyle;
      std::string styleInput = {};
      std::string reason = {};
      if (!ResolveStyleImage(state, spec, false, state->plan.inputBounds, &styleInput, &reason)) {
        SetFallback(
            state, SVGDocumentEffectCapability::Baked, reason,
            spec.excludesChildEffects ? "style-exclude-child-effects" : "effect-plan-unsupported",
            node);
        return StyleBranchStatus::Failed;
      }
      const float spread = spec.shadow.spread;
      bool spreadAnimated =
          state->animation != nullptr && state->animation->HasSpreadAnimates(node);
      int spreadDirection = spread > 0.0f ? 1 : (spread < 0.0f ? -1 : 1);
      if (spreadAnimated) {
        const int animatedDirection = state->animation->SpreadDirection(node);
        if (animatedDirection == 0) {
          const bool strict = state->animation->TrackBudget().strict;
          if (strict) {
            SetFallbackWithAction(state, SVGDocumentEffectCapability::Baked,
                                  "Shadow spread changes sign; feMorphology operator cannot be "
                                  "animated across zero.",
                                  "animation-rejected", node, SVGDiagnosticAction::Rejected);
            return StyleBranchStatus::Failed;
          }
          AddDiagnostic(state, node, "animation-rejected", SVGDiagnosticAction::Dropped,
                        "Shadow spread changes sign; feMorphology operator cannot be animated and "
                        "the static spread is used.");
          spreadAnimated = false;
        } else {
          spreadDirection = animatedDirection;
        }
      }
      const bool spreadActive = spread != 0.0f || spreadAnimated;
      bool certified = false;
      std::string baseInput = styleInput;
      std::string shadowInput = styleInput;
      Rect shadowInputBounds = state->plan.inputBounds;
      if (spreadActive) {
        const bool bothBlurAxes = spec.shadow.blurX > 0.0f && spec.shadow.blurY > 0.0f;
        const auto& inputs = state->context.inputs;
        certified = inputs.spreadEquivalent && inputs.spreadSource == node &&
                    !inputs.spreadId.empty() && FiniteRect(inputs.spreadBounds) &&
                    !inputs.spreadBounds.isEmpty() && FiniteDouble(inputs.spreadResidual) &&
                    inputs.spreadResidual >= 0 &&
                    inputs.spreadResidual + state->context.compiledGeometryMaxResidual <= 0.25 &&
                    inputs.viewportImages && !bothBlurAxes && !spreadAnimated;
        if (certified) {
          std::string spreadImage = {};
          if (!AddInputImage(state, inputs.spreadId, inputs.spreadBounds, &spreadImage)) {
            SetFallback(state, SVGDocumentEffectCapability::Baked,
                        "Source spread coverage definition is unavailable.",
                        "effect-plan-unsupported", node);
            return StyleBranchStatus::Failed;
          }
          shadowInput = spreadImage;
          shadowInputBounds = inputs.spreadBounds;
          if (inner) {
            if (inputs.spreadBaseId.empty()) {
              SetFallback(state, SVGDocumentEffectCapability::Baked,
                          "Inner spread requires the source's zero-spread shape, not its content "
                          "raster.",
                          "effect-plan-unsupported", node);
              return StyleBranchStatus::Failed;
            }
            std::string baseImage = {};
            if (!AddInputImage(state, inputs.spreadBaseId, state->plan.inputBounds, &baseImage)) {
              SetFallback(state, SVGDocumentEffectCapability::Baked,
                          "Inner spread base shape definition is unavailable.",
                          "effect-plan-unsupported", node);
              return StyleBranchStatus::Failed;
            }
            baseInput = baseImage;
          }
          state->generated = true;
        }
      }
      if (spreadAnimated && state->animation != nullptr) {
        if (state->animation->TrackBudget().strict) {
          SetFallbackWithAction(
              state, SVGDocumentEffectCapability::Baked,
              "Animated shadow spread has no certified outline equivalence for feMorphology.",
              "animation-rejected", node, SVGDiagnosticAction::Rejected);
          return StyleBranchStatus::Failed;
        }
        if (spreadDirection < 0) {
          AddDiagnostic(state, node, "animation-rejected", SVGDiagnosticAction::Dropped,
                        "Animated erode shadow spread has an unsigned feMorphology radius; the "
                        "radius track is dropped and the static spread is used.");
          spreadAnimated = false;
        }
      }
      Rect shadowOut = {};
      std::string shadowResult = {};
      if (!AddShadowGraph(state, spec, baseInput, shadowInput, shadowInputBounds,
                          state->plan.outputBounds, inner, true, certified, spreadAnimated,
                          spreadDirection, &shadowOut, &shadowResult)) {
        if (state->plan.capability != SVGDocumentEffectCapability::Baked &&
            state->plan.capability != SVGDocumentEffectCapability::Unsupported) {
          SetFallback(state, SVGDocumentEffectCapability::Baked,
                      "Style shadow graph cannot be represented with a source-equivalent SVG "
                      "filter.",
                      "effect-plan-unsupported", node);
        }
        return StyleBranchStatus::Failed;
      }
      if (branchBounds != nullptr) {
        *branchBounds = shadowOut;
      }
      if (branchResult != nullptr) {
        *branchResult = shadowResult;
      }
      return StyleBranchStatus::Valid;
    }
    case SVGDocumentEffectKind::NoiseStyle: {
      std::string styleInput = {};
      std::string reason = {};
      if (!ResolveStyleImage(state, spec, false, state->plan.inputBounds, &styleInput, &reason)) {
        SetFallback(
            state, SVGDocumentEffectCapability::Baked, reason,
            spec.excludesChildEffects ? "style-exclude-child-effects" : "effect-plan-unsupported",
            node);
        return StyleBranchStatus::Failed;
      }
      bool noOp = false;
      std::string result = {};
      if (!AddNoiseStyleGraph(state, spec, styleInput, state->plan.inputBounds, &noOp, &result)) {
        SetFallback(state, SVGDocumentEffectCapability::Baked,
                    "NoiseStyle graph cannot be emitted.", "effect-plan-unsupported", node);
        return StyleBranchStatus::Failed;
      }
      if (noOp) {
        return StyleBranchStatus::NoOp;
      }
      if (branchBounds != nullptr) {
        *branchBounds = state->plan.inputBounds;
      }
      if (branchResult != nullptr) {
        *branchResult = result;
      }
      return StyleBranchStatus::Valid;
    }
    default:
      SetFallback(state, SVGDocumentEffectCapability::Baked,
                  "Style node type has no document-level effect plan.", "effect-plan-unsupported",
                  node);
      return StyleBranchStatus::Failed;
  }
  return StyleBranchStatus::Failed;
}

bool ValidateEffectFilterId(const std::string& id) {
  if (id.empty()) {
    return false;
  }
  for (const char character : id) {
    const bool safe = (character >= 'a' && character <= 'z') ||
                      (character >= 'A' && character <= 'Z') ||
                      (character >= '0' && character <= '9') || character == '-' ||
                      character == '_' || character == ':' || character == '.';
    if (!safe) {
      return false;
    }
  }
  return true;
}

bool ValidateEffectPrimitive(const SVGDocumentEffectPrimitive& primitive,
                             const std::unordered_set<std::string>& defined) {
  if (primitive.tag.empty() || primitive.id.empty() ||
      defined.find(primitive.id) != defined.end() || !FiniteRect(primitive.bounds)) {
    return false;
  }
  for (const auto& attribute : primitive.attributes) {
    if (attribute.first.empty()) {
      return false;
    }
    if (attribute.first == "in" || attribute.first == "in2") {
      if (attribute.second.empty() || defined.find(attribute.second) == defined.end()) {
        return false;
      }
    }
  }
  for (const auto& child : primitive.children) {
    if (child.tag.empty()) {
      return false;
    }
    for (const auto& attribute : child.attributes) {
      if (attribute.first.empty()) {
        return false;
      }
      if (attribute.first == "in" &&
          (attribute.second.empty() || defined.find(attribute.second) == defined.end())) {
        return false;
      }
    }
  }
  for (const auto& animation : primitive.animations) {
    if (animation.kind != SVGDocumentEffectAnimation::None && animation.node == nullptr) {
      return false;
    }
    if (animation.kind == SVGDocumentEffectAnimation::FloodColor && animation.channel.empty()) {
      return false;
    }
  }
  return true;
}

bool ValidateEffectPlan(const SVGDocumentEffectPlan& plan, std::string* reason) {
  if (plan.capability != SVGDocumentEffectCapability::Native &&
      plan.capability != SVGDocumentEffectCapability::Generated &&
      plan.capability != SVGDocumentEffectCapability::Approximated) {
    *reason = "Native effect plan has no emit-capable graph.";
    return false;
  }
  if (plan.noOp) {
    if (!plan.primitives.empty()) {
      *reason = "No-op effect plan unexpectedly carries primitives.";
      return false;
    }
    return true;
  }
  if (!ValidateEffectFilterId(plan.filterId)) {
    *reason = "Effect plan filter id is missing or not a legal SVG id.";
    return false;
  }
  if (plan.primitives.empty()) {
    *reason = "Effect plan has no primitives to emit.";
    return false;
  }
  if (!FiniteRect(plan.inputBounds) || !FiniteRect(plan.outputBounds) ||
      plan.inputBounds.isEmpty() || plan.outputBounds.isEmpty() ||
      !FiniteDouble(plan.maxChannelResidual) || plan.maxChannelResidual < 0 ||
      plan.maxChannelResidual > 1.0 / 255.0) {
    *reason = "Effect plan bounds or residual certificate are invalid.";
    return false;
  }
  std::unordered_set<std::string> defined = {"SourceGraphic",   "SourceAlpha", "BackgroundImage",
                                             "BackgroundAlpha", "FillPaint",   "StrokePaint"};
  if (!plan.inputId.empty()) {
    defined.insert(plan.inputId);
  }
  for (const auto& primitive : plan.primitives) {
    if (!ValidateEffectPrimitive(primitive, defined)) {
      *reason = "Effect primitive id, input reference or bounds are invalid.";
      return false;
    }
    defined.insert(primitive.id);
  }
  if (plan.outputId.empty() || defined.find(plan.outputId) == defined.end()) {
    *reason = "Effect plan output does not reference an emitted primitive.";
    return false;
  }
  return true;
}

bool EffectAnimationApplies(const SVGAnimationWriter* writer,
                            const SVGDocumentEffectAnimationBinding& binding) {
  if (writer == nullptr || binding.node == nullptr ||
      binding.kind == SVGDocumentEffectAnimation::None) {
    return false;
  }
  switch (binding.kind) {
    case SVGDocumentEffectAnimation::GaussianBlur:
      return writer->HasFilterBlurAnimates(binding.node);
    case SVGDocumentEffectAnimation::GaussianBlurX:
      return writer->HasFilterBlurAxisAnimates(binding.node, false);
    case SVGDocumentEffectAnimation::GaussianBlurY:
      return writer->HasFilterBlurAxisAnimates(binding.node, true);
    case SVGDocumentEffectAnimation::Offset:
      return writer->HasFilterOffsetAnimates(binding.node);
    case SVGDocumentEffectAnimation::FloodColor:
      return !binding.channel.empty() &&
             writer->HasFloodColorAnimates(binding.node, binding.channel.c_str());
    case SVGDocumentEffectAnimation::TurbulenceSize:
      return writer->HasNoiseSizeAnimates(binding.node);
    case SVGDocumentEffectAnimation::TurbulenceSeed:
      return writer->HasNoiseSeedAnimates(binding.node);
    case SVGDocumentEffectAnimation::MorphologyRadius:
      return writer->HasSpreadAnimates(binding.node);
    case SVGDocumentEffectAnimation::ShadowColor:
      return writer->HasShadowColorAnimates(binding.node);
    case SVGDocumentEffectAnimation::None:
      return false;
  }
  return false;
}

bool WriteEffectAnimation(SVGAnimationWriter* writer, XMLBuilder& defs,
                          const SVGDocumentEffectAnimationBinding& binding) {
  if (writer == nullptr) {
    return false;
  }
  switch (binding.kind) {
    case SVGDocumentEffectAnimation::GaussianBlur:
      return writer->WriteFilterBlurAnimates(defs, binding.node);
    case SVGDocumentEffectAnimation::GaussianBlurX:
      return writer->WriteFilterBlurAxisAnimates(defs, binding.node, false);
    case SVGDocumentEffectAnimation::GaussianBlurY:
      return writer->WriteFilterBlurAxisAnimates(defs, binding.node, true);
    case SVGDocumentEffectAnimation::Offset:
      return writer->WriteFilterOffsetAnimates(defs, binding.node);
    case SVGDocumentEffectAnimation::FloodColor:
      return writer->WriteFloodColorAnimates(defs, binding.node, binding.channel.c_str());
    case SVGDocumentEffectAnimation::TurbulenceSize:
      return writer->WriteNoiseSizeAnimates(defs, binding.node);
    case SVGDocumentEffectAnimation::TurbulenceSeed:
      return writer->WriteNoiseSeedAnimates(defs, binding.node);
    case SVGDocumentEffectAnimation::MorphologyRadius:
      return writer->WriteSpreadRadiusAnimates(defs, binding.node);
    case SVGDocumentEffectAnimation::ShadowColor:
      return writer->WriteShadowColorAnimates(defs, binding.node);
    case SVGDocumentEffectAnimation::None:
      return true;
  }
  return true;
}

float AnimatedChannelHigh(const SVGAnimationWriter* animation, const Node* node, const char* name,
                          float fallback) {
  if (animation == nullptr || node == nullptr || name == nullptr) {
    return fallback;
  }
  return animation->MaxChannelValue(node, name, fallback);
}

float AnimatedChannelMagnitude(const SVGAnimationWriter* animation, const Node* node,
                               const char* name, float fallback) {
  if (animation == nullptr || node == nullptr || name == nullptr) {
    return fallback;
  }
  return animation->MaxChannelMagnitude(node, name, fallback);
}

bool LayerEffectHalo(const Layer& layer, const SVGAnimationWriter* animation, float scale,
                     float* haloX, float* haloY) {
  if (haloX == nullptr || haloY == nullptr || !FiniteFloat(scale) || scale <= 0.0f) {
    return false;
  }
  float x = 0.0f;
  float y = 0.0f;
  for (const auto* filter : layer.filters) {
    if (filter == nullptr) {
      continue;
    }
    switch (filter->nodeType()) {
      case NodeType::BlurFilter: {
        const auto* blur = static_cast<const BlurFilter*>(filter);
        if (!FiniteFloat(blur->blurX) || !FiniteFloat(blur->blurY) || blur->blurX < 0.0f ||
            blur->blurY < 0.0f) {
          return false;
        }
        const float blurX =
            std::max(blur->blurX, AnimatedChannelHigh(animation, filter, "blurX", blur->blurX));
        const float blurY =
            std::max(blur->blurY, AnimatedChannelHigh(animation, filter, "blurY", blur->blurY));
        if (!FiniteFloat(blurX) || !FiniteFloat(blurY) || blurX < 0.0f || blurY < 0.0f) {
          return false;
        }
        x = std::max(x, std::ceil(3.0f * blurX * scale) / scale);
        y = std::max(y, std::ceil(3.0f * blurY * scale) / scale);
        break;
      }
      case NodeType::DropShadowFilter: {
        const auto* shadow = static_cast<const DropShadowFilter*>(filter);
        if (!FiniteFloat(shadow->blurX) || !FiniteFloat(shadow->blurY) || shadow->blurX < 0.0f ||
            shadow->blurY < 0.0f) {
          return false;
        }
        const float blurX =
            std::max(shadow->blurX, AnimatedChannelHigh(animation, filter, "blurX", shadow->blurX));
        const float blurY =
            std::max(shadow->blurY, AnimatedChannelHigh(animation, filter, "blurY", shadow->blurY));
        const float offsetX =
            AnimatedChannelMagnitude(animation, filter, "offsetX", shadow->offsetX);
        const float offsetY =
            AnimatedChannelMagnitude(animation, filter, "offsetY", shadow->offsetY);
        if (!FiniteFloat(blurX) || !FiniteFloat(blurY) || !FiniteFloat(offsetX) ||
            !FiniteFloat(offsetY) || blurX < 0.0f || blurY < 0.0f) {
          return false;
        }
        x = std::max(x, std::ceil(3.0f * blurX * scale) / scale + std::fabs(offsetX));
        y = std::max(y, std::ceil(3.0f * blurY * scale) / scale + std::fabs(offsetY));
        break;
      }
      case NodeType::InnerShadowFilter:
      case NodeType::BlendFilter:
      case NodeType::ColorMatrixFilter:
      case NodeType::NoiseFilter:
        break;
      default:
        return false;
    }
  }
  for (const auto* style : layer.styles) {
    if (style == nullptr) {
      continue;
    }
    switch (style->nodeType()) {
      case NodeType::DropShadowStyle: {
        const auto* shadow = static_cast<const DropShadowStyle*>(style);
        if (!FiniteFloat(shadow->blurX) || !FiniteFloat(shadow->blurY) || shadow->blurX < 0.0f ||
            shadow->blurY < 0.0f) {
          return false;
        }
        const float blurX =
            std::max(shadow->blurX, AnimatedChannelHigh(animation, style, "blurX", shadow->blurX));
        const float blurY =
            std::max(shadow->blurY, AnimatedChannelHigh(animation, style, "blurY", shadow->blurY));
        const float offsetX =
            AnimatedChannelMagnitude(animation, style, "offsetX", shadow->offsetX);
        const float offsetY =
            AnimatedChannelMagnitude(animation, style, "offsetY", shadow->offsetY);
        const float spread = AnimatedChannelMagnitude(animation, style, "spread", shadow->spread);
        if (!FiniteFloat(blurX) || !FiniteFloat(blurY) || !FiniteFloat(offsetX) ||
            !FiniteFloat(offsetY) || !FiniteFloat(spread) || blurX < 0.0f || blurY < 0.0f) {
          return false;
        }
        x = std::max(x, std::ceil(3.0f * blurX * scale) / scale + std::fabs(offsetX) +
                           std::fabs(spread));
        y = std::max(y, std::ceil(3.0f * blurY * scale) / scale + std::fabs(offsetY) +
                           std::fabs(spread));
        break;
      }
      case NodeType::InnerShadowStyle:
      case NodeType::NoiseStyle:
      case NodeType::BackgroundBlurStyle:
      case NodeType::GlassStyle:
        break;
      default:
        return false;
    }
  }
  *haloX = x;
  *haloY = y;
  return true;
}

bool CollectLayerContentLocalBounds(const Layer& layer, bool includeChildEffects,
                                    const SVGAnimationWriter* animation, float scale,
                                    Rect* bounds, bool* complete, size_t depth) {
  if (bounds == nullptr) {
    return false;
  }
  bool isComplete = depth <= 64;
  if (!layer.matrix3D.isIdentity() || layer.rotationX != 0.0f || layer.rotationY != 0.0f ||
      layer.perspective != 0.0f) {
    isComplete = false;
  }
  Rect local = {};
  bool hasLocal = false;
  if (layer.composition != nullptr) {
    for (const auto* compositionLayer : layer.composition->layers) {
      if (compositionLayer == nullptr) {
        isComplete = false;
        continue;
      }
      if (!compositionLayer->visible) {
        continue;
      }
      Rect childBounds = {};
      bool childComplete = true;
      const bool childHas = CollectLayerContentLocalBounds(
          *compositionLayer, includeChildEffects, animation, scale, &childBounds, &childComplete,
          depth + 1);
      isComplete = isComplete && childComplete;
      if (!childHas) {
        continue;
      }
      Rect expanded = childBounds;
      if (includeChildEffects) {
        float haloX = 0.0f;
        float haloY = 0.0f;
        if (!LayerEffectHalo(*compositionLayer, animation, scale, &haloX, &haloY)) {
          isComplete = false;
        } else {
          OutsetRect(&expanded, haloX, haloY);
        }
      }
      const Matrix matrix = BuildLayerMatrix(compositionLayer);
      if (!FiniteMatrix(matrix)) {
        isComplete = false;
        continue;
      }
      Rect mapped = {};
      MapRect(expanded, matrix, &mapped);
      if (mapped.width > 0 && mapped.height > 0) {
        JoinRect(&local, mapped);
        hasLocal = true;
      }
    }
  } else if (!layer.contents.empty()) {
    bool contentComplete = true;
    CollectElementBounds(layer.contents, &local, &contentComplete);
    isComplete = isComplete && contentComplete;
    float strokeExtent = 0.0f;
    if (!CollectStrokeExtent(layer.contents, &strokeExtent)) {
      isComplete = false;
    } else if (contentComplete && strokeExtent > 0.0f) {
      OutsetRect(&local, strokeExtent / 2.0f, strokeExtent / 2.0f);
    }
    if (local.width > 0 && local.height > 0) {
      hasLocal = true;
    }
  } else if (layer.children.empty()) {
    const Rect layout = layer.layoutBounds();
    if (FiniteRect(layout) && layout.width > 0 && layout.height > 0) {
      local = layout;
      hasLocal = true;
    } else {
      isComplete = false;
    }
  }
  for (const auto* child : layer.children) {
    if (child == nullptr) {
      continue;
    }
    if (!child->visible) {
      continue;
    }
    Rect childBounds = {};
    bool childComplete = true;
    const bool childHas = CollectLayerContentLocalBounds(
        *child, includeChildEffects, animation, scale, &childBounds, &childComplete, depth + 1);
    isComplete = isComplete && childComplete;
    if (!childHas) {
      continue;
    }
    Rect expanded = childBounds;
    if (includeChildEffects) {
      float haloX = 0.0f;
      float haloY = 0.0f;
      if (!LayerEffectHalo(*child, animation, scale, &haloX, &haloY)) {
        isComplete = false;
      } else {
        OutsetRect(&expanded, haloX, haloY);
      }
    }
    const Matrix matrix = BuildLayerMatrix(child);
    if (!FiniteMatrix(matrix)) {
      isComplete = false;
      continue;
    }
    Rect mapped = {};
    MapRect(expanded, matrix, &mapped);
    if (mapped.width > 0 && mapped.height > 0) {
      JoinRect(&local, mapped);
      hasLocal = true;
    }
  }
  if (!FiniteRect(local)) {
    isComplete = false;
  }
  *bounds = hasLocal && FiniteRect(local) ? local : Rect{};
  if (complete != nullptr) {
    *complete = isComplete && hasLocal && local.width > 0 && local.height > 0;
  }
  return hasLocal && FiniteRect(local) && local.width > 0 && local.height > 0;
}

}  // namespace

bool CaptureSVGDocumentFilter(const LayerFilter* filter, SVGDocumentEffectSpec* spec,
                              std::string* reason) {
  if (filter == nullptr || spec == nullptr) {
    if (reason != nullptr) {
      *reason = "Filter node is null.";
    }
    return false;
  }
  SVGDocumentEffectSpec result = {};
  result.source = filter;
  result.style = false;
  switch (filter->nodeType()) {
    case NodeType::BlurFilter: {
      const auto* blur = static_cast<const BlurFilter*>(filter);
      result.kind = SVGDocumentEffectKind::BlurFilter;
      result.blur.blurX = blur->blurX;
      result.blur.blurY = blur->blurY;
      result.blur.tileMode = blur->tileMode;
      if (!FiniteFloat(blur->blurX) || !FiniteFloat(blur->blurY)) {
        if (reason != nullptr) {
          *reason = "BlurFilter parameters are not finite.";
        }
        return false;
      }
      break;
    }
    case NodeType::DropShadowFilter:
    case NodeType::InnerShadowFilter: {
      result.kind = filter->nodeType() == NodeType::DropShadowFilter
                        ? SVGDocumentEffectKind::DropShadowFilter
                        : SVGDocumentEffectKind::InnerShadowFilter;
      const auto* shadow = filter->nodeType() == NodeType::DropShadowFilter
                               ? static_cast<const DropShadowFilter*>(filter)
                               : nullptr;
      if (shadow != nullptr) {
        result.shadow.offsetX = shadow->offsetX;
        result.shadow.offsetY = shadow->offsetY;
        result.shadow.blurX = shadow->blurX;
        result.shadow.blurY = shadow->blurY;
        result.shadow.color = shadow->color;
        result.shadow.shadowOnly = shadow->shadowOnly;
      } else {
        const auto* inner = static_cast<const InnerShadowFilter*>(filter);
        result.shadow.offsetX = inner->offsetX;
        result.shadow.offsetY = inner->offsetY;
        result.shadow.blurX = inner->blurX;
        result.shadow.blurY = inner->blurY;
        result.shadow.color = inner->color;
        result.shadow.shadowOnly = inner->shadowOnly;
      }
      if (!FiniteFloat(result.shadow.offsetX) || !FiniteFloat(result.shadow.offsetY) ||
          !FiniteFloat(result.shadow.blurX) || !FiniteFloat(result.shadow.blurY) ||
          !FiniteColor(result.shadow.color)) {
        if (reason != nullptr) {
          *reason = "Shadow filter parameters are not finite.";
        }
        return false;
      }
      break;
    }
    case NodeType::BlendFilter: {
      const auto* blend = static_cast<const BlendFilter*>(filter);
      result.kind = SVGDocumentEffectKind::BlendFilter;
      result.blend.color = blend->color;
      result.blend.blendMode = blend->blendMode;
      if (!FiniteColor(blend->color)) {
        if (reason != nullptr) {
          *reason = "BlendFilter color is not finite.";
        }
        return false;
      }
      break;
    }
    case NodeType::ColorMatrixFilter: {
      const auto* matrix = static_cast<const ColorMatrixFilter*>(filter);
      result.kind = SVGDocumentEffectKind::ColorMatrixFilter;
      result.colorMatrix.matrix = matrix->matrix;
      for (const auto value : matrix->matrix) {
        if (!FiniteFloat(value)) {
          if (reason != nullptr) {
            *reason = "ColorMatrixFilter matrix contains a non-finite entry.";
          }
          return false;
        }
      }
      break;
    }
    case NodeType::NoiseFilter: {
      const auto* noise = static_cast<const NoiseFilter*>(filter);
      result.kind = SVGDocumentEffectKind::NoiseFilter;
      result.noise.mode = noise->mode;
      result.noise.size = noise->size;
      result.noise.density = noise->density;
      result.noise.seed = noise->seed;
      result.noise.opacity = noise->opacity;
      result.noise.blendMode = noise->blendMode;
      result.noise.color = noise->color;
      result.noise.firstColor = noise->firstColor;
      result.noise.secondColor = noise->secondColor;
      if (!FiniteFloat(noise->size) || !FiniteFloat(noise->density) || !FiniteFloat(noise->seed) ||
          !FiniteFloat(noise->opacity) || !FiniteColor(noise->color) ||
          !FiniteColor(noise->firstColor) || !FiniteColor(noise->secondColor)) {
        if (reason != nullptr) {
          *reason = "NoiseFilter parameters are not finite.";
        }
        return false;
      }
      break;
    }
    default:
      if (reason != nullptr) {
        *reason = "Filter node type has no document-level effect plan.";
      }
      return false;
  }
  *spec = std::move(result);
  return true;
}

bool CaptureSVGDocumentStyle(const LayerStyle* style, SVGDocumentEffectSpec* spec,
                             std::string* reason) {
  if (style == nullptr || spec == nullptr) {
    if (reason != nullptr) {
      *reason = "Style node is null.";
    }
    return false;
  }
  SVGDocumentEffectSpec result = {};
  result.source = style;
  result.style = true;
  result.excludesChildEffects = style->excludeChildEffects;
  result.blendMode = style->blendMode;
  switch (style->nodeType()) {
    case NodeType::DropShadowStyle: {
      const auto* shadow = static_cast<const DropShadowStyle*>(style);
      result.kind = SVGDocumentEffectKind::DropShadowStyle;
      result.above = false;
      result.shadow.offsetX = shadow->offsetX;
      result.shadow.offsetY = shadow->offsetY;
      result.shadow.blurX = shadow->blurX;
      result.shadow.blurY = shadow->blurY;
      result.shadow.spread = shadow->spread;
      result.shadow.color = shadow->color;
      result.shadow.showBehindLayer = shadow->showBehindLayer;
      if (!FiniteFloat(shadow->offsetX) || !FiniteFloat(shadow->offsetY) ||
          !FiniteFloat(shadow->blurX) || !FiniteFloat(shadow->blurY) ||
          !FiniteFloat(shadow->spread) || !FiniteColor(shadow->color)) {
        if (reason != nullptr) {
          *reason = "DropShadowStyle parameters are not finite.";
        }
        return false;
      }
      break;
    }
    case NodeType::InnerShadowStyle: {
      const auto* shadow = static_cast<const InnerShadowStyle*>(style);
      result.kind = SVGDocumentEffectKind::InnerShadowStyle;
      result.above = true;
      result.shadow.offsetX = shadow->offsetX;
      result.shadow.offsetY = shadow->offsetY;
      result.shadow.blurX = shadow->blurX;
      result.shadow.blurY = shadow->blurY;
      result.shadow.spread = shadow->spread;
      result.shadow.color = shadow->color;
      result.shadow.showBehindLayer = true;
      if (!FiniteFloat(shadow->offsetX) || !FiniteFloat(shadow->offsetY) ||
          !FiniteFloat(shadow->blurX) || !FiniteFloat(shadow->blurY) ||
          !FiniteFloat(shadow->spread) || !FiniteColor(shadow->color)) {
        if (reason != nullptr) {
          *reason = "InnerShadowStyle parameters are not finite.";
        }
        return false;
      }
      break;
    }
    case NodeType::BackgroundBlurStyle: {
      const auto* blur = static_cast<const BackgroundBlurStyle*>(style);
      result.kind = SVGDocumentEffectKind::BackgroundBlurStyle;
      result.above = false;
      result.backdrop.blurX = blur->blurX;
      result.backdrop.blurY = blur->blurY;
      result.backdrop.tileMode = blur->tileMode;
      if (!FiniteFloat(blur->blurX) || !FiniteFloat(blur->blurY)) {
        if (reason != nullptr) {
          *reason = "BackgroundBlurStyle parameters are not finite.";
        }
        return false;
      }
      break;
    }
    case NodeType::NoiseStyle: {
      const auto* noise = static_cast<const NoiseStyle*>(style);
      result.kind = SVGDocumentEffectKind::NoiseStyle;
      result.above = true;
      result.noise.mode = noise->mode;
      result.noise.size = noise->size;
      result.noise.density = noise->density;
      result.noise.seed = noise->seed;
      result.noise.opacity = noise->opacity;
      result.noise.blendMode = style->blendMode;
      result.noise.color = noise->color;
      result.noise.firstColor = noise->firstColor;
      result.noise.secondColor = noise->secondColor;
      if (!FiniteFloat(noise->size) || !FiniteFloat(noise->density) || !FiniteFloat(noise->seed) ||
          !FiniteFloat(noise->opacity) || !FiniteColor(noise->color) ||
          !FiniteColor(noise->firstColor) || !FiniteColor(noise->secondColor)) {
        if (reason != nullptr) {
          *reason = "NoiseStyle parameters are not finite.";
        }
        return false;
      }
      break;
    }
    case NodeType::GlassStyle: {
      const auto* glass = static_cast<const GlassStyle*>(style);
      result.kind = SVGDocumentEffectKind::GlassStyle;
      result.above = false;
      result.backdrop.refraction = glass->refraction;
      result.backdrop.depth = glass->depth;
      result.backdrop.frost = glass->frost;
      result.backdrop.dispersion = glass->dispersion;
      result.backdrop.splay = glass->splay;
      result.backdrop.lightAngle = glass->lightAngle;
      result.backdrop.lightIntensity = glass->lightIntensity;
      if (!FiniteFloat(glass->refraction) || !FiniteFloat(glass->depth) ||
          !FiniteFloat(glass->frost) || !FiniteFloat(glass->dispersion) ||
          !FiniteFloat(glass->splay) || !FiniteFloat(glass->lightAngle) ||
          !FiniteFloat(glass->lightIntensity)) {
        if (reason != nullptr) {
          *reason = "GlassStyle parameters are not finite.";
        }
        return false;
      }
      break;
    }
    default:
      if (reason != nullptr) {
        *reason = "Style node type has no document-level effect plan.";
      }
      return false;
  }
  *spec = std::move(result);
  return true;
}

bool ResolveSVGDocumentEffectBounds(const Layer& layer, Rect* bounds, bool* complete) {
  if (bounds == nullptr) {
    return false;
  }
  Rect local = {};
  bool isComplete = true;
  if (!CollectLayerContentLocalBounds(layer, true, nullptr, 1.0f, &local, &isComplete, 0)) {
    *bounds = {};
    if (complete != nullptr) {
      *complete = false;
    }
    return false;
  }
  const Matrix matrix = BuildLayerMatrix(&layer);
  if (!FiniteMatrix(matrix) || !layer.matrix3D.isIdentity() || layer.rotationX != 0.0f ||
      layer.rotationY != 0.0f || layer.perspective != 0.0f) {
    isComplete = false;
  }
  Rect mapped = {};
  if (FiniteMatrix(matrix)) {
    MapRect(local, matrix, &mapped);
  } else {
    mapped = local;
  }
  if (!FiniteRect(mapped) || mapped.width <= 0 || mapped.height <= 0) {
    *bounds = {};
    if (complete != nullptr) {
      *complete = false;
    }
    return false;
  }
  *bounds = mapped;
  if (!layer.compositionFilePath.empty() || layer.externalDoc != nullptr) {
    isComplete = false;
  }
  if (complete != nullptr) {
    *complete = isComplete;
  }
  return true;
}

bool ResolveSVGDocumentContourBounds(const Layer& layer, Rect* bounds, bool* complete) {
  if (bounds == nullptr) {
    return false;
  }
  Rect local = {};
  bool isComplete = true;
  const bool hasBounds =
      CollectLayerContentLocalBounds(layer, false, nullptr, 1.0f, &local, &isComplete, 0);
  if (!hasBounds || !FiniteRect(local) || local.width <= 0 || local.height <= 0) {
    *bounds = {};
    if (complete != nullptr) {
      *complete = false;
    }
    return false;
  }
  *bounds = local;
  if (complete != nullptr) {
    *complete = isComplete && layer.compositionFilePath.empty() && layer.externalDoc == nullptr;
  }
  return true;
}

SVGDocumentEffectPlan BuildSVGDocumentFilterPlan(const Layer& layer,
                                                 const SVGDocumentEffectContext& context,
                                                 const std::shared_ptr<SVGExportBudget>& budget) {
  EffectPlanState state = {};
  state.context = context;
  state.budget = budget;
  state.animation = context.animation;
  state.layer = &layer;
  if (StartEffectPlan(&state, "")) {
    std::string currentSource = state.plan.inputId;
    if (!BuildFilterChain(&state, layer.filters, &currentSource)) {
      state.plan.outputId.clear();
    } else {
      state.plan.outputId = currentSource;
    }
  }
  FinishEffectPlan(&state);
  return state.plan;
}

SVGDocumentEffectPlan BuildSVGDocumentStylePlan(const Layer& layer, size_t styleIndex,
                                                const SVGDocumentEffectContext& context,
                                                const std::shared_ptr<SVGExportBudget>& budget) {
  EffectPlanState state = {};
  state.context = context;
  state.budget = budget;
  state.animation = context.animation;
  state.layer = &layer;
  if (StartEffectPlan(&state, "-style-" + std::to_string(styleIndex))) {
    state.plan.replacesSource = false;
    if (styleIndex >= layer.styles.size() || layer.styles[styleIndex] == nullptr) {
      SetFallback(&state, SVGDocumentEffectCapability::Baked,
                  "Style source, contour or exclusion inputs are incomplete.",
                  "effect-plan-unsupported", nullptr);
    } else {
      SVGDocumentEffectSpec spec = {};
      std::string reason = {};
      if (!CaptureSVGDocumentStyle(layer.styles[styleIndex], &spec, &reason)) {
        SetFallback(&state, SVGDocumentEffectCapability::Baked, reason, "effect-plan-unsupported",
                    layer.styles[styleIndex]);
      } else {
        Rect branchBounds = {};
        std::string branchResult = {};
        const auto status = BuildStyleBranch(&state, layer, spec, &branchBounds, &branchResult);
        if (status == StyleBranchStatus::Valid) {
          state.plan.above = spec.above;
          state.plan.outputId = branchResult;
          state.plan.outputBounds = branchBounds;
        } else if (status == StyleBranchStatus::NoOp) {
          state.plan.noOp = true;
          state.plan.outputId = state.plan.inputId;
          state.plan.outputBounds = state.plan.inputBounds;
        }
      }
    }
  }
  FinishEffectPlan(&state);
  return state.plan;
}

SVGDocumentEffectPlan BuildSVGDocumentLayerEffectPlan(
    const Layer& layer, const SVGDocumentEffectContext& context,
    const std::shared_ptr<SVGExportBudget>& budget) {
  EffectPlanState state = {};
  state.context = context;
  state.budget = budget;
  state.animation = context.animation;
  state.layer = &layer;
  if (StartEffectPlan(&state, "")) {
    std::vector<std::string> belowResults = {};
    std::vector<std::string> aboveResults = {};
    for (const auto* style : layer.styles) {
      if (style == nullptr) {
        SetFallback(&state, SVGDocumentEffectCapability::Baked, "Layer style is null.",
                    "effect-plan-unsupported", nullptr);
        break;
      }
      SVGDocumentEffectSpec spec = {};
      std::string reason = {};
      if (!CaptureSVGDocumentStyle(style, &spec, &reason)) {
        SetFallback(&state, SVGDocumentEffectCapability::Baked, reason, "effect-plan-unsupported",
                    style);
        break;
      }
      Rect branchBounds = {};
      std::string branchResult = {};
      const auto status = BuildStyleBranch(&state, layer, spec, &branchBounds, &branchResult);
      if (status == StyleBranchStatus::Failed) {
        break;
      }
      if (status == StyleBranchStatus::NoOp) {
        continue;
      }
      if (spec.kind == SVGDocumentEffectKind::DropShadowStyle) {
        belowResults.push_back(branchResult);
      } else {
        aboveResults.push_back(branchResult);
      }
      JoinRect(&state.plan.outputBounds, branchBounds);
    }
    if (state.plan.capability != SVGDocumentEffectCapability::Baked &&
        state.plan.capability != SVGDocumentEffectCapability::Unsupported) {
      std::string currentSource = state.plan.inputId;
      if (!belowResults.empty() || !aboveResults.empty()) {
        std::vector<SVGDocumentEffectChildElement> children = {};
        for (const auto& result : belowResults) {
          SVGDocumentEffectChildElement child = {};
          child.tag = "feMergeNode";
          child.attributes = {{"in", result}};
          children.push_back(std::move(child));
        }
        SVGDocumentEffectChildElement sourceChild = {};
        sourceChild.tag = "feMergeNode";
        sourceChild.attributes = {{"in", state.plan.inputId}};
        children.push_back(std::move(sourceChild));
        for (const auto& result : aboveResults) {
          SVGDocumentEffectChildElement child = {};
          child.tag = "feMergeNode";
          child.attributes = {{"in", result}};
          children.push_back(std::move(child));
        }
        std::string merged = {};
        if (!AddPrimitive(&state, "feMerge", state.plan.outputBounds, {}, std::move(children), {},
                          &merged)) {
          SetFallback(&state, SVGDocumentEffectCapability::Baked,
                      "Style merge requires finite source bounds.", "effect-plan-unsupported",
                      nullptr);
        } else {
          currentSource = merged;
        }
      }
      if (state.plan.capability != SVGDocumentEffectCapability::Baked &&
          state.plan.capability != SVGDocumentEffectCapability::Unsupported) {
        if (BuildFilterChain(&state, layer.filters, &currentSource)) {
          state.plan.outputId = currentSource;
        } else {
          state.plan.outputId.clear();
        }
      }
    }
  }
  FinishEffectPlan(&state);
  return state.plan;
}

bool EmitSVGDocumentEffectPlan(XMLBuilder& defs, const SVGDocumentEffectPlan& plan,
                               SVGAnimationWriter* writer,
                               const std::shared_ptr<SVGExportBudget>& budget) {
  if (budget == nullptr) {
    return false;
  }
  if (budget->failed()) {
    return false;
  }
  std::string reason = {};
  if (!ValidateEffectPlan(plan, &reason)) {
    budget->reject(reason);
    return false;
  }
  if (plan.noOp) {
    return true;
  }
  if (!budget->consume(SVGBudgetKind::GeneratedElements, plan.primitives.size())) {
    return false;
  }
  Rect filterBounds = plan.inputBounds;
  JoinRect(&filterBounds, plan.outputBounds);
  for (const auto& primitive : plan.primitives) {
    JoinRect(&filterBounds, primitive.bounds);
  }
  if (!FiniteRect(filterBounds) || filterBounds.isEmpty()) {
    budget->reject("Effect filter region is not finite.");
    return false;
  }
  defs.openElement("filter");
  defs.addRequiredAttribute("id", plan.filterId);
  defs.addRequiredAttribute("filterUnits", "userSpaceOnUse");
  defs.addRequiredAttribute("primitiveUnits", "userSpaceOnUse");
  defs.addRequiredAttribute("color-interpolation-filters", "sRGB");
  defs.addRequiredAttribute("x", filterBounds.x);
  defs.addRequiredAttribute("y", filterBounds.y);
  defs.addRequiredAttribute("width", filterBounds.width);
  defs.addRequiredAttribute("height", filterBounds.height);
  defs.closeElementStart();
  for (const auto& primitive : plan.primitives) {
    bool hasAnimation = false;
    for (const auto& animation : primitive.animations) {
      if (EffectAnimationApplies(writer, animation)) {
        hasAnimation = true;
        break;
      }
    }
    defs.openElement(primitive.tag.c_str());
    defs.addRequiredAttribute("x", primitive.bounds.x);
    defs.addRequiredAttribute("y", primitive.bounds.y);
    defs.addRequiredAttribute("width", primitive.bounds.width);
    defs.addRequiredAttribute("height", primitive.bounds.height);
    for (const auto& attribute : primitive.attributes) {
      defs.addRequiredAttribute(attribute.first.c_str(), attribute.second);
    }
    if (hasAnimation) {
      defs.closeElementStart();
      for (const auto& animation : primitive.animations) {
        if (!EffectAnimationApplies(writer, animation)) {
          continue;
        }
        if (!WriteEffectAnimation(writer, defs, animation)) {
          defs.closeElement();
          budget->reject("Effect primitive attribute animation failed.");
          return false;
        }
      }
      defs.closeElement();
    } else if (!primitive.children.empty()) {
      defs.closeElementStart();
      for (const auto& child : primitive.children) {
        defs.openElement(child.tag.c_str());
        for (const auto& attribute : child.attributes) {
          defs.addRequiredAttribute(attribute.first.c_str(), attribute.second);
        }
        defs.closeElementSelfClosing();
      }
      defs.closeElement();
    } else {
      defs.closeElementSelfClosing();
    }
  }
  defs.closeElement();
  if (defs.failed()) {
    budget->reject("Effect XML exceeds its output quota.");
    return false;
  }
  if (writer != nullptr && writer->failed()) {
    budget->reject(writer->failureReason().empty() ? "Effect attribute animation failed."
                                                   : writer->failureReason());
    return false;
  }
  return true;
}

}  // namespace pagx
