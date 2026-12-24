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

#include "pagx/svg/SVGDocumentSceneRuntime.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_set>
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/StateMachineTimeline.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "renderer/TextHolder.h"

namespace pagx {

namespace {

constexpr size_t NoIndex = std::numeric_limits<size_t>::max();

size_t ResolveLimit(size_t value, size_t defaultValue) {
  return value == 0 ? defaultValue : value;
}

SVGBudget ResolveDocumentSceneBudget(const SVGBudget& input) {
  SVGBudget result = input;
  SVGBudget defaults = {};
  result.maxReferenceDepth = ResolveLimit(input.maxReferenceDepth, defaults.maxReferenceDepth);
  result.maxInstances = ResolveLimit(input.maxInstances, defaults.maxInstances);
  result.maxGeometryPoints = ResolveLimit(input.maxGeometryPoints, defaults.maxGeometryPoints);
  result.maxGlyphs = ResolveLimit(input.maxGlyphs, defaults.maxGlyphs);
  result.maxGeneratedElements =
      ResolveLimit(input.maxGeneratedElements, defaults.maxGeneratedElements);
  result.maxTotalSamples = ResolveLimit(input.maxTotalSamples, defaults.maxTotalSamples);
  return result;
}

const char* ResourceFailureCode(ResourceState state) {
  if (state == ResourceState::Missing) {
    return "resource-missing";
  }
  if (state == ResourceState::Invalid) {
    return "resource-invalid";
  }
  return "resource-failed";
}

bool ResourceFailureReasonIsBudget(const std::string& reason) {
  if (reason.rfind("budget exceeded", 0) == 0 ||
      reason.rfind("image resource cache allocation size overflow", 0) == 0 ||
      reason.rfind("image data URI allocation size overflow", 0) == 0) {
    return true;
  }
  return reason.find(" budget exceeded") != std::string::npos ||
         reason.find("allocation budget exceeded") != std::string::npos ||
         reason.find("allocation limits") != std::string::npos ||
         reason.find("allocation size overflow") != std::string::npos;
}

bool ResourceFailureIsBudget(const RuntimeResourceFailure& failure) {
  return ResourceFailureReasonIsBudget(failure.reason);
}

std::string ResourceFailureKey(const std::string& instancePath,
                               const RuntimeResourceFailure& failure) {
  const Node* node = failure.node;
  std::string key = instancePath + "|" + std::to_string(static_cast<int>(failure.state)) + "|";
  key += node == nullptr ? std::string() : node->id;
  key += "|" + std::to_string(node == nullptr ? -1 : node->sourceLine) + "|";
  key += std::to_string(reinterpret_cast<uintptr_t>(node)) + "|" + failure.reason;
  return key;
}

std::string ResourceFailureMessage(const RuntimeResourceFailure& failure) {
  std::string message =
      failure.reason.empty() ? "An actual image source could not be resolved." : failure.reason;
  if (failure.node != nullptr && failure.node->nodeType() == NodeType::Image) {
    const auto* image = static_cast<const Image*>(failure.node);
    if (!image->filePath.empty()) {
      message += " (" + image->filePath + ")";
    }
  }
  return message;
}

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

}  // namespace

const SVGDocumentSceneLayer* SVGDocumentSceneFrame::LookupLayer(const std::string& path,
                                                                const Layer* layer) const {
  for (const auto& instance : layers) {
    if (instance.instancePath == path && instance.source == layer && instance.isBindingTarget) {
      return &instance;
    }
  }
  return nullptr;
}

const SVGDocumentSceneLayer* SVGDocumentSceneFrame::LookupLayer(const std::string& path) const {
  for (const auto& instance : layers) {
    if (instance.layerPath == path) {
      return &instance;
    }
  }
  return nullptr;
}

SVGDocumentSceneRuntime::SVGDocumentSceneRuntime(PAGXDocument* document,
                                                 const SVGExportOptions& options,
                                                 std::vector<std::string>* warnings,
                                                 std::shared_ptr<SVGExportBudget> budget)
    : document(document), options(options), warnings(warnings), budget(std::move(budget)) {
  imageResources = std::make_shared<ImageResourceCache>(this->budget);
}

std::shared_ptr<const ResourceResult> SVGDocumentSceneRuntime::resolveImage(
    const Image* image, ImageConsumer consumer, const ImageResourceLimits& limits,
    tgfx::Context* context, const std::string& instancePath) {
  auto result = imageResources->resolve(image, consumer, limits, context, document);
  if (image == nullptr || image->getRuntimeImage() == nullptr ||
      result->state == ResourceState::Ready || result->state == ResourceState::ValidEmpty) {
    return result;
  }
  // Runtime pixels are authoritative only when the image has no authored stream (the cache prefers
  // authored bytes for image patterns). BestEffort drops a non-budget runtime failure per paint so
  // the rest of the document keeps exporting instead of latching the shared budget and rejecting
  // every later layer.
  const char* code =
      result->state == ResourceState::Missing ? "resource-missing" : "resource-failed";
  std::string message =
      result->reason.empty() ? "The runtime image could not be resolved." : result->reason;
  const bool budgetFailure = ResourceFailureReasonIsBudget(result->reason);
  if (options.staticPolicy == SVGStaticExportPolicy::BestEffort && !budgetFailure) {
    reportDropped(code, instancePath.empty() ? "root" : instancePath, image, message);
  } else {
    report(code, instancePath.empty() ? "root" : instancePath, image, message);
  }
  return result;
}

std::unique_ptr<SVGDocumentSceneRuntime> SVGDocumentSceneRuntime::Make(
    PAGXDocument* document, const SVGExportOptions& options, std::vector<std::string>* warnings,
    std::shared_ptr<SVGExportBudget> budget) {
  if (budget == nullptr) {
    budget = std::make_shared<SVGExportBudget>(ResolveDocumentSceneBudget(options.budget));
  }
  ScopedAllocationBudget sourceBudget(budget);
  auto runtime = std::unique_ptr<SVGDocumentSceneRuntime>(
      new SVGDocumentSceneRuntime(document, options, warnings, std::move(budget)));
  return runtime->initialize() ? std::move(runtime) : nullptr;
}

bool SVGDocumentSceneRuntime::report(const std::string& code, const std::string& path,
                                     const Node* source, const std::string& message, bool fatal) {
  if (warnings != nullptr) {
    warnings->push_back(path + ": " + message);
  }
  if (options.diagnostics != nullptr) {
    SVGDiagnostic diagnostic = {};
    diagnostic.reasonCode = code;
    diagnostic.instancePath = path;
    diagnostic.nodeId = source == nullptr ? "" : source->id;
    diagnostic.sourceLine = source == nullptr ? -1 : source->sourceLine;
    diagnostic.outputClass = "none";
    diagnostic.stateSource = "template-static";
    diagnostic.message = message;
    diagnostic.action = fatal ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen;
    if (!fatal) {
      diagnostic.consumedRangeOrFreezeTime = "template-static:t=0";
    }
    options.diagnostics->push_back(std::move(diagnostic));
  }
  if (fatal) {
    budget->reject(message, path, source);
  }
  return !fatal;
}

void SVGDocumentSceneRuntime::reportDropped(const std::string& code, const std::string& path,
                                            const Node* source, const std::string& message) {
  if (warnings != nullptr) {
    warnings->push_back(path + ": " + message);
  }
  if (options.diagnostics == nullptr) {
    return;
  }
  SVGDiagnostic diagnostic = {};
  diagnostic.reasonCode = code;
  diagnostic.instancePath = path;
  diagnostic.nodeId = source == nullptr ? "" : source->id;
  diagnostic.sourceLine = source == nullptr ? -1 : source->sourceLine;
  diagnostic.outputClass = "native";
  diagnostic.stateSource = "template-static";
  diagnostic.message = message;
  diagnostic.action = SVGDiagnosticAction::Dropped;
  options.diagnostics->push_back(std::move(diagnostic));
}

bool SVGDocumentSceneRuntime::initialize() {
  if (document == nullptr || !document->isLayoutApplied()) {
    return report("document-template-invalid", "root", document,
                  "SVG export requires an already laid-out template document.");
  }
  if (!budget->consume(SVGBudgetKind::Instances, 1)) {
    return report("budget-exceeded", "root", document, budget->failureReason());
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
  if (options.exportAnimation) {
    plan = SVGAnimationPlan::Build(drivers, warnings, options.animation, options.diagnostics);
    if (plan->rejected()) {
      return report("animation-rejected", "root", document,
                    "An actual animation actor has an unsupported or invalid output dependency.");
    }
  }
  return true;
}

bool SVGDocumentSceneRuntime::collectLayers(const std::vector<Layer*>& layers, size_t instanceIndex,
                                            size_t parentLayer, const std::string& parentPath,
                                            size_t depth, std::vector<const Node*>* ancestors) {
  if (depth > budget->limits.maxReferenceDepth) {
    return report("budget-exceeded", parentPath, nullptr, "Reference depth exceeds export budget.");
  }
  for (size_t ordinal = 0; ordinal < layers.size(); ordinal++) {
    const auto* layer = layers[ordinal];
    if (layer == nullptr) {
      continue;
    }
    auto path = parentPath + "/layer[" + std::to_string(ordinal) + "]";
    auto* contextDoc = scopes[instanceIndex].contextDoc;
    if (!contextDoc->ownsNode(layer)) {
      return report("instance-context-invalid", path, layer,
                    "A layer is not owned by its actual instance context document.");
    }
    if (std::find(ancestors->begin(), ancestors->end(), layer) != ancestors->end()) {
      return report("reference-cycle", path, layer, "A layer references an ancestor layer.");
    }
    if (layerDefinitions.size() >= budget->limits.maxGeneratedElements) {
      return report("budget-exceeded", path, layer, "Layer count exceeds export budget.");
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
        return report("composition-unresolved", path, layer,
                      "Composition content is unresolved or its context has no layout.");
      }
      if (!contextDoc->ownsNode(composition) && !childDocument->ownsNode(composition)) {
        return report("instance-context-invalid", path, layer,
                      "Composition content is not owned by its wrapper or content context.");
      }
      if (std::find(ancestors->begin(), ancestors->end(), composition) != ancestors->end()) {
        return report("reference-cycle", path, layer, "A composition references an ancestor.");
      }
      if (!budget->consume(SVGBudgetKind::Instances, 1)) {
        return report("budget-exceeded", path, layer, budget->failureReason());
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
      ancestors->push_back(composition);
      if (!collectLayers(composition->layers, childIndex, layerIndex,
                         scopes[childIndex].instancePath, depth + 1, ancestors)) {
        return false;
      }
      ancestors->pop_back();
    } else if (!collectElements(layer->contents, path, depth + 1, ancestors)) {
      return false;
    }
    if (!collectLayers(layer->children, instanceIndex, layerIndex, path, depth + 1, ancestors)) {
      return false;
    }
    ancestors->pop_back();
  }
  return true;
}

bool SVGDocumentSceneRuntime::collectElements(const std::vector<Element*>& elements,
                                              const std::string& path, size_t depth,
                                              std::vector<const Node*>* ancestors) {
  if (depth > budget->limits.maxReferenceDepth) {
    return report("budget-exceeded", path, nullptr, "Element depth exceeds export budget.");
  }
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (std::find(ancestors->begin(), ancestors->end(), element) != ancestors->end()) {
      return report("reference-cycle", path, element, "An element references an ancestor.");
    }
    ancestors->push_back(element);
    auto type = element->nodeType();
    if (type == NodeType::Group || type == NodeType::TextBox) {
      if (!collectElements(static_cast<const Group*>(element)->elements, path, depth + 1,
                           ancestors)) {
        return false;
      }
    }
    if (type == NodeType::Path) {
      const auto* data = static_cast<const Path*>(element)->data;
      if (data != nullptr && !checkTemplateQuota(SVGBudgetKind::GeometryPoints, data->countPoints(),
                                                 &templateGeometryPoints, path, element)) {
        return false;
      }
    }
    const ColorSource* colorSource = nullptr;
    if (type == NodeType::Fill) {
      colorSource = static_cast<const Fill*>(element)->color;
    } else if (type == NodeType::Stroke) {
      colorSource = static_cast<const Stroke*>(element)->color;
    }
    if (colorSource != nullptr) {
      auto colorType = colorSource->nodeType();
      if (colorType == NodeType::LinearGradient || colorType == NodeType::RadialGradient ||
          colorType == NodeType::ConicGradient || colorType == NodeType::DiamondGradient) {
        auto* gradient = static_cast<const Gradient*>(colorSource);
        size_t stops = 0;
        for (const auto* stop : gradient->colorStops) {
          stops += stop == nullptr ? 0 : 1;
        }
        if (!checkTemplateQuota(SVGBudgetKind::GeometryPoints, stops, &templateGeometryPoints, path,
                                element)) {
          return false;
        }
      }
    }
    if (type == NodeType::Polystar) {
      float points = static_cast<const Polystar*>(element)->pointCount;
      if (!std::isfinite(points)) {
        return report("geometry-input-invalid", path, element,
                      "Polystar point count must be finite.");
      }
    }
    if (type == NodeType::Text) {
      const auto* text = static_cast<const Text*>(element);
      size_t glyphs = 0;
      if (!LayerBuilder::GetLayoutGlyphCount(text, &glyphs)) {
        return report("glyph-count-invalid", path, element,
                      "The laid-out text glyph count is not representable.");
      }
      if (!checkTemplateQuota(SVGBudgetKind::Glyphs, glyphs, &templateGlyphs, path, element)) {
        return false;
      }
    }
    if (type == NodeType::Repeater) {
      const auto* repeater = static_cast<const Repeater*>(element);
      if (!std::isfinite(repeater->copies) || !std::isfinite(repeater->offset)) {
        return report("geometry-input-invalid", path, element,
                      "Repeater copy count and offset must be finite.");
      }
    }
    ancestors->pop_back();
  }
  return true;
}

bool SVGDocumentSceneRuntime::checkTemplateQuota(SVGBudgetKind kind, size_t amount, size_t* total,
                                                 const std::string& path, const Node* source) {
  size_t available = budget->remaining(kind);
  if (*total > available || amount > available - *total) {
    return report("budget-exceeded", path, source,
                  "Expanded template geometry or glyph inputs exceed export allocation quota.");
  }
  *total += amount;
  return true;
}

std::shared_ptr<SVGDocumentSceneFrame> SVGDocumentSceneRuntime::buildActors(
    bool pinRepeaterCopies) {
  if (templateGeometryPoints > budget->remaining(SVGBudgetKind::GeometryPoints) ||
      templateGlyphs > budget->remaining(SVGBudgetKind::Glyphs)) {
    report("budget-exceeded", "root", document,
           "The remaining export quota cannot allocate another template actor graph.");
    return nullptr;
  }
  auto frame = std::make_shared<SVGDocumentSceneFrame>();
  for (const auto& scope : scopes) {
    auto instance = std::make_unique<SVGDocumentSceneInstance>();
    instance->instancePath = scope.instancePath;
    instance->contextDoc = scope.contextDoc;
    instance->composition = scope.composition;
    instance->slot = scope.slot;
    instance->parentInstance = scope.parentInstance;
    // Pre-build every copy an animated `copies` channel can reach, so the writer hides the inactive
    // ones with opacity steps instead of rebuilding the scope per frame.
    std::unordered_map<const Repeater*, float> repeaterCopies = {};
    const auto* plan = animationPlan();
    if (plan != nullptr && scope.contextDoc != nullptr) {
      for (const auto& node : scope.contextDoc->nodes) {
        if (node == nullptr || node->nodeType() != NodeType::Repeater) {
          continue;
        }
        const auto* repeater = static_cast<const Repeater*>(node.get());
        auto maxCopies = plan->MaxRepeaterCopies(scope.instancePath, repeater);
        if (maxCopies >= 0.0f && maxCopies > repeater->copies) {
          repeaterCopies[repeater] = maxCopies;
        }
      }
    }
    {
      // Authored images resolve once here; runtime images stay lazy until an output consumer has a
      // locked context, but the shared cache still keys them by their source node.
      ScopedImageResourceCache scopedResources(imageResources, nullptr, document);
      instance->actors = scope.composition == nullptr
                             ? LayerBuilder::BuildForRuntime(scope.contextDoc, true,
                                                             &repeaterCopies, pinRepeaterCopies)
                             : LayerBuilder::BuildCompositionSubtree(scope.composition, true);
    }
    if (!instance->actors.resourceFailures.empty()) {
      const bool bestEffort = options.staticPolicy == SVGStaticExportPolicy::BestEffort;
      std::vector<char> budgetFailures(instance->actors.resourceFailures.size(), 0);
      std::vector<char> freshFailures(instance->actors.resourceFailures.size(), 0);
      bool budgetFailure = false;
      bool reportedBudgetFailure = false;
      for (size_t index = 0; index < instance->actors.resourceFailures.size(); index++) {
        const auto& failure = instance->actors.resourceFailures[index];
        budgetFailures[index] = ResourceFailureIsBudget(failure) ? 1 : 0;
        budgetFailure = budgetFailure || budgetFailures[index] != 0;
        freshFailures[index] =
            reportedResourceDiagnostics.insert(ResourceFailureKey(scope.instancePath, failure))
                    .second
                ? 1
                : 0;
      }
      // Budget failures stay fatal under every policy and latch the shared budget before any
      // non-budget failure is reported, so mixed failures keep budget-exceeded as the primary
      // cause.
      for (size_t index = 0; index < instance->actors.resourceFailures.size(); index++) {
        if (!budgetFailures[index] || !freshFailures[index]) {
          continue;
        }
        reportedBudgetFailure = true;
        const auto& failure = instance->actors.resourceFailures[index];
        report("budget-exceeded", scope.instancePath, failure.node,
               ResourceFailureMessage(failure));
        reportedBudgetDiagnostic = true;
      }
      if (budgetFailure && !reportedBudgetFailure && !reportedBudgetDiagnostic &&
          !budget->failureReason().empty()) {
        std::string key = scope.instancePath + "|budget|" + budget->failureReason();
        if (reportedResourceDiagnostics.insert(std::move(key)).second) {
          report("budget-exceeded", scope.instancePath, nullptr, budget->failureReason());
          reportedBudgetDiagnostic = true;
        }
      }
      // BestEffort keeps the document and reports every dropped image paint; the other policies
      // reject and report every unresolved image instead of stopping at the first one.
      for (size_t index = 0; index < instance->actors.resourceFailures.size(); index++) {
        if (budgetFailures[index] || !freshFailures[index]) {
          continue;
        }
        const auto& failure = instance->actors.resourceFailures[index];
        const char* code = ResourceFailureCode(failure.state);
        const std::string message = ResourceFailureMessage(failure);
        if (bestEffort) {
          reportDropped(code, scope.instancePath, failure.node, message);
        } else {
          report(code, scope.instancePath, failure.node, message);
        }
      }
      if (!bestEffort || budgetFailure) {
        return nullptr;
      }
    }
    if (!instance->actors.textFailures.empty()) {
      for (const auto& failure : instance->actors.textFailures) {
        report(failure.reason == nullptr ? "text-layout-failed" : failure.reason,
               scope.instancePath, failure.node,
               "An actual text input failed to produce a complete layout or glyph blob.");
      }
      return nullptr;
    }
    if (instance->actors.root == nullptr) {
      report("actor-build-failed", scope.instancePath, scope.slot,
             "An actual instance failed to build its private runtime actors.");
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
      report("actor-layer-missing", definition.layerPath, definition.source,
             "An actual layer has no runtime binding in its instance.");
      return nullptr;
    }
    SVGDocumentSceneLayer snapshot = {};
    snapshot.instancePath = instance->instancePath;
    snapshot.layerPath = definition.layerPath;
    snapshot.contextDoc = instance->contextDoc;
    snapshot.source = definition.source;
    snapshot.instanceIndex = definition.instanceIndex;
    snapshot.copyOrdinal = copyOrdinal;
    snapshot.isBindingTarget =
        instance->actors.binding.get<tgfx::Layer>(definition.source) == runtimeLayer;
    snapshot.parentLayer = definition.parentLayer;
    snapshot.runtimeLayer = std::move(runtimeLayer);
    frame->layers.push_back(std::move(snapshot));
  }
  for (size_t i = 1; i < scopes.size(); i++) {
    const auto& scope = scopes[i];
    auto slot = frame->layers[scope.slotLayer].runtimeLayer;
    if (!slot->addChildAt(frame->instances[i]->actors.root, 0)) {
      report("actor-attachment-failed", scope.instancePath, scope.slot,
             "An actual composition could not be attached to its runtime slot.");
      return nullptr;
    }
  }
  return resolveMasks(frame.get()) ? frame : nullptr;
}

bool SVGDocumentSceneRuntime::resolveMasks(SVGDocumentSceneFrame* frame) {
  for (size_t i = 0; i < frame->layers.size(); i++) {
    auto& layer = frame->layers[i];
    if (layer.source->mask == nullptr) {
      continue;
    }
    size_t scopeIndex = layer.instanceIndex;
    const SVGDocumentSceneLayer* mask = nullptr;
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
          return report(
              "mask-instance-ambiguous", layer.layerPath, layer.source,
              "A cross-instance mask reference resolves to multiple actual layer copies.");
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
        return report("reference-cycle", frame->layers[i].layerPath, frame->layers[i].source,
                      "Actual mask references form a cycle.");
      }
      current = frame->layers[current].maskLayer;
    }
  }
  for (auto& layer : frame->layers) {
    if (layer.maskLayer != NoIndex) {
      layer.runtimeLayer->setMask(frame->layers[layer.maskLayer].runtimeLayer);
    }
  }
  // A tgfx Layer holds one mask at a time, so shared masks stay addressable through each owner's
  // resolved maskLayer index.
  return true;
}

