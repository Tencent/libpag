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
//  license is distributed on an "AS IS" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/svg/SVGAnimationPlan.h"
#include <cmath>
#include <unordered_set>
#include "pagx/PAGXChannelTable.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/svg/SVGBlendMode.h"
#include "pagx/svg/SVGCoverageLedger.h"
#include "pagx/svg/SVGTrackCompiler.h"
#include "pagx/utils/LayerTransformUtils.h"
#include "renderer/LayerBuilder.h"

namespace pagx {

namespace {

void AddWarning(std::vector<std::string>* warnings, const std::string& instancePath,
                const std::string& message) {
  if (warnings != nullptr) {
    warnings->push_back(instancePath + ": " + message);
  }
}

void AddWarning(std::vector<std::string>* warnings, const SVGAnimationDriver& driver,
                const std::string& message) {
  AddWarning(warnings, driver.instancePath, message);
}

static bool IsMountedElement(const Element* element, const Node* target,
                             std::unordered_set<const Node*>* visited, size_t depth);

// Returns true when the node belongs to the actual mounted tree of one actor scope, so an absent
// runtime binding is a real loss instead of a definition this instance never mounts.
static bool IsMountedLayer(const Layer* layer, const Node* target,
                           std::unordered_set<const Node*>* visited, size_t depth) {
  if (layer == nullptr || depth > 64 || !visited->insert(layer).second) {
    return false;
  }
  if (target == layer) {
    return true;
  }
  for (const auto* style : layer->styles) {
    if (style == target) {
      return true;
    }
  }
  for (const auto* filter : layer->filters) {
    if (filter == target) {
      return true;
    }
  }
  for (const auto* element : layer->contents) {
    if (IsMountedElement(element, target, visited, depth)) {
      return true;
    }
  }
  for (const auto* child : layer->children) {
    if (IsMountedLayer(child, target, visited, depth + 1)) {
      return true;
    }
  }
  return false;
}

static bool IsMountedElement(const Element* element, const Node* target,
                             std::unordered_set<const Node*>* visited, size_t depth) {
  if (element == nullptr || target == nullptr || depth > 64) {
    return false;
  }
  if (element == target) {
    return true;
  }
  switch (element->nodeType()) {
    case NodeType::Group:
    case NodeType::TextBox: {
      for (const auto* child : static_cast<const Group*>(element)->elements) {
        if (IsMountedElement(child, target, visited, depth + 1)) {
          return true;
        }
      }
      break;
    }
    case NodeType::Fill:
    case NodeType::Stroke: {
      const auto& color = element->nodeType() == NodeType::Fill
                              ? static_cast<const Fill*>(element)->color
                              : static_cast<const Stroke*>(element)->color;
      if (color == target) {
        return true;
      }
      if (color == nullptr) {
        break;
      }
      switch (color->nodeType()) {
        case NodeType::LinearGradient:
        case NodeType::RadialGradient:
        case NodeType::ConicGradient:
        case NodeType::DiamondGradient: {
          for (const auto* stop : static_cast<const Gradient*>(color)->colorStops) {
            if (stop == target) {
              return true;
            }
          }
          break;
        }
        case NodeType::ImagePattern: {
          if (static_cast<const Node*>(static_cast<const ImagePattern*>(color)->image) == target) {
            return true;
          }
          break;
        }
        default:
          break;
      }
      break;
    }
    case NodeType::TextModifier: {
      for (const auto* selector : static_cast<const TextModifier*>(element)->selectors) {
        if (selector == target) {
          return true;
        }
      }
      break;
    }
    default:
      break;
  }
  return false;
}

static bool IsMountedInScope(const Node* target, const LayerBuildResult* actors) {
  if (target == nullptr || actors == nullptr) {
    return false;
  }
  if (target->nodeType() == NodeType::Layer) {
    auto* layer = static_cast<const Layer*>(target);
    return actors->layerMap.find(layer) != actors->layerMap.end() ||
           actors->layerCopies.find(layer) != actors->layerCopies.end();
  }
  std::unordered_set<const Node*> visited = {};
  for (const auto& entry : actors->layerMap) {
    if (IsMountedLayer(entry.first, target, &visited, 0)) {
      return true;
    }
  }
  return false;
}

void AddPlanDiagnostic(std::vector<SVGDiagnostic>* diagnostics, const std::string& instancePath,
                       const Animation* animation, const char* code, const std::string& channel,
                       const std::string& message, SVGDiagnosticAction action,
                       const Node* target = nullptr) {
  if (diagnostics == nullptr) {
    return;
  }
  SVGDiagnostic diagnostic = {};
  diagnostic.reasonCode = code;
  diagnostic.instancePath = instancePath;
  diagnostic.nodeId =
      target != nullptr ? target->id : (animation != nullptr ? animation->id : std::string());
  diagnostic.sourceLine = target == nullptr ? -1 : target->sourceLine;
  diagnostic.channelOrOutput = channel;
  diagnostic.outputClass = action == SVGDiagnosticAction::Rejected ? "none" : "native";
  diagnostic.stateSource = "template-static";
  diagnostic.message = message;
  diagnostic.action = action;
  if (action == SVGDiagnosticAction::Frozen) {
    diagnostic.consumedRangeOrFreezeTime = "template-static:t=0";
  }
  diagnostics->push_back(std::move(diagnostic));
}

void AddPlanDiagnostic(std::vector<SVGDiagnostic>* diagnostics, const SVGAnimationDriver& driver,
                       const char* code, const std::string& channel, const std::string& message,
                       SVGDiagnosticAction action, const Node* target = nullptr) {
  AddPlanDiagnostic(diagnostics, driver.instancePath, driver.animation, code, channel, message,
                    action, target);
}

SVGAnimationBinding MakePlanBinding(const SVGAnimationDriver& driver, const Animation* animation,
                                    const Node* target, const Channel* channel,
                                    size_t channelOrdinal) {
  SVGAnimationBinding binding = {};
  binding.channel = channel;
  binding.animation = animation;
  binding.timeline = driver.timeline;
  binding.contextDoc = driver.contextDoc;
  binding.instancePath = driver.instancePath;
  binding.driverOrdinal = driver.driverOrdinal;
  binding.writeOrdinal = channelOrdinal;
  if (target != nullptr && target->nodeType() == NodeType::Layer && driver.actors != nullptr &&
      driver.runtimeBinding != nullptr) {
    auto* layer = static_cast<const Layer*>(target);
    auto copies = driver.actors->layerCopies.find(layer);
    auto endpoint = driver.runtimeBinding->get<tgfx::Layer>(layer);
    if (copies != driver.actors->layerCopies.end()) {
      for (size_t i = 0; i < copies->second.size(); i++) {
        if (copies->second[i] == endpoint) {
          binding.targetLayerCopy = i;
          break;
        }
      }
    }
  }
  binding.offsetUs = driver.offsetUs;
  binding.playing = driver.playing;
  return binding;
}

void AddPlanCandidate(SVGAnimationPlan::NodeBindings* nodes, const SVGAnimationDriver& driver,
                      const Node* target, const Channel* channel, size_t channelOrdinal) {
  if (nodes == nullptr || target == nullptr || channel == nullptr) {
    return;
  }
  (*nodes)[target].push_back(
      MakePlanBinding(driver, driver.animation, target, channel, channelOrdinal));
}

bool ImageReferencesExist(const Channel* channel, const SVGAnimationDriver& driver,
                          std::string* reason) {
  if (channel == nullptr || channel->valueType() != ChannelValueType::ImageRef) {
    return true;
  }
  SVGAnimationBinding binding;
  binding.animation = driver.animation;
  binding.timeline = driver.timeline;
  binding.offsetUs = driver.offsetUs;
  binding.playing = driver.playing;
  auto clock = SVGTrackCompiler::Clock(binding);
  std::vector<double> frames;
  if (!SVGTrackCompiler::CollectReachableFrames(channel, clock, &frames)) {
    *reason = "ImageRef source clock or reachable events are invalid";
    return false;
  }
  for (auto frame : frames) {
    auto value = SVGTrackCompiler::Evaluate(channel, frame);
    const auto* reference = std::get_if<ImageRef>(&value);
    const auto* resource =
        reference != nullptr ? driver.contextDoc->findNode(reference->id) : nullptr;
    if (resource == nullptr || resource->nodeType() != NodeType::Image) {
      *reason = "reachable ImageRef does not identify an Image resource";
      return false;
    }
  }
  return true;
}

template <typename T>
bool KeysAreConstant(const Channel* channel, const KeyValue& authored) {
  const auto* value = std::get_if<T>(&authored);
  if (value == nullptr) {
    return false;
  }
  const auto& keys = static_cast<const TypedChannel<T>*>(channel)->keyframes;
  if (keys.empty()) {
    return T{} == *value;
  }
  for (const auto& key : keys) {
    if (key.value != *value) {
      return false;
    }
  }
  return true;
}

// Equal scalar or discrete keys prove a constant for every easing and both clock directions.
// Matrix decomposition can change even equal keys, so it needs its own representation proof.
bool IsNoOpChannel(const Node* target, const Channel* channel) {
  if (target == nullptr || channel == nullptr) {
    return false;
  }
  const auto* definition = FindChannelDef(target->nodeType(), channel->name);
  if (definition == nullptr || definition->access == nullptr) {
    return false;
  }
  KeyValue authored = {};
  if (!definition->access(const_cast<Node*>(target), &authored, nullptr)) {
    return false;
  }
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      return KeysAreConstant<float>(channel, authored);
    case ChannelValueType::Bool:
      return KeysAreConstant<bool>(channel, authored);
    case ChannelValueType::Int:
      return KeysAreConstant<int>(channel, authored);
    case ChannelValueType::String:
      return KeysAreConstant<std::string>(channel, authored);
    case ChannelValueType::ImageRef:
      return KeysAreConstant<ImageRef>(channel, authored);
    case ChannelValueType::Color:
      return KeysAreConstant<Color>(channel, authored);
    default:
      return false;
  }
}

static bool ScalarTrackUpperBound(const Channel* channel, double staticValue, double* bound);

bool ScalarNeverPositive(const std::vector<SVGAnimationDriver>& drivers,
                         const std::string& instancePath, const Node* target, const char* name,
                         float authored) {
  const Channel* effective = nullptr;
  const SVGAnimationDriver* actor = nullptr;
  for (const auto& driver : drivers) {
    if (driver.instancePath != instancePath || driver.animation == nullptr) {
      continue;
    }
    for (const auto* object : driver.animation->objects) {
      if (object == nullptr || object->target != target->id) {
        continue;
      }
      for (const auto* channel : object->channels) {
        if (channel != nullptr && channel->name == name) {
          effective = channel;
          actor = &driver;
        }
      }
    }
  }
  if (effective == nullptr) {
    return authored <= 0;
  }
  if (effective->valueType() != ChannelValueType::Float) {
    return false;
  }
  if (!actor->playing) {
    SVGAnimationBinding binding;
    binding.animation = actor->animation;
    binding.timeline = actor->timeline;
    binding.offsetUs = actor->offsetUs;
    binding.playing = false;
    auto frame = SVGTrackCompiler::Clock(binding).contentFrame(0);
    return std::get<float>(SVGTrackCompiler::Evaluate(effective, frame)) <= 0;
  }
  double bound = 0;
  return ScalarTrackUpperBound(effective, 0, &bound) && bound <= 0;
}

bool InactiveNoise(const std::vector<SVGAnimationDriver>& drivers, const SVGAnimationDriver& driver,
                   const Node* target) {
  if (target->nodeType() != NodeType::NoiseStyle && target->nodeType() != NodeType::NoiseFilter) {
    return false;
  }
  auto density = target->nodeType() == NodeType::NoiseStyle
                     ? static_cast<const NoiseStyle*>(target)->density
                     : static_cast<const NoiseFilter*>(target)->density;
  auto opacity = target->nodeType() == NodeType::NoiseStyle
                     ? static_cast<const NoiseStyle*>(target)->opacity
                     : static_cast<const NoiseFilter*>(target)->opacity;
  auto mode = target->nodeType() == NodeType::NoiseStyle
                  ? static_cast<const NoiseStyle*>(target)->mode
                  : static_cast<const NoiseFilter*>(target)->mode;
  return ScalarNeverPositive(drivers, driver.instancePath, target, "density", density) ||
         (mode == NoiseMode::Multi &&
          ScalarNeverPositive(drivers, driver.instancePath, target, "opacity", opacity));
}

bool SetTextHoldReason(std::string* reason, const std::string& message) {
  if (reason != nullptr) {
    *reason = message;
  }
  return false;
}

std::string TextHoldNodeName(const Text* target) {
  if (target == nullptr || target->id.empty()) {
    return "(unnamed)";
  }
  return target->id;
}

}  // namespace

