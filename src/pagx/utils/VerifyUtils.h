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

#pragma once

#include <string>
#include <unordered_set>
#include <vector>
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Element.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Node.h"

namespace pagx {

// ============================================================================
// Layer classification
// ============================================================================

/**
 * Returns true if the Layer uses any feature that Group does not support at all (e.g. blendMode,
 * styles, filters, mask, 3D transforms, container layout, composition, alpha with offscreen
 * semantics). Does NOT check contents or children (callers handle those based on context), nor
 * attributes whose values can be mechanically transferred to a Group (2D matrix, x/y position,
 * width/height, padding, constraint positioning). When adding a new Layer-only attribute, add a
 * corresponding check here; otherwise the attribute will be silently ignored by the "can this
 * Layer be downgraded to a Group?" / "is this a pure shell Layer?" logic shared by the cli
 * verify / resolve commands and by PAGXOptimizer.
 */
bool HasLayerOnlyFeatures(const Layer* layer);

/**
 * Returns true if the Layer is a plain shell — all attributes are at their default values. Does
 * NOT check contents (the payload to retain). Stricter than HasLayerOnlyFeatures: also requires
 * attributes transferable to Group (x/y position, 2D matrix, size, padding, constraints) to be
 * at their defaults.
 */
bool IsLayerShell(const Layer* layer);

/**
 * Lists what a slot or hotspot layer carries although a role layer must stay empty, in a fixed
 * order: "vector contents", "child layers", "a composition reference", "layer styles", "filters"
 * and "a mask". Returns an empty list for a conforming role layer and for an ordinary layer.
 * Builders ignore this content, and verification reports it.
 */
std::vector<std::string> GetRoleLayerContentKinds(const Layer* layer);

/**
 * Appends the slot and hotspot layers in the subtree of the given layer to roleLayers, in drawing
 * order. A referenced Composition, including an external sub-document, is entered only the first
 * time visitedCompositions sees it, so callers walking several subtrees of one document share the
 * set to list every role layer once. Nothing under a role layer is visited, since builders ignore
 * it.
 */
void CollectRoleLayers(const Layer* layer,
                       std::unordered_set<const Composition*>* visitedCompositions,
                       std::vector<const Layer*>* roleLayers);

// ============================================================================
// Element / painter classification
// ============================================================================

/**
 * Returns true if `type` denotes a painter (Fill or Stroke). Painter elements consume geometry
 * that precedes them inside the enclosing Group; this predicate is used pervasively to detect
 * painter-isolation boundaries and paint-order leaks.
 */
inline bool IsPainter(NodeType type) {
  return type == NodeType::Fill || type == NodeType::Stroke;
}

/**
 * Returns true if `elements` contains at least one painter (Fill or Stroke).
 */
bool HasPainter(const std::vector<Element*>& elements);

}  // namespace pagx
