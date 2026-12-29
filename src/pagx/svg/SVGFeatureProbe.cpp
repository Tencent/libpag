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

#include "pagx/svg/SVGFeatureProbe.h"
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include "pagx/PAGXChannelTable.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/ColorSource.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/LayerFilter.h"
#include "pagx/nodes/LayerStyle.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/svg/SVGTrackCompiler.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/LayerTransformUtils.h"
#include "pagx/utils/TextureFilterUtils.h"

namespace pagx {

struct MountedInputScope {
  PAGXDocument* document = nullptr;
  const Composition* composition = nullptr;
  const Layer* slot = nullptr;
  std::string path = {};
  std::unordered_set<const Node*> nodes = {};
  std::unordered_map<const Layer*, bool> visible = {};
};

class SVGInputValidator {
 public:
  SVGInputValidator(const std::shared_ptr<SVGExportBudget>& budget, const SVGExportOptions& options)
      : budget(budget), options(options),
        sourceMetadata(GetAllocationBudget(), AllocationKind::WorkingBytes) {
  }

  bool validate(PAGXDocument* document) {
    if (document == nullptr || budget == nullptr || !collectDocuments(document, 0)) {
      return false;
    }
    if (!sourceMetadata.grow(sizeof(MountedInputScope) + 256)) {
      budget->reject("reachable input metadata allocation budget exceeded", "root", document);
      return false;
    }
    MountedInputScope root = {};
    root.document = document;
    root.path = "root";
    scopes.push_back(std::move(root));
    if (!indexMountedLayers(document->layers, document, 0, "root")) {
      return false;
    }
    for (size_t index = 0; index < scopes.size(); ++index) {
      activeScope = index;
      const auto& layers = scopes[index].composition != nullptr ? scopes[index].composition->layers
                                                                : scopes[index].document->layers;
      for (const auto* layer : layers) {
        if (!visit(layer, 0, scopes[index].path)) {
          return false;
        }
      }
    }
    if (!validateDriverResources(document)) {
      return false;
    }
    for (const auto& scope : scopes) {
      for (const auto& entry : scope.visible) {
        possibleVisible[entry.first] = possibleVisible[entry.first] || entry.second;
      }
    }
    for (const auto* layer : mountedOrder) {
      if (!validateMaskChain(layer, "root/mask")) {
        return false;
      }
    }
    return !budget->failed();
  }

 private:
  bool checkCount(size_t& current, size_t amount, size_t maximum, const char* name,
                  const std::string& path, const Node* node) {
    if (current > maximum || amount > maximum - current) {
      budget->reject(std::string("budget exceeded: ") + name, path, node);
      return false;
    }
    current += amount;
    return true;
  }

  bool collectDocuments(PAGXDocument* document, size_t depth) {
    if (depth > budget->limits.maxReferenceDepth) {
      budget->reject("budget exceeded: maxReferenceDepth");
      return false;
    }
    if (documents.count(document) != 0) {
      return true;
    }
    if (!sourceMetadata.grow(64)) {
      budget->reject("reachable document metadata budget exceeded");
      return false;
    }
    documents.insert(document);
    std::string blockingError = {};
    for (const auto& error : document->errors) {
      if (error.rfind("Duplicate node id ", 0) == 0) {
        continue;
      }
      blockingError = error;
      break;
    }
    if (!blockingError.empty() || !std::isfinite(document->width) ||
        !std::isfinite(document->height) || document->width < 0 || document->height < 0) {
      budget->reject(blockingError.empty() ? "invalid document dimensions" : blockingError);
      return false;
    }
    return true;
  }

