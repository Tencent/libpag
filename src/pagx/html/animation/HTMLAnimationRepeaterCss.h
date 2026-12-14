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

#include <map>
#include <string>
#include <vector>
#include "pagx/html/animation/HTMLAnimationScalarTracks.h"
#include "pagx/nodes/Keyframe.h"

namespace pagx {

class Animation;
class Channel;
class Repeater;

namespace html_animation {

struct BundleChannelSet;
struct BundleTimingInfo;
struct DomTargetBundle;

// Emits the registered variables a repeater copy raises to its own exponent. The variable carries
// the authored scale keys and their per-segment curves, so the copy's `pow(var(...), <exponent>)`
// needs no stops of its own beyond the keys the animation already has.
bool EmitRepeaterScaleTracks(const BundleChannelSet& chSet, const BundleTimingInfo& timing,
                             int64_t evalOffset, bool compositionScoped, const Animation* anim,
                             bool emitDefinitions, std::string& keyframesCss,
                             std::vector<std::string>& animDeclsOut,
                             std::map<std::string, std::string>& registeredVars,
                             std::map<std::string, std::string>& registeredVarInitials);

/**
 * Emits the `opacity` and `transform` of one Repeater copy at frame `t`: the copy recomposes its own
 * pose from the channel values, and its scale is the authored scale raised to the copy's own
 * exponent. `copies` decides how many copies exist and shifts the remaining indices.
 */
void EmitRepeaterTransformCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                                     Frame t, std::string& decls, bool& needsZeroOrigin);

}  // namespace html_animation
}  // namespace pagx
