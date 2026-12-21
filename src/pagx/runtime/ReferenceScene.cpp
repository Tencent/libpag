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

#include "pagx/runtime/ReferenceScene.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Keyframe.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Node.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/StateMachineTimeline.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "renderer/TextHolder.h"
#include "tgfx/layers/Layer.h"

namespace pagx {

namespace {

constexpr size_t NoIndex = std::numeric_limits<size_t>::max();
constexpr size_t MaxReferenceDepth = 128;

void CollectElementOwners(const Layer* owner, const std::vector<Element*>& elements,
                          std::unordered_map<const Node*, const Layer*>* owners) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    (*owners)[element] = owner;
    if (element->nodeType() == NodeType::Group) {
      CollectElementOwners(owner, static_cast<const Group*>(element)->elements, owners);
    } else if (element->nodeType() == NodeType::TextBox) {
      CollectElementOwners(owner, static_cast<const TextBox*>(element)->elements, owners);
    }
  }
}

void CollectRootLayerOwners(const std::vector<Layer*>& layers,
                            std::unordered_map<const Node*, const Layer*>* owners) {
  for (const auto* layer : layers) {
    if (layer == nullptr) {
      continue;
    }
    (*owners)[layer] = layer;
    CollectElementOwners(layer, layer->contents, owners);
    CollectRootLayerOwners(layer->children, owners);
  }
}

// Computes the upper bound of an animated Repeater copies channel.
bool ScalarTrackUpperBound(const Channel* channel, double staticValue, double* bound) {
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

float MaxRepeaterCopies(const std::vector<ReferenceDriver>& drivers,
                        const std::string& instancePath, const Repeater* repeater) {
  if (repeater == nullptr) {
    return 0.0f;
  }
  const Channel* effective = nullptr;
  for (const auto& driver : drivers) {
    if (driver.instancePath != instancePath || driver.animation == nullptr ||
        driver.contextDoc == nullptr) {
      continue;
    }
    for (const auto* object : driver.animation->objects) {
      if (object == nullptr) {
        continue;
      }
      auto* target = driver.contextDoc->findNode(object->target);
      if (target != repeater ||
          (driver.runtimeBinding != nullptr && !driver.runtimeBinding->contains(target))) {
        continue;
      }
      for (const auto* channel : object->channels) {
        if (channel != nullptr && channel->name == "copies") {
          effective = channel;
        }
      }
    }
  }
  if (effective == nullptr || effective->valueType() != ChannelValueType::Float) {
    return repeater->copies;
  }
  double maximum = repeater->copies;
  if (!ScalarTrackUpperBound(effective, repeater->copies, &maximum)) {
    return -1.0f;
  }
  maximum = std::max(maximum, static_cast<double>(repeater->copies));
  if (!std::isfinite(maximum) || maximum < 0.0 ||
      std::ceil(maximum) > std::numeric_limits<int>::max()) {
    return -1.0f;
  }
  return static_cast<float>(std::ceil(maximum));
}

}  // namespace

const ReferenceLayerInstance* ReferenceSceneFrame::LookupLayer(const std::string& path,
                                                               const Layer* layer) const {
  for (const auto& instance : layers) {
    if (instance.instancePath == path && instance.source == layer && instance.isBindingTarget) {
      return &instance;
    }
  }
  return nullptr;
}

const ReferenceLayerInstance* ReferenceSceneFrame::LookupLayer(const std::string& path) const {
  for (const auto& instance : layers) {
    if (instance.layerPath == path) {
      return &instance;
    }
  }
  return nullptr;
}

ReferenceScene::ReferenceScene(PAGXDocument* document, const ReferenceFrameOptions& options)
    : document(document), options(options), budget(options.budget) {
  if (budget == nullptr) {
    budget = std::make_shared<SourceAllocationBudget>();
  }
  imageResources = std::make_shared<ImageResourceCache>(budget);
}

std::unique_ptr<ReferenceScene> ReferenceScene::Make(PAGXDocument* document,
                                                     const ReferenceFrameOptions& options,
                                                     std::string* failure) {
  auto scene = std::unique_ptr<ReferenceScene>(new ReferenceScene(document, options));
  ScopedAllocationBudget sourceBudget(scene->budget);
  if (!scene->initialize()) {
    if (failure != nullptr) {
      *failure = scene->firstFailureReason;
    }
    return nullptr;
  }
  return scene;
}

