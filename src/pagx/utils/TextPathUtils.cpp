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
//  License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/utils/TextPathUtils.h"
#include <cmath>
#include <vector>
#include "geometry_evaluation/TextPathGeometry.h"
#include "pagx/nodes/TextPath.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/PathMeasure.h"

namespace pagx {
namespace {

tgfx::evaluation::TextPathMatrix ToTextPathMatrix(const Matrix& matrix) {
  tgfx::evaluation::TextPathMatrix result = {};
  result.scaleX = matrix.a;
  result.skewX = matrix.c;
  result.translateX = matrix.tx;
  result.skewY = matrix.b;
  result.scaleY = matrix.d;
  result.translateY = matrix.ty;
  return result;
}

Matrix ToMatrix(const tgfx::evaluation::TextPathMatrix& matrix) {
  Matrix result = {};
  result.a = matrix.scaleX;
  result.c = matrix.skewX;
  result.tx = matrix.translateX;
  result.b = matrix.skewY;
  result.d = matrix.scaleY;
  result.ty = matrix.translateY;
  return result;
}

bool SamplePosTan(void* context, float distance, tgfx::evaluation::TextPathPoint* position,
                  tgfx::evaluation::TextPathPoint* tangent) {
  auto* pathMeasure = static_cast<tgfx::PathMeasure*>(context);
  tgfx::Point pos = {};
  tgfx::Point tan = {};
  if (!pathMeasure->getPosTan(distance, &pos, &tan)) {
    return false;
  }
  position->x = pos.x;
  position->y = pos.y;
  tangent->x = tan.x;
  tangent->y = tan.y;
  return true;
}

}  // namespace

bool ApplyTextPathToGlyphs(const TextPath& textPath, const std::vector<TextPathGlyphInput>& glyphs,
                           std::vector<Matrix>* outTransforms) {
  if (outTransforms == nullptr) {
    return false;
  }
  outTransforms->clear();
  if (textPath.path == nullptr || glyphs.empty()) {
    return false;
  }
  auto path = ToTGFX(*textPath.path);
  if (path.isEmpty()) {
    return false;
  }
  float scale = textPath.renderScale();
  if (!std::isfinite(scale) || scale <= 0.0f) {
    return false;
  }
  if (scale != 1.0f) {
    path.transform(tgfx::Matrix::MakeScale(scale, scale));
  }
  auto position = textPath.renderPosition();
  if (position.x != 0.0f || position.y != 0.0f) {
    path.transform(tgfx::Matrix::MakeTrans(position.x, position.y));
  }
  auto pathMeasure = tgfx::PathMeasure::MakeFrom(path);
  if (pathMeasure == nullptr) {
    return false;
  }
  float pathLength = pathMeasure->getLength();
  if (!std::isfinite(pathLength) || pathLength <= 0.0f) {
    return false;
  }

  tgfx::evaluation::TextPathOptions options = {};
  auto baselineOrigin = textPath.renderBaselineOrigin();
  options.baselineOrigin = {baselineOrigin.x, baselineOrigin.y};
  options.baselineAngle = textPath.baselineAngle;
  options.firstMargin = textPath.firstMargin;
  options.lastMargin = textPath.lastMargin;
  options.perpendicular = textPath.perpendicular;
  options.reversed = textPath.reversed;
  options.forceAlignment = textPath.forceAlignment;

  std::vector<tgfx::evaluation::TextPathGlyph> inputs(glyphs.size());
  for (size_t i = 0; i < glyphs.size(); i++) {
    inputs[i].matrix = ToTextPathMatrix(glyphs[i].transform);
    inputs[i].parentMatrix = ToTextPathMatrix(glyphs[i].parentTransform);
    inputs[i].inverseParentMatrix = ToTextPathMatrix(glyphs[i].inverseParentTransform);
    inputs[i].anchor = {glyphs[i].anchor.x, glyphs[i].anchor.y};
    inputs[i].advance = glyphs[i].advance;
  }

  tgfx::evaluation::TextPathMeasure measure = {};
  measure.length = pathLength;
  measure.closed = pathMeasure->isClosed();
  measure.context = pathMeasure.get();
  measure.getPosTan = &SamplePosTan;

  std::vector<tgfx::evaluation::TextPathMatrix> outputs = {};
  if (!tgfx::evaluation::EvaluateTextPath(measure, options, inputs, &outputs) ||
      outputs.size() != glyphs.size()) {
    return false;
  }
  outTransforms->resize(outputs.size());
  for (size_t i = 0; i < outputs.size(); i++) {
    (*outTransforms)[i] = ToMatrix(outputs[i]);
  }
  return true;
}

}  // namespace pagx
