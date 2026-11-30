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
#include "pagx/PAGScene.h"
#include "pagx/nodes/Animation.h"
#include "pagx/runtime/AnimationEvaluator.h"

namespace pagx {

static int64_t DurationMicros(const Animation* animation) {
  int64_t duration = 0;
  AnimationDurationUs(animation, &duration);
  return duration;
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
  for (const auto& entry : resolvedTargets) {
    auto* targetNode = entry.first;
    for (auto* channel : entry.second) {
      auto value = channel->evaluateAt(microseconds, animation->frameRate);
      binding->apply(targetNode, channel->name, value, mix);
    }
  }
}
}

PAGAnimation::PAGAnimation(Animation* anim, RuntimeBinding* binding, PAGXDocument* contextDoc,
                           std::weak_ptr<PAGScene> owner)
    : PAGTimeline(binding, contextDoc, std::move(owner)), animation(anim) {
}

void PAGAnimation::resolveTargets(const RuntimeBinding* effectiveBinding) {
  resolvedTargets = ResolveAnimationTargets(animation, effectiveBinding, contextDoc);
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
  return animation->loop == LoopMode::PingPong ? duration * 2 : duration;
}

int64_t PAGAnimation::playbackPosition() const {
  auto period = playbackPeriod();
  if (period <= 0) {
    return 0;
  }
  if (animation->loop == LoopMode::Once) {
    return std::clamp<int64_t>(elapsedUs, 0, period);
  }
  auto pos = elapsedUs % period;
  if (pos < 0) {
    pos += period;
  }
  // Period boundaries stay at the right edge of a playback control instead of snapping to zero.
  if (pos == 0 && elapsedUs > 0) {
    return period;
  }
  return pos;
}

void PAGAnimation::setCurrentTime(int64_t microseconds) {
  elapsedUs = std::max<int64_t>(0, microseconds);
}

int64_t PAGAnimation::currentTime() const {
  if (animation == nullptr) {
    return 0;
  }
  int64_t result = elapsedUs;
  ResolveAnimationContentTime(animation, elapsedUs, 0, &result);
  return result;
}

bool PAGAnimation::advance(int64_t deltaMicroseconds) {
  if (owner.expired() || deltaMicroseconds == 0 || animation == nullptr) {
    return false;
  }
  auto duration = DurationMicros(animation);
  if (duration <= 0) {
    return false;
  }
  auto previousPhase = currentTime();
  int64_t next = 0;
  if (deltaMicroseconds > 0 && elapsedUs > INT64_MAX - deltaMicroseconds) {
    next = INT64_MAX;
  } else if (deltaMicroseconds < 0 && elapsedUs < INT64_MIN - deltaMicroseconds) {
    next = INT64_MIN;
  } else {
    next = elapsedUs + deltaMicroseconds;
  }
  elapsedUs = next;
  return currentTime() != previousPhase;
}

void PAGAnimation::apply(float mix) {
  if (owner.expired() || animation == nullptr || !std::isfinite(mix) || mix <= 0) {
    return;
  }
  RuntimeBinding* effectiveBinding = this->effectiveBinding();
  if (effectiveBinding == nullptr) {
    return;
  }
  if (targetsDirty) {
    resolveTargets(effectiveBinding);
    targetsDirty = false;
  }
  ApplyResolvedAnimationToBinding(resolvedTargets, animation, effectiveBinding, contextDoc,
                                  elapsedUs, evaluationOffsetUs, mix);
}

}  // namespace pagx