bool ReferenceScene::fail(const std::string& reason) {
  if (firstFailureReason.empty()) {
    firstFailureReason = reason;
  }
  return false;
}

bool ReferenceScene::initialize() {
  if (document == nullptr || !document->isLayoutApplied()) {
    return fail("Reference scene requires an already laid-out document.");
  }
  if (budget->failed()) {
    return fail(budget->failureReason());
  }
  ScopeDefinition root = {};
  root.instancePath = "root";
  root.contextDoc = document;
  scopes.push_back(std::move(root));
  std::vector<const Node*> ancestors = {document};
  if (!collectLayers(document->layers, 0, NoIndex, "root", 0, &ancestors)) {
    return false;
  }
  latest = buildActors();
  if (latest == nullptr || !selectDrivers(latest.get())) {
    return false;
  }
  return true;
}

bool ReferenceScene::collectLayers(const std::vector<Layer*>& layers, size_t instanceIndex,
                                   size_t parentLayer, const std::string& parentPath, size_t depth,
                                   std::vector<const Node*>* ancestors) {
  if (depth > MaxReferenceDepth) {
    return fail("Reference depth exceeds the runtime limit.");
  }
  for (size_t ordinal = 0; ordinal < layers.size(); ordinal++) {
    const auto* layer = layers[ordinal];
    if (layer == nullptr) {
      continue;
    }
    auto path = parentPath + "/layer[" + std::to_string(ordinal) + "]";
    auto* contextDoc = scopes[instanceIndex].contextDoc;
    if (!contextDoc->ownsNode(layer)) {
      return fail("A layer is not owned by its actual instance context document.");
    }
    if (std::find(ancestors->begin(), ancestors->end(), layer) != ancestors->end()) {
      return fail("A layer references an ancestor layer.");
    }
    LayerDefinition definition = {};
    definition.source = layer;
    definition.layerPath = path;
    definition.instanceIndex = instanceIndex;
    definition.parentLayer = parentLayer;
    size_t layerIndex = layerDefinitions.size();
    layerDefinitions.push_back(std::move(definition));
    ancestors->push_back(layer);
    if (layer->composition != nullptr || !layer->compositionFilePath.empty()) {
      auto* composition = layer->composition;
      auto* childDocument = layer->externalDoc == nullptr ? contextDoc : layer->externalDoc.get();
      if (composition == nullptr || !childDocument->isLayoutApplied()) {
        return fail("Composition content is unresolved or its context has no layout.");
      }
      if (!contextDoc->ownsNode(composition) && !childDocument->ownsNode(composition)) {
        return fail("Composition content is not owned by its wrapper or content context.");
      }
      if (std::find(ancestors->begin(), ancestors->end(), composition) != ancestors->end()) {
        return fail("A composition references an ancestor.");
      }
      ScopeDefinition scope = {};
      scope.instancePath = path + "/composition";
      scope.contextDoc = childDocument;
      scope.composition = composition;
      scope.slot = layer;
      scope.parentInstance = instanceIndex;
      scope.slotLayer = layerIndex;
      size_t childIndex = scopes.size();
      scopes.push_back(std::move(scope));
      std::string childPath = scopes[childIndex].instancePath;
      ancestors->push_back(composition);
      if (!collectLayers(composition->layers, childIndex, layerIndex, childPath, depth + 1,
                         ancestors)) {
        return false;
      }
      ancestors->pop_back();
    }
    if (!collectLayers(layer->children, instanceIndex, layerIndex, path, depth + 1, ancestors)) {
      return false;
    }
    ancestors->pop_back();
  }
  return true;
}