bool ValidateSVGTextTextHold(const Text* target, const SVGAnimationBinding& binding,
                             std::string* reason) {
  if (reason != nullptr) {
    reason->clear();
  }
  if (target == nullptr || target->nodeType() != NodeType::Text) {
    return SetTextHoldReason(reason, "Text.text animation requires a Text target.");
  }
  const auto name = TextHoldNodeName(target);
  if (binding.channel == nullptr || binding.channel->name != "text" ||
      binding.channel->valueType() != ChannelValueType::String || binding.animation == nullptr) {
    return SetTextHoldReason(
        reason, "Text.text animation on '" + name + "' has no typed string channel or animation.");
  }
  if (!target->glyphRuns.empty()) {
    return SetTextHoldReason(
        reason, "Text.text animation on '" + name + "' cannot reshape authored GlyphRun content.");
  }
  if (target->hasConstraints() || std::isfinite(target->width) || std::isfinite(target->height)) {
    return SetTextHoldReason(reason, "Text.text animation on '" + name +
                                         "' is inside a constrained or fixed-size layout.");
  }
  if (!std::isfinite(target->fontSize) || target->fontSize <= 0.0f) {
    return SetTextHoldReason(reason, "Text.text animation on '" + name +
                                         "' has a non-positive or non-finite font size.");
  }
  const float renderSize = target->renderFontSize();
  if (!std::isfinite(renderSize) || renderSize <= 0.0f ||
      std::fabs(renderSize - target->fontSize) > 1e-4f * std::max(1.0f, target->fontSize)) {
    return SetTextHoldReason(
        reason, "Text.text animation on '" + name + "' cannot preserve layout-scaled text.");
  }
  const Point origin = target->renderPosition();
  if (!std::isfinite(origin.x) || !std::isfinite(origin.y)) {
    return SetTextHoldReason(reason,
                             "Text.text animation on '" + name + "' has no finite runtime origin.");
  }
  if (binding.animation->loop != LoopMode::Once) {
    return SetTextHoldReason(
        reason, "Text.text animation on '" + name + "' requires a once animation clock.");
  }
  if (!binding.playing || binding.offsetUs != 0) {
    return SetTextHoldReason(reason, "Text.text animation on '" + name +
                                         "' requires a playing forward clock with zero offset.");
  }
  if (binding.timeline != nullptr &&
      (binding.timeline->evaluationOffset != 0 || !binding.timeline->playing)) {
    return SetTextHoldReason(reason, "Text.text animation on '" + name +
                                         "' timeline must start at frame zero while playing.");
  }
  SVGTrackClock clock = SVGTrackCompiler::Clock(binding);
  int64_t durationUs = 0;
  int64_t offsetUs = 0;
  if (!clock.resolve(&durationUs, &offsetUs) || durationUs <= 0 || offsetUs != 0 ||
      clock.loop != LoopMode::Once || !clock.playing || clock.repeatStartUs != 0 ||
      clock.evaluationOffset != 0 || !std::isfinite(clock.frameRate) || clock.frameRate <= 0.0f) {
    return SetTextHoldReason(
        reason, "Text.text animation on '" + name + "' has an invalid forward zero-offset clock.");
  }
  const auto* channel = static_cast<const TypedChannel<std::string>*>(binding.channel);
  const auto& keys = channel->keyframes;
  if (keys.size() < 2) {
    return SetTextHoldReason(
        reason, "Text.text animation on '" + name + "' requires at least two hold keyframes.");
  }
  const double durationFrames = static_cast<double>(binding.animation->duration);
  for (size_t index = 0; index < keys.size(); ++index) {
    const auto& key = keys[index];
    if (key.interpolation != KeyframeInterpolationType::Hold &&
        key.interpolation != KeyframeInterpolationType::None) {
      return SetTextHoldReason(
          reason, "Text.text animation on '" + name + "' only supports hold keyframes.");
    }
    if (key.time < 0 || static_cast<double>(key.time) > durationFrames) {
      return SetTextHoldReason(reason, "Text.text animation on '" + name +
                                           "' has a key outside the animation duration.");
    }
    if (index == 0 && key.time != 0) {
      return SetTextHoldReason(
          reason, "Text.text animation on '" + name + "' must start with a key at frame zero.");
    }
    if (index > 0 && key.time <= keys[index - 1].time) {
      return SetTextHoldReason(
          reason, "Text.text animation on '" + name + "' requires strictly increasing key times.");
    }
    if (key.value.find('\n') != std::string::npos || key.value.find('\r') != std::string::npos) {
      return SetTextHoldReason(
          reason, "Text.text animation on '" + name + "' cannot switch multiline text content.");
    }
  }
  return true;
}

