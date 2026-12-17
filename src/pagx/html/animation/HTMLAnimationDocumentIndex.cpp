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

#include "pagx/html/animation/HTMLAnimationDocumentIndex.h"
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/LayerTransformUtils.h"

namespace pagx {
namespace html_animation {

namespace {

// Appends the playable animations among `nodes` that were not collected yet. An invalid frame rate
// normalizes to the default at export, so only duration and targets decide playability.
void AppendPlayableAnimations(const std::vector<Node*>& nodes, DocumentIndex& index,
                              std::unordered_set<const Animation*>& seen) {
  for (auto* node : nodes) {
    if (node == nullptr || node->nodeType() != NodeType::Animation) {
      continue;
    }
    auto* anim = static_cast<const Animation*>(node);
    if (anim->duration > 0 && !anim->objects.empty() && seen.insert(anim).second) {
      index.animations.push_back(anim);
    }
  }
}

void IndexElements(const std::vector<Element*>& elements,
                   std::unordered_map<const SolidColor*, const Node*>& solidToPainter) {
  for (auto* el : elements) {
    if (el == nullptr) {
      continue;
    }
    auto type = el->nodeType();
    if (type == NodeType::Fill) {
      auto* fill = static_cast<const Fill*>(el);
      if (fill->color != nullptr && fill->color->nodeType() == NodeType::SolidColor) {
        solidToPainter[static_cast<const SolidColor*>(fill->color)] = fill;
      }
    } else if (type == NodeType::Stroke) {
      auto* stroke = static_cast<const Stroke*>(el);
      if (stroke->color != nullptr && stroke->color->nodeType() == NodeType::SolidColor) {
        solidToPainter[static_cast<const SolidColor*>(stroke->color)] = stroke;
      }
    } else if (type == NodeType::Group || type == NodeType::TextBox) {
      auto* grp = static_cast<const Group*>(el);
      IndexElements(grp->elements, solidToPainter);
    }
  }
}

// A mask reaches its paths through the same tree the static mask writer walks: element contents,
// nested layers and the mounted composition. Groups wrap the mask shapes in the common authored
// form, so a Group's own elements have to be visited too — otherwise a point animation on a path
// inside a mask Group finds no DOM target and the whole mask stays static.
void CollectMaskElements(const std::vector<Element*>& elements, Layer* hostLayer,
                         std::unordered_map<const Path*, Layer*>& maskPathToLayer, int depth);

void CollectMaskPaths(const Layer* maskLayer, Layer* hostLayer,
                      std::unordered_map<const Path*, Layer*>& maskPathToLayer, int depth = 0) {
  if (maskLayer == nullptr || hostLayer == nullptr ||
      depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return;
  }
  CollectMaskElements(maskLayer->contents, hostLayer, maskPathToLayer, depth);
  for (auto* child : maskLayer->children) {
    CollectMaskPaths(child, hostLayer, maskPathToLayer, depth + 1);
  }
  if (maskLayer->composition != nullptr) {
    for (auto* layer : maskLayer->composition->layers) {
      CollectMaskPaths(layer, hostLayer, maskPathToLayer, depth + 1);
    }
  }
}

void CollectMaskElements(const std::vector<Element*>& elements, Layer* hostLayer,
                         std::unordered_map<const Path*, Layer*>& maskPathToLayer, int depth) {
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return;
  }
  for (auto* el : elements) {
    if (el == nullptr) {
      continue;
    }
    if (el->nodeType() == NodeType::Path) {
      maskPathToLayer[static_cast<const Path*>(el)] = hostLayer;
    } else if (el->nodeType() == NodeType::Group) {
      CollectMaskElements(static_cast<const Group*>(el)->elements, hostLayer, maskPathToLayer,
                          depth + 1);
    }
  }
}

// Collects what a single layer contributes on its own: its element painters, its animation filters,
// the paths of its mask subtree and the offsets of the timelines it mounts.
void IndexLayerContents(Layer* layer, DocumentIndex& index, bool insideComposition) {
  IndexElements(layer->contents, index.solidToPainter);
  for (auto* filter : layer->filters) {
    if (filter != nullptr) {
      index.filterToLayer[filter] = layer;
    }
  }
  if (layer->mask != nullptr) {
    CollectMaskPaths(layer->mask, layer, index.maskPathToLayer);
  }
  for (const auto& tl : layer->timelines) {
    if (tl != nullptr && tl->timelineType() == TimelineType::Animation) {
      auto* animTl = static_cast<const AnimationTimeline*>(tl.get());
      std::string id = StripAtPrefix(animTl->animationId);
      // The offset is applied by the playback that owns a pre-composition: measured on
      // boundary/03, a root-level layer mounting a root animation renders identically with
      // evaluationOffset 0, 15 and 30, so emitting it as a CSS delay put the whole channel 30
      // frames late. A composition instance (and anything inside one) does honour it, which is
      // what timing/04-08 measure.
      bool offsetApplies = layer->composition != nullptr || insideComposition;
      if (!id.empty() && animTl->evaluationOffset != 0 && offsetApplies) {
        index.timelineOffsets[id] = animTl->evaluationOffset;
      }
    }
  }
}

// Walks the layer tree once, filling every part of `index`. A Composition is visited only the first
// time it is reached: siblings can mount the same source Composition.
void IndexLayerTree(const std::vector<Layer*>& layers, DocumentIndex& index,
                    std::unordered_set<const Animation*>& seenAnimations,
                    std::unordered_set<const Composition*>& visitedCompositions,
                    bool insideComposition) {
  for (auto* layer : layers) {
    if (layer == nullptr) {
      continue;
    }
    IndexLayerContents(layer, index, insideComposition);
    if (layer->composition != nullptr && visitedCompositions.insert(layer->composition).second) {
      AppendPlayableAnimations(layer->composition->animations, index, seenAnimations);
      IndexLayerTree(layer->composition->layers, index, seenAnimations, visitedCompositions, true);
    }
    IndexLayerTree(layer->children, index, seenAnimations, visitedCompositions,
                   insideComposition || layer->composition != nullptr);
  }
}

}  // namespace

// Single entry point for every document view the animation export needs.
DocumentIndex BuildDocumentIndex(const PAGXDocument& doc) {
  DocumentIndex index = {};
  std::unordered_set<const Animation*> seenAnimations = {};
  AppendPlayableAnimations(doc.animations, index, seenAnimations);
  std::unordered_set<const Composition*> visitedCompositions = {};
  IndexLayerTree(doc.layers, index, seenAnimations, visitedCompositions, false);
  return index;
}

// A coverage mask (Alpha / Luminance) is emitted as an inline <mask> whose geometry is a live SVG
// subtree, so the animated mask path needs a tag of its own. A contour mask is a clip outline: its
// animated geometry belongs to the masked element's `clip-path` instead.
bool MaskPathHasOwnTag(const Layer* maskedLayer) {
  return maskedLayer != nullptr && maskedLayer->maskType != MaskType::Contour;
}

namespace {

// A Path used by a mask lives in the mask layer's subtree, so the chain from the mask root down to
// its parent layer has to be accumulated the same way writeMaskGeometry does.
// Element-level half of the mask-path lookup. The target can sit directly in a layer's contents or
// inside a Group, and a Group bakes its own matrix into everything it paints, so a path nested in one
// carries that factor too. Only `contents` used to be scanned, so a mask path inside a Group came
// back as "not found" and its rebuilt `d` was emitted untransformed.
bool FindMaskPathMatrixInElements(const std::vector<Element*>& elements, const Path* target,
                                  const Matrix& parent, int depth, Matrix& out) {
  // Same ceiling the writers use: a pathological group tree must not recurse without bound.
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return false;
  }
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element == target) {
      out = parent;
      return true;
    }
    if (element->nodeType() != NodeType::Group) {
      continue;
    }
    auto* group = static_cast<const Group*>(element);
    if (FindMaskPathMatrixInElements(group->elements, target, parent * BuildGroupMatrix(group),
                                     depth + 1, out)) {
      return true;
    }
  }
  return false;
}