std::shared_ptr<ReferenceSceneFrame> ReferenceScene::buildActors() {
  auto frame = std::make_shared<ReferenceSceneFrame>();
  for (const auto& scope : scopes) {
    auto instance = std::make_unique<ReferenceSceneInstance>();
    instance->instancePath = scope.instancePath;
    instance->contextDoc = scope.contextDoc;
    instance->composition = scope.composition;
    instance->slot = scope.slot;
    instance->parentInstance = scope.parentInstance;
    std::unordered_map<const Repeater*, float> repeaterCopies = {};
    if (options.exportAnimation && scope.contextDoc != nullptr) {
      for (const auto& node : scope.contextDoc->nodes) {
        if (node == nullptr || node->nodeType() != NodeType::Repeater) {
          continue;
        }
        const auto* repeater = static_cast<const Repeater*>(node.get());
        auto maxCopies = MaxRepeaterCopies(selectedDrivers, scope.instancePath, repeater);
        if (maxCopies >= 0.0f && maxCopies > repeater->copies) {
          repeaterCopies[repeater] = maxCopies;
        }
      }
    }
    {
      ScopedImageResourceCache scopedResources(imageResources, nullptr, document);
      instance->actors =
          scope.composition == nullptr
              ? LayerBuilder::BuildForRuntime(scope.contextDoc, true, &repeaterCopies, false)
              : LayerBuilder::BuildCompositionSubtree(scope.composition, true);
    }
    if (!instance->actors.resourceFailures.empty()) {
      fail("An actual image source could not be resolved.");
      return nullptr;
    }
    if (!instance->actors.textFailures.empty()) {
      fail("An actual text input failed to produce a complete layout or glyph blob.");
      return nullptr;
    }
    if (instance->actors.root == nullptr) {
      fail("An actual instance failed to build its private runtime actors.");
      return nullptr;
    }
    frame->instances.push_back(std::move(instance));
  }
  frame->root = frame->instances.front()->actors.root;
  std::vector<std::unordered_map<const Layer*, size_t>> copyOrdinals(frame->instances.size());
  for (const auto& definition : layerDefinitions) {
    auto* instance = frame->instances[definition.instanceIndex].get();
    size_t copyOrdinal = copyOrdinals[definition.instanceIndex][definition.source]++;
    auto copies = instance->actors.layerCopies.find(definition.source);
    auto runtimeLayer =
        copies != instance->actors.layerCopies.end() && copyOrdinal < copies->second.size()
            ? copies->second[copyOrdinal]
            : nullptr;
    if (runtimeLayer == nullptr) {
      fail("An actual layer has no runtime binding in its instance.");
      return nullptr;
    }
    ReferenceLayerInstance entry = {};
    entry.instancePath = instance->instancePath;
    entry.layerPath = definition.layerPath;
    entry.contextDoc = instance->contextDoc;
    entry.source = definition.source;
    entry.instanceIndex = definition.instanceIndex;
    entry.copyOrdinal = copyOrdinal;
    entry.isBindingTarget =
        instance->actors.binding.get<tgfx::Layer>(definition.source) == runtimeLayer;
    entry.parentLayer = definition.parentLayer;
    entry.runtimeLayer = std::move(runtimeLayer);
    frame->layers.push_back(std::move(entry));
  }
  for (size_t i = 1; i < scopes.size(); i++) {
    const auto& scope = scopes[i];
    auto slot = frame->layers[scope.slotLayer].runtimeLayer;
    if (!slot->addChildAt(frame->instances[i]->actors.root, 0)) {
      fail("An actual composition could not be attached to its runtime slot.");
      return nullptr;
    }
  }
  return resolveMasks(frame.get()) ? frame : nullptr;
}

bool ReferenceScene::resolveMasks(ReferenceSceneFrame* frame) {
  for (size_t i = 0; i < frame->layers.size(); i++) {
    auto& layer = frame->layers[i];
    if (layer.source->mask == nullptr) {
      continue;
    }
    size_t scopeIndex = layer.instanceIndex;
    const ReferenceLayerInstance* mask = nullptr;
    while (scopeIndex != NoIndex && mask == nullptr) {
      auto* scope = frame->instances[scopeIndex].get();
      mask = frame->LookupLayer(scope->instancePath, layer.source->mask);
      scopeIndex = scope->parentInstance;
    }
    if (mask == nullptr) {
      for (const auto& candidate : frame->layers) {
        if (candidate.source != layer.source->mask) {
          continue;
        }
        if (mask != nullptr) {
          return fail("A cross-instance mask reference resolves to multiple actual layer copies.");
        }
        mask = &candidate;
      }
    }
    if (mask == nullptr) {
      continue;
    }
    layer.maskLayer = static_cast<size_t>(mask - frame->layers.data());
  }
  for (size_t i = 0; i < frame->layers.size(); i++) {
    size_t current = frame->layers[i].maskLayer;
    size_t count = 0;
    while (current != NoIndex) {
      if (current == i || count++ >= frame->layers.size()) {
        return fail("Actual mask references form a cycle.");
      }
      current = frame->layers[current].maskLayer;
    }
  }
  for (auto& layer : frame->layers) {
    if (layer.maskLayer != NoIndex) {
      layer.runtimeLayer->setMask(frame->layers[layer.maskLayer].runtimeLayer);
    }
  }
  for (auto& layer : frame->layers) {
    auto mask = layer.runtimeLayer->mask();
    layer.maskLayer = NoIndex;
    if (mask != nullptr) {
      for (size_t i = 0; i < frame->layers.size(); i++) {
        if (frame->layers[i].runtimeLayer == mask) {
          layer.maskLayer = i;
          break;
        }
      }
    }
  }
  return true;
}

