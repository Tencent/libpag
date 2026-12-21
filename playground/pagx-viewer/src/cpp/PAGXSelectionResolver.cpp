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

#include "PAGXSelectionResolver.h"
#include <algorithm>
#include "pagx/PAGComposition.h"
#include "pagx/PAGLayer.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Element.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"

namespace pagx {

Rect TextBoxOf(const Layer* layer) {
  for (const auto* element : layer->contents) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::TextBox) {
      return static_cast<const TextBox*>(element)->layoutBounds();
    }
    if (element->nodeType() == NodeType::Text) {
      return static_cast<const Text*>(element)->layoutBounds();
    }
  }
  return {};
}

static bool SurfaceToLayerLocal(const PAGLayer& layer, float surfaceX, float surfaceY,
                                Point* localPoint) {
  auto matrix = layer.getGlobalMatrix();
  float determinant = matrix.a * matrix.d - matrix.b * matrix.c;
  if (determinant == 0.0f) {
    return false;
  }
  float dx = surfaceX - matrix.tx;
  float dy = surfaceY - matrix.ty;
  localPoint->x = (matrix.d * dx - matrix.c * dy) / determinant;
  localPoint->y = (matrix.a * dy - matrix.b * dx) / determinant;
  return true;
}

static bool RectContainsPoint(const Rect& rect, const Point& point) {
  return point.x >= rect.x && point.x <= rect.x + rect.width && point.y >= rect.y &&
         point.y <= rect.y + rect.height;
}

// Finds the runtime instance of node inside one composition instance, without descending into
// nested composition instances (a mask always refers to a layer of the same composition).
static std::shared_ptr<PAGLayer> FindLayerInComposition(const std::shared_ptr<PAGLayer>& layer,
                                                        const Layer* node) {
  for (const auto& child : layer->getChildren()) {
    if (child == nullptr) {
      continue;
    }
    if (child->getNode() == node) {
      return child;
    }
    if (child->layerType() == LayerType::Composition) {
      continue;
    }
    auto found = FindLayerInComposition(child, node);
    if (found != nullptr) {
      return found;
    }
  }
  return nullptr;
}

// True when the authored visibility, scroll clip and mask of the layer and all of its ancestors
// let the point through. The core already applies the runtime equivalents to its shape hits; this
// check only gates the text boxes the host adds on top of them.
static bool AuthoredChainAcceptsPoint(const std::shared_ptr<PAGLayer>& layer, float surfaceX,
                                      float surfaceY) {
  for (auto walker = layer; walker != nullptr; walker = walker->getParent()) {
    const auto* node = walker->getNode();
    if (node == nullptr) {
      continue;
    }
    if (!node->visible) {
      return false;
    }
    // Layout converts clipToBounds into scrollRect (Layer::updateScrollRect), so a single check
    // covers both authored forms.
    if (node->hasScrollRect) {
      Point localPoint = {};
      if (!SurfaceToLayerLocal(*walker, surfaceX, surfaceY, &localPoint) ||
          !RectContainsPoint(node->scrollRect, localPoint)) {
        return false;
      }
    }
    if (node->mask != nullptr) {
      auto composition = walker->getParent();
      while (composition != nullptr && composition->layerType() != LayerType::Composition) {
        composition = composition->getParent();
      }
      auto maskLayer =
          composition != nullptr ? FindLayerInComposition(composition, node->mask) : nullptr;
      if (maskLayer != nullptr && !maskLayer->hitTestPoint(surfaceX, surfaceY, true)) {
        return false;
      }
    }
  }
  return true;
}

static bool TextBoxContainsPoint(const PAGLayer& layer, float surfaceX, float surfaceY) {
  const auto* node = layer.getNode();
  if (node == nullptr) {
    return false;
  }
  // SurfaceToLayerLocal uses the 2D getGlobalMatrix(), which cannot express a 3D transform.
  // Sketching a 3D text layer by its box would mis-place the hit, so leave those layers to the
  // core's shape hit instead.
  if (node->rotationX != 0 || node->rotationY != 0 || node->scaleZ != 1 ||
      !node->matrix3D.isIdentity()) {
    return false;
  }
  auto box = TextBoxOf(node);
  if (box.isEmpty()) {
    return false;
  }
  Point localPoint = {};
  return SurfaceToLayerLocal(layer, surfaceX, surfaceY, &localPoint) &&
         RectContainsPoint(box, localPoint);
}

// Walks the runtime tree in reverse paint order (later children first, a layer's children before
// the layer itself) and returns the first layer that is either the core's top-most shape hit or a
// text layer whose laid-out box contains the point. Selecting text by its box is an editor policy:
// the core reports exact glyph outlines, which reject the gaps between glyphs and make a text
// block feel unclickable, so the host widens text to its box here without changing what the core
// reports to other callers.
static std::shared_ptr<PAGLayer> FindTopMostSelectable(const std::shared_ptr<PAGLayer>& layer,
                                                       const PAGLayer* shapeHit, float surfaceX,
                                                       float surfaceY) {
  const auto& children = layer->getChildren();
  for (auto item = children.rbegin(); item != children.rend(); ++item) {
    if (*item == nullptr) {
      continue;
    }
    auto found = FindTopMostSelectable(*item, shapeHit, surfaceX, surfaceY);
    if (found != nullptr) {
      return found;
    }
  }
  if (layer.get() == shapeHit) {
    return layer;
  }
  if (TextBoxContainsPoint(*layer, surfaceX, surfaceY) &&
      AuthoredChainAcceptsPoint(layer, surfaceX, surfaceY)) {
    return layer;
  }
  return nullptr;
}

std::shared_ptr<PAGLayer> ResolveSelectionTarget(const std::shared_ptr<PAGScene>& scene,
                                                 PAGXDocument* document, float surfaceX,
                                                 float surfaceY) {
  if (scene == nullptr || document == nullptr) {
    return nullptr;
  }
  auto root = scene->rootComposition();
  if (root == nullptr) {
    return nullptr;
  }
  auto layers = scene->getLayersUnderPoint(surfaceX, surfaceY);
  const PAGLayer* shapeHit = nullptr;
  for (const auto& layer : layers) {
    if (layer != nullptr && layer->hitTestPoint(surfaceX, surfaceY, true)) {
      shapeHit = layer.get();
      break;
    }
  }
  auto target = FindTopMostSelectable(root, shapeHit, surfaceX, surfaceY);
  if (target == nullptr) {
    return nullptr;
  }
  for (auto walker = target; walker != nullptr; walker = walker->getParent()) {
    const auto* node = walker->getNode();
    if (walker->layerType() == LayerType::Composition && node != nullptr &&
        document->ownsNode(node)) {
      target = walker;
      break;
    }
  }
  const auto* node = target->getNode();
  if (node == nullptr || !document->ownsNode(node)) {
    return nullptr;
  }
  return target;
}

}  // namespace pagx