bool SVGDocumentSceneRuntime::appendDriver(SVGDocumentSceneInstance* instance, Animation* animation,
                                           const AnimationTimeline* timeline, size_t ordinal) {
  int64_t durationUs = 0;
  int64_t offsetUs = 0;
  if (!AnimationDurationUs(animation, &durationUs) ||
      (timeline != nullptr &&
       !FramesToUsChecked(timeline->evaluationOffset, animation->frameRate, &offsetUs))) {
    return report(
        "animation-time-invalid", instance->instancePath, animation,
        "An actual animation duration, frame rate or content offset is outside safe bounds.");
  }
  SVGAnimationDriver driver = {};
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

bool SVGDocumentSceneRuntime::selectDrivers(SVGDocumentSceneFrame* frame) {
  drivers.clear();
  if (!options.exportAnimation) {
    return true;
  }
  auto* root = frame->instances.front().get();
  auto* selectionWarnings = plan == nullptr ? warnings : nullptr;
  auto* selectionDiagnostics = plan == nullptr ? options.diagnostics : nullptr;
  if (!SVGAnimationPlan::SelectRootDrivers(document, &root->actors.binding, options.animation,
                                           selectionWarnings, &root->drivers,
                                           selectionDiagnostics)) {
    return report("animation-selection-failed", "root", document,
                  "The requested root animation selection is missing or host-driven.");
  }
  // A root animation is driven by the timeline attached to the Layer that owns its target. A
  // timeline on an unrelated Layer must not leak into the root driver, and nested offsets stay
  // with the mounted Composition drivers below.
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
        return report("animation-time-invalid", "root", animation,
                      "An actual root layer timeline offset is outside safe bounds.");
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
          return report("timeline-target-invalid", instance->instancePath, instance->slot,
                        "A StateMachine driver target is missing or has the wrong node type.");
        }
        bool strict = options.animation.policy == SVGAnimationPolicy::Strict;
        if ((strict || plan == nullptr) &&
            !report("state-machine-selected", instance->instancePath, node,
                    "An actual Composition driver is a host-driven StateMachine.", strict)) {
          return false;
        }
        continue;
      }
      if (timeline->timelineType() != TimelineType::Animation) {
        return report("timeline-type-unsupported", instance->instancePath, instance->slot,
                      "An actual Composition driver has an unknown timeline type.");
      }
      const auto* animationTimeline = static_cast<const AnimationTimeline*>(timeline);
      auto* node = instance->contextDoc->findNode(animationTimeline->animationId);
      if (node == nullptr || node->nodeType() != NodeType::Animation) {
        return report("timeline-target-invalid", instance->instancePath, instance->slot,
                      "An Animation driver target is missing or has the wrong node type.");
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
    drivers.insert(drivers.end(), instance->drivers.begin(), instance->drivers.end());
  }
  return true;
}

