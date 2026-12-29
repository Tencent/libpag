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

#include "pagx/utils/VectorGeometryUtils.h"
#include <cmath>
#include <limits>
#include <utility>
#include "tgfx/core/PathEffect.h"
#include "tgfx/core/PathMeasure.h"

namespace pagx {

DashPatternResult ResolveDashPattern(const std::vector<float>& dashes, float strokeWidth,
                                     bool squareCap, bool adaptive, DashPattern* outPattern) {
  if (outPattern == nullptr) {
    return DashPatternResult::Invalid;
  }
  if (dashes.empty()) {
    outPattern->intervals.clear();
    outPattern->mode = DashMode::None;
    return DashPatternResult::NoDash;
  }
  if (!std::isfinite(strokeWidth)) {
    return DashPatternResult::Invalid;
  }
  float total = 0.0f;
  for (const float token : dashes) {
    if (!std::isfinite(token) || token < 0.0f) {
      return DashPatternResult::Invalid;
    }
    total += token;
    if (!std::isfinite(total)) {
      return DashPatternResult::Invalid;
    }
  }
  if (!(total > 0.0f)) {
    return DashPatternResult::Invalid;
  }

  const auto maxIntCount = static_cast<size_t>(std::numeric_limits<int>::max());
  const bool needsExpansion = dashes.size() % 2 != 0;
  if (dashes.size() > maxIntCount || (needsExpansion && dashes.size() > maxIntCount / 2)) {
    return DashPatternResult::Invalid;
  }
  if (needsExpansion) {
    const float doubledTotal = total + total;
    if (!std::isfinite(doubledTotal)) {
      return DashPatternResult::Invalid;
    }
  }
  const size_t expandedCount = needsExpansion ? dashes.size() * 2 : dashes.size();
  DashPattern resolved = {};
  if (expandedCount > resolved.intervals.max_size()) {
    return DashPatternResult::Invalid;
  }
  resolved.intervals.reserve(expandedCount);
  resolved.intervals.insert(resolved.intervals.end(), dashes.begin(), dashes.end());
  if (needsExpansion) {
    resolved.intervals.insert(resolved.intervals.end(), dashes.begin(), dashes.end());
  }

  if (squareCap) {
    std::vector<float> simplified = {};
    simplified.reserve(expandedCount);
    float addedPaintLength = 0.0f;
    for (size_t i = 0; i < resolved.intervals.size(); i += 2) {
      const float paintedLength = resolved.intervals[i];
      const float unpaintedLength = resolved.intervals[i + 1];
      if (unpaintedLength <= strokeWidth) {
        const float span = paintedLength + unpaintedLength;
        if (!std::isfinite(span)) {
          return DashPatternResult::Invalid;
        }
        addedPaintLength += span;
        if (!std::isfinite(addedPaintLength)) {
          return DashPatternResult::Invalid;
        }
      } else {
        const float merged = paintedLength + addedPaintLength;
        if (!std::isfinite(merged)) {
          return DashPatternResult::Invalid;
        }
        simplified.push_back(merged);
        simplified.push_back(unpaintedLength);
        addedPaintLength = 0.0f;
      }
    }
    if (simplified.empty()) {
      outPattern->intervals.clear();
      outPattern->mode = DashMode::None;
      return DashPatternResult::NoCutout;
    }
    // A trailing merge wraps across the cycle boundary; keeping the expanded intervals preserves
    // the original period and dash phase for external dashOffset.
    if (addedPaintLength == 0.0f) {
      resolved.intervals = std::move(simplified);
    }
  }

  float period = 0.0f;
  for (const float interval : resolved.intervals) {
    period += interval;
    if (!std::isfinite(period)) {
      return DashPatternResult::Invalid;
    }
  }

  resolved.mode = adaptive ? DashMode::Adaptive : DashMode::Fixed;
  *outPattern = std::move(resolved);
  return DashPatternResult::Pattern;
}

VectorPathTrimResult TrimTGFXPathByLength(const tgfx::Path& source, float start, float end,
                                          tgfx::Path* outPath) {
  if (outPath == nullptr) {
    return VectorPathTrimResult::Invalid;
  }
  if (!std::isfinite(start) || !std::isfinite(end)) {
    return VectorPathTrimResult::Invalid;
  }
  const float range = end - start;
  if (!std::isfinite(range)) {
    return VectorPathTrimResult::Invalid;
  }
  if (range >= 1.0f) {
    return VectorPathTrimResult::Unchanged;
  }
  if (start == end) {
    outPath->reset();
    return VectorPathTrimResult::Empty;
  }
  tgfx::Path path = source;
  auto effect = tgfx::PathEffect::MakeTrim(start, end);
  if (effect == nullptr) {
    return VectorPathTrimResult::Unchanged;
  }
  if (!effect->filterPath(&path)) {
    return VectorPathTrimResult::Invalid;
  }
  if (path.isEmpty()) {
    outPath->reset();
    return VectorPathTrimResult::Empty;
  }
  *outPath = std::move(path);
  return VectorPathTrimResult::Path;
}

bool MeasureTGFXPathLength(const tgfx::Path& path, float* outLength) {
  if (outLength == nullptr) {
    return false;
  }
  auto measure = tgfx::PathMeasure::MakeFrom(path);
  if (measure == nullptr) {
    return false;
  }
  float totalLength = 0.0f;
  do {
    const float length = measure->getLength();
    if (!std::isfinite(length) || length < 0.0f) {
      return false;
    }
    totalLength += length;
    if (!std::isfinite(totalLength)) {
      return false;
    }
  } while (measure->nextContour());
  *outLength = totalLength;
  return true;
}

size_t CountTGFXPathPoints(const tgfx::Path& path) {
  const size_t maxCount = std::numeric_limits<size_t>::max();
  size_t count = 0;
  for (const auto& segment : path) {
    size_t weight = 0;
    switch (segment.verb) {
      case tgfx::PathVerb::Move:
        weight = 1;
        break;
      case tgfx::PathVerb::Line:
        weight = 2;
        break;
      case tgfx::PathVerb::Quad:
      case tgfx::PathVerb::Conic:
        weight = 3;
        break;
      case tgfx::PathVerb::Cubic:
        weight = 4;
        break;
      case tgfx::PathVerb::Close:
        weight = 0;
        break;
      default:
        weight = 0;
        break;
    }
    if (weight > maxCount - count) {
      return maxCount;
    }
    count += weight;
  }
  return count;
}

}  // namespace pagx
