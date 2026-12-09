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
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/runtime/PlaybackController.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGTimeline.h"

namespace pagx {

void PlaybackController::setRepeatCount(int count) {
  repeatCountValue = count;
}

bool PlaybackController::advanceTimeline(const std::shared_ptr<PAGScene>& scene,
                                         int64_t deltaMicroseconds) {
  if (scene == nullptr || playbackEnded) {
    return false;
  }
  auto timeline = scene->getDefaultTimeline();
  if (timeline == nullptr || timeline->type() != TimelineType::Animation) {
    // A state machine has no fixed length, so it neither counts cycles nor reports an end.
    if (timeline != nullptr) {
      timeline->advanceAndApply(deltaMicroseconds);
    }
    return false;
  }
  auto animation = std::static_pointer_cast<PAGAnimation>(timeline);
  rememberLoopMode(animation);
  if (repeatCountValue > 0 && animation->loopMode() == LoopMode::Once) {
    // A timeline that plays once holds its last frame instead of replaying, so counting cycles
    // needs it to wrap. The override is undone by restart().
    animation->setLoopMode(LoopMode::Loop);
  }
  auto limit = playbackLimit(animation);
  if (limit <= 0) {
    timeline->advanceAndApply(deltaMicroseconds);
    return false;
  }
  auto remaining = limit - animation->elapsedTime();
  if (remaining > deltaMicroseconds) {
    timeline->advanceAndApply(deltaMicroseconds);
    return false;
  }
  // Advance exactly to the end of the last cycle so the timeline never overshoots into a cycle the
  // host did not ask for, then hold that frame.
  if (remaining > 0) {
    timeline->advanceAndApply(remaining);
  }
  holdEndFrame(animation);
  playbackEnded = true;
  return true;
}

void PlaybackController::restart(const std::shared_ptr<PAGScene>& scene) {
  playbackEnded = false;
  if (scene == nullptr) {
    return;
  }
  auto timeline = scene->getDefaultTimeline();
  if (timeline == nullptr || timeline->type() != TimelineType::Animation) {
    return;
  }
  auto animation = std::static_pointer_cast<PAGAnimation>(timeline);
  if (hasOriginalLoopMode) {
    animation->setLoopMode(originalLoopMode);
    hasOriginalLoopMode = false;
  }
  animation->setCurrentTime(0);
  animation->apply();
}

int64_t PlaybackController::playbackLimit(const std::shared_ptr<PAGAnimation>& animation) const {
  auto period = animation->playbackPeriod();
  if (period <= 0) {
    return 0;
  }
  if (repeatCountValue > 0) {
    return period * static_cast<int64_t>(repeatCountValue);
  }
  return animation->loopMode() == LoopMode::Once ? period : 0;
}

void PlaybackController::rememberLoopMode(const std::shared_ptr<PAGAnimation>& animation) {
  if (hasOriginalLoopMode) {
    return;
  }
  originalLoopMode = animation->loopMode();
  hasOriginalLoopMode = true;
}

void PlaybackController::holdEndFrame(const std::shared_ptr<PAGAnimation>& animation) const {
  // One period of a ping-pong timeline ends where it started, so its end frame is the first one.
  // Every other mode ends on the last frame of the cycle.
  auto endTime = animation->loopMode() == LoopMode::PingPong ? 0 : animation->duration();
  // Once clamps instead of wrapping, which keeps the held frame at the end of the cycle.
  animation->setLoopMode(LoopMode::Once);
  animation->setCurrentTime(endTime);
  animation->apply();
}

}  // namespace pagx
