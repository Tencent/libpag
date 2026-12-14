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

#include <string>
#include <vector>
#include "pagx/nodes/Keyframe.h"
#include "tgfx/core/Point.h"

namespace pagx {

class AnimationObject;
class Channel;
class HTMLWriterContext;
class Node;
class PAGXDocument;

namespace html_animation {

struct BundleChannelSet;
struct BundleTimingInfo;

// One sampled layout of a mixed text pose: the frame, whether it is the left limit of a hold, the
// font size it lays the text out with, and every glyph's position in that layout.
struct MixedLayoutFrame {
  Frame time = 0;
  bool leftLimit = false;
  float fontSize = 0.0f;
  std::vector<tgfx::Point> positions = {};
};

// The layouts one mixed bundle evaluates, keyed by the channels that produce them. A bundle whose
// text only translates reuses the recorded positions, so the cache also remembers which channels
// were bound.
struct MixedLayoutCache {
  const Channel* fontSizeChannel = nullptr;
  const Channel* spacingChannel = nullptr;
  std::vector<MixedLayoutFrame> frames = {};
};

/**
 * True when every channel of the object is one the mixed text route can drive: ordered keys and a
 * kind the per-glyph pose can express.
 */
bool MixedObjectSupported(const AnimationObject* object, const Node* target);

/**
 * Lays the text out at every frame a mixed pose needs and fills `cache`. Refuses (with `error`) a
 * request whose glyph/frame budget is exceeded, whose font face or synthesis is animated, or whose
 * glyph mapping changes between frames.
 */
bool BuildMixedLayoutFrames(PAGXDocument& doc, const BundleChannelSet& channels,
                            const BundleTimingInfo& timing, MixedLayoutCache& cache,
                            const HTMLWriterContext& ctx, std::string& error);

/**
 * Emits the stops of a mixed pose: one per sampled layout, each carrying that frame's per-glyph pose
 * and position.
 */
std::string MixedGlyphStops(const BundleChannelSet& channels, const BundleTimingInfo& timing,
                            const MixedLayoutCache& layout);

}  // namespace html_animation
}  // namespace pagx
