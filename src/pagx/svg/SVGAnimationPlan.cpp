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
#include "pagx/PAGXChannelTable.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/runtime/Matrix3DDecompose.h"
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

bool IsSupportedChannel(NodeType type, const std::string& name) {
  switch (type) {
    case NodeType::Layer:
      return name == "alpha" || name == "visible" || IsLayerTransformChannel(name);
    case NodeType::Group:
    case NodeType::TextBox:
      return name == "alpha" || IsGroupTransformChannel(name);
    case NodeType::Text:
      return name == "x" || name == "y";
    case NodeType::TrimPath:
      return name == "start" || name == "end" || name == "offset";
    case NodeType::RoundCorner:
      return name == "radius";
    case NodeType::Polystar:
      return name == "rotation" || name == "outerRadius" || name == "innerRadius" ||
             name == "outerRoundness" || name == "innerRoundness" || name == "position.x" ||
             name == "position.y";
    case NodeType::Rectangle:
      return name == "position.x" || name == "position.y" || name == "size.width" ||
             name == "size.height" || name == "roundness";
    case NodeType::Ellipse:
      return name == "position.x" || name == "position.y" || name == "size.width" ||
             name == "size.height";
    case NodeType::Fill:
      return name == "color" || name == "alpha";
    case NodeType::SolidColor:
      return name == "color";
    case NodeType::ColorStop:
      return name == "offset" || name == "color";
    case NodeType::LinearGradient:
      return name == "startPoint.x" || name == "startPoint.y" || name == "endPoint.x" ||
             name == "endPoint.y";
    case NodeType::RadialGradient:
      return name == "center.x" || name == "center.y" || name == "radius";
    case NodeType::Stroke:
      return name == "color" || name == "alpha" || name == "width" || name == "dashOffset" ||
             name == "miterLimit";
    case NodeType::BlurFilter:
      return name == "blurX" || name == "blurY";
    case NodeType::DropShadowFilter:
    case NodeType::InnerShadowFilter:
    case NodeType::DropShadowStyle:
    case NodeType::InnerShadowStyle:
      return name == "offsetX" || name == "offsetY" || name == "blurX" || name == "blurY" ||
             name == "color" || name == "spread";
    case NodeType::BlendFilter:
      return name == "color";
    case NodeType::NoiseFilter:
    case NodeType::NoiseStyle:
      return name == "size" || name == "seed" || name == "color" || name == "firstColor" ||
             name == "secondColor";
    default:
      return false;
  }
}

}  // namespace

bool SVGAnimationPlan::IsTransformChannel(NodeType type, const std::string& name) {
  return type == NodeType::Layer ? IsLayerTransformChannel(name)
                                 : (type == NodeType::Group || type == NodeType::TextBox) &&
                                       IsGroupTransformChannel(name);
}

bool SVGAnimationPlan::SupportsChannel(NodeType type, const std::string& name) {
  if (type == NodeType::Path) {
    size_t index = 0;
    bool isX = false;
    if (ParsePathPointChannel(name, &index, &isX)) {
      return true;
    }
  }
  return IsSupportedChannel(type, name);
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
                                                          const SVGAnimationOptions& options) {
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
  auto plan = Build(drivers, warnings, options);
  plan->_rejected = plan->_rejected || !valid;
  return plan;
}

std::unique_ptr<SVGAnimationPlan> SVGAnimationPlan::Build(
    const std::vector<SVGAnimationDriver>& drivers, std::vector<std::string>* warnings,
    const SVGAnimationOptions& options) {
  auto plan = std::unique_ptr<SVGAnimationPlan>(new SVGAnimationPlan());
  bool strict = options.policy == SVGAnimationPolicy::Strict;
  for (const auto& driver : drivers) {
    auto* animation = driver.animation;
    if (animation == nullptr || driver.contextDoc == nullptr || driver.runtimeBinding == nullptr) {
      plan->_rejected = true;
      AddWarning(warnings, driver,
                 "animation actor is missing its definition, context or binding.");
      continue;
    }
    int64_t durationUs = 0;
    if (!AnimationDurationUs(animation, &durationUs) || durationUs <= 0) {
      plan->_skippedAnimations++;
      plan->_rejected = plan->_rejected || strict;
      AddWarning(
          warnings, driver,
          "animation '" + animation->id + "' has a non-positive duration or invalid timing.");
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
          AddWarning(
              warnings, driver,
              "channel '" + channel->name + "' on '" + object->target + "' is invalid: " + reason);
        }
      }
      if (target == nullptr) {
        plan->_rejected = plan->_rejected || strict;
        AddWarning(warnings, driver,
                   "animation '" + animation->id + "' target '" + object->target +
                       "' is missing from its context document.");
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
          AddWarning(warnings, driver,
                     "channel '" + channel->name + "' on '" + target.first->id +
                         "' has no effective runtime writer for its output dependency.");
          continue;
        }
        if (!SupportsChannel(target.first->nodeType(), channel->name)) {
          plan->_rejected = plan->_rejected || strict;
          AddWarning(warnings, driver,
                     "channel '" + channel->name + "' on '" + target.first->id +
                         "' has no SMIL equivalent for its output dependency.");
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
          AddWarning(
              warnings, driver,
              "channel '" + channel->name + "' on '" + target.first->id +
                  (strict ? "' is written by multiple animations; Strict rejects the conflict."
                          : "' is written by multiple animations; the last write wins."));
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

bool SVGAnimationPlan::HasVisibilityAnimation(const Node* node) const {
  return Find(node, "visible") != nullptr;
}

bool SVGAnimationPlan::HasTransformAnimation(const Node* node) const {
  auto* list = BindingsFor(node);
  if (list != nullptr) {
    for (const auto& binding : *list) {
      if (IsTransformChannel(node->nodeType(), binding.channel->name)) {
        return true;
      }
    }
  }
  return false;
}

bool SVGAnimationPlan::HasAlphaAnimation(const Node* node) const {
  return Find(node, "alpha") != nullptr;
}

bool SVGAnimationPlan::HasPainterAnimation(const Node* fill, const Node* stroke) const {
  if (fill != nullptr && (BindingsFor(fill) != nullptr ||
                          (fill->nodeType() == NodeType::Fill &&
                           BindingsFor(static_cast<const Fill*>(fill)->color) != nullptr))) {
    return true;
  }
  return stroke != nullptr && (BindingsFor(stroke) != nullptr ||
                               (stroke->nodeType() == NodeType::Stroke &&
                                BindingsFor(static_cast<const Stroke*>(stroke)->color) != nullptr));
}

}  // namespace pagx