  bool indexMountedLayers(const std::vector<Layer*>& layers, PAGXDocument* contextDoc, size_t depth,
                          const std::string& path) {
    if (depth > budget->limits.maxReferenceDepth) {
      budget->reject("budget exceeded: maxReferenceDepth", path);
      return false;
    }
    for (size_t index = 0; index < layers.size(); ++index) {
      const auto* layer = layers[index];
      auto layerPath = path + "/layer[" + std::to_string(index) + "]";
      if (layer == nullptr || !contextDoc->ownsNode(layer)) {
        budget->reject("mounted layer is outside its context document", layerPath);
        return false;
      }
      if (!ancestors.insert(layer).second) {
        budget->reject("cyclic mounted layer reference", layerPath, layer);
        return false;
      }
      if (!checkCount(mountedCount, 1, budget->limits.maxGeneratedElements, "maxGeneratedElements",
                      layerPath, layer)) {
        return false;
      }
      if (!sourceMetadata.grow(512)) {
        budget->reject("mounted layer metadata budget exceeded", layerPath, layer);
        return false;
      }
      if (mountedLayers.insert(layer).second) {
        mountedOrder.push_back(layer);
      }
      possibleVisible[layer] = false;
      if (layer->composition != nullptr || !layer->compositionFilePath.empty()) {
        auto* composition = layer->composition;
        auto* childDoc = layer->externalDoc != nullptr ? layer->externalDoc.get() : contextDoc;
        if (composition == nullptr || !collectDocuments(childDoc, depth + 1)) {
          budget->reject("unresolved mounted composition", layerPath, layer);
          return false;
        }
        if (!contextDoc->ownsNode(composition) && !childDoc->ownsNode(composition)) {
          budget->reject("mounted composition is outside its context documents", layerPath, layer);
          return false;
        }
        if (!std::isfinite(composition->width) || !std::isfinite(composition->height) ||
            composition->width < 0 || composition->height < 0) {
          budget->reject("invalid mounted composition dimensions", layerPath, composition);
          return false;
        }
        if (!ancestors.insert(composition).second) {
          budget->reject("cyclic mounted composition reference", layerPath, composition);
          return false;
        }
        if (!sourceMetadata.grow(sizeof(MountedInputScope) + 256)) {
          budget->reject("mounted scope metadata budget exceeded", layerPath, composition);
          return false;
        }
        MountedInputScope scope = {};
        scope.document = childDoc;
        scope.composition = composition;
        scope.slot = layer;
        scope.path = layerPath + "/composition";
        scopes.push_back(std::move(scope));
        if (!indexMountedLayers(composition->layers, childDoc, depth + 2,
                                layerPath + "/composition")) {
          return false;
        }
        ancestors.erase(composition);
      }
      if (!indexMountedLayers(layer->children, contextDoc, depth + 1, layerPath + "/children")) {
        return false;
      }
      ancestors.erase(layer);
    }
    return true;
  }