// Collects the shapes a RoundCorner rounds: every shape declared before it in the same element list.
// A nested Group opens its own scope, so the scan only looks at direct children.
bool CollectShapesBeforeRoundCorner(const std::vector<Element*>& elements,
                                    const RoundCorner* target,
                                    std::vector<const Element*>& shapes) {
  for (auto* element : elements) {
    if (element == target) {
      return true;
    }
    if (element == nullptr) {
      continue;
    }
    auto type = element->nodeType();
    if (type == NodeType::Rectangle || type == NodeType::Ellipse || type == NodeType::Path ||
        type == NodeType::Polystar) {
      shapes.push_back(element);
    }
  }
  return false;
}

bool FindRoundCornerShapesInElements(const std::vector<Element*>& elements,
                                     const RoundCorner* target, std::vector<const Element*>& shapes,
                                     int depth) {
  // Same ceiling the writers use, so a pathological group tree cannot recurse without bound.
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return false;
  }
  for (auto* element : elements) {
    if (element == nullptr || element->nodeType() != NodeType::Group) {
      continue;
    }
    auto* group = static_cast<const Group*>(element);
    // Collect into a scratch list: a container that does not own the modifier must not contribute
    // its shapes to the result.
    std::vector<const Element*> groupShapes = {};
    if (CollectShapesBeforeRoundCorner(group->elements, target, groupShapes)) {
      shapes.insert(shapes.end(), groupShapes.begin(), groupShapes.end());
      return true;
    }
    if (FindRoundCornerShapesInElements(group->elements, target, shapes, depth + 1)) {
      return true;
    }
  }
  return false;
}

}  // namespace

