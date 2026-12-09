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

#pragma once

#include <cstdint>
#include <memory>
#include "pagx/nodes/Animation.h"

namespace pagx {

class PAGAnimation;
class PAGScene;

/**
 * Drives the default timeline of a scene for one render target. It applies the repeat count the
 * host asks for, counts the cycles the timeline has played, and reports the frame on which a finite
 * playback reaches its end. A playback that ends holds its last frame and ignores further advances
 * until the host plays it again.
 *
 * Not thread-safe: every call must happen on the thread that drives the scene.
 */
class PlaybackController {
 public:
  /**
   * Sets how many times the default timeline plays before it stops. Zero follows the loop mode the
   * asset declares: a timeline that plays once ends on its last frame, a looping one never ends.
   */
  void setRepeatCount(int count);

  /**
   * Returns the repeat count set by the host.
   */
  int repeatCount() const {
    return repeatCountValue;
  }

  /**
   * Returns whether the playback has reached its end and is holding its last frame.
   */
  bool ended() const {
    return playbackEnded;
  }

  /**
   * Advances the default timeline of the scene by deltaMicroseconds and applies the result.
   * Returns true when this advance ended the playback; the timeline then holds its last frame and
   * further advances are ignored until restart() is called.
   */
  bool advanceTimeline(const std::shared_ptr<PAGScene>& scene, int64_t deltaMicroseconds);

  /**
   * Moves the default timeline back to its first frame and clears the ended state, so that the
   * next advance starts a new playback from the beginning.
   */
  void restart(const std::shared_ptr<PAGScene>& scene);

 private:
  int64_t playbackLimit(const std::shared_ptr<PAGAnimation>& animation) const;
  void rememberLoopMode(const std::shared_ptr<PAGAnimation>& animation);
  void holdEndFrame(const std::shared_ptr<PAGAnimation>& animation) const;

  int repeatCountValue = 0;
  bool playbackEnded = false;
  // Loop mode the timeline played with before this controller overrode it, so that a replay starts
  // from the mode the asset declares again.
  bool hasOriginalLoopMode = false;
  LoopMode originalLoopMode = LoopMode::Once;
};

}  // namespace pagx