bool SVGAnimationPlan::IsTransformChannel(NodeType type, const std::string& name) {
  auto descriptor = DescribeSVGChannel(type, name);
  return descriptor.consumer == SVGChannelConsumer::LayerPose ||
         descriptor.consumer == SVGChannelConsumer::GroupPose;
}

bool SVGAnimationPlan::SupportsChannel(NodeType type, const std::string& name) {
  return IsSVGChannelSupported(type, name);
}

bool SVGAnimationPlan::SelectRootDrivers(PAGXDocument* document, RuntimeBinding* binding,
                                         const SVGAnimationOptions& options,
                                         std::vector<std::string>* warnings,
                                         std::vector<SVGAnimationDriver>* drivers,
                                         std::vector<SVGDiagnostic>* diagnostics) {
  if (document == nullptr || drivers == nullptr) {
    return false;
  }
  bool selected = false;
  SVGAnimationDriver driver = {};
  driver.contextDoc = document;
  driver.runtimeBinding = binding;
  driver.instancePath = "root";
  for (size_t ordinal = 0; ordinal < document->animations.size(); ordinal++) {
    auto* node = document->animations[ordinal];
    if (node == nullptr ||
        (node->nodeType() != NodeType::Animation && node->nodeType() != NodeType::StateMachine)) {
      continue;
    }
    if (options.selection == SVGAnimationSelection::Named &&
        (node->nodeType() != NodeType::Animation || node->id != options.animationId)) {
      continue;
    }
    if (options.selection == SVGAnimationSelection::All &&
        node->nodeType() != NodeType::Animation) {
      continue;
    }
    selected = true;
    if (node->nodeType() == NodeType::StateMachine) {
      AddWarning(warnings, driver, "The default root timeline is a host-driven StateMachine.");
      if (diagnostics != nullptr) {
        SVGDiagnostic diagnostic = {};
        diagnostic.reasonCode = "state-machine-selected";
        diagnostic.instancePath = "root";
        diagnostic.nodeId = node->id;
        diagnostic.channelOrOutput = "animation";
        diagnostic.outputClass = "none";
        diagnostic.stateSource = "template-static";
        diagnostic.message = "The default root timeline is a host-driven StateMachine.";
        diagnostic.action = options.policy == SVGAnimationPolicy::Strict
                                ? SVGDiagnosticAction::Rejected
                                : SVGDiagnosticAction::Frozen;
        diagnostics->push_back(std::move(diagnostic));
      }
      if (options.policy == SVGAnimationPolicy::Strict) {
        return false;
      }
    } else {
      driver.animation = static_cast<Animation*>(node);
      driver.timeline = nullptr;
      driver.offsetUs = 0;
      driver.playing = true;
      driver.driverOrdinal = ordinal;
      drivers->push_back(driver);
    }
    if (options.selection != SVGAnimationSelection::All) {
      break;
    }
  }
  if (!selected && options.selection == SVGAnimationSelection::Named) {
    AddWarning(
        warnings, driver,
        "The named animation '" + options.animationId + "' is not a declared root Animation.");
    return false;
  }
  return true;
}

