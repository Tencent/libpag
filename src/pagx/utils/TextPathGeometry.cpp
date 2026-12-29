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

#include "pagx/utils/TextPathGeometry.h"
#include <cmath>
#include <cstddef>
#include <vector>

namespace pagx {
namespace {

constexpr float Pi = 3.14159265358979323846f;

TextPathPoint MapPoint(const TextPathMatrix& matrix, const TextPathPoint& point) {
  return {matrix.scaleX * point.x + matrix.skewX * point.y + matrix.translateX,
          matrix.skewY * point.x + matrix.scaleY * point.y + matrix.translateY};
}

TextPathMatrix MakeRotation(float sinValue, float cosValue) {
  return {cosValue, -sinValue, 0.0f, sinValue, cosValue, 0.0f};
}

void PostTranslate(TextPathMatrix* matrix, float tx, float ty) {
  matrix->translateX += tx;
  matrix->translateY += ty;
}

bool GetPosTanExtended(const TextPathMeasure& measure, float distance, TextPathPoint* position,
                       TextPathPoint* tangent) {
  if (distance >= 0.0f && distance <= measure.length) {
    return measure.getPosTan(measure.context, distance, position, tangent);
  }
  if (distance < 0.0f) {
    if (!measure.getPosTan(measure.context, 0.0f, position, tangent)) {
      return false;
    }
    position->x += tangent->x * distance;
    position->y += tangent->y * distance;
  } else {
    if (!measure.getPosTan(measure.context, measure.length, position, tangent)) {
      return false;
    }
    const auto overflow = distance - measure.length;
    position->x += tangent->x * overflow;
    position->y += tangent->y * overflow;
  }
  return true;
}

float AdjustPathOffset(float pathOffset, float pathLength, bool reversed, bool isClosed) {
  if (reversed) {
    pathOffset = pathLength - pathOffset;
  }
  if (isClosed && (pathOffset < 0.0f || pathOffset > pathLength)) {
    pathOffset = std::fmod(std::fmod(pathOffset, pathLength) + pathLength, pathLength);
  }
  return pathOffset;
}

TextPathMatrix PlaceGlyphOnCurve(const TextPathGlyph& glyph, const TextPathPoint& curvePoint,
                                 const TextPathPoint& curveTangent, const TextPathOptions& options,
                                 float baselineCos, float baselineSin) {
  auto rotationScale = glyph.matrix;
  rotationScale.translateX = 0;
  rotationScale.translateY = 0;
  const auto localAnchor = MapPoint(rotationScale, glyph.anchor);
  TextPathMatrix placed = {};
  if (options.perpendicular) {
    const float curveC = options.reversed ? -curveTangent.x : curveTangent.x;
    const float curveS = options.reversed ? -curveTangent.y : curveTangent.y;
    const float finalCos = curveC * baselineCos + curveS * baselineSin;
    const float finalSin = curveS * baselineCos - curveC * baselineSin;
    const auto curveRotation = MakeRotation(finalSin, finalCos);
    const auto rotatedAnchor = MapPoint(curveRotation, localAnchor);
    placed = rotationScale;
    placed = tgfx::vector::ComposeMatrix(curveRotation, placed);
    PostTranslate(&placed, curvePoint.x - rotatedAnchor.x, curvePoint.y - rotatedAnchor.y);
  } else {
    placed = rotationScale;
    PostTranslate(&placed, curvePoint.x - localAnchor.x, curvePoint.y - localAnchor.y);
  }
  return tgfx::vector::ComposeMatrix(glyph.inverseParentMatrix, placed);
}

}  // namespace

bool EvaluateTextPath(const TextPathMeasure& measure, const TextPathOptions& options,
                      const std::vector<TextPathGlyph>& glyphs,
                      std::vector<TextPathMatrix>* outMatrices) {
  if (outMatrices == nullptr) {
    return false;
  }
  outMatrices->clear();
  if (measure.getPosTan == nullptr || !std::isfinite(measure.length) || measure.length <= 0.0f) {
    return false;
  }
  const size_t glyphCount = glyphs.size();
  if (glyphCount == 0) {
    return true;
  }

  outMatrices->resize(glyphCount);
  for (size_t i = 0; i < glyphCount; i++) {
    (*outMatrices)[i] = glyphs[i].matrix;
  }

  const float pathLength = measure.length;
  const bool isClosed = measure.closed;
  if (options.forceAlignment) {
    float totalAdvance = 0.0f;
    for (const auto& glyph : glyphs) {
      totalAdvance += glyph.advance;
    }
    const float availableLength = pathLength + options.lastMargin - options.firstMargin;
    float extraSpacingPerGap = 0.0f;
    if (glyphCount > 1 && totalAdvance > 0.0f) {
      extraSpacingPerGap = (availableLength - totalAdvance) / static_cast<float>(glyphCount - 1);
    }
    float accumulatedAdvance = 0.0f;
    for (size_t i = 0; i < glyphCount; i++) {
      float pathOffset = options.firstMargin + glyphs[i].advance * 0.5f + accumulatedAdvance +
                         static_cast<float>(i) * extraSpacingPerGap;
      pathOffset = AdjustPathOffset(pathOffset, pathLength, options.reversed, isClosed);
      TextPathPoint curvePoint = {};
      TextPathPoint tangent = {};
      if (GetPosTanExtended(measure, pathOffset, &curvePoint, &tangent)) {
        (*outMatrices)[i] = PlaceGlyphOnCurve(glyphs[i], curvePoint, tangent, options, 1.0f, 0.0f);
      }
      accumulatedAdvance += glyphs[i].advance;
    }
  } else {
    const float baselineRadians = options.baselineAngle * Pi / 180.0f;
    const float baselineCos = std::cos(baselineRadians);
    const float baselineSin = std::sin(baselineRadians);
    for (size_t i = 0; i < glyphCount; i++) {
      const auto localPos = MapPoint(glyphs[i].matrix, glyphs[i].anchor);
      const auto anchorOld = MapPoint(glyphs[i].parentMatrix, localPos);
      const float dx = anchorOld.x - options.baselineOrigin.x;
      const float dy = anchorOld.y - options.baselineOrigin.y;
      const float tangentDistance = dx * baselineCos + dy * baselineSin;
      const float normalOffset = dy * baselineCos - dx * baselineSin;
      float pathOffset = options.firstMargin + tangentDistance;
      pathOffset = AdjustPathOffset(pathOffset, pathLength, options.reversed, isClosed);
      TextPathPoint curvePoint = {};
      TextPathPoint tangent = {};
      if (!GetPosTanExtended(measure, pathOffset, &curvePoint, &tangent)) {
        continue;
      }
      const TextPathPoint anchorNew = {curvePoint.x - tangent.y * normalOffset,
                                       curvePoint.y + tangent.x * normalOffset};
      (*outMatrices)[i] =
          PlaceGlyphOnCurve(glyphs[i], anchorNew, tangent, options, baselineCos, baselineSin);
    }
  }
  return true;
}

}  // namespace pagx