bool ReferenceScene::appendDriver(ReferenceSceneInstance* instance, Animation* animation,
                                  const AnimationTimeline* timeline, size_t ordinal) {
  int64_t durationUs = 0;
  int64_t offsetUs = 0;
  if (!AnimationDurationUs(animation, &durationUs) ||
      (timeline != nullptr &&
       !FramesToUsChecked(timeline->evaluationOffset, animation->frameRate, &offsetUs))) {
    return fail(
        "An actual animation duration, frame rate or content offset is outside safe bounds.");
  }
  ReferenceDriver driver = {};
  driver.animation = animation;
  driver.timeline = timeline;
  driver.contextDoc = instance->contextDoc;
  driver.runtimeBinding = &instance->actors.binding;
  driver.actors = &instance->actors;
  driver.instancePath = instance->instancePath;
  driver.driverOrdinal = ordinal;
  driver.offsetUs = offsetUs;
  driver.playing = timeline == nullptr || timeline->playing;
  instance->drivers.push_back(std::move(driver));
  return true;
}

bool ReferenceScene::selectDrivers(ReferenceSceneFrame* frame) {
  selectedDrivers.clear();
  if (!options.exportAnimation) {
    return true;
  }
  auto* root = frame->instances.front().get();
  bool selected = false;
  for (size_t ordinal = 0; ordinal < document->animations.size(); ordinal++) {
    auto* node = document->animations[ordinal];
    if (node == nullptr ||
        (node->nodeType() != NodeType::Animation && node->nodeType() != NodeType::StateMachine)) {
      continue;
    }
    if (options.selection == ReferenceAnimationSelection::Named &&
        (node->nodeType() != NodeType::Animation || node->id != options.animationId)) {
      continue;
    }
    if (options.selection == ReferenceAnimationSelection::All &&
        node->nodeType() != NodeType::Animation) {
      continue;
    }
    selected = true;
    if (node->nodeType() == NodeType::StateMachine) {
      return fail("The default root timeline is a host-driven StateMachine.");
    }
    ReferenceDriver driver = {};
    driver.animation = static_cast<Animation*>(node);
    driver.contextDoc = document;
    driver.runtimeBinding = &root->actors.binding;
    driver.actors = &root->actors;
    driver.instancePath = "root";
    driver.driverOrdinal = ordinal;
    driver.offsetUs = 0;
    driver.playing = true;
    root->drivers.push_back(std::move(driver));
    if (options.selection != ReferenceAnimationSelection::All) {
      break;
    }
  }
  if (!selected && options.selection == ReferenceAnimationSelection::Named) {
    return fail("The named animation '" + options.animationId +
                "' is not a declared root Animation.");
  }
  {
    std::unordered_map<const Node*, const Layer*> owners = {};
    CollectRootLayerOwners(document->layers, &owners);
    for (auto& driver : root->drivers) {
      if (driver.animation == nullptr) {
        continue;
      }
      const auto* animation = static_cast<const Animation*>(driver.animation);
      const AnimationTimeline* found = nullptr;
      for (const auto* object : animation->objects) {
        if (object == nullptr) {
          continue;
        }
        auto owner = owners.find(document->findNode(object->target));
        if (owner == owners.end()) {
          continue;
        }
        for (const auto& timeline : owner->second->timelines) {
          if (timeline == nullptr || timeline->timelineType() != TimelineType::Animation) {
            continue;
          }
          const auto* candidate = static_cast<const AnimationTimeline*>(timeline.get());
          if (candidate->animationId == animation->id) {
            found = candidate;
            break;
          }
        }
        if (found != nullptr) {
          break;
        }
      }
      if (found == nullptr) {
        continue;
      }
      int64_t offsetUs = 0;
      if (!FramesToUsChecked(found->evaluationOffset, animation->frameRate, &offsetUs)) {
        return fail("An actual root layer timeline offset is outside safe bounds.");
      }
      driver.timeline = found;
      driver.offsetUs = offsetUs;
      driver.playing = found->playing;
    }
  }
  for (size_t index = 1; index < frame->instances.size(); index++) {
    auto* instance = frame->instances[index].get();
    std::unordered_set<std::string> pausedIds = {};
    for (size_t ordinal = 0; ordinal < instance->slot->timelines.size(); ordinal++) {
      const auto* timeline = instance->slot->timelines[ordinal].get();
      if (timeline == nullptr) {
        continue;
      }
      if (timeline->timelineType() == TimelineType::StateMachine) {
        const auto* stateTimeline = static_cast<const StateMachineTimeline*>(timeline);
        auto* node = instance->contextDoc->findNode(stateTimeline->stateMachineId);
        if (node == nullptr || node->nodeType() != NodeType::StateMachine) {
          return fail("A StateMachine driver target is missing or has the wrong node type.");
        }
        return fail("An actual Composition driver is a host-driven StateMachine.");
      }
      if (timeline->timelineType() != TimelineType::Animation) {
        return fail("An actual Composition driver has an unknown timeline type.");
      }
      const auto* animationTimeline = static_cast<const AnimationTimeline*>(timeline);
      auto* node = instance->contextDoc->findNode(animationTimeline->animationId);
      if (node == nullptr || node->nodeType() != NodeType::Animation) {
        return fail("An animation driver target is missing or has the wrong node type.");
      }
      auto* animation = static_cast<Animation*>(node);
      if (!appendDriver(instance, animation, animationTimeline, ordinal)) {
        return false;
      }
      if (!animationTimeline->playing) {
        pausedIds.insert(animation->id);
      }
    }
    for (auto& driver : instance->drivers) {
      driver.playing = pausedIds.count(driver.animation->id) == 0;
    }
  }
  for (const auto& instance : frame->instances) {
    for (auto& driver : instance->drivers) {
      driver.actors = &instance->actors;
    }
    selectedDrivers.insert(selectedDrivers.end(), instance->drivers.begin(),
                           instance->drivers.end());
  }
  return true;
}