std::shared_ptr<const SVGDocumentSceneFrame> SVGDocumentSceneRuntime::PrepareFrame(
    int64_t elapsedUs, float mix, bool pinRepeaterCopies) {
  if (budget->failed() || !std::isfinite(mix)) {
    return nullptr;
  }
  ScopedAllocationBudget sourceBudget(budget);
  auto frame = buildActors(pinRepeaterCopies);
  if (frame == nullptr || !selectDrivers(frame.get())) {
    return nullptr;
  }
  frame->elapsedUs = std::max<int64_t>(0, elapsedUs);
  for (const auto& instance : frame->instances) {
    for (const auto& driver : instance->drivers) {
      bool skipUnsupported = options.animation.policy == SVGAnimationPolicy::BestEffort;
      if (!ApplyAnimationToBinding(driver.animation, &instance->actors.binding, driver.contextDoc,
                                   driver.playing ? frame->elapsedUs : 0, driver.offsetUs, mix,
                                   skipUnsupported)) {
        report("animation-evaluation-failed", driver.instancePath, driver.animation,
               "An actual animation failed typed payload, clock or runtime writer validation.");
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
        report(holder->failureReason() == nullptr ? "text-layout-failed" : holder->failureReason(),
               instance->instancePath, holder->failedNode(),
               "An actual text reshape failed; no stale or partial glyph output is exported.");
        return nullptr;
      }
    }
  }
  latest = frame;
  return frame;
}

const SVGDocumentSceneLayer* SVGDocumentSceneRuntime::LookupLayer(const std::string& path,
                                                                  const Layer* layer) const {
  return latest == nullptr ? nullptr : latest->LookupLayer(path, layer);
}

const SVGDocumentSceneLayer* SVGDocumentSceneRuntime::LookupLayer(const std::string& path) const {
  return latest == nullptr ? nullptr : latest->LookupLayer(path);
}

}  // namespace pagx