std::unique_ptr<SVGAnimationPlan> SVGAnimationPlan::Build(PAGXDocument* document,
                                                          std::vector<std::string>* warnings,
                                                          const SVGAnimationOptions& options,
                                                          std::vector<SVGDiagnostic>* diagnostics) {
  if (document == nullptr) {
    return std::unique_ptr<SVGAnimationPlan>(new SVGAnimationPlan());
  }
  std::vector<SVGAnimationDriver> drivers = {};
  bool valid = document->isLayoutApplied();
  LayerBuildResult actors = {};
  if (valid) {
    actors = LayerBuilder::BuildForRuntime(document, true);
    valid = actors.root != nullptr &&
            SelectRootDrivers(document, &actors.binding, options, warnings, &drivers);
  }
  for (auto& driver : drivers) {
    driver.actors = &actors;
  }
  auto plan = Build(drivers, warnings, options, diagnostics);
  plan->_rejected = plan->_rejected || !valid;
  return plan;
}

std::unique_ptr<SVGAnimationPlan> SVGAnimationPlan::Build(
    const std::vector<SVGAnimationDriver>& drivers, std::vector<std::string>* warnings,
    const SVGAnimationOptions& options, std::vector<SVGDiagnostic>* diagnostics) {
  auto plan = std::unique_ptr<SVGAnimationPlan>(new SVGAnimationPlan());
  bool strict = options.policy == SVGAnimationPolicy::Strict;
  for (const auto& driver : drivers) {
    auto* animation = driver.animation;
    if (animation == nullptr || driver.contextDoc == nullptr || driver.runtimeBinding == nullptr) {
      plan->_rejected = true;
      auto message = std::string("animation actor is missing its definition, context or binding.");
      AddWarning(warnings, driver, message);
      AddPlanDiagnostic(diagnostics, driver, "animation-rejected", "animation", message,
                        SVGDiagnosticAction::Rejected);
      continue;
    }
    if (!driver.contextDoc->isLayoutApplied()) {
      plan->_rejected = true;
      auto message = std::string("animation actor lacks its source layout products.");
      AddWarning(warnings, driver, message);
      AddPlanDiagnostic(diagnostics, driver, "animation-rejected", "layout", message,
                        SVGDiagnosticAction::Rejected);
      continue;
    }
    int64_t durationUs = 0;
    if (!AnimationDurationUs(animation, &durationUs) || durationUs <= 0) {
      plan->_skippedAnimations++;
      plan->_rejected = plan->_rejected || strict;
      auto message =
          "animation '" + animation->id + "' has a non-positive duration or invalid timing.";
      AddWarning(warnings, driver, message);
      AddPlanDiagnostic(diagnostics, driver, strict ? "animation-rejected" : "animation-frozen",
                        "animation", message,
                        strict ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen);
      continue;
    }
    // The whole clock, including the frame rate and the offset fold, is validated once at the
    // dependency boundary so no output representation can reach a later timing failure.
    int64_t resolvedDurationUs = 0;
    int64_t resolvedOffsetUs = 0;
    if (!SVGTrackCompiler::Clock(animation, driver.timeline)
             .resolve(&resolvedDurationUs, &resolvedOffsetUs)) {
      plan->_skippedAnimations++;
      plan->_rejected = plan->_rejected || strict;
      auto message = "animation '" + animation->id +
                     "' has a frame rate or evaluation offset that cannot form a valid clock.";
      AddWarning(warnings, driver, message);
      AddPlanDiagnostic(diagnostics, driver, strict ? "animation-rejected" : "animation-frozen",
                        "animation", message,
                        strict ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen);
      continue;
    }
    for (const auto* object : animation->objects) {
      if (object == nullptr) {
        continue;
      }
      auto* target = driver.contextDoc->findNode(object->target);
      for (const auto* channel : object->channels) {
        std::string reason = {};
        if (channel != nullptr && (!ValidateAnimationChannel(target, channel, &reason) ||
                                   (target != nullptr && driver.runtimeBinding->contains(target) &&
                                    !ImageReferencesExist(channel, driver, &reason)))) {
          // A typed payload that violates its own schema is invalid input, not an unsupported
          // output, so BestEffort does not rescue it.
          plan->_rejected = true;
          auto message =
              "channel '" + channel->name + "' on '" + object->target + "' is invalid: " + reason;
          AddWarning(warnings, driver, message);
          AddPlanDiagnostic(diagnostics, driver, "animation-rejected", channel->name, message,
                            SVGDiagnosticAction::Rejected, target);
        }
      }
      if (target == nullptr) {
        plan->_rejected = plan->_rejected || strict;
        auto message = "animation '" + animation->id + "' target '" + object->target +
                       "' is missing from its context document.";
        AddWarning(warnings, driver, message);
        AddPlanDiagnostic(diagnostics, driver, strict ? "animation-rejected" : "animation-frozen",
                          object->target, message,
                          strict ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen);
      } else if (!driver.runtimeBinding->contains(target) &&
                 IsMountedInScope(target, driver.actors)) {
        plan->_rejected = plan->_rejected || strict;
        auto message = "animation '" + animation->id + "' target '" + object->target +
                       "' is mounted in this scope but has no runtime binding.";
        AddWarning(warnings, driver, message);
        AddPlanDiagnostic(
            diagnostics, driver, strict ? "animation-rejected" : "animation-frozen", object->target,
            message, strict ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen, target);
      }
    }
    auto targets = ResolveAnimationTargets(animation, driver.runtimeBinding, driver.contextDoc);
    size_t writeOrdinal = 0;
    for (const auto& target : targets) {
      for (const auto* channel : target.second) {
        size_t channelOrdinal = writeOrdinal++;
        if (target.first->nodeType() == NodeType::Layer &&
            IsLayerChannelMaskedByStaticTransform(static_cast<const Layer*>(target.first),
                                                  channel->name)) {
          continue;
        }
        if (!driver.runtimeBinding->hasWriter(target.first, channel->name)) {
          plan->_rejected = plan->_rejected || strict;
          auto message = "channel '" + channel->name + "' on '" + target.first->id +
                         "' has no effective runtime writer for its output dependency.";
          AddWarning(warnings, driver, message);
          AddPlanDiagnostic(diagnostics, driver, strict ? "animation-rejected" : "animation-frozen",
                            channel->name, message,
                            strict ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen,
                            target.first);
          continue;
        }
        bool degenerateGradientChannel = false;
        if (target.first->nodeType() == NodeType::LinearGradient) {
          const auto* gradient = static_cast<const LinearGradient*>(target.first);
          float dx = gradient->endPoint.x - gradient->startPoint.x;
          float dy = gradient->endPoint.y - gradient->startPoint.y;
          if (dx * dx + dy * dy < 1e-8f &&
              (channel->name == "startPoint.x" || channel->name == "startPoint.y" ||
               channel->name == "endPoint.x" || channel->name == "endPoint.y")) {
            degenerateGradientChannel = true;
          }
        } else if (target.first->nodeType() == NodeType::RadialGradient) {
          const auto* gradient = static_cast<const RadialGradient*>(target.first);
          if (gradient->radius >= 0.0f && gradient->radius < 1e-4f &&
              (channel->name == "center.x" || channel->name == "center.y" ||
               channel->name == "radius")) {
            degenerateGradientChannel = true;
          }
        }
        if (degenerateGradientChannel) {
          auto message = "gradient '" + target.first->id +
                         "' is degenerate before the animation; channel '" + channel->name +
                         "' is frozen to its static endpoint color.";
          if (strict) {
            plan->_rejected = true;
            if (!IsNoOpChannel(target.first, channel)) {
              AddPlanCandidate(&plan->_instanceCandidates[driver.instancePath], driver,
                               target.first, channel, channelOrdinal);
            }
            AddWarning(warnings, driver, message);
            AddPlanDiagnostic(diagnostics, driver, "animation-rejected", channel->name, message,
                              SVGDiagnosticAction::Rejected, target.first);
            continue;
          }
          AddWarning(warnings, driver, message);
          AddPlanDiagnostic(diagnostics, driver, "animation-frozen", channel->name, message,
                            SVGDiagnosticAction::Frozen, target.first);
        }
        auto descriptor = DescribeSVGChannel(target.first->nodeType(), channel->name);
        if (target.first->nodeType() == NodeType::BlendFilter && channel->name == "color" &&
            BlendModeToFEBlendString(static_cast<const BlendFilter*>(target.first)->blendMode) ==
                nullptr) {
          plan->_rejected = plan->_rejected || strict;
          auto message = "channel 'color' on '" + target.first->id +
                         "' has no feBlend equivalent for its Plus blend mode; that composition "
                         "is class B.";
          if (!IsNoOpChannel(target.first, channel) &&
              !InactiveNoise(drivers, driver, target.first)) {
            AddPlanCandidate(&plan->_instanceCandidates[driver.instancePath], driver, target.first,
                             channel, channelOrdinal);
          }
          AddWarning(warnings, driver, message);
          AddPlanDiagnostic(diagnostics, driver, strict ? "animation-rejected" : "animation-frozen",
                            channel->name, message,
                            strict ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen,
                            target.first);
          continue;
        }
        std::string reason;
        if (!ValidateSVGChannelOutput(descriptor, descriptor.consumer, descriptor.representation,
                                      channel->valueType(), &reason)) {
          if (IsNoOpChannel(target.first, channel) ||
              InactiveNoise(drivers, driver, target.first)) {
            continue;
          }
          AddPlanCandidate(&plan->_instanceCandidates[driver.instancePath], driver, target.first,
                           channel, channelOrdinal);
          auto message = "channel '" + channel->name + "' on '" + target.first->id + "'";
          if (descriptor.capability == SVGCapabilityClass::Baked) {
            message += " requires a finite-scene bake (class B), which is disabled.";
            SVGDiagnostic deferred = {};
            deferred.reasonCode = strict ? "animation-rejected" : "animation-frozen";
            deferred.instancePath = driver.instancePath;
            deferred.nodeId = target.first->id;
            deferred.sourceLine = target.first->sourceLine;
            deferred.channelOrOutput = channel->name;
            deferred.outputClass = strict ? "none" : "native";
            deferred.stateSource = "template-static";
            deferred.message = message;
            deferred.action = strict ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen;
            if (!strict) {
              deferred.consumedRangeOrFreezeTime = "template-static:t=0";
            }
            plan->_deferredDiagnostics[driver.instancePath][target.first].push_back(
                std::move(deferred));
            plan->_deferredCandidateCount++;
            continue;
          }
          plan->_rejected = plan->_rejected || strict;
          message += " has no SMIL equivalent for its output dependency";
          if (!descriptor.note.empty()) {
            message += " (" + descriptor.note + ")";
          }
          message += ".";
          AddWarning(warnings, driver, message);
          AddPlanDiagnostic(diagnostics, driver, strict ? "animation-rejected" : "animation-frozen",
                            channel->name, message,
                            strict ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen,
                            target.first);
          continue;
        }
        auto& bindings = plan->_instanceBindings[driver.instancePath][target.first];
        bindings.push_back(
            MakePlanBinding(driver, animation, target.first, channel, channelOrdinal));
        plan->_bindingCount++;
      }
    }
  }
  for (auto scope = plan->_instanceBindings.begin(); scope != plan->_instanceBindings.end();
       ++scope) {
    auto& nodes = scope->second;
    for (auto node = nodes.begin(); node != nodes.end();) {
      if (node->first == nullptr || node->first->nodeType() != NodeType::Text) {
        ++node;
        continue;
      }
      size_t textCount = 0;
      const SVGAnimationBinding* textBinding = nullptr;
      for (const auto& binding : node->second) {
        if (binding.channel != nullptr && binding.channel->name == "text") {
          ++textCount;
          textBinding = &binding;
        }
      }
      if (textCount == 0) {
        ++node;
        continue;
      }
      std::string reason;
      if (textCount != 1) {
        reason = "channel 'text' on '" + node->first->id + "' has " + std::to_string(textCount) +
                 " ordered bindings; a single independent Text.text hold driver is supported.";
      } else if (!ValidateSVGTextTextHold(static_cast<const Text*>(node->first), *textBinding,
                                          &reason)) {
        reason = "channel 'text' on '" + node->first->id + "' is not representable: " + reason;
      }
      if (reason.empty()) {
        ++node;
        continue;
      }
      const Animation* failedAnimation = textBinding == nullptr ? nullptr : textBinding->animation;
      const Node* failedTarget = node->first;
      size_t removed = 0;
      auto& candidates = plan->_instanceCandidates[scope->first][node->first];
      for (auto binding = node->second.begin(); binding != node->second.end();) {
        if (binding->channel != nullptr && binding->channel->name == "text") {
          candidates.push_back(*binding);
          binding = node->second.erase(binding);
          ++removed;
        } else {
          ++binding;
        }
      }
      plan->_bindingCount = plan->_bindingCount > removed ? plan->_bindingCount - removed : 0;
      plan->_rejected = plan->_rejected || strict;
      AddWarning(warnings, scope->first, reason);
      AddPlanDiagnostic(diagnostics, scope->first, failedAnimation,
                        strict ? "animation-rejected" : "animation-frozen", "text", reason,
                        strict ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen,
                        failedTarget);
      if (node->second.empty()) {
        node = nodes.erase(node);
      } else {
        ++node;
      }
    }
  }
  return plan;
}

