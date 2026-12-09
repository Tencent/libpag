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

#include "SlotVisibilityTracker.h"
#include <utility>
#include "pagx/PAGLayer.h"
#include "pagx/PAGScene.h"
#include "pagx/types/LayerRole.h"

namespace pagx {

bool SlotVisibilityTracker::collectChanges(PAGScene* scene,
                                           std::vector<SlotVisibilityChange>* changes) {
  if (scene == nullptr || changes == nullptr) {
    return false;
  }
  bool changed = false;
  std::unordered_map<std::string, bool> current = {};
  for (const auto& layer : scene->getLayersByRole(LayerRole::Slot)) {
    if (layer == nullptr) {
      continue;
    }
    auto layerId = layer->id();
    if (layerId.empty()) {
      continue;
    }
    bool visible = scene->isLayerVisible(layer);
    current[layerId] = visible;
    auto previous = visibility.find(layerId);
    if (previous == visibility.end() || previous->second != visible) {
      changes->push_back({layerId, visible});
      changed = true;
    }
  }
  for (const auto& entry : visibility) {
    if (current.find(entry.first) == current.end()) {
      changes->push_back({entry.first, false});
      changed = true;
    }
  }
  visibility = std::move(current);
  return changed;
}

void SlotVisibilityTracker::reset() {
  visibility.clear();
}

}  // namespace pagx
