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

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>
#include "pagx/nodes/Layer.h"

namespace pagx {

inline float EffectiveLineGap(const Layer& layer) {
  // Distributed space is determined after line sizing and never contributes to HUG measurement.
  if (layer.lineArrangement == LineArrangement::SpaceBetween) {
    return 0.0f;
  }
  if (std::isfinite(layer.lineGap) && layer.lineGap >= 0.0f) {
    return layer.lineGap;
  }
  return std::max(0.0f, layer.gap);
}

struct WrapLine {
  size_t start = 0;
  size_t count = 0;
  float mainSize = 0;
  float crossSize = 0;
};

// A sum of float dimensions can land half a float step above an exact fit (e.g. at 3840).
// Keep the existing small-size tolerance, but never round positions to pixels to decide a break.
inline double WrapMainLimit(float limit) {
  if (!std::isfinite(limit)) {
    return std::numeric_limits<double>::infinity();
  }
  double step =
      static_cast<double>(std::nextafter(limit, std::numeric_limits<float>::max())) - limit;
  return static_cast<double>(limit) + std::max(1e-4, step * 0.5);
}

// Greedy single-scan partition over item main sizes. start/count address the item arrays passed to
// the caller (indices into the participating child list). A non-finite mainLimit means unbounded
// main axis and keeps everything on a single line. Items and gaps are summed in double in one fixed
// order so measurement and placement never disagree on an exact fit.
inline std::vector<WrapLine> PartitionWrapLines(const std::vector<float>& itemMains, float gap,
                                                float mainLimit) {
  std::vector<WrapLine> lines;
  double breakLimit = WrapMainLimit(mainLimit);
  double usedItemsMain = 0.0;
  size_t lineItemCount = 0;
  for (size_t i = 0; i < itemMains.size(); i++) {
    double itemMain = std::isfinite(itemMains[i]) ? static_cast<double>(itemMains[i]) : 0.0;
    double nextMain =
        usedItemsMain + static_cast<double>(gap) * static_cast<double>(lineItemCount) + itemMain;
    bool startNewLine = lines.empty() || nextMain > breakLimit;
    if (startNewLine) {
      WrapLine line = {};
      line.start = i;
      line.count = 1;
      lines.push_back(line);
      usedItemsMain = itemMain;
      lineItemCount = 1;
    } else {
      lines.back().count += 1;
      usedItemsMain += itemMain;
      lineItemCount += 1;
    }
  }
  return lines;
}

}  // namespace pagx
