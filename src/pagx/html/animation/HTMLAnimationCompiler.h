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

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace pagx {

class Animation;
class HTMLWriterContext;
class Layer;
class LayerFilter;
class Node;
class PAGXDocument;
class Path;
class SolidColor;

namespace html_animation {

// One <Animation> mount: a document-level animation, or one Composition slot's timeline. Both carry
// their own timeline offset, so siblings that share a source Composition stay independent.
struct AnimationMount {
  const Animation* animation = nullptr;
  size_t scope = 0;
  int64_t offset = 0;
  bool playing = true;
};

/**
 * Lists the document-level animations and the timelines mounted by Composition slots, and records
 * which animation owns each of their objects. `timelineOffsets` maps an animation id to the
 * evaluation offset the document assigned to it.
 */
std::vector<AnimationMount> CollectAnimationMounts(
    PAGXDocument& doc, HTMLWriterContext& ctx,
    const std::unordered_map<std::string, int64_t>& timelineOffsets);

/**
 * Compiles every mount into CSS `@keyframes` rules and weaves the matching `animation: ...`
 * declarations into `bodyHtml`. Mounts that share a timeline are merged first, so two animations
 * driving one element compose into a single rule instead of overwriting each other. Returns the
 * `@keyframes` text, with the registered custom properties in front of it. A target whose animation
 * cannot be expressed is reported once on stderr and exported as its static picture; every other
 * target keeps its animation, and the export itself still succeeds.
 */
std::string CompileAnimation(
    PAGXDocument& doc, HTMLWriterContext& ctx, std::string& bodyHtml,
    const std::vector<AnimationMount>& mounts,
    const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
    const std::unordered_map<const LayerFilter*, const Layer*>& filterToLayer,
    const std::unordered_map<const Path*, Layer*>& maskPathToLayer);

}  // namespace html_animation
}  // namespace pagx
