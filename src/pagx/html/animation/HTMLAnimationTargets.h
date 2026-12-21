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
#include <unordered_map>
#include <utility>
#include <vector>
#include "pagx/html/animation/HTMLAnimationDocumentIndex.h"
#include "pagx/nodes/Keyframe.h"
#include "pagx/nodes/Node.h"

namespace pagx {

class Animation;
class AnimationObject;
class HTMLWriterContext;
class Layer;
class LayerFilter;
class Node;
class PAGXDocument;
class Path;
class SolidColor;

namespace html_animation {

/**
 * What the target preparation borrows from the export session: the document it reads, the state it
 * records, and the index views it needs. Only references, so the session keeps ownership of every
 * container (the restored ids in particular stay the session's, which restores them on destruction).
 */
struct TargetResolver {
  PAGXDocument& doc;
  HTMLWriterContext& ctx;
  const std::unordered_map<const SolidColor*, const Node*>& solidToPainter;
  const std::unordered_map<const LayerFilter*, const Layer*>& filterToLayer;
  const std::unordered_map<const Path*, Layer*>& maskPathToLayer;
  std::vector<std::pair<Node*, std::string>>& restoredIds;
};

/**
 * A generated DOM id must not collide with an authored one: the tag index keeps the first match, so
 * a collision silently attaches the keyframes to another element.
 */
std::string GenerateUnusedNodeId(const PAGXDocument& doc, HTMLWriterContext& ctx,
                                 const std::string& prefix);

/**
 * The id a target's tag carries: the authored one when there is one, otherwise the reference the
 * animation used (the authored id minus any '@'), and only then a generated id that the document
 * does not already use.
 */
std::string TargetDomId(const Node* node, const std::string& target, PAGXDocument& doc,
                        HTMLWriterContext& ctx, const char* prefix);

/**
 * Resolves an animation target reference to its node. A reference may carry the '@' marker the
 * authoring tool puts in front of ids.
 */
Node* ResolveTargetNode(PAGXDocument& doc, const std::string& target);

/**
 * Returns true when at least one channel of the object has an HTML animation mapping for the target
 * node type.
 */
bool HasBindableChannel(const AnimationObject* object, NodeType nodeType);

/**
 * The id a target's tag will carry, assigning one when the node has none. The assigned id is
 * recorded in the session's restore list, so the document is handed back unchanged.
 */
std::string EnsureNodeId(TargetResolver& resolver, const Node* node, const char* prefix);

/**
 * Resolves every animated object target to the DOM id its tag will carry. Layer and Group targets
 * may need an id assigned; a Path used by a mask registers as coverage-mask geometry instead.
 * Runs in the authored object order, which decides the ids the tags get.
 */
void PrepareAnimationTargets(TargetResolver& resolver,
                             const std::vector<const Animation*>& animations);

}  // namespace html_animation
}  // namespace pagx
