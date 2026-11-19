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
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/ColorSource.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/utils/LayerTransformUtils.h"

namespace pagx {

class SVGInputValidator {
 public:
  explicit SVGInputValidator(const std::shared_ptr<SVGExportBudget>& budget) : budget(budget) {
  }

  bool validate(PAGXDocument* document) {
    if (document == nullptr || budget == nullptr || !collectDocuments(document, 0)) {
      return false;
    }
    for (const auto* layer : document->layers) {
      if (!visit(layer, 0, "root")) {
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
    if (!documents.insert(document).second) {
      return true;
    }
    if (!document->errors.empty() || !std::isfinite(document->width) ||
        !std::isfinite(document->height) || document->width < 0 || document->height < 0) {
      budget->reject(document->errors.empty() ? "invalid document dimensions"
                                              : document->errors.front());
      return false;
    }
    for (const auto& node : document->nodes) {
      if (node == nullptr) {
        budget->reject("invalid null document node");
        return false;
      }
      owners.emplace(node.get(), document);
    }
    for (const auto& node : document->nodes) {
      if (node->nodeType() != NodeType::Layer) {
        continue;
      }
      const auto* layer = static_cast<const Layer*>(node.get());
      if (layer->externalDoc != nullptr && !collectDocuments(layer->externalDoc.get(), depth + 1)) {
        return false;
      }
    }
    return true;
  }

  template <typename T>
  bool visitChildren(const std::vector<T*>& children, size_t depth, const std::string& path) {
    for (size_t index = 0; index < children.size(); ++index) {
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
    if (owners.find(node) == owners.end()) {
      budget->reject("reference outside the supplied documents", path);
      return false;
    }
    if (!ancestors.insert(node).second) {
      budget->reject("cyclic reachable reference", path, node);
      return false;
    }
    bool valid = true;
    switch (node->nodeType()) {
      case NodeType::Layer: {
        const auto* layer = static_cast<const Layer*>(node);
        valid = checkCount(layerCount, 1, budget->limits.maxGeneratedElements,
                           "maxGeneratedElements", path, node);
        if (valid &&
            (!layer->importDirective.source.empty() || !layer->importDirective.content.empty())) {
          budget->reject("unresolved layer import", path, node);
          valid = false;
        }
        if (valid) {
          valid = visit(layer->mask, depth + 1, path + "/mask");
        }
        if (valid && layer->composition != nullptr) {
          valid = visit(layer->composition, depth + 1, path + "/composition");
        } else if (valid) {
          valid = visitChildren(layer->contents, depth, path + "/contents");
        }
        if (valid) {
          valid = visitChildren(layer->children, depth, path + "/children");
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
  std::unordered_set<const PAGXDocument*> documents = {};
  std::unordered_map<const Node*, const PAGXDocument*> owners = {};
  std::unordered_set<const Node*> ancestors = {};
  size_t layerCount = 0;
  size_t glyphCount = 0;
  size_t pointCount = 0;
};

bool ValidateReachableInput(PAGXDocument* document, const SVGExportOptions&,
                            const std::shared_ptr<SVGExportBudget>& budget) {
  SVGInputValidator validator(budget);
  return validator.validate(document);
}

static void Merge(SVGFeatureFlags* dst, const SVGFeatureFlags& src) {
  dst->hasTextPath |= src.hasTextPath;
  dst->hasTextModifier |= src.hasTextModifier;
  dst->hasPerspectiveTransform |= src.hasPerspectiveTransform;
  dst->hasConicGradient |= src.hasConicGradient;
  dst->hasDiamondGradient |= src.hasDiamondGradient;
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

SVGFeatureFlags ProbeLayerFeaturesForSVG(const Layer* layer) {
  SVGFeatureFlags out;
  if (layer == nullptr || !layer->visible) {
    return out;
  }
  // Aggregating descendant flags here would force the smallest enclosing layer to bake the
  // entire sub-tree into one PNG when any grandchild trips the probe, which both blows up the
  // output size and turns surrounding native content into non-editable raster. Composition
  // layers and child layers are visited separately by writeLayer, each running its own probe.
  Merge(&out, ProbeElementsFeaturesForSVG(layer->contents));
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
