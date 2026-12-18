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

#include "pagx/svg/SVGExportSession.h"
#include <algorithm>
#include <cmath>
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
#include "pagx/svg/SVGEffectEmitter.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "renderer/TextHolder.h"
#include "tgfx/core/Path.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/vectors/VectorGroup.h"

namespace pagx {

namespace {

constexpr size_t NoIndex = std::numeric_limits<size_t>::max();

void AppendRuntimeElementPaths(const std::vector<std::shared_ptr<tgfx::VectorElement>>& elements,
                               const std::vector<Element*>& authored, const std::string& parentPath,
                               std::unordered_map<const void*, std::string>* paths) {
  std::unordered_map<const void*, std::vector<size_t>> ordinals = {};
  std::unordered_map<const void*, size_t> occurrences = {};
  for (size_t index = 0; index < authored.size(); index++) {
    if (authored[index] != nullptr) {
      ordinals[authored[index]].push_back(index);
    }
  }
  for (size_t index = 0; index < elements.size(); index++) {
    const auto& element = elements[index];
    if (element == nullptr) {
      continue;
    }
    const auto* source = element->sourceTag();
    auto found = ordinals.find(source);
    size_t occurrence = occurrences[source]++;
    size_t ordinal = found != ordinals.end() && occurrence < found->second.size()
                         ? found->second[occurrence]
                         : NoIndex;
    auto path = parentPath +
                (ordinal == NoIndex ? "/generated[" + std::to_string(index)
                                    : "/element[" + std::to_string(ordinal)) +
                "]";
    paths->emplace(element.get(), path);
    if (source != nullptr) {
      paths->emplace(source, path);
    }
    if (element->type() == tgfx::VectorElement::Type::VectorGroup) {
      const auto* group = static_cast<const tgfx::VectorGroup*>(element.get());
      const std::vector<Element*> empty = {};
      const Group* authoredGroup = nullptr;
      if (ordinal != NoIndex && (authored[ordinal]->nodeType() == NodeType::Group ||
                                 authored[ordinal]->nodeType() == NodeType::TextBox)) {
        authoredGroup = static_cast<const Group*>(authored[ordinal]);
      }
      AppendRuntimeElementPaths(group->elements(),
                                authoredGroup == nullptr ? empty : authoredGroup->elements, path,
                                paths);
    }
  }
}

std::string RuntimeElementPath(const SVGInstanceLayerSnapshot& layer, const void* endpoint,
                               const void* source, size_t fallback) {
  auto found = layer.elementPaths.find(endpoint);
  if (found == layer.elementPaths.end()) {
    found = layer.elementPaths.find(source);
  }
  return found == layer.elementPaths.end() ? "/geometry[" + std::to_string(fallback) + "]"
                                           : found->second;
}

bool ContourNeedsPixels(const SVGFrameSnapshot& frame, const std::shared_ptr<tgfx::Layer>& root,
                        size_t depth, size_t maximumDepth) {
  if (root == nullptr || depth > maximumDepth) {
    return root != nullptr;
  }
  for (const auto& layer : frame.layers) {
    if (layer.runtimeLayer != root) {
      continue;
    }
    for (const auto& draw : layer.draws) {
      for (const auto& paint : draw.paintSnapshots) {
        if (paint.colorSource.kind == tgfx::VectorColorSnapshot::Kind::ImagePattern) {
          return true;
        }
      }
      if (draw.textBlob != nullptr) {
        for (const auto& run : *draw.textBlob) {
          if (run.font.hasColor()) {
            return true;
          }
        }
      }
    }
    break;
  }
  auto mask = root->mask();
  if (mask != nullptr && mask->visible() && frame.root->contains(mask)) {
    if (root->maskType() != tgfx::LayerMaskType::Contour ||
        ContourNeedsPixels(frame, mask, depth + 1, maximumDepth)) {
      return true;
    }
  }
  for (const auto& child : root->children()) {
    if (!child->visible() || child->alpha() <= 0) {
      continue;
    }
    bool maskOwned = false;
    for (const auto& owner : frame.layers) {
      maskOwned = maskOwned || owner.runtimeLayer->mask() == child;
    }
    if (!maskOwned && ContourNeedsPixels(frame, child, depth + 1, maximumDepth)) {
      return true;
    }
  }
  return false;
}

size_t ResolveLimit(size_t value, size_t defaultValue) {
  return value == 0 ? defaultValue : value;
}

SVGBudget ResolveSessionBudget(const SVGBudget& input) {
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

void RecordBindingEndpoint(const void* sourceTag, SVGExportInstance* instance) {
  if (sourceTag == nullptr) {
    return;
  }
  auto* source = static_cast<const Node*>(sourceTag);
  auto* target = instance->actors.binding.getTarget(source);
  if (target != nullptr && target->rawObject() != nullptr) {
    instance->normalEndpoints[source] = target->rawObject();
  }
}

// A filter/style is not part of any draw op, so its runtime object must be paired with the authored
// node through the instance's actual effect-source map or its channel bindings never resolve.
void RecordEffectEndpoint(const void* effect, SVGExportInstance* instance) {
  if (effect == nullptr) {
    return;
  }
  const auto& sources = instance->actors.effectSources;
  auto found = sources.find(effect);
  if (found != sources.end() && found->second != nullptr) {
    instance->normalEndpoints[found->second] = effect;
  }
}

void RecordDrawEndpoints(const tgfx::VectorDrawOp& op, SVGExportInstance* instance) {
  RecordBindingEndpoint(op.sourceTag, instance);
  RecordBindingEndpoint(op.painterTag, instance);
  for (const auto& paint : op.paintSnapshots) {
    for (const auto& factor : paint.alphaFactors) {
      RecordBindingEndpoint(factor.sourceTag, instance);
    }
  }
  for (const auto& dependency : op.dependencies) {
    RecordBindingEndpoint(dependency.sourceTag, instance);
  }
  for (const auto& copy : op.copyProvenance) {
    RecordBindingEndpoint(copy.sourceTag, instance);
  }
  for (const auto& origin : op.sourceProvenance) {
    RecordBindingEndpoint(origin.sourceTag, instance);
    for (const auto& copy : origin.copyProvenance) {
      RecordBindingEndpoint(copy.sourceTag, instance);
    }
  }
}

const char* PreparedLimitName(tgfx::VectorPrepareUsage::Limit limit) {
  switch (limit) {
    case tgfx::VectorPrepareUsage::Limit::Draws:
    case tgfx::VectorPrepareUsage::Limit::Copies:
      return "maxGeneratedElements";
    case tgfx::VectorPrepareUsage::Limit::GeometryPoints:
      return "maxGeometryPoints";
    case tgfx::VectorPrepareUsage::Limit::Glyphs:
      return "maxGlyphs";
    case tgfx::VectorPrepareUsage::Limit::Depth:
      return "maxReferenceDepth";
    case tgfx::VectorPrepareUsage::Limit::None:
      return nullptr;
  }
  return nullptr;
}

class SnapshotDrawCollector : public tgfx::VectorDrawSink {
 public:
  SnapshotDrawCollector(std::vector<tgfx::VectorDrawOp>* draws,
                        const std::shared_ptr<SVGExportBudget>& budget, const std::string& path,
                        const Layer* source)
      : draws(draws), budget(budget), path(path), source(source) {
  }

  void drawShape(const tgfx::VectorDrawOp& op) override {
    append(op);
  }

  void drawGlyphRun(const tgfx::VectorDrawOp& op) override {
    append(op);
  }

  void drawOwnGeometry(const tgfx::VectorDrawOp& op) override {
    append(op);
  }

 private:
  void append(const tgfx::VectorDrawOp& op) {
    if (!budget->consume(SVGBudgetKind::GeneratedElements, 1)) {
      return;
    }
    if (op.shape != nullptr) {
      auto geometry = op.shape->getPath();
      if (!budget->consume(SVGBudgetKind::GeometryPoints, geometry.countPoints())) {
        return;
      }
    }
    if (op.textBlob != nullptr) {
      for (const auto& run : *op.textBlob) {
        if (!budget->consume(SVGBudgetKind::Glyphs, run.glyphCount)) {
          return;
        }
      }
    }
    if (op.paints.size() != op.paintSnapshots.size()) {
      budget->reject("prepared paint snapshot count does not match paint count", path, source);
      return;
    }
    for (const auto& paint : op.paintSnapshots) {
      size_t stops = std::max(paint.colorSource.colors.size(), paint.colorSource.positions.size());
      if (!budget->consume(SVGBudgetKind::GeometryPoints, stops)) {
        return;
      }
    }
    draws->push_back(op);
    draws->back().geometry = nullptr;
  }

  std::vector<tgfx::VectorDrawOp>* draws = nullptr;
  std::shared_ptr<SVGExportBudget> budget = nullptr;
  std::string path = {};
  const Layer* source = nullptr;
};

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

std::string FormatSVGPreparedDrawIdentity(const SVGPreparedDrawIdentityParts& parts) {
  std::string identity =
      parts.layerPath + "/source" + parts.sourcePath + "/painter" + parts.painterPath;
  for (const auto& origin : parts.origins) {
    identity += "/origin" + origin.path;
    for (const auto& copy : origin.copies) {
      identity += "/from" + copy.path + "/copy[" + std::to_string(copy.copyIndex) + "]";
    }
  }
  for (const auto& copy : parts.repeats) {
    identity += "/repeat" + copy.path + "/copy[" + std::to_string(copy.copyIndex) + "]";
  }
  identity += "/glyph[" + std::to_string(parts.glyphOrdinal) + "]";
  identity += parts.overlay ? "/overlay" : "/base";
  return identity;
}

std::string SVGPreparedDrawIdentity(const SVGInstanceLayerSnapshot& layer,
                                    const tgfx::VectorDrawOp& draw, size_t glyphOrdinal,
                                    tgfx::VectorPaintSnapshot::Role role) {
  SVGPreparedDrawIdentityParts parts = {};
  parts.layerPath = layer.layerPath;
  parts.sourcePath =
      RuntimeElementPath(layer, draw.sourceEndpoint, draw.sourceTag, draw.geometryOrdinal);
  parts.painterPath =
      RuntimeElementPath(layer, draw.painterEndpoint, draw.painterTag, draw.geometryOrdinal);
  for (const auto& origin : draw.sourceProvenance) {
    SVGProvenanceOriginRef originRef = {};
    originRef.path =
        RuntimeElementPath(layer, origin.runtimeEndpoint, origin.sourceTag, draw.geometryOrdinal);
    for (const auto& copy : origin.copyProvenance) {
      SVGProvenanceCopyRef copyRef = {};
      copyRef.path = RuntimeElementPath(layer, copy.runtimeEndpoint, copy.sourceTag, 0);
      copyRef.copyIndex = copy.copyIndex;
      originRef.copies.push_back(copyRef);
    }
    parts.origins.push_back(originRef);
  }
  for (const auto& copy : draw.copyProvenance) {
    SVGProvenanceCopyRef copyRef = {};
    copyRef.path = RuntimeElementPath(layer, copy.runtimeEndpoint, copy.sourceTag, 0);
    copyRef.copyIndex = copy.copyIndex;
    parts.repeats.push_back(copyRef);
  }
  parts.glyphOrdinal = glyphOrdinal;
  parts.overlay = role != tgfx::VectorPaintSnapshot::Role::Base;
  return FormatSVGPreparedDrawIdentity(parts);
}

const SVGInstanceLayerSnapshot* SVGFrameSnapshot::LookupLayer(const std::string& path,
                                                              const Layer* layer) const {
  for (const auto& snapshot : layers) {
    if (snapshot.instancePath == path && snapshot.source == layer && snapshot.isBindingTarget) {
      return &snapshot;
    }
  }
  return nullptr;
}

const SVGInstanceLayerSnapshot* SVGFrameSnapshot::LookupLayer(const std::string& path) const {
  for (const auto& snapshot : layers) {
    if (snapshot.layerPath == path) {
      return &snapshot;
    }
  }
  return nullptr;
}

bool SVGFrameSnapshot::IsBindingEndpoint(const std::string& path, const Node* source,
                                         const void* endpoint) const {
  if (source == nullptr || endpoint == nullptr) {
    return false;
  }
  for (const auto& instance : instances) {
    if (instance->instancePath == path) {
      auto target = instance->normalEndpoints.find(source);
      return target != instance->normalEndpoints.end() && target->second == endpoint;
    }
  }
  return false;
}

bool SVGFrameSnapshot::IsResourceEndpoint(const std::string& path, const Node* source,
                                          const void* identity, size_t index) const {
  if (source == nullptr || identity == nullptr) {
    return false;
  }
  for (const auto& instance : instances) {
    if (instance->instancePath != path) {
      continue;
    }
    for (const auto& endpoint : instance->resourceEndpoints) {
      if (endpoint.node == source && endpoint.identity == identity && endpoint.index == index) {
        return true;
      }
    }
    return false;
  }
  return false;
}

const RuntimeBinding* SVGFrameSnapshot::Bindings(const std::string& path) const {
  for (const auto& instance : instances) {
    if (instance->instancePath == path) {
      return &instance->actors.binding;
    }
  }
  return nullptr;
}

SVGExportSession::SVGExportSession(PAGXDocument* document, const SVGExportOptions& options,
                                   std::vector<std::string>* warnings,
                                   std::shared_ptr<SVGExportBudget> budget)
    : document(document), options(options), warnings(warnings), budget(std::move(budget)) {
  imageResources = std::make_shared<ImageResourceCache>(this->budget);
}

std::shared_ptr<const ResourceResult> SVGExportSession::resolveImage(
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
  const bool budgetFailure = result->reason.find("budget") != std::string::npos ||
                             budget->failureReason().find("budget") != std::string::npos;
  if (options.staticPolicy == SVGStaticExportPolicy::BestEffort && !budgetFailure) {
    reportDropped(code, instancePath.empty() ? "root" : instancePath, image, message);
  } else {
    report(code, instancePath.empty() ? "root" : instancePath, image, message);
  }
  return result;
}

std::unique_ptr<SVGExportSession> SVGExportSession::Make(PAGXDocument* document,
                                                         const SVGExportOptions& options,
                                                         std::vector<std::string>* warnings,
                                                         std::shared_ptr<SVGExportBudget> budget) {
  if (budget == nullptr) {
    budget = std::make_shared<SVGExportBudget>(ResolveSessionBudget(options.budget));
  }
  ScopedAllocationBudget sourceBudget(budget);
  auto session = std::unique_ptr<SVGExportSession>(
      new SVGExportSession(document, options, warnings, std::move(budget)));
  return session->initialize() ? std::move(session) : nullptr;
}

bool SVGExportSession::report(const std::string& code, const std::string& path, const Node* source,
                              const std::string& message, bool fatal) {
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
    diagnostic.stateSource = "export-session";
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

void SVGExportSession::reportDropped(const std::string& code, const std::string& path,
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
  diagnostic.stateSource = "export-session";
  diagnostic.message = message;
  diagnostic.action = SVGDiagnosticAction::Dropped;
  options.diagnostics->push_back(std::move(diagnostic));
}

bool SVGExportSession::initialize() {
  if (document == nullptr || !document->isLayoutApplied()) {
    return report("session-template-invalid", "root", document,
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

bool SVGExportSession::collectLayers(const std::vector<Layer*>& layers, size_t instanceIndex,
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

bool SVGExportSession::collectElements(const std::vector<Element*>& elements,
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

bool SVGExportSession::checkTemplateQuota(SVGBudgetKind kind, size_t amount, size_t* total,
                                          const std::string& path, const Node* source) {
  size_t available = budget->remaining(kind);
  if (*total > available || amount > available - *total) {
    return report("budget-exceeded", path, source,
                  "Expanded template geometry or glyph inputs exceed export allocation quota.");
  }
  *total += amount;
  return true;
}

std::shared_ptr<SVGFrameSnapshot> SVGExportSession::buildActors(bool pinRepeaterCopies) {
  if (templateGeometryPoints > budget->remaining(SVGBudgetKind::GeometryPoints) ||
      templateGlyphs > budget->remaining(SVGBudgetKind::Glyphs)) {
    report("budget-exceeded", "root", document,
           "The remaining export quota cannot allocate another template actor graph.");
    return nullptr;
  }
  auto frame = std::make_shared<SVGFrameSnapshot>();
  for (const auto& scope : scopes) {
    auto instance = std::make_unique<SVGExportInstance>();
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
      const auto& failure = instance->actors.resourceFailures.front();
      const char* code = "resource-failed";
      if (failure.state == ResourceState::Missing) {
        code = "resource-missing";
      } else if (failure.state == ResourceState::Invalid) {
        code = "resource-invalid";
      }
      std::string message =
          failure.reason.empty() ? "An actual image source could not be resolved." : failure.reason;
      if (failure.node != nullptr && failure.node->nodeType() == NodeType::Image) {
        const auto* image = static_cast<const Image*>(failure.node);
        if (!image->filePath.empty()) {
          message += " (" + image->filePath + ")";
        }
      }
      if (options.staticPolicy == SVGStaticExportPolicy::BestEffort &&
          failure.reason.find("budget") == std::string::npos) {
        // The runtime builder already left the affected paint empty. BestEffort keeps the rest of
        // the document, matching the export panel's "a missing image only loses that image" rule;
        // allocation budget failures stay fatal under every policy.
        reportDropped(code, scope.instancePath, failure.node, message);
      } else {
        report(code, scope.instancePath, failure.node, message);
        return nullptr;
      }
    }
    if (!instance->actors.textFailures.empty()) {
      const auto& failure = instance->actors.textFailures.front();
      report(failure.reason == nullptr ? "text-layout-failed" : failure.reason, scope.instancePath,
             failure.node,
             "An actual text input failed to produce a complete layout or glyph blob.");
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
    SVGInstanceLayerSnapshot snapshot = {};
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

bool SVGExportSession::resolveMasks(SVGFrameSnapshot* frame) {
  for (size_t i = 0; i < frame->layers.size(); i++) {
    auto& layer = frame->layers[i];
    if (layer.source->mask == nullptr) {
      continue;
    }
    size_t scopeIndex = layer.instanceIndex;
    const SVGInstanceLayerSnapshot* mask = nullptr;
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

bool SVGExportSession::appendDriver(SVGExportInstance* instance, Animation* animation,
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

bool SVGExportSession::selectDrivers(SVGFrameSnapshot* frame) {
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

bool SVGExportSession::captureLayers(SVGFrameSnapshot* frame) {
  for (const auto& instance : frame->instances) {
    instance->actors.binding.collectResourceEndpoints(instance->resourceEndpoints);
  }
  for (auto& layer : frame->layers) {
    auto* runtime = layer.runtimeLayer.get();
    auto* instance = frame->instances[layer.instanceIndex].get();
    RecordBindingEndpoint(layer.source, instance);
    layer.runtimeParent = runtime->parent();
    layer.filters = runtime->filters();
    layer.styles = runtime->layerStyles();
    for (const auto& filter : layer.filters) {
      RecordEffectEndpoint(filter.get(), instance);
    }
    for (const auto& style : layer.styles) {
      RecordEffectEndpoint(style.get(), instance);
    }
    layer.matrix = runtime->matrix();
    layer.matrix3D = runtime->matrix3D();
    layer.alpha = runtime->alpha();
    layer.visible = runtime->visible();
    layer.blendMode = runtime->blendMode();
    layer.scrollRect = runtime->scrollRect();
    layer.maskType = runtime->maskType();
    layer.preserve3D = runtime->preserve3D();
    layer.groupOpacity = runtime->allowsGroupOpacity();
    layer.passThroughBackground = runtime->passThroughBackground();
    layer.antiAlias = runtime->allowsEdgeAntialiasing();
    if (runtime->type() == tgfx::LayerType::Vector) {
      const auto* vector = static_cast<const tgfx::VectorLayer*>(runtime);
      AppendRuntimeElementPaths(vector->contents(), layer.source->contents, "",
                                &layer.elementPaths);
      SnapshotDrawCollector collector(&layer.draws, budget, layer.layerPath, layer.source);
      tgfx::VectorPrepareLimits limits = {};
      limits.maxDraws = budget->remaining(SVGBudgetKind::GeneratedElements);
      limits.maxGeometryPoints = budget->remaining(SVGBudgetKind::GeometryPoints);
      limits.maxGlyphs = budget->remaining(SVGBudgetKind::Glyphs);
      limits.maxCopies = budget->remaining(SVGBudgetKind::GeneratedElements);
      limits.maxDepth = budget->limits.maxReferenceDepth;
      tgfx::VectorPrepareUsage usage = {};
      bool prepared =
          static_cast<tgfx::VectorLayer*>(runtime)->prepareDraws(&collector, limits, &usage);
      layer.prepareUsage = usage;
      if (!prepared || budget->failed()) {
        if (budget->failed() && budget->failureReason().find("budget") != std::string::npos) {
          return report("budget-exceeded", layer.layerPath, layer.source, budget->failureReason());
        }
        auto* limitName = PreparedLimitName(usage.limit);
        if (limitName != nullptr) {
          return report("budget-exceeded", layer.layerPath, layer.source,
                        std::string("budget exceeded: ") + limitName);
        }
        if (budget->failed()) {
          // A non-quota failure already latched the shared budget; name the actual draw failure
          // instead of relabelling it as a quota rejection.
          return report("prepared-draw-failed", layer.layerPath, layer.source,
                        budget->failureReason());
        }
        return report("prepared-draw-failed", layer.layerPath, layer.source,
                      "An actual vector layer failed to prepare its final draws.");
      }
      for (const auto& draw : layer.draws) {
        RecordDrawEndpoints(draw, instance);
      }
    }
  }
  for (auto& layer : frame->layers) {
    auto mask = layer.runtimeLayer->mask();
    bool validMask = mask != nullptr && mask->visible() && frame->root->contains(mask);
    bool pixelMask =
        validMask && (layer.maskType != tgfx::LayerMaskType::Contour ||
                      ContourNeedsPixels(*frame, mask, 0, budget->limits.maxReferenceDepth));
    layer.preserves3DContext = layer.preserve3D && layer.filters.empty() && layer.styles.empty() &&
                               !validMask && layer.scrollRect.isEmpty();
    bool isolation = layer.blendMode != tgfx::BlendMode::SrcOver || !layer.passThroughBackground ||
                     !layer.filters.empty() || pixelMask;
    layer.compositesAlpha = !layer.preserves3DContext && (isolation || layer.groupOpacity);
    layer.needsOffscreen =
        !layer.preserves3DContext && (isolation || (layer.alpha < 1 && layer.groupOpacity));
  }
  return true;
}

std::shared_ptr<const SVGFrameSnapshot> SVGExportSession::PrepareFrame(int64_t elapsedUs, float mix,
                                                                       bool pinRepeaterCopies) {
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
  if (!captureLayers(frame.get())) {
    return nullptr;
  }
  latest = frame;
  if (!CaptureSVGEffectSnapshots(frame.get(), budget, warnings)) {
    return nullptr;
  }
  return frame;
}

std::shared_ptr<const SVGFrameSnapshot> SVGExportSession::PrepareProbeFrame(
    int64_t elapsedUs, bool pinRepeaterCopies) {
  auto mainBudget = budget;
  budget = std::make_shared<SVGExportBudget>(mainBudget->limits);
  auto frame = PrepareFrame(elapsedUs, 1, pinRepeaterCopies);
  budget = mainBudget;
  return frame;
}

const SVGInstanceLayerSnapshot* SVGExportSession::LookupLayer(const std::string& path,
                                                              const Layer* layer) const {
  return latest == nullptr ? nullptr : latest->LookupLayer(path, layer);
}

const SVGInstanceLayerSnapshot* SVGExportSession::LookupLayer(const std::string& path) const {
  return latest == nullptr ? nullptr : latest->LookupLayer(path);
}

const RuntimeBinding* SVGExportSession::Bindings(const std::string& path) const {
  return latest == nullptr ? nullptr : latest->Bindings(path);
}

}  // namespace pagx