const SVGAnimationPlan::NodeBindings& SVGAnimationPlan::AllBindings() const {
  static const NodeBindings Empty = {};
  auto iter = _instanceBindings.find("root");
  return iter == _instanceBindings.end() ? Empty : iter->second;
}

const SVGAnimationPlan::NodeBindings& SVGAnimationPlan::AllCandidateBindings() const {
  static const NodeBindings Empty = {};
  auto iter = _instanceCandidates.find("root");
  return iter == _instanceCandidates.end() ? Empty : iter->second;
}

const std::vector<SVGAnimationBinding>* SVGAnimationPlan::CandidateBindingsFor(
    const std::string& instancePath, const Node* node) const {
  auto scope = _instanceCandidates.find(instancePath);
  if (scope == _instanceCandidates.end() || node == nullptr) {
    return nullptr;
  }
  auto iter = scope->second.find(node);
  return iter == scope->second.end() ? nullptr : &iter->second;
}

const std::vector<SVGDiagnostic>* SVGAnimationPlan::DeferredDiagnosticsFor(
    const std::string& instancePath, const Node* node) const {
  auto scope = _deferredDiagnostics.find(instancePath);
  if (scope == _deferredDiagnostics.end() || node == nullptr) {
    return nullptr;
  }
  auto iter = scope->second.find(node);
  return iter == scope->second.end() ? nullptr : &iter->second;
}

