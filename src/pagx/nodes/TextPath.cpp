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

#include "pagx/nodes/TextPath.h"
#include <cmath>
#include "pagx/LayoutContext.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/nodes/LayoutResult.h"

namespace pagx {

void TextPath::onMeasure(LayoutContext* context) {
  auto& result = ResultOf(context, *this);
  if (path) {
    auto bounds = path->getBounds();
    result.preferredX = bounds.x;
    result.preferredY = bounds.y;
    result.preferredWidth = std::isnan(width) ? bounds.width : width;
    result.preferredHeight = std::isnan(height) ? bounds.height : height;
  }
}

void TextPath::setLayoutSize(LayoutContext* context, float targetWidth, float targetHeight) {
  auto& result = ResultOf(context, *this);
  if (!path) {
    return;
  }
  auto bounds = path->getBounds();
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

Point TextPath::renderPosition() const {
  return renderPosition(static_cast<const LayoutResult&>(*this));
}

Point TextPath::renderPosition(const LayoutResult& result) const {
  if (!path) {
    return computeRenderPosition(result, {}, 0, 0);
  }
  auto bounds = path->getBounds();
  return computeRenderPosition(result, bounds, bounds.width, bounds.height);
}

float TextPath::renderScale() const {
  return renderScale(static_cast<const LayoutResult&>(*this));
}

float TextPath::renderScale(const LayoutResult& result) const {
  if (!path) {
    return 1.0f;
  }
  auto bounds = path->getBounds();
  return computeRenderScale(result, bounds.width, bounds.height);
}

Point TextPath::renderBaselineOrigin() const {
  return renderBaselineOrigin(static_cast<const LayoutResult&>(*this));
}

Point TextPath::renderBaselineOrigin(const LayoutResult& result) const {
  auto pos = renderPosition(result);
  float scale = renderScale(result);
  return {pos.x + baselineOrigin.x * scale, pos.y + baselineOrigin.y * scale};
}

}  // namespace pagx
