/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making tgfx available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the BSD 3-Clause License (the "License"); you may not use this file except
//  in compliance with the License. You may obtain a copy of the License at
//
//      https://opensource.org/licenses/BSD-3-Clause
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <vector>
#include "vector/Matrix.h"

namespace pagx {

struct TextPathPoint {
  float x = 0;
  float y = 0;
};

using TextPathMatrix = tgfx::vector::Matrix;

// The glyph matrix stays local; the parent maps it to path space and the inverse parent receives
// the placement write-back. A caller that already holds a scope matrix uses identity parents.
struct TextPathGlyph {
  TextPathMatrix matrix = {};
  TextPathMatrix parentMatrix = {};
  TextPathMatrix inverseParentMatrix = {};
  TextPathPoint anchor = {};
  float advance = 0;
};

struct TextPathOptions {
  TextPathPoint baselineOrigin = {};
  float baselineAngle = 0;
  float firstMargin = 0;
  float lastMargin = 0;
  bool perpendicular = true;
  bool reversed = false;
  bool forceAlignment = false;
};

// The callback must sample the first contour of the caller's existing path measure.
struct TextPathMeasure {
  float length = 0;
  bool closed = false;
  void* context = nullptr;
  bool (*getPosTan)(void* context, float distance, TextPathPoint* position,
                    TextPathPoint* tangent) = nullptr;
};

// Returns false when outMatrices is null, the sampler is missing, or the path length is invalid.
bool EvaluateTextPath(const TextPathMeasure& measure, const TextPathOptions& options,
                      const std::vector<TextPathGlyph>& glyphs,
                      std::vector<TextPathMatrix>* outMatrices);

}  // namespace pagx