namespace {

// The signed value controls, not an unsigned easing maximum, bound rising and falling tracks.
static bool ScalarTrackUpperBound(const Channel* channel, double staticValue, double* bound) {
  double maximum = staticValue;
  auto* typed = channel == nullptr ? nullptr : static_cast<const TypedChannel<float>*>(channel);
  if (typed == nullptr || typed->keyframes.empty()) {
    *bound = maximum;
    return std::isfinite(maximum);
  }
  for (const auto& keyframe : typed->keyframes) {
    maximum = std::max(maximum, static_cast<double>(keyframe.value));
  }
  for (size_t index = 0; index + 1 < typed->keyframes.size(); index++) {
    const auto& left = typed->keyframes[index];
    const auto& right = typed->keyframes[index + 1];
    if (left.interpolation == KeyframeInterpolationType::Bezier && left.time < right.time) {
      double first = left.value;
      double delta = static_cast<double>(right.value) - first;
      maximum =
          std::max({maximum, first + delta * left.bezierOut.y, first + delta * right.bezierIn.y});
    }
  }
  *bound = maximum;
  return std::isfinite(maximum);
}

}  // namespace

float SVGAnimationPlan::MaxRepeaterCopies(const std::string& instancePath,
                                          const Repeater* repeater) const {
  if (repeater == nullptr) {
    return 0.0f;
  }
  const auto* binding =
      instancePath.empty() ? Find(repeater, "copies") : Find(instancePath, repeater, "copies");
  if (binding == nullptr || binding->channel == nullptr || binding->animation == nullptr) {
    return repeater->copies;
  }
  double maximum = repeater->copies;
  if (!ScalarTrackUpperBound(binding->channel, repeater->copies, &maximum)) {
    return -1.0f;
  }
  maximum = std::max(maximum, static_cast<double>(repeater->copies));
  if (!std::isfinite(maximum) || maximum < 0.0 ||
      std::ceil(maximum) > std::numeric_limits<int>::max()) {
    return -1.0f;
  }
  return static_cast<float>(std::ceil(maximum));
}

