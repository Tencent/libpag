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
#include <cstdint>
#include "pagx/PAGScene.h"
#include "pagx/PAGStateMachineRegion.h"
#include "pagx/PAGXDocument.h"
#include "pagx/animation/ChannelInternal.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/utils/FrameRate.h"

namespace pagx {

// Returns the animation duration in microseconds using the normalized frame rate. Returns 0 when
// the animation is missing or has a non-positive duration; a non-positive or non-finite frame rate
// falls back to DEFAULT_PAGX_FRAME_RATE so duration and channel evaluation share one time base.
static int64_t DurationMicros(const Animation* animation) {
  if (animation == nullptr || animation->duration <= 0) {
    return 0;
  }
  return FramesToUs(animation->duration, NormalizeFrameRate(animation->frameRate));
}

// Evaluates the given animation at the given microsecond time and writes the results into the
// supplied runtime binding, using the pre-resolved (target node, channels) pairs to avoid a
// per-frame node lookup. includeTrailingSpringTail controls the last-segment physical spring
// behavior passed to each channel. Stateless: depends only on its arguments.
static void ApplyResolved(
    const std::vector<std::pair<Node*, std::vector<Channel*>>>& resolvedTargets,
    const void* source, Animation* animation, RuntimeBinding* binding, int64_t microseconds,
    float mix, bool includeTrailingSpringTail) {
  if (animation == nullptr || binding == nullptr) {
    return;
  }
  const float effectiveFrameRate = NormalizeFrameRate(animation->frameRate);
  for (const auto& entry : resolvedTargets) {
    auto* targetNode = entry.first;
    for (auto* channel : entry.second) {
      auto value = detail::EvaluateChannelAtTime(channel, microseconds, effectiveFrameRate,
                                                 includeTrailingSpringTail);
      binding->apply(targetNode, channel->name, value, mix, source);
    }
  }
}

// Applies the Layer transform priority within one animation, independent of the channel order:
// matrix3D overrides matrix, x / y / z and the transform components, and matrix overrides x / y
// and the transform components.
static void FilterLayerChannels(std::vector<Channel*>* channels) {
  bool hasMatrix = false;
  bool hasMatrix3D = false;
  for (auto* channel : *channels) {
    hasMatrix = hasMatrix || channel->name == "matrix";
    hasMatrix3D = hasMatrix3D || channel->name == "matrix3D";
  }
  if (!hasMatrix && !hasMatrix3D) {
    return;
  }
  auto component = Matrix3DComponent::RotateX;
  auto end = channels->begin();
  for (auto* channel : *channels) {
    const auto& name = channel->name;
    bool overridden = name == "x" || name == "y" || Matrix3DComponentFromChannel(name, &component);
    if (hasMatrix3D) {
      overridden = overridden || name == "z" || name == "matrix";
    }
    if (!overridden) {
      *end++ = channel;
    }
  }
  channels->erase(end, channels->end());
}

PAGAnimation::PAGAnimation(Animation* anim, RuntimeBinding* binding, PAGXDocument* contextDoc,
                           std::weak_ptr<PAGScene> owner)
    : PAGTimeline(binding, contextDoc, std::move(owner)), animation(anim) {
}

PAGAnimation::~PAGAnimation() {
  if (owner.expired()) {
    return;
  }
  auto* effective = effectiveBinding();
  if (effective == nullptr) {
    return;
  }
  static const std::vector<std::pair<Node*, std::string>> kNoKeys = {};
  releaseSourceKeys(effective, sourceKeys, kNoKeys);
  sourceKeys.clear();
}

void PAGAnimation::releaseSourceKeys(RuntimeBinding* binding,
                                     const std::vector<std::pair<Node*, std::string>>& previous,
                                     const std::vector<std::pair<Node*, std::string>>& current) {
  if (binding == nullptr) {
    return;
  }
  for (const auto& entry : previous) {
    bool kept = false;
    for (const auto& retained : current) {
      if (retained.first == entry.first && retained.second == entry.second) {
        kept = true;
        break;
      }
    }
    if (!kept) {
      binding->releaseSource(this, entry.first, entry.second);
    }
  }
}

void PAGAnimation::resolveTargets(RuntimeBinding* effectiveBinding) {
  auto previous = std::move(sourceKeys);
  sourceKeys.clear();
  resolvedTargets.clear();
  if (animation == nullptr || contextDoc == nullptr || effectiveBinding == nullptr) {
    releaseSourceKeys(effectiveBinding, previous, sourceKeys);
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
    // Objects targeting the same node share one entry so the Layer channel precedence below spans
    // the whole animation.
    std::vector<Channel*>* channels = nullptr;
    for (auto& entry : resolvedTargets) {
      if (entry.first == targetNode) {
        channels = &entry.second;
        break;
      }
    }
    if (channels == nullptr) {
      resolvedTargets.emplace_back(targetNode, std::vector<Channel*>{});
      channels = &resolvedTargets.back().second;
    }
    for (auto* ch : object->channels) {
      if (ch != nullptr) {
        channels->push_back(ch);
      }
    }
  }
  size_t count = 0;
  for (size_t i = 0; i < resolvedTargets.size(); ++i) {
    auto& entry = resolvedTargets[i];
    if (entry.first->nodeType() == NodeType::Layer) {
      FilterLayerChannels(&entry.second);
    }
    if (entry.second.empty()) {
      continue;
    }
    if (count != i) {
      resolvedTargets[count] = std::move(entry);
    }
    ++count;
  }
  resolvedTargets.resize(count);
  for (const auto& entry : resolvedTargets) {
    for (auto* channel : entry.second) {
      if (channel == nullptr) {
        continue;
      }
      std::string name = channel->name;
      bool exists = false;
      for (const auto& key : sourceKeys) {
        if (key.first == entry.first && key.second == name) {
          exists = true;
          break;
        }
      }
      if (!exists) {
        sourceKeys.emplace_back(entry.first, std::move(name));
      }
    }
  }
  releaseSourceKeys(effectiveBinding, previous, sourceKeys);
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
  // Once does not repeat: clamp to [0, period] so the position stays at the end after finishing,
  // instead of wrapping back to 0 (which would make the progress bar jump to the start).
  if (animation->loop == LoopMode::Once) {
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
  return WrapTime(elapsedUs, DurationMicros(animation), animation->loop);
}

bool PAGAnimation::advance(int64_t deltaMicroseconds) {
  if (owner.expired() || deltaMicroseconds == 0 || animation == nullptr) {
    return false;
  }
  auto duration = DurationMicros(animation);
  if (duration <= 0) {
    return false;
  }
  auto previousPhase = WrapTime(elapsedUs, duration, animation->loop);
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
  auto newPhase = WrapTime(elapsedUs, duration, animation->loop);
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
  // the fold clamps to [offset, offset + duration] without forming the sum, so a large positive
  // offset cannot overflow; the clamped result fits [0, duration]. Reaching duration ends Once
  // playback and suppresses the trailing physical spring tail so the last keyframe value wins.
  // Under Loop/PingPong the fold is a mod over the period. A positive offset delays the first
  // frame; a negative offset skips ahead.
  auto duration = DurationMicros(animation);
  int64_t evaluationTimeUs;
  bool includeTrailingSpringTail = true;
  if (duration <= 0) {
    evaluationTimeUs = elapsedUs - evaluationOffsetUs;
  } else if (animation->loop == LoopMode::Once) {
    if (elapsedUs <= evaluationOffsetUs) {
      evaluationTimeUs = 0;
    } else {
      uint64_t elapsedFromOffset =
          static_cast<uint64_t>(elapsedUs) - static_cast<uint64_t>(evaluationOffsetUs);
      if (elapsedFromOffset >= static_cast<uint64_t>(duration)) {
        evaluationTimeUs = duration;
        includeTrailingSpringTail = false;
      } else {
        evaluationTimeUs = static_cast<int64_t>(elapsedFromOffset);
      }
    }
  } else {
    int64_t period = (animation->loop == LoopMode::PingPong) ? duration * 2 : duration;
    evaluationTimeUs =
        WrapTime((elapsedUs % period) - evaluationOffsetUs, duration, animation->loop);
  }
  ApplyResolved(resolvedTargets, this, animation, effectiveBinding, evaluationTimeUs, clamped,
                includeTrailingSpringTail);
}

}  // namespace pagx
