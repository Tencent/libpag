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

#include "PAGXPlaybackClock.h"

namespace pagx {

void PAGXPlaybackClock::reset(const std::shared_ptr<PAGScene>& newScene) {
  scene = newScene;
  defaultTimeline = scene != nullptr ? scene->getDefaultTimeline() : nullptr;
  defaultAnimation = nullptr;
  if (defaultTimeline != nullptr && defaultTimeline->type() == TimelineType::Animation) {
    defaultAnimation = std::static_pointer_cast<PAGAnimation>(defaultTimeline);
  }
  sceneHasSpawnedTimelines = scene != nullptr && scene->hasSpawnedTimelines();
  fallbackClockUs = 0;
}

void PAGXPlaybackClock::refreshSpawnedTimelines() {
  sceneHasSpawnedTimelines = scene != nullptr && scene->hasSpawnedTimelines();
}

void PAGXPlaybackClock::advanceAnimationUnit(const std::shared_ptr<PAGAnimation>& animation,
                                             int64_t deltaUs) {
  int64_t duration = animation->duration();
  int64_t before = animation->playbackPosition();
  bool changed = animation->advanceAndApply(deltaUs);
  int64_t after = animation->playbackPosition();
  if (!changed) {
    if (duration > 0) {
      animation->setCurrentTime(0);
      animation->apply();
    }
    if (!loopEnabled) {
      playing = false;
    }
  } else if (!loopEnabled && duration > 0 && after < before) {
    animation->setCurrentTime(0);
    animation->apply();
    playing = false;
  }
}

void PAGXPlaybackClock::advanceFallbackTimeline(int64_t deltaUs) {
  defaultTimeline->advanceAndApply(deltaUs);
  fallbackClockUs += deltaUs;
}

void PAGXPlaybackClock::advance(int64_t deltaUs) {
  if (deltaUs <= 0 || !playing) {
    return;
  }
  if (defaultAnimation != nullptr) {
    advanceAnimationUnit(defaultAnimation, deltaUs);
  } else if (defaultTimeline != nullptr) {
    advanceFallbackTimeline(deltaUs);
  }
  if (scene != nullptr) {
    scene->advanceAndApply(deltaUs);
    if (defaultTimeline == nullptr) {
      fallbackClockUs += deltaUs;
    }
  }
}

void PAGXPlaybackClock::play() {
  playing = true;
}

void PAGXPlaybackClock::pause() {
  playing = false;
}

bool PAGXPlaybackClock::isPlaying() const {
  return playing;
}

int64_t PAGXPlaybackClock::currentTimeMicros() const {
  if (defaultAnimation != nullptr) {
    return defaultAnimation->playbackPosition();
  }
  if (defaultTimeline != nullptr || scene != nullptr) {
    return fallbackClockUs;
  }
  return 0;
}

int64_t PAGXPlaybackClock::durationMicros() const {
  if (defaultAnimation != nullptr) {
    return defaultAnimation->playbackPeriod();
  }
  return 0;
}

float PAGXPlaybackClock::frameRate() const {
  if (defaultAnimation != nullptr) {
    return defaultAnimation->frameRate();
  }
  if (hasTimeline()) {
    return 60.0f;
  }
  return 0.0f;
}

bool PAGXPlaybackClock::hasTimeline() const {
  return defaultTimeline != nullptr || sceneHasSpawnedTimelines;
}

bool PAGXPlaybackClock::hasDefaultTimeline() const {
  return defaultTimeline != nullptr;
}

bool PAGXPlaybackClock::setCurrentTimeMicros(int64_t micros) {
  if (defaultAnimation != nullptr) {
    defaultAnimation->setCurrentTime(micros);
    defaultAnimation->apply();
    return true;
  }
  if (defaultTimeline != nullptr) {
    int64_t delta = micros - fallbackClockUs;
    if (delta != 0) {
      advanceFallbackTimeline(delta);
      return true;
    }
    return false;
  }
  if (scene != nullptr) {
    int64_t delta = micros - fallbackClockUs;
    if (delta != 0) {
      scene->advanceAndApply(delta);
      fallbackClockUs += delta;
      return true;
    }
  }
  return false;
}

void PAGXPlaybackClock::setLoop(bool loop) {
  loopEnabled = loop;
}

bool PAGXPlaybackClock::isLoop() const {
  return loopEnabled;
}

}  // namespace pagx