const std::vector<SVGAnimationBinding>* SVGAnimationPlan::BindingsFor(const Node* node) const {
  return BindingsFor("root", node);
}

const std::vector<SVGAnimationBinding>* SVGAnimationPlan::BindingsFor(
    const std::string& instancePath, const Node* node) const {
  auto scope = _instanceBindings.find(instancePath);
  if (scope == _instanceBindings.end() || node == nullptr) {
    return nullptr;
  }
  auto iter = scope->second.find(node);
  return iter == scope->second.end() ? nullptr : &iter->second;
}

const SVGAnimationBinding* SVGAnimationPlan::Find(const Node* node, const char* name) const {
  return Find("root", node, name);
}

const SVGAnimationBinding* SVGAnimationPlan::Find(const std::string& instancePath, const Node* node,
                                                  const char* name) const {
  auto* list = BindingsFor(instancePath, node);
  const SVGAnimationBinding* result = nullptr;
  if (list != nullptr && name != nullptr) {
    for (const auto& binding : *list) {
      if (binding.channel->name == name) {
        result = &binding;
      }
    }
  }
  return result;
}

bool SVGAnimationPlan::HasVisibilityAnimation(const std::string& instancePath,
                                              const Node* node) const {
  return Find(instancePath, node, "visible") != nullptr;
}

bool SVGAnimationPlan::HasTransformAnimation(const std::string& instancePath,
                                             const Node* node) const {
  auto* list = BindingsFor(instancePath, node);
  if (list != nullptr) {
    for (const auto& binding : *list) {
      if (IsTransformChannel(node->nodeType(), binding.channel->name)) {
        return true;
      }
    }
  }
  return false;
}

bool SVGAnimationPlan::HasAlphaAnimation(const std::string& instancePath, const Node* node) const {
  return Find(instancePath, node, "alpha") != nullptr;
}

bool SVGAnimationPlan::HasPainterAnimation(const std::string& instancePath, const Node* fill,
                                           const Node* stroke) const {
  if (fill != nullptr &&
      (BindingsFor(instancePath, fill) != nullptr ||
       (fill->nodeType() == NodeType::Fill &&
        BindingsFor(instancePath, static_cast<const Fill*>(fill)->color) != nullptr))) {
    return true;
  }
  return stroke != nullptr &&
         (BindingsFor(instancePath, stroke) != nullptr ||
          (stroke->nodeType() == NodeType::Stroke &&
           BindingsFor(instancePath, static_cast<const Stroke*>(stroke)->color) != nullptr));
}

}  // namespace pagx
