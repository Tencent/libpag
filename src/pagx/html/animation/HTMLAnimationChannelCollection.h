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
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"

namespace pagx {

class Animation;
class AnimationObject;
class Channel;
class Layer;
class PAGXDocument;
class Path;
class SolidColor;

namespace html_animation {

/**
 * Binds every channel of the bundle's objects to its CSS-mapped slot and collects the frames the
 * resulting rule needs: the keyframe times, the easing of each segment, the per-property-group
 * timing splits and the sampling grid a composition CSS cannot interpolate requires. Matrix-covered
 * channels are dropped first, so an overridden pose component cannot rebuild the transform behind
 * the matrix. `frameRate` is the owning animation's rate, stored on the result for channel
 * evaluation. `suppressTrailingSpringTailAtEnd` records that a Once timeline freezes at
 * `samplingLimit` instead of showing a trailing physical spring tail.
 */
BundleChannelSet CollectBundleChannels(
    PAGXDocument& doc, const DomTargetBundle& bundle,
    const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
    const std::unordered_map<const Path*, Layer*>& maskPathToLayer, Frame samplingLimit,
    float frameRate, bool suppressTrailingSpringTailAtEnd,
    const std::unordered_map<const AnimationObject*, const Animation*>& objectOwner);

}  // namespace html_animation
}  // namespace pagx
