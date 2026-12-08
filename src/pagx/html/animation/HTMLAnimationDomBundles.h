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

#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"

namespace pagx {

class Animation;
class AnimationObject;
class HTMLWriterContext;
class Layer;
class LayerFilter;
class PAGXDocument;
class Path;
class SolidColor;

namespace html_animation {

/**
 * Splits a mount's animated objects into one bundle per DOM tag they drive, in the authored object
 * order: a glyph fan-out gets one bundle per glyph, a Repeater one per copy this mount rendered, and
 * every other target the bundle of the tag its rule rewrites. `objectsOverride` supplies the objects
 * of an ad-hoc mount instead of the ones the animation declares.
 *
 * `liveSources` receives the animations whose objects still bundle, so the caller can derive the
 * playback window from them instead of from an animation that was skipped.
 *
 * `objectSources` maps each object to the animation that contributed it, which a merged mount needs:
 * when one animation's channel cannot drive a Text, only that animation's objects for that Text are
 * dropped and the other objects still bundle. The dropped contribution is reported here so the
 * warning names the animation that actually failed.
 */
std::vector<DomTargetBundle> GroupObjectsIntoDomBundles(
    PAGXDocument& doc, const Animation* anim, HTMLWriterContext& ctx,
    const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
    const std::unordered_map<const LayerFilter*, const Layer*>& filterToLayer,
    const std::unordered_map<const Path*, Layer*>& maskPathToLayer, size_t mountScope,
    const std::vector<AnimationObject*>* objectsOverride,
    const std::unordered_map<const AnimationObject*, const Animation*>& objectSources,
    std::unordered_set<const Animation*>& liveSources);

/**
 * Merges the bundles that ended up on the same DOM tag, keeping the first bundle as the one that
 * owns the tag, so a target that points its animation at another target's tag contributes its
 * channels to that tag's single rule.
 */
void MergeBundlesByDomId(std::vector<DomTargetBundle>& bundles);

}  // namespace html_animation
}  // namespace pagx
