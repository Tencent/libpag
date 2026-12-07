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
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"

namespace pagx {
namespace html_animation {

// A stop's timing function drives every property in its rule, so the segment that starts there
// declares its own curve. The shorthand is always linear: a rule that mixes a sampled segment with
// an eased one then neither eases a stop twice nor drops the curve of the segment it did not sample.
// Attached from one place so the opacity-only rule (which returns before the transform/paint half)
// gets it too - it used to return early and lose the hold, so a held value played as a ramp.
void AppendStopTimingFunction(const BundleChannelSet& chSet, Frame t, std::string& decls);

/**
 * True when the emitted stops declare a property besides the stop's own timing function: a stop with
 * an empty body would not carry the rule and is dropped by the compiler.
 */
bool StopsDeclareSomething(const std::string& stops);

/**
 * Emits the `@keyframes` body of one bundle: the boundary stops, the pinned hold frames, the samples a
 * mixed-easing rule needs and each stop's declarations in time order. `outNeedsZeroOrigin` and
 * `outMovesExtent` collect the element-level consequences of the stops, and `outSampled` reports that
 * they come from a sampling grid rather than from source events.
 */
std::string EmitBundleKeyframeStops(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                                    const BundleTimingInfo& timing, const std::string& tagName,
                                    bool& outNeedsZeroOrigin, bool& outMovesExtent,
                                    bool* outSampled = nullptr);

}  // namespace html_animation
}  // namespace pagx
