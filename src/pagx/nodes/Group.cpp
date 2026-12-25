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

#include "pagx/nodes/Group.h"
#include <cmath>
#include "pagx/LayoutContext.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/nodes/LayoutResult.h"

namespace pagx {

void Group::updateSize(LayoutContext* context) {
  for (auto* child : elements) {
    auto* node = LayoutNode::AsLayoutNode(child);
    if (node) {
      node->updateSize(context);
    }
  }
  LayoutNode::updateSize(context);
}

void Group::onMeasure(LayoutContext* context) {
  auto& result = ResultOf(context, *this);
  result.preferredX = position.x;
  result.preferredY = position.y;
  // Preferred size: authored width/height overrides the content-measured size. percentWidth/
  // percentHeight are not consulted here; they are resolved by the parent via
  // PerformConstraintLayout.
  MeasureChildNodes(context, elements, width, height, result.preferredWidth,
                    result.preferredHeight);
  if (!padding.isZero()) {
    if (std::isnan(width)) {
      result.preferredWidth += padding.left + padding.right;
    }
    if (std::isnan(height)) {
      result.preferredHeight += padding.top + padding.bottom;
    }
  }
}

void Group::setLayoutSize(LayoutContext* context, float targetWidth, float targetHeight) {
  auto& result = ResultOf(context, *this);
  // Mirror Layer::setLayoutSize: keep content-measured axes NaN during pass 1 so percent
  // descendants fall back to their preferred size; refine from children's actual bounds and run
  // updateLayout again so size-dependent descendants pick up the refined container size.
  bool widthFromContent = std::isnan(targetWidth) && std::isnan(this->width);
  bool heightFromContent = std::isnan(targetHeight) && std::isnan(this->height);
  result.layoutWidth =
      widthFromContent ? NAN : (!std::isnan(targetWidth) ? targetWidth : result.preferredWidth);
  result.layoutHeight =
      heightFromContent ? NAN : (!std::isnan(targetHeight) ? targetHeight : result.preferredHeight);
  updateLayout(context);
  if (!widthFromContent && !heightFromContent) {
    return;
  }
  float maxX = 0;
  float maxY = 0;
  for (auto* element : elements) {
    auto* node = AsLayoutNode(element);
    if (node == nullptr) {
      continue;
    }
    // Match MeasureChildNodes: unconstrained nodes use their preferredX/Y as extent origin.
    const auto& childResult = ReadResult(context, *node);
    float extX = node->hasConstraints() ? node->constraintExtentX() : childResult.preferredX;
    float extY = node->hasConstraints() ? node->constraintExtentY() : childResult.preferredY;
    extX += childResult.bounds().width;
    extY += childResult.bounds().height;
    maxX = std::max(maxX, extX);
    maxY = std::max(maxY, extY);
  }
  if (!padding.isZero()) {
    maxX += padding.left + padding.right;
    maxY += padding.top + padding.bottom;
  }
  float prevW = result.layoutWidth;
  float prevH = result.layoutHeight;
  // Content-measured refinement: `maxX` / `maxY` are measurement results derived from children's
  // actual layout bounds, not sizes allocated by the layout engine. Keep them un-ceiled so the
  // container mirrors the exact extent of its children — rounding here would drift the container
  // away from authored child sizes. Rounding is applied only at layout-allocation sites
  // (PerformConstraintLayout's targetW/H, Layer flex main/cross computation, TextBox cross-axis
  // re-typesetting).
  if (widthFromContent) {
    result.layoutWidth = maxX;
  }
  if (heightFromContent) {
    result.layoutHeight = maxY;
  }
  if ((widthFromContent && result.layoutWidth != prevW) ||
      (heightFromContent && result.layoutHeight != prevH)) {
    updateLayout(context);
  }
}

Point Group::renderPosition() const {
  return renderPosition(static_cast<const LayoutResult&>(*this));
}

Point Group::renderPosition(const LayoutResult& result) const {
  auto bounds = result.bounds();
  return {bounds.x, bounds.y};
}

void Group::updateLayout(LayoutContext* context) {
  auto& result = ResultOf(context, *this);
  auto nodes = CollectLayoutNodes(elements, false);
  PerformConstraintLayout(nodes, result.layoutWidth, result.layoutHeight, padding, context);
}

}  // namespace pagx
