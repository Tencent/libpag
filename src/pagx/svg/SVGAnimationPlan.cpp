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
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/svg/SVGCoverageLedger.h"
#include "pagx/svg/SVGTrackCompiler.h"
#include "pagx/utils/LayerTransformUtils.h"
#include "renderer/LayerBuilder.h"

namespace pagx {

namespace {

void AddWarning(std::vector<std::string>* warnings, const SVGAnimationDriver& driver,
                const std::string& message) {
  if (warnings != nullptr) {
    warnings->push_back(driver.instancePath + ": " + message);
  }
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

void AddPlanDiagnostic(std::vector<SVGDiagnostic>* diagnostics, const SVGAnimationDriver& driver,
                       const char* code, const std::string& channel, const std::string& message,
                       SVGDiagnosticAction action, const Node* target = nullptr) {
  if (diagnostics == nullptr) {
    return;
  }
  SVGDiagnostic diagnostic = {};
  diagnostic.reasonCode = code;
  diagnostic.instancePath = driver.instancePath;
  diagnostic.nodeId = target != nullptr
                          ? target->id
                          : (driver.animation != nullptr ? driver.animation->id : std::string());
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

// A channel whose every keyframe equals the target's authored value has no effective contribution.
// tgfx applies the same value, so SMIL can omit the track instead of rejecting the whole export.
bool IsNoOpChannel(const Node* target, const Channel* channel, double duration) {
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
  std::vector<double> frames = {};
  if (!SVGTrackCompiler::CollectFrames(channel, duration, &frames) || frames.empty()) {
    return false;
  }
  for (auto frame : frames) {
    if (SVGTrackCompiler::Evaluate(channel, frame) != authored) {
      return false;
    }
  }
  return true;
}

const AnimationTimeline* FindRootTimeline(const std::vector<Layer*>& layers,
                                          const Animation* animation) {
  for (const auto* layer : layers) {
    // A Composition slot's timelines drive that instance's animations, not root animations that
    // happen to share the id.
    if (layer == nullptr || layer->composition != nullptr) {
      continue;
    }
    for (const auto& timeline : layer->timelines) {
      if (timeline == nullptr || timeline->timelineType() != TimelineType::Animation) {
        continue;
      }
      const auto* animationTimeline = static_cast<const AnimationTimeline*>(timeline.get());
      if (animationTimeline->animationId == animation->id) {
        return animationTimeline;
      }
    }
    auto* nested = FindRootTimeline(layer->children, animation);
    if (nested != nullptr) {
      return nested;
    }
  }
  return nullptr;
}

bool IsLayerTransformChannel(const std::string& name) {
  return name == "matrix" || name == "x" || name == "y" || name == "rotation.z" ||
         name == "scale.x" || name == "scale.y" || name == "skew.x" || name == "skew.y" ||
         name == "anchor.x" || name == "anchor.y";
}

bool IsGroupTransformChannel(const std::string& name) {
  return name == "position.x" || name == "position.y" || name == "anchor.x" || name == "anchor.y" ||
         name == "rotation" || name == "scale.x" || name == "scale.y" || name == "skew" ||
         name == "skewAxis";
}

}  // namespace

bool SVGAnimationPlan::IsTransformChannel(NodeType type, const std::string& name) {
  return type == NodeType::Layer ? IsLayerTransformChannel(name)
                                 : (type == NodeType::Group || type == NodeType::TextBox) &&
                                       IsGroupTransformChannel(name);
}

bool SVGAnimationPlan::SupportsChannel(NodeType type, const std::string& name) {
  return IsSVGChannelSupported(type, name);
}

bool SVGAnimationPlan::SelectRootDrivers(PAGXDocument* document, RuntimeBinding* binding,
                                         const SVGAnimationOptions& options,
                                         std::vector<std::string>* warnings,
                                         std::vector<SVGAnimationDriver>* drivers,
                                         std::vector<SVGDiagnostic>* diagnostics) {
  if (document == nullptr || binding == nullptr || drivers == nullptr) {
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
        diagnostic.stateSource = "export-session";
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
      auto* animation = static_cast<Animation*>(node);
      auto* timeline = FindRootTimeline(document->layers, animation);
      int64_t offsetUs = 0;
      if (timeline != nullptr &&
          !FramesToUsChecked(timeline->evaluationOffset, animation->frameRate, &offsetUs)) {
        AddWarning(
            warnings, driver,
            "animation '" + animation->id + "' has an evaluation offset outside safe bounds.");
        return false;
      }
      driver.animation = animation;
      driver.timeline = timeline;
      driver.offsetUs = offsetUs;
      driver.playing = timeline == nullptr || timeline->playing;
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
        if (channel != nullptr && !ValidateAnimationChannel(target, channel, &reason)) {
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
        if (!SupportsChannel(target.first->nodeType(), channel->name)) {
          if (IsNoOpChannel(target.first, channel, static_cast<double>(animation->duration))) {
            continue;
          }
          plan->_rejected = plan->_rejected || strict;
          auto descriptor = DescribeSVGChannel(target.first->nodeType(), channel->name);
          std::string reason;
          if (descriptor.capability == SVGCapabilityClass::Baked) {
            reason = " requires a finite-scene bake (class B), which is disabled.";
          } else {
            reason = " has no SMIL equivalent for its output dependency";
            if (!descriptor.note.empty()) {
              reason += " (" + descriptor.note + ")";
            }
            reason += ".";
          }
          auto message = "channel '" + channel->name + "' on '" + target.first->id + "'" + reason;
          AddWarning(warnings, driver, message);
          AddPlanDiagnostic(diagnostics, driver, strict ? "animation-rejected" : "animation-frozen",
                            channel->name, message,
                            strict ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen,
                            target.first);
          continue;
        }
        SVGAnimationBinding binding = {};
        binding.channel = channel;
        binding.animation = animation;
        binding.timeline = driver.timeline;
        binding.contextDoc = driver.contextDoc;
        binding.instancePath = driver.instancePath;
        binding.driverOrdinal = driver.driverOrdinal;
        binding.writeOrdinal = channelOrdinal;
        if (target.first->nodeType() == NodeType::Layer && driver.actors != nullptr) {
          auto* layer = static_cast<const Layer*>(target.first);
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
        auto& bindings = plan->_instanceBindings[driver.instancePath][target.first];
        bool duplicate = false;
        for (const auto& existing : bindings) {
          if (existing.channel->name == channel->name) {
            duplicate = true;
            break;
          }
        }
        if (duplicate) {
          // Every write stays in the ordered plan so the runtime still applies them in order; only
          // the SMIL projection cannot represent the conflict.
          auto message =
              "channel '" + channel->name + "' on '" + target.first->id +
              (strict ? "' is written by multiple animations; Strict rejects the conflict."
                      : "' is written by multiple animations; the last write wins.");
          AddWarning(warnings, driver, message);
          AddPlanDiagnostic(diagnostics, driver, strict ? "animation-rejected" : "animation-frozen",
                            channel->name, message,
                            strict ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen,
                            target.first);
          plan->_rejected = plan->_rejected || strict;
        }
        bindings.push_back(std::move(binding));
        plan->_bindingCount++;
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

namespace {

// Returns a rigorous upper bound for a scalar track, including Bezier easing outside [0, 1].
// The eased progress of one segment is the y component of a cubic Bezier whose control points are
// (0, 0), (x1, y1), (x2, y2) and (1, 1), so it stays inside the convex hull of those four values.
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
    double low = std::min(static_cast<double>(left.value), static_cast<double>(right.value));
    double high = std::max(static_cast<double>(left.value), static_cast<double>(right.value));
    double easedHigh = 1.0;
    if (left.interpolation == KeyframeInterpolationType::Bezier) {
      easedHigh = std::max(
          {1.0, static_cast<double>(left.bezierOut.y), static_cast<double>(left.bezierIn.y)});
    }
    maximum = std::max(maximum, low + (high - low) * easedHigh);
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
  if (!std::isfinite(maximum) || maximum < 0.0) {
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
