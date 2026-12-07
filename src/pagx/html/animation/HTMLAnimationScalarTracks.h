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
#include <map>
#include <string>
#include <vector>
#include "pagx/nodes/Keyframe.h"

namespace pagx {

class Animation;
class Channel;
class Node;
class PAGXDocument;

namespace html_animation {

struct BundleChannelSet;
struct BundleTimingInfo;
struct DomTargetBundle;

// Target resolution borrowed from the writer: the pure-translation route resolves its objects'
// targets before any stop text exists, so the route never depends on the emitted stops.
Node* ResolveTargetNode(PAGXDocument& doc, const std::string& target);

/**
 * One registered custom property per scalar pose channel, composed by a single `transform`: each
 * axis keeps its own keys and its own per-segment easing, which one `transform` keyframe cannot
 * express (a stop's timing function covers every property in its rule, so two axes with different
 * curves had to be sampled onto shared stops). This is step one of the per-channel model and covers
 * a layer's own translation only.
 */
struct PoseTrackOutput {
  std::string css = {};
  std::vector<std::string> shorthands = {};
  std::map<std::string, std::string> vars = {};
};

std::string MakeSafeVarFragment(const std::string& text);

std::string MakeSafeKeyframesName(const std::string& domId, int animIndex);

/**
 * A duplicated key time is a jump: one registered property cannot express it through the stops the
 * track model writes, so such a channel keeps the per-stop path (which pins the held value
 * separately).
 */
bool HasStrictlyIncreasingKeys(const Channel* channel);

/**
 * True when every channel the bundle drives is one of a layer's two translation axes. The route is
 * chosen from the source objects, before any stop text exists, so a rule that also drives a
 * rotation, a paint or a geometry channel keeps the per-stop builder.
 */
bool IsPureTranslationBundle(PAGXDocument& doc, const DomTargetBundle& bundle);

std::string FormatPercent(Frame time, Frame duration);

std::string BuildAnimationShorthand(const Animation* anim, const std::string& kfName,
                                    const BundleTimingInfo& timing, int64_t evalOffsetFrames,
                                    bool compositionMount = false);

/**
 * One axis track's CSS: the registered property's keyframes plus the shorthand that plays it. Keys
 * that do not cover the window hold their first and last value outside the key range, so the edges
 * get an explicit stop; without one the browser falls back to the element's static `transform`.
 */
void EmitOnePoseTrack(PoseTrackOutput& out, const std::string& kfName, const std::string& varName,
                      const Channel* channel, float baseValue, const BundleTimingInfo& timing,
                      const Animation* anim, int64_t evalOffset, bool compositionScoped);

/**
 * Emits the per-axis tracks for a pure translation. The caller has already accepted the rule through
 * IsPureTranslationBundle, so no other property can be lost by building tracks instead of stops.
 */
bool EmitPoseTrackRules(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                        const BundleTimingInfo& timing, const std::string& tagName, bool singleRule,
                        int64_t evalOffset, bool compositionScoped, const Animation* anim,
                        int& animCounter, std::string& keyframesCss,
                        std::vector<std::string>& animDeclsOut, std::string& baseDeclOut,
                        std::map<std::string, std::string>& registeredVars);

}  // namespace html_animation
}  // namespace pagx
