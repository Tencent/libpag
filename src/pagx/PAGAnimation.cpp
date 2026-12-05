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

#include "pagx/PAGAnimation.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "base/utils/Log.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGStateMachineRegion.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"

namespace pagx {

// Returns the animation duration in microseconds. Returns 0 for invalid animations.
static int64_t DurationMicros(const Animation* animation) {
  if (animation == nullptr || animation->frameRate <= 0.0f || animation->duration <= 0) {
    return 0;
  }
  return FramesToUs(animation->duration, animation->frameRate);
}

// Returns true for the channels that make up a layer's 2D transform. These are the channels a
// motion-blurred layer must also sample at the previous frame.
static bool IsLayerTransformChannel(const std::string& name) {
  return name == "x" || name == "y" || name == "matrix" || name == "matrix3D" ||
         name == "anchor.x" || name == "anchor.y" || name == "scale.x" || name == "scale.y" ||
         name == "skew" || name == "skewAxis" || name == "rotation";
}

// Evaluates the given animation at the given microsecond time and writes the results into the
// supplied runtime binding, using the pre-resolved (target node, channels) pairs to avoid a
// per-frame node lookup. Stateless: depends only on its arguments.
static void ApplyResolved(
    const std::vector<std::pair<Node*, std::vector<Channel*>>>& resolvedTargets,
    Animation* animation, RuntimeBinding* binding, int64_t microseconds, float mix) {
  if (animation == nullptr || binding == nullptr) {
    return;
  }
  // Motion blur samples the layer transform at frame N-1. Derive the integer frame from the
  // evaluation clock (frame-aligned seeks land exactly on it) and skip frame 0, which has no
  // predecessor - the same clamp the legacy LayerCache applies.
  Frame previousFrame = 0;
  bool hasPreviousFrame = false;
  if (animation->frameRate > 0.0f) {
    double framePosition = static_cast<double>(microseconds) * animation->frameRate / 1.0e6;
    auto currentFrame = static_cast<Frame>(std::floor(framePosition + 1.0e-6));
    if (currentFrame > 0) {
      previousFrame = currentFrame - 1;
      hasPreviousFrame = true;
    }
  }
  for (const auto& entry : resolvedTargets) {
    auto* targetNode = entry.first;
    for (auto* channel : entry.second) {
      binding->apply(targetNode, channel->name,
                     channel->evaluateAt(microseconds, animation->frameRate), mix);
    }
    if (!binding->hasMotionBlur(targetNode)) {
      continue;
    }
    bool hasTransform = false;
    for (auto* channel : entry.second) {
      if (IsLayerTransformChannel(channel->name)) {
        hasTransform = true;
        break;
      }
    }
    if (!hasTransform) {
      continue;
    }
    binding->beginMotionBlurFrame(targetNode, hasPreviousFrame ? previousFrame : -1);
    if (!hasPreviousFrame) {
      continue;
    }
    for (auto* channel : entry.second) {
      if (!IsLayerTransformChannel(channel->name)) {
        continue;
      }
      binding->applyPreviousTransform(targetNode, channel->name, channel->evaluateAt(previousFrame),
                                      mix);
    }
  }
}

PAGAnimation::PAGAnimation(Animation* anim, RuntimeBinding* binding, PAGXDocument* contextDoc,
                           std::weak_ptr<PAGScene> owner)
    : PAGTimeline(binding, contextDoc, std::move(owner)), animation(anim) {
}

void PAGAnimation::resolveTargets(const RuntimeBinding* effectiveBinding) {
  resolvedTargets.clear();
  if (animation == nullptr || contextDoc == nullptr || effectiveBinding == nullptr) {
    return;
  }
  for (auto* object : animation->objects) {
    if (object == nullptr) {
      continue;
    }
    auto* targetNode = contextDoc->findNode(object->target);
    if (targetNode == nullptr) {
      continue;
    }
    // Drop targets outside this binding's scope. findNode does a flat document-wide lookup, so it
    // can resolve a node living inside a nested composition; that node is bound in the composition's
    // own binding, not here, so applying to it would cross the composition boundary.
    if (!effectiveBinding->contains(targetNode)) {
      continue;
    }
    std::vector<Channel*> channels = {};
    for (auto* ch : object->channels) {
      if (ch != nullptr) {
        channels.push_back(ch);
      }
    }
    if (!channels.empty()) {
      resolvedTargets.emplace_back(targetNode, std::move(channels));
    }
  }
}

const std::string& PAGAnimation::getId() const {
  static const std::string EMPTY;
  return (!owner.expired() && animation != nullptr) ? animation->id : EMPTY;
}

int64_t PAGAnimation::duration() const {
  return owner.expired() ? 0 : DurationMicros(animation);
}

float PAGAnimation::frameRate() const {
  return (!owner.expired() && animation != nullptr) ? animation->frameRate : 0.0f;
}

int64_t PAGAnimation::playbackPeriod() const {
  if (owner.expired() || animation == nullptr) {
    return 0;
  }
  auto duration = DurationMicros(animation);
  return effectiveLoop() == LoopMode::PingPong ? duration * 2 : duration;
}

int64_t PAGAnimation::playbackPosition() const {
  auto period = playbackPeriod();
  if (period <= 0) {
    return 0;
  }
  // Once does not repeat: clamp to [0, period] so the position stays at the end after finishing,
  // instead of wrapping back to 0 (which would make the progress bar jump to the start).
  if (effectiveLoop() == LoopMode::Once) {
    return std::clamp<int64_t>(elapsedUs, 0, period);
  }
  auto pos = elapsedUs % period;
  if (pos < 0) {
    pos += period;
  }
  // Keep the very end of a period at period rather than folding to 0. Seeking the progress bar to
  // the far right lands elapsedUs exactly on a period boundary; without this it would immediately
  // read back as 0 and snap the bar to the start. Reporting period also lets the consumer's replay
  // check (currentTime >= duration) trigger for Loop/PingPong at the tail.
  if (pos == 0 && elapsedUs > 0) {
    return period;
  }
  return pos;
}

void PAGAnimation::setCurrentTime(int64_t microseconds) {
  elapsedUs = std::max<int64_t>(0, microseconds);
}

void PAGAnimation::setLoopMode(LoopMode mode, bool reset) {
  if (reset) {
    loopOverridden = false;
    return;
  }
  loopOverridden = true;
  loopOverride = mode;
}

// Maps an absolute time to a valid playback position according to the loop mode. Once clamps to
// [0, duration]; Loop wraps modulo duration; PingPong mirrors over a period of 2 * duration. Pure:
// has no side effect on playback state.
static int64_t WrapTime(int64_t time, int64_t duration, LoopMode loop) {
  if (duration <= 0) {
    return time;
  }
  switch (loop) {
    case LoopMode::Once:
      return std::clamp<int64_t>(time, 0, duration);
    case LoopMode::Loop: {
      auto pos = time % duration;
      if (pos < 0) {
        pos += duration;
      }
      return pos;
    }
    case LoopMode::PingPong: {
      auto period = duration * 2;
      auto pos = time % period;
      if (pos < 0) {
        pos += period;
      }
      return pos < duration ? pos : period - pos;
    }
  }
  return time;
}

int64_t PAGAnimation::currentTime() const {
  if (animation == nullptr) {
    return 0;
  }
  return WrapTime(elapsedUs, DurationMicros(animation), effectiveLoop());
}

bool PAGAnimation::advance(int64_t deltaMicroseconds) {
  if (owner.expired() || deltaMicroseconds == 0 || animation == nullptr) {
    return false;
  }
  auto duration = DurationMicros(animation);
  if (duration <= 0) {
    return false;
  }
  auto previousPhase = WrapTime(elapsedUs, duration, effectiveLoop());
  // Use saturating add to prevent signed overflow UB when deltaMicroseconds is extreme.
  int64_t next = 0;
  if (deltaMicroseconds > 0 && elapsedUs > INT64_MAX - deltaMicroseconds) {
    next = INT64_MAX;
  } else if (deltaMicroseconds < 0 && elapsedUs < INT64_MIN - deltaMicroseconds) {
    next = INT64_MIN;
  } else {
    next = elapsedUs + deltaMicroseconds;
  }
  elapsedUs = next;
  auto newPhase = WrapTime(elapsedUs, duration, effectiveLoop());
  return newPhase != previousPhase;
}

void PAGAnimation::apply(float mix) {
  if (owner.expired() || animation == nullptr) {
    return;
  }
  auto clamped = std::clamp(mix, 0.0f, 1.0f);
  if (clamped <= 0.0f) {
    return;
  }
  RuntimeBinding* effectiveBinding = this->effectiveBinding();
  if (effectiveBinding == nullptr) {
    return;
  }
  // Re-resolve only when needed: targetsDirty covers an incremental refresh that changed binding
  // membership in place (same binding pointer, patched members). A runtime-tree rebuild recreates
  // PAGAnimation instances, so no separate pointer-based invalidation is needed.
  if (targetsDirty) {
    resolveTargets(effectiveBinding);
    targetsDirty = false;
  }
  // Apply content offset on raw time. Fold first, then subtract, to avoid signed overflow when
  // elapsedUs is at an int64 extreme (setCurrentTime(INT64_MAX) or sustained rewind). Under Once
  // the fold is a clamp; under Loop/PingPong it is a mod over the period. The clamped/moded value
  // is bounded, so the subsequent subtraction cannot overflow. A positive offset delays the first
  // frame; a negative offset skips ahead.
  auto duration = DurationMicros(animation);
  int64_t evaluationTimeUs;
  if (duration <= 0) {
    evaluationTimeUs = elapsedUs - evaluationOffsetUs;
  } else if (effectiveLoop() == LoopMode::Once) {
    evaluationTimeUs = std::clamp(elapsedUs, evaluationOffsetUs, evaluationOffsetUs + duration) -
                       evaluationOffsetUs;
  } else {
    int64_t period = (effectiveLoop() == LoopMode::PingPong) ? duration * 2 : duration;
    evaluationTimeUs =
        WrapTime((elapsedUs % period) - evaluationOffsetUs, duration, effectiveLoop());
  }
  ApplyResolved(resolvedTargets, animation, effectiveBinding, evaluationTimeUs, clamped);
}

}  // namespace pagx
