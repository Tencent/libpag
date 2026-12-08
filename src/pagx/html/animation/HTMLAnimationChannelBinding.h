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

#include <unordered_map>
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"

namespace pagx {

class Channel;
class Node;
class SolidColor;

namespace html_animation {

/**
 * Writes the slot `ch` drives on `targetNode` into `out` and returns true, or returns false when the
 * exporter has no CSS mapping for it: an unknown channel, a SolidColor no painter uses, or a
 * malformed Path point channel. Only bound channels may contribute keyframe stops and easing to the
 * bundle.
 */
bool BindChannelToBundleSet(
    const Node* targetNode, const Channel* ch,
    const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
    BundleChannelSet& out);

}  // namespace html_animation
}  // namespace pagx
