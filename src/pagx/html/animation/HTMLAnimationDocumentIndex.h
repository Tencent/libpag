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

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "pagx/types/Matrix.h"

namespace pagx {

class Animation;
class Element;
class Layer;
class LayerFilter;
class Node;
class PAGXDocument;
class Path;
class RoundCorner;
class SolidColor;

namespace html_animation {

/**
 * Everything the animation export needs from the document tree. Collected by a single traversal:
 * the playable animations, the SolidColor and filter owners, the mask paths and the timeline offsets
 * all describe the same tree, so walking it once keeps those views consistent.
 */
struct DocumentIndex {
  std::vector<const Animation*> animations = {};
  std::unordered_map<const SolidColor*, const Node*> solidToPainter = {};
  std::unordered_map<const LayerFilter*, const Layer*> filterToLayer = {};
  std::unordered_map<const Path*, Layer*> maskPathToLayer = {};
  std::vector<std::pair<const Node*, const Layer*>> maskRectangles = {};
  std::unordered_map<std::string, int64_t> timelineOffsets = {};
};

/**
 * A coverage mask (Alpha / Luminance) is emitted as an inline <mask> whose geometry is a live SVG
 * subtree, so the animated mask path needs a tag of its own. A contour mask is a clip outline: its
 * animated geometry belongs to the masked element's `clip-path` instead.
 */
bool MaskPathHasOwnTag(const Layer* maskedLayer);

// The authored id without its `@` reference marker. Shared with the id utilities, which take it over
// in the next step.
std::string StripAtPrefix(const std::string& ref);

/**
 * Single entry point for every document view the animation export needs.
 */
DocumentIndex BuildDocumentIndex(const PAGXDocument& doc);

/**
 * The transform chain from the mask root down to the layer holding `target`. A clip-path carries no
 * matrix of its own, so the mask geometry has to be baked into the generated coordinates.
 */
bool FindMaskPathMatrix(const Layer* layer, const Path* target, const Matrix& parent, int depth,
                        Matrix& out);

/**
 * Collects the shapes a RoundCorner rounds: every shape declared before it in the same element list.
 */
bool FindRoundCornerShapes(const std::vector<Layer*>& layers, const RoundCorner* target,
                           std::vector<const Element*>& shapes);

}  // namespace html_animation
}  // namespace pagx