  bool validateDriver(const SVGAnimationDriver& driver, size_t scopeIndex) {
    auto clock = SVGTrackCompiler::Clock(driver.animation, driver.timeline);
    clock.playing = driver.playing;
    int64_t duration = 0;
    int64_t offset = 0;
    if (!clock.resolve(&duration, &offset) || duration <= 0) {
      if (options.animation.policy == SVGAnimationPolicy::BestEffort) {
        return true;
      }
      budget->reject("animation has a non-positive duration or invalid timing",
                     scopes[scopeIndex].path, driver.animation);
      return false;
    }
    for (const auto* object : driver.animation->objects) {
      if (object == nullptr) {
        budget->reject("invalid reachable animation object", scopes[scopeIndex].path,
                       driver.animation);
        return false;
      }
      const auto* target = driver.contextDoc->findNode(object->target);
      if (target == nullptr || scopes[scopeIndex].nodes.count(target) == 0) {
        continue;
      }
      for (const auto* channel : object->channels) {
        if (channel == nullptr) {
          budget->reject("invalid reachable animation channel", scopes[scopeIndex].path, target);
          return false;
        }
        // The animation schema also covers reference channels such as ImagePattern.image.
        const auto* definition = FindAnimationChannelDef(target->nodeType(), channel->name);
        if (definition == nullptr || !HasFlag(definition->flags, ChannelFlags::Animatable)) {
          continue;
        }
        bool image = channel->valueType() == ChannelValueType::ImageRef;
        bool visibility = target->nodeType() == NodeType::Layer && channel->name == "visible" &&
                          channel->valueType() == ChannelValueType::Bool;
        if (!image && !visibility) {
          continue;
        }
        size_t keys = image ? static_cast<const TypedChannel<ImageRef>*>(channel)->keyframes.size()
                            : static_cast<const TypedChannel<bool>*>(channel)->keyframes.size();
        if (keys > budget->limits.maxSamplesPerTrack) {
          budget->reject("budget exceeded: reachable resource events", scopes[scopeIndex].path,
                         target);
          return false;
        }
        size_t eventBytes = 0;
        AllocationReservation eventStorage(GetAllocationBudget(), AllocationKind::WorkingBytes);
        if (keys > std::numeric_limits<size_t>::max() - 4 ||
            !CheckedAllocationSize(keys + 4, 4 * sizeof(double), &eventBytes) ||
            !eventStorage.resize(eventBytes)) {
          budget->reject("reachable resource event allocation budget exceeded",
                         scopes[scopeIndex].path, target);
          return false;
        }
        std::vector<double> frames = {};
        if (!SVGTrackCompiler::CollectReachableFrames(channel, clock, &frames)) {
          budget->reject("reachable resource events are not representable", scopes[scopeIndex].path,
                         target);
          return false;
        }
        bool visible = false;
        for (auto frame : frames) {
          auto value = SVGTrackCompiler::Evaluate(channel, frame);
          if (image) {
            const auto* reference = std::get_if<ImageRef>(&value);
            const auto* resource =
                reference != nullptr ? driver.contextDoc->findNode(reference->id) : nullptr;
            if (resource == nullptr || resource->nodeType() != NodeType::Image) {
              budget->reject("invalid reachable image reference", scopes[scopeIndex].path, target);
              return false;
            }
            activeScope = scopeIndex;
            if (!visit(resource, 0, scopes[scopeIndex].path + "/resource")) {
              return false;
            }
            auto cache = ScopedImageResourceCache::Current();
            if (cache != nullptr) {
              ImageResourceLimits limits = {};
              auto result = cache->resolve(
                  static_cast<const Image*>(resource), ImageConsumer::ImagePattern, limits,
                  ScopedImageResourceCache::CurrentContext(), driver.contextDoc);
              if (result->state != ResourceState::Ready &&
                  result->state != ResourceState::ValidEmpty) {
                budget->reject(result->reason, scopes[scopeIndex].path, resource);
                return false;
              }
            }
          } else {
            const auto* enabled = std::get_if<bool>(&value);
            if (enabled == nullptr) {
              budget->reject("invalid reachable visibility value", scopes[scopeIndex].path, target);
              return false;
            }
            visible = visible || *enabled;
          }
        }
        if (visibility) {
          scopes[scopeIndex].visible[static_cast<const Layer*>(target)] = visible;
        }
      }
    }
    return true;
  }

  bool validateDriverResources(PAGXDocument* document) {
    if (!options.exportAnimation) {
      return true;
    }
    std::vector<SVGAnimationDriver> drivers = {};
    if (!SVGAnimationPlan::SelectRootDrivers(document, nullptr, options.animation, nullptr,
                                             &drivers, options.diagnostics)) {
      budget->reject("invalid root animation selection", "root", document);
      return false;
    }
    for (const auto& driver : drivers) {
      if (!validateDriver(driver, 0)) {
        return false;
      }
    }
    for (size_t index = 1; index < scopes.size(); ++index) {
      const auto& scope = scopes[index];
      std::vector<SVGAnimationDriver> nested = {};
      std::unordered_set<std::string> paused = {};
      for (const auto& timeline : scope.slot->timelines) {
        if (timeline == nullptr) {
          continue;
        }
        if (timeline->timelineType() != TimelineType::Animation) {
          if (options.animation.policy == SVGAnimationPolicy::Strict) {
            budget->reject("host-driven reachable timeline", scope.path, scope.slot);
            return false;
          }
          continue;
        }
        const auto* source = static_cast<const AnimationTimeline*>(timeline.get());
        auto* node = scope.document->findNode(source->animationId);
        if (node == nullptr || node->nodeType() != NodeType::Animation) {
          budget->reject("invalid reachable timeline target", scope.path, scope.slot);
          return false;
        }
        SVGAnimationDriver driver = {};
        driver.animation = static_cast<Animation*>(node);
        driver.timeline = source;
        driver.contextDoc = scope.document;
        driver.instancePath = scope.path;
        driver.playing = source->playing;
        nested.push_back(driver);
        if (!source->playing) {
          paused.insert(source->animationId);
        }
      }
      for (auto& driver : nested) {
        driver.playing = paused.count(driver.animation->id) == 0;
        if (!validateDriver(driver, index)) {
          return false;
        }
      }
    }
    return true;
  }