// Returns the matrix that maps the mask path's own coordinates into the masked element's space.
bool FindMaskPathMatrix(const Layer* layer, const Path* target, const Matrix& parent, int depth,
                        Matrix& out) {
  if (layer == nullptr || depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return false;
  }
  Matrix combined = parent * BuildLayerMatrix(layer);
  if (FindMaskPathMatrixInElements(layer->contents, target, combined, depth, out)) {
    return true;
  }
  for (auto* child : layer->children) {
    if (FindMaskPathMatrix(child, target, combined, depth + 1, out)) {
      return true;
    }
  }
  if (layer->composition != nullptr) {
    // A composition mount renders the same tree again, starting from this layer's matrix.
    for (auto* compLayer : layer->composition->layers) {
      if (FindMaskPathMatrix(compLayer, target, combined, depth + 1, out)) {
        return true;
      }
    }
  }
  return false;
}

bool FindRoundCornerShapes(const std::vector<Layer*>& layers, const RoundCorner* target,
                           std::vector<const Element*>& shapes) {
  for (auto* layer : layers) {
    if (layer == nullptr) {
      continue;
    }
    std::vector<const Element*> layerShapes = {};
    if (CollectShapesBeforeRoundCorner(layer->contents, target, layerShapes)) {
      shapes.insert(shapes.end(), layerShapes.begin(), layerShapes.end());
      return true;
    }
    if (FindRoundCornerShapesInElements(layer->contents, target, shapes, 1)) {
      return true;
    }
    if (layer->composition != nullptr &&
        FindRoundCornerShapes(layer->composition->layers, target, shapes)) {
      return true;
    }
    if (FindRoundCornerShapes(layer->children, target, shapes)) {
      return true;
    }
  }
  return false;
}

std::string StripAtPrefix(const std::string& ref) {
  if (!ref.empty() && ref[0] == '@') {
    return ref.substr(1);
  }
  return ref;
}

}  // namespace html_animation
}  // namespace pagx
