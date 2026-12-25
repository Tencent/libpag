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

#include "pagx/nodes/Polystar.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include "pagx/LayoutContext.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/nodes/LayoutResult.h"
#include "pagx/utils/NodeLimits.h"

namespace pagx {

Rect Polystar::getContentBounds() const {
  if (std::isnan(pointCount) || pointCount <= 0.0f) {
    return Rect::MakeXYWH(0, 0, 0, 0);
  }
  // Clamp infinite and oversized counts before ceilf and the int conversion so the vertex loop
  // stays bounded and the conversion cannot overflow.
  auto clampedPointCount = std::min(pointCount, detail::MAX_POLYSTAR_POINT_COUNT);
  auto numPoints = static_cast<int>(ceilf(clampedPointCount));
  if (numPoints <= 0) {
    return Rect::MakeXYWH(0, 0, 0, 0);
  }
  float startAngle = (rotation - 90.0f) * static_cast<float>(M_PI) / 180.0f;
  float minX = std::numeric_limits<float>::max();
  float minY = std::numeric_limits<float>::max();
  float maxX = std::numeric_limits<float>::lowest();
  float maxY = std::numeric_limits<float>::lowest();
  if (type == PolystarType::Star) {
    // Keep the step divisor at a positive normal value so tiny counts cannot produce a non-finite
    // angle step.
    auto stepPointCount = std::max(clampedPointCount, std::numeric_limits<float>::min());
    float angleStep = static_cast<float>(M_PI) / stepPointCount;
    float angle = startAngle;
    for (int i = 0; i < numPoints * 2; i++) {
      float radius = (i % 2 == 0) ? outerRadius : innerRadius;
      float vx = radius * cosf(angle);
      float vy = radius * sinf(angle);
      minX = std::min(minX, vx);
      minY = std::min(minY, vy);
      maxX = std::max(maxX, vx);
      maxY = std::max(maxY, vy);
      angle += angleStep;
    }
  } else {
    float angleStep = 2.0f * static_cast<float>(M_PI) / static_cast<float>(numPoints);
    float angle = startAngle;
    for (int i = 0; i < numPoints; i++) {
      float vx = outerRadius * cosf(angle);
      float vy = outerRadius * sinf(angle);
      minX = std::min(minX, vx);
      minY = std::min(minY, vy);
      maxX = std::max(maxX, vx);
      maxY = std::max(maxY, vy);
      angle += angleStep;
    }
  }
  return Rect::MakeXYWH(minX, minY, maxX - minX, maxY - minY);
}

void Polystar::onMeasure(LayoutContext* context) {
  auto& result = ResultOf(context, *this);
  auto bounds = getContentBounds();
  // position specifies the polystar center; when unset, top-left of the bounding box sits at (0,0).
  result.preferredX = std::isnan(position.x) ? 0 : (position.x + bounds.x);
  result.preferredY = std::isnan(position.y) ? 0 : (position.y + bounds.y);
  // Preferred size: authored width/height overrides the intrinsic content bounds when present.
  result.preferredWidth = std::isnan(width) ? bounds.width : width;
  result.preferredHeight = std::isnan(height) ? bounds.height : height;
}

void Polystar::setLayoutSize(LayoutContext* context, float targetWidth, float targetHeight) {
  auto& result = ResultOf(context, *this);
  auto bounds = getContentBounds();
  float tW = targetWidth;
  float tH = targetHeight;
  if (std::isnan(tW) && std::isnan(tH)) {
    tW = result.preferredWidth;
    tH = result.preferredHeight;
  }
  float scale = LayoutNode::ComputeUniformScale(bounds.width, bounds.height, tW, tH);
  result.layoutWidth = bounds.width * scale;
  result.layoutHeight = bounds.height * scale;
}

Point Polystar::renderPosition() const {
  return renderPosition(static_cast<const LayoutResult&>(*this));
}

Point Polystar::renderPosition(const LayoutResult& result) const {
  auto bounds = getContentBounds();
  return computeRenderPosition(result, bounds, bounds.width, bounds.height);
}

float Polystar::renderScale() const {
  return renderScale(static_cast<const LayoutResult&>(*this));
}

float Polystar::renderScale(const LayoutResult& result) const {
  auto bounds = getContentBounds();
  return computeRenderScale(result, bounds.width, bounds.height);
}

float Polystar::renderOuterRadius() const {
  return renderOuterRadius(static_cast<const LayoutResult&>(*this));
}

float Polystar::renderOuterRadius(const LayoutResult& result) const {
  return outerRadius * renderScale(result);
}

float Polystar::renderInnerRadius() const {
  return renderInnerRadius(static_cast<const LayoutResult&>(*this));
}

float Polystar::renderInnerRadius(const LayoutResult& result) const {
  return innerRadius * renderScale(result);
}

}  // namespace pagx