  bool validateMaskChain(const Layer* layer, const std::string& path) {
    std::unordered_set<const Layer*> chain = {layer};
    const auto* current = layer;
    size_t depth = 0;
    while (current->mask != nullptr && mountedLayers.count(current->mask) != 0 &&
           possibleVisible[current->mask]) {
      current = current->mask;
      if (!chain.insert(current).second) {
        budget->reject("cyclic mounted mask reference", path, layer);
        return false;
      }
      if (++depth > budget->limits.maxReferenceDepth) {
        budget->reject("budget exceeded: maxReferenceDepth", path, layer);
        return false;
      }
    }
    return true;
  }

  template <typename T>
  bool visitChildren(const std::vector<T*>& children, size_t depth, const std::string& path) {
    for (size_t index = 0; index < children.size(); ++index) {
      if (children[index] == nullptr) {
        budget->reject("invalid null reachable child", path + "/" + std::to_string(index));
        return false;
      }
      if (!visit(children[index], depth + 1, path + "/" + std::to_string(index))) {
        return false;
      }
    }
    return true;
  }

  bool visit(const Node* node, size_t depth, const std::string& path) {
    if (node == nullptr) {
      return true;
    }
    if (depth > budget->limits.maxReferenceDepth) {
      budget->reject("budget exceeded: maxReferenceDepth", path, node);
      return false;
    }
    if (!scopes[activeScope].document->ownsNode(node)) {
      budget->reject("reference outside its actual context document", path);
      return false;
    }
    if (!sourceMetadata.grow(256)) {
      budget->reject("reachable node metadata budget exceeded", path, node);
      return false;
    }
    if (!ancestors.insert(node).second) {
      budget->reject("cyclic reachable reference", path, node);
      return false;
    }
    scopes[activeScope].nodes.insert(node);
    bool valid = true;
    switch (node->nodeType()) {
      case NodeType::Layer: {
        const auto* layer = static_cast<const Layer*>(node);
        scopes[activeScope].visible[layer] = layer->visible;
        valid = checkCount(layerCount, 1, budget->limits.maxGeneratedElements,
                           "maxGeneratedElements", path, node);
        if (valid && layer->composition == nullptr &&
            (!layer->importDirective.source.empty() || !layer->importDirective.content.empty())) {
          budget->reject("unresolved layer import", path, node);
          valid = false;
        }
        if (valid && layer->composition == nullptr) {
          valid = visitChildren(layer->contents, depth, path + "/contents");
        }
        if (valid) {
          valid = visitChildren(layer->children, depth, path + "/children");
        }
        if (valid) {
          valid = visitChildren(layer->styles, depth, path + "/styles") &&
                  visitChildren(layer->filters, depth, path + "/filters");
        }
        break;
      }
      case NodeType::Composition:
        valid = visitChildren(static_cast<const Composition*>(node)->layers, depth, path);
        break;
      case NodeType::Group:
      case NodeType::TextBox:
        valid = visitChildren(static_cast<const Group*>(node)->elements, depth, path);
        break;
      case NodeType::Fill:
        valid = visit(static_cast<const Fill*>(node)->color, depth + 1, path + "/color");
        break;
      case NodeType::Stroke:
        valid = visit(static_cast<const Stroke*>(node)->color, depth + 1, path + "/color");
        break;
      case NodeType::LinearGradient:
      case NodeType::RadialGradient:
      case NodeType::ConicGradient:
      case NodeType::DiamondGradient:
        valid = visitChildren(static_cast<const Gradient*>(node)->colorStops, depth, path);
        break;
      case NodeType::ImagePattern:
        valid = visit(static_cast<const ImagePattern*>(node)->image, depth + 1, path + "/image");
        break;
      case NodeType::Path:
        valid = visit(static_cast<const Path*>(node)->data, depth + 1, path + "/data");
        break;
      case NodeType::TextPath:
        valid = visit(static_cast<const TextPath*>(node)->path, depth + 1, path + "/path");
        break;
      case NodeType::TextModifier:
        valid = visitChildren(static_cast<const TextModifier*>(node)->selectors, depth, path);
        break;
      case NodeType::Text:
        valid = visitChildren(static_cast<const Text*>(node)->glyphRuns, depth, path);
        break;
      case NodeType::GlyphRun: {
        const auto* run = static_cast<const GlyphRun*>(node);
        valid = checkCount(glyphCount, run->glyphs.size(), budget->limits.maxGlyphs, "maxGlyphs",
                           path, node) &&
                visit(run->font, depth + 1, path + "/font");
        break;
      }
      case NodeType::Font:
        valid = visitChildren(static_cast<const Font*>(node)->glyphs, depth, path);
        break;
      case NodeType::Glyph: {
        const auto* glyph = static_cast<const Glyph*>(node);
        valid = visit(glyph->path, depth + 1, path + "/path") &&
                visit(glyph->image, depth + 1, path + "/image");
        break;
      }
      case NodeType::PathData: {
        const auto* data = static_cast<const PathData*>(node);
        valid = checkCount(pointCount, data->countPoints(), budget->limits.maxGeometryPoints,
                           "maxGeometryPoints", path, node);
        size_t used = 0;
        for (auto verb : data->verbs()) {
          auto count = PathData::PointsPerVerb(verb);
          if (count < 0 || used > data->countPoints() ||
              static_cast<size_t>(count) > data->countPoints() - used) {
            valid = false;
            break;
          }
          used += static_cast<size_t>(count);
        }
        valid = valid && used == data->countPoints();
        for (const auto& point : data->points()) {
          valid = valid && std::isfinite(point.x) && std::isfinite(point.y);
        }
        if (!valid && !budget->failed()) {
          budget->reject("invalid path data", path, node);
        }
        break;
      }
      default:
        break;
    }
    ancestors.erase(node);
    return valid;
  }

