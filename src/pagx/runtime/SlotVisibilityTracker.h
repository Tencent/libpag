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

#include <string>
#include <unordered_map>
#include <vector>

namespace pagx {

class PAGScene;

/**
 * One slot layer whose visibility changed since the previous frame.
 */
struct SlotVisibilityChange {
  std::string layerId = {};
  bool visible = false;
};

/**
 * Watches the visibility of the slot layers of a scene between frames, so that a host can hide the
 * views it placed in a slot while the layer behind it is invisible. The tracker keeps the state of
 * the previous frame and reports only the layers whose visibility changed.
 *
 * Not thread-safe: every call must happen on the thread that drives the scene.
 */
class SlotVisibilityTracker {
 public:
  /**
   * Samples the visibility of every slot layer of the scene. Call it after the scene was drawn, so
   * that the state it samples is the one the host just displayed: a ViewModel value, a data bind or
   * an animation may have changed a layer since the previous frame. Returns true when at least one
   * layer changed since the previous call, and appends the changed layers to the given vector. A
   * layer that is reported for the first time counts as a change, and a layer that left the scene
   * is reported as invisible.
   */
  bool collectChanges(PAGScene* scene, std::vector<SlotVisibilityChange>* changes);

  /**
   * Forgets the previous state, so that the next call reports every slot layer again.
   */
  void reset();

 private:
  std::unordered_map<std::string, bool> visibility = {};
};

}  // namespace pagx
