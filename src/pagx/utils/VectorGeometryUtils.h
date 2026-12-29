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

#include <cstddef>
#include <cstdint>
#include <vector>
#include "tgfx/core/Path.h"

namespace pagx {

enum class DashMode : uint8_t { None, Fixed, Adaptive };
enum class DashPatternResult : uint8_t { NoDash, NoCutout, Pattern, Invalid };

struct DashPattern {
  std::vector<float> intervals = {};
  DashMode mode = DashMode::None;
};

// Expands odd dash lists, merges Square gaps no wider than strokeWidth, and selects the mode
// from adaptive. When the trailing merge wraps across the pattern boundary while a long gap
// remains, the expanded intervals are kept so the pattern period and dash phase stay unchanged.
// Returns NoDash for empty input, NoCutout for a solid result, Invalid without changing
// outPattern for null out, non-finite or negative values, zero total, or overflowing counts/sums.
DashPatternResult ResolveDashPattern(const std::vector<float>& dashes, float strokeWidth,
                                     bool squareCap, bool adaptive, DashPattern* outPattern);

enum class VectorPathTrimResult : uint8_t { Invalid, Unchanged, Empty, Path };

// Trims source by normalized path length. Returns Invalid for a null outPath, non-finite start,
// end or range, or a rejected effect without changing outPath; returns Unchanged when the range
// covers the whole path or no trim effect is created, also without changing outPath; resets
// outPath and returns Empty when the trimmed path is empty; otherwise writes the trimmed path
// and returns Path. Negative ranges and ranges crossing 1.0 are supported.
VectorPathTrimResult TrimTGFXPathByLength(const tgfx::Path& source, float start, float end,
                                          tgfx::Path* outPath);

// Sums the length of every contour. Returns false without writing outLength when outLength is
// null, the measure cannot be created, or a contour length or the total is negative or
// non-finite. An empty path succeeds with zero length.
bool MeasureTGFXPathLength(const tgfx::Path& path, float* outLength);

// Counts outline point entries with the shared verb weight: Move 1, Line 2, Quad 3, Conic 3,
// Cubic 4, Close 0, matching PathGeometry point accounting. Saturates at SIZE_MAX on overflow.
size_t CountTGFXPathPoints(const tgfx::Path& path);

}  // namespace pagx
