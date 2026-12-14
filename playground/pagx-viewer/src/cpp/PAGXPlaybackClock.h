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
#include <memory>
#include "pagx/PAGAnimation.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGTimeline.h"

namespace pagx {

// Owns playback state for a PAGXView: the default timeline, the duration-less fallback clock,
// play/pause and loop flags. The view computes the frame delta and forwards it here; all timeline
// advancement and playback queries live in this class.
class PAGXPlaybackClock {
 public:
  void reset(const std::shared_ptr<PAGScene>& scene);

  // Refreshes the cached whole-tree scan after a channel edit rebuilds the runtime tree.
  void refreshSpawnedTimelines();

  // Advances all timelines by deltaUs (microseconds) when playing.
  void advance(int64_t deltaUs);

  void play();
  void pause();
  bool isPlaying() const;

  int64_t currentTimeMicros() const;
  int64_t durationMicros() const;
  float frameRate() const;
  bool hasTimeline() const;
  bool hasDefaultTimeline() const;
  // Returns true when a seek actually moved a timeline and the view should force a present.
  bool setCurrentTimeMicros(int64_t micros);

  void setLoop(bool loop);
  bool isLoop() const;

 private:
  void advanceAnimationUnit(const std::shared_ptr<PAGAnimation>& animation, int64_t deltaUs);
  void advanceFallbackTimeline(int64_t deltaUs);

  std::shared_ptr<PAGScene> scene = nullptr;
  std::shared_ptr<PAGTimeline> defaultTimeline = nullptr;
  std::shared_ptr<PAGAnimation> defaultAnimation = nullptr;
  int64_t fallbackClockUs = 0;
  bool playing = true;
  bool loopEnabled = true;
  bool sceneHasSpawnedTimelines = false;
};

}  // namespace pagx