std::shared_ptr<const ReferenceSceneFrame> ReferenceScene::PrepareFrame(int64_t elapsedUs,
                                                                        float mix) {
  if ((budget != nullptr && budget->failed()) || !std::isfinite(mix)) {
    fail("Reference frame budget or mix is invalid.");
    return nullptr;
  }
  ScopedAllocationBudget sourceBudget(budget);
  auto frame = buildActors();
  if (frame == nullptr || !selectDrivers(frame.get())) {
    return nullptr;
  }
  frame->elapsedUs = std::max<int64_t>(0, elapsedUs);
  for (const auto& instance : frame->instances) {
    for (const auto& driver : instance->drivers) {
      if (!ApplyAnimationToBinding(driver.animation, &instance->actors.binding, driver.contextDoc,
                                   driver.playing ? frame->elapsedUs : 0, driver.offsetUs, mix,
                                   false)) {
        fail("An actual animation failed typed payload, clock or runtime writer validation.");
        return nullptr;
      }
    }
  }
  for (const auto& instance : frame->instances) {
    std::vector<std::shared_ptr<TextHolder>> holders = {};
    instance->actors.binding.collectTextHolders(holders);
    auto* config =
        options.fontConfig != nullptr ? options.fontConfig : &instance->contextDoc->fontConfig();
    for (const auto& holder : holders) {
      if (!holder->flush(config)) {
        fail("An actual text reshape failed; no stale or partial glyph output is rendered.");
        return nullptr;
      }
    }
  }
  latest = frame;
  return frame;
}

}  // namespace pagx
