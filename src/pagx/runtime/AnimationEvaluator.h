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
#include <utility>
#include <vector>
#include "pagx/nodes/Animation.h"

namespace pagx {

class Channel;
class Node;
class PAGXDocument;
struct RuntimeBinding;

using ResolvedAnimationTargets = std::vector<std::pair<Node*, std::vector<Channel*>>>;

// Converts signed author frames to microseconds without accepting non-finite or overflowing clocks.
bool FramesToUsChecked(Frame frames, float frameRate, int64_t* out);

// Validates the animation clock and returns its representable positive duration in microseconds.
// A non-positive or non-finite frame rate falls back to the default frame rate.
bool AnimationDurationUs(const Animation* animation, int64_t* out);

// Resolves targets within one binding scope and applies the runtime's per-animation layer priority.
ResolvedAnimationTargets ResolveAnimationTargets(Animation* animation,
                                                 const RuntimeBinding* binding,
                                                 PAGXDocument* contextDoc);

// Maps an elapsed clock to content time without overflowing at signed clock or offset boundaries.
// When provided, includeTrailingSpringTail is false only for a Once animation whose elapsed time
// from offset has reached its duration; Loop and PingPong always keep the trailing spring tail.
bool ResolveContentTime(int64_t elapsedUs, int64_t offsetUs, int64_t durationUs, LoopMode loop,
                        int64_t* out, bool* includeTrailingSpringTail = nullptr);

// Validates an animation and maps its elapsed clock to the content evaluation time.
bool ResolveAnimationContentTime(Animation* animation, int64_t elapsedUs, int64_t offsetUs,
                                 int64_t* out, bool* includeTrailingSpringTail = nullptr);

// Applies cached resolved targets through the shared content clock and typed runtime payload path.
bool ApplyResolvedAnimationToBinding(const ResolvedAnimationTargets& resolvedTargets,
                                     Animation* animation, RuntimeBinding* binding,
                                     PAGXDocument* contextDoc, int64_t elapsedUs, int64_t offsetUs,
                                     float mix, bool skipUnsupported = false);

// Evaluates and applies one animation through the same clock, payload and writers as PAGAnimation.
// Returns false for invalid clocks, targets, payloads or channels without an effective writer.
bool ApplyAnimationToBinding(Animation* animation, RuntimeBinding* binding,
                             PAGXDocument* contextDoc, int64_t elapsedUs, int64_t offsetUs,
                             float mix, bool skipUnsupported = false);

}  // namespace pagx
