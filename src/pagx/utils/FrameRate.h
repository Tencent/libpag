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

#include <cmath>

namespace pagx {

/**
 * The default frame rate used when a frame-based animation or transition does not declare a usable
 * frame rate.
 */
constexpr float DEFAULT_PAGX_FRAME_RATE = 60.0f;

/**
 * Reports whether a frame rate can convert frames to elapsed time.
 *
 * @param frameRate the candidate frame rate in frames per second.
 * @return true when frameRate is finite and greater than zero; false otherwise.
 */
inline bool IsValidFrameRate(float frameRate) {
  return std::isfinite(frameRate) && frameRate > 0.0f;
}

/**
 * Returns the frame rate used for playback and frame-to-time conversion.
 *
 * @param frameRate the authored frame rate in frames per second.
 * @return frameRate when it is valid, otherwise DEFAULT_PAGX_FRAME_RATE.
 */
inline float NormalizeFrameRate(float frameRate) {
  return IsValidFrameRate(frameRate) ? frameRate : DEFAULT_PAGX_FRAME_RATE;
}

}  // namespace pagx