  std::shared_ptr<SVGExportBudget> budget = nullptr;
  const SVGExportOptions& options;
  std::vector<MountedInputScope> scopes = {};
  std::unordered_map<const Layer*, bool> possibleVisible = {};
  size_t activeScope = 0;
  std::unordered_set<const PAGXDocument*> documents = {};
  AllocationReservation sourceMetadata;
  std::unordered_set<const Node*> ancestors = {};
  std::unordered_set<const Layer*> mountedLayers = {};
  std::vector<const Layer*> mountedOrder = {};
  size_t mountedCount = 0;
  size_t layerCount = 0;
  size_t glyphCount = 0;
  size_t pointCount = 0;
};

bool ValidateReachableInput(PAGXDocument* document, const SVGExportOptions& options,
                            const std::shared_ptr<SVGExportBudget>& budget) {
  SVGInputValidator validator(budget, options);
  return validator.validate(document);
}

static void Merge(SVGFeatureFlags* dst, const SVGFeatureFlags& src) {
  dst->hasTextPath |= src.hasTextPath;
  dst->hasTextModifier |= src.hasTextModifier;
  dst->hasPerspectiveTransform |= src.hasPerspectiveTransform;
  dst->hasConicGradient |= src.hasConicGradient;
  dst->hasDiamondGradient |= src.hasDiamondGradient;
  dst->hasTextureFilterUnsupportedChain |= src.hasTextureFilterUnsupportedChain;
  dst->hasBakedImagePattern |= src.hasBakedImagePattern;
}

static bool PatternNeedsRenderedTile(const ImagePattern* pattern) {
  if (pattern == nullptr || pattern->image == nullptr) {
    return false;
  }
  return pattern->tileModeX == TileMode::Mirror || pattern->tileModeY == TileMode::Mirror ||
         pattern->tileModeX == TileMode::Clamp || pattern->tileModeY == TileMode::Clamp;
}

static void ProbeColorSource(const ColorSource* source, SVGFeatureFlags* out) {
  if (source == nullptr) {
    return;
  }
  switch (source->nodeType()) {
    case NodeType::ConicGradient:
      out->hasConicGradient = true;
      break;
    case NodeType::DiamondGradient:
      out->hasDiamondGradient = true;
      break;
    case NodeType::ImagePattern:
      if (PatternNeedsRenderedTile(static_cast<const ImagePattern*>(source))) {
        out->hasBakedImagePattern = true;
      }
      break;
    default:
      break;
  }
}

SVGFeatureFlags ProbeElementsFeaturesForSVG(const std::vector<Element*>& elements) {
  SVGFeatureFlags out;
  for (const auto* el : elements) {
    if (el == nullptr) {
      continue;
    }
    switch (el->nodeType()) {
      case NodeType::TextPath:
        out.hasTextPath = true;
        break;
      case NodeType::TextModifier:
      case NodeType::RangeSelector:
        out.hasTextModifier = true;
        break;
      case NodeType::Fill:
        ProbeColorSource(static_cast<const Fill*>(el)->color, &out);
        break;
      case NodeType::Stroke:
        ProbeColorSource(static_cast<const Stroke*>(el)->color, &out);
        break;
      case NodeType::Group:
        Merge(&out, ProbeElementsFeaturesForSVG(static_cast<const Group*>(el)->elements));
        break;
      case NodeType::TextBox:
        Merge(&out, ProbeElementsFeaturesForSVG(static_cast<const TextBox*>(el)->elements));
        break;
      default:
        break;
    }
  }
  return out;
}

SVGFeatureFlags ProbeLayerFeaturesForSVG(const Layer* layer, bool ignoreRootVisibility) {
  SVGFeatureFlags out;
  if (layer == nullptr || (!ignoreRootVisibility && !layer->visible)) {
    return out;
  }
  // Aggregating descendant flags here would force the smallest enclosing layer to bake the
  // entire sub-tree into one PNG when any grandchild trips the probe, which both blows up the
  // output size and turns surrounding native content into non-editable raster. Composition
  // layers and child layers are visited separately by writeLayer, each running its own probe.
  // Filters and styles still belong to this layer, so they participate in the local probe.
  Merge(&out, ProbeElementsFeaturesForSVG(layer->contents));
  bool hasEffectiveTexture = false;
  bool hasUnsupportedTextureCompanion = false;
  for (const auto* filter : layer->filters) {
    if (filter == nullptr) {
      continue;
    }
    if (filter->nodeType() == NodeType::TextureFilter) {
      auto* texture = static_cast<const TextureFilter*>(filter);
      hasEffectiveTexture |=
          !IsTextureFilterIdentity(texture->sizeX, texture->sizeY, texture->radius);
    } else if (filter->nodeType() == NodeType::InnerShadowFilter ||
               filter->nodeType() == NodeType::NoiseFilter) {
      hasUnsupportedTextureCompanion = true;
    }
  }
  out.hasTextureFilterUnsupportedChain =
      hasEffectiveTexture && (hasUnsupportedTextureCompanion || !layer->styles.empty());
  // Mirrors tgfx Layer::canPreserve3D(): effects, a mask or a scrollRect flatten the subtree, so
  // such a layer keeps its vector output.
  out.hasPreserve3D = layer->preserve3D && layer->filters.empty() && layer->styles.empty() &&
                      layer->mask == nullptr && !layer->hasScrollRect;
  // Same narrowing as the PPT probe: only an x/y-varying perspective cannot flatten into the 2D
  // affine SVG output; a pure z-axis perspective matches tgfx's flattening (a constant w divide)
  // and preserve3D subtrees bake through hasPreserve3D.
  const auto localTransform = BuildLayerTransform3DWithAnchor(layer);
  out.hasPerspectiveTransform = localTransform.getRowColumn(3, 0) != 0 ||
                                localTransform.getRowColumn(3, 1) != 0 ||
                                localTransform.getRowColumn(3, 3) <= 0;
  return out;
}

}  // namespace pagx
