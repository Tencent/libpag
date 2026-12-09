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
class Text;

namespace html_animation {

/**
 * Splits a mount's animated objects into one bundle per DOM tag they drive, in the authored object
 * order: a glyph fan-out gets one bundle per glyph, a Repeater one per copy this mount rendered, and
 * every other target the bundle of the tag its rule rewrites. `objectsOverride` supplies the objects
 * of an ad-hoc mount instead of the ones the animation declares.
 *
 * The caller filters unexpressible contributions first (see FilterGroupContributions), so every
 * object that reaches this function still has a surviving animation.
 */
std::vector<DomTargetBundle> GroupObjectsIntoDomBundles(
    PAGXDocument& doc, const Animation* anim, HTMLWriterContext& ctx,
    const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
    const std::unordered_map<const LayerFilter*, const Layer*>& filterToLayer,
    const std::unordered_map<const Path*, Layer*>& maskPathToLayer, size_t mountScope,
    const std::vector<AnimationObject*>* objectsOverride);

/**
 * Drops the objects whose (animation, Text) contribution cannot be expressed, reporting each one
 * once. It runs before the mount groups are ordered, so a skipped animation changes neither the
 * playback window nor the rule order of the animations that survive.
 */
void FilterGroupContributions(PAGXDocument& doc, HTMLWriterContext& ctx,
                              std::vector<AnimationObject*>& objects, const Animation* fallback);

/**
 * The Text a target belongs to: the Text itself, or the Text whose modifier / selector it is. Only
 * such a target can carry a layout channel.
 */
const Text* TextOfTarget(const HTMLWriterContext& ctx, const Node* targetNode);

/**
 * True when the object drives a layout channel (font size or letter spacing). Only those objects
 * can make the composed layout fail, so a failure is attributed through them.
 */
bool AnimatesLayoutChannel(const AnimationObject* obj);

/**
 * Merges the bundles that ended up on the same DOM tag, keeping the first bundle as the one that
 * owns the tag, so a target that points its animation at another target's tag contributes its
 * channels to that tag's single rule.
 */
void MergeBundlesByDomId(std::vector<DomTargetBundle>& bundles);

}  // namespace html_animation
}  // namespace pagx
