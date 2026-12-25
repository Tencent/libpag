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

#include "pagx/nodes/Rectangle.h"
#include <cmath>
#include "pagx/LayoutContext.h"
#include "pagx/nodes/LayoutResult.h"

namespace pagx {

void Rectangle::onMeasure(LayoutContext* context) {
  auto& result = ResultOf(context, *this);
  // Preferred size: authored width/height overrides the intrinsic 'size'. percentWidth/Height are
  // not consulted here; they are resolved by the parent via PerformConstraintLayout.
  float w = std::isnan(width) ? size.width : width;
  float h = std::isnan(height) ? size.height : height;
  // position specifies the rectangle center. When position.x/y is NaN, the rectangle's top-left is
  // placed at the origin (0, 0).
  result.preferredX = std::isnan(position.x) ? 0 : (position.x - w * 0.5f);
  result.preferredY = std::isnan(position.y) ? 0 : (position.y - h * 0.5f);
  result.preferredWidth = w;
  result.preferredHeight = h;
}

void Rectangle::setLayoutSize(LayoutContext* context, float targetWidth, float targetHeight) {
  auto& result = ResultOf(context, *this);
  result.layoutWidth = !std::isnan(targetWidth) ? targetWidth : result.preferredWidth;
  result.layoutHeight = !std::isnan(targetHeight) ? targetHeight : result.preferredHeight;
}

Point Rectangle::renderPosition() const {
  return renderPosition(static_cast<const LayoutResult&>(*this));
}

Point Rectangle::renderPosition(const LayoutResult& result) const {
  auto bounds = result.bounds();
  return {bounds.x + bounds.width * 0.5f, bounds.y + bounds.height * 0.5f};
}

Size Rectangle::renderSize() const {
  return renderSize(static_cast<const LayoutResult&>(*this));
}

Size Rectangle::renderSize(const LayoutResult& result) const {
  auto bounds = result.bounds();
  return {bounds.width, bounds.height};
}

}  // namespace pagx
