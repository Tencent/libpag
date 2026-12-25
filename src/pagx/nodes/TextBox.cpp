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

#include "pagx/nodes/TextBox.h"
#include <cmath>
#include "pagx/LayoutContext.h"
#include "pagx/TextLayout.h"
#include "pagx/TextLayoutParams.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/nodes/LayoutResult.h"
#include "pagx/utils/TextUtils.h"

namespace pagx {

static std::vector<TextElement> TextBoxElements(LayoutContext* context,
                                                const std::vector<Text*>& childText) {
  return context != nullptr ? context->makeTextElements(childText)
                            : TextLayout::MakeElements(childText);
}

void TextBox::onMeasure(LayoutContext* context) {
  auto& result = ResultOf(context, *this);
  // TextBox keeps width/height as the authored text-box dimensions for shaping. this->width /
  // this->height constrain the shaping box and also become the preferred size when set; otherwise
  // the shaped text bounds drive the preferred size. percentWidth/percentHeight are not consulted
  // here; they are resolved by the parent via PerformConstraintLayout.
  bool hasPadding = !padding.isZero();
  float boxW = width;
  float boxH = height;
  if (hasPadding) {
    if (!std::isnan(boxW)) {
      boxW = std::max(0.0f, boxW - padding.left - padding.right);
    }
    if (!std::isnan(boxH)) {
      boxH = std::max(0.0f, boxH - padding.top - padding.bottom);
    }
  }
  auto params = MakeTextBoxParams(this, boxW, boxH, context);
  std::vector<Text*> childText = {};
  TextLayout::CollectTextElements(elements, childText);
  auto layoutOutput = TextLayout::Layout(TextBoxElements(context, childText), params, context);
  result.preferredWidth = std::isnan(width) ? layoutOutput.bounds.width : width;
  result.preferredHeight = std::isnan(height) ? layoutOutput.bounds.height : height;
  if (hasPadding) {
    if (std::isnan(width)) {
      result.preferredWidth += padding.left + padding.right;
    }
    if (std::isnan(height)) {
      result.preferredHeight += padding.top + padding.bottom;
    }
  }
}

void TextBox::setLayoutSize(LayoutContext* context, float targetWidth, float targetHeight) {
  auto& result = ResultOf(context, *this);
  // Mirror Group::setLayoutSize: keep content-measured axes NaN during pass 1 so percent
  // descendants fall back to their preferred size instead of locking onto a provisional value.
  bool widthFromContent = std::isnan(targetWidth) && std::isnan(this->width);
  bool heightFromContent = std::isnan(targetHeight) && std::isnan(this->height);
  result.layoutWidth =
      widthFromContent ? NAN : (!std::isnan(targetWidth) ? targetWidth : result.preferredWidth);
  result.layoutHeight =
      heightFromContent ? NAN : (!std::isnan(targetHeight) ? targetHeight : result.preferredHeight);
  updateLayout(context);
  // Settle deferred axes to the preferred size and re-run updateLayout so descendants pick up
  // the numeric container size before the cross-axis re-typesetting below.
  if (widthFromContent || heightFromContent) {
    if (widthFromContent) {
      result.layoutWidth = result.preferredWidth;
    }
    if (heightFromContent) {
      result.layoutHeight = result.preferredHeight;
    }
    updateLayout(context);
  }
  // For TextBox, only a change in the wrap axis (width for horizontal, height for vertical)
  // can affect the cross axis measurement. Re-typeset to compute the correct cross-axis size,
  // then re-run updateLayout so non-Text descendants pick up the refined container size.
  bool horizontal = (writingMode == WritingMode::Horizontal);
  bool wrapAxisChanged =
      horizontal ? (!std::isnan(targetWidth) && targetWidth != result.preferredWidth)
                 : (!std::isnan(targetHeight) && targetHeight != result.preferredHeight);
  bool crossAxisFromContent = horizontal ? heightFromContent : widthFromContent;
  if (crossAxisFromContent && wrapAxisChanged) {
    bool hasPadding = !padding.isZero();
    float boxW = hasPadding ? std::max(0.0f, result.layoutWidth - padding.left - padding.right)
                            : result.layoutWidth;
    float boxH = hasPadding ? std::max(0.0f, result.layoutHeight - padding.top - padding.bottom)
                            : result.layoutHeight;
    auto params = MakeTextBoxParams(this, boxW, boxH, context);
    std::vector<Text*> childText = {};
    TextLayout::CollectTextElements(elements, childText);
    auto layoutOutput = TextLayout::Layout(TextBoxElements(context, childText), params, context);
    // Measurement result: keep un-rounded so the TextBox mirrors the exact typeset extent.
    // Rounding is reserved for layout-allocation sites (see LayoutNode::setLayoutSize contract).
    float crossSize = horizontal ? layoutOutput.bounds.height : layoutOutput.bounds.width;
    if (hasPadding) {
      crossSize += horizontal ? (padding.top + padding.bottom) : (padding.left + padding.right);
    }
    float prevCross = horizontal ? result.layoutHeight : result.layoutWidth;
    if (horizontal) {
      result.layoutHeight = crossSize;
    } else {
      result.layoutWidth = crossSize;
    }
    if (crossSize != prevCross) {
      updateLayout(context);
    }
  }
}

void TextBox::updateLayout(LayoutContext* context) {
  auto& result = ResultOf(context, *this);
  bool hasPadding = !padding.isZero();
  // Non-Text elements: constraint layout with padding.
  auto nodes = CollectLayoutNodes(elements, true);
  PerformConstraintLayout(nodes, result.layoutWidth, result.layoutHeight, padding, context);
  // Text elements: typeset with inset bounds, then offset positions by padding.
  auto params = MakeTextBoxParams(this, result.layoutWidth, result.layoutHeight, context);
  std::vector<Text*> childText = {};
  std::vector<tgfx::Matrix> matrices = {};
  TextLayout::CollectTextElements(elements, childText, matrices, context);
  auto layoutOutput = TextLayout::Layout(TextBoxElements(context, childText), params, context);
  for (size_t i = 0; i < childText.size(); i++) {
    auto* text = childText[i];
    TextOutput out = context != nullptr ? context->textOutput(*text)
                                        : TextOutput{text->textBounds, text->textScale,
                                                     text->glyphData->layoutRuns, nullptr};
    out.bounds = layoutOutput.getTextBounds(text);
    out.layoutRuns = layoutOutput.extractLayoutRuns(text);
    if (hasPadding) {
      out.bounds.x += padding.left;
      out.bounds.y += padding.top;
      ApplyPaddingToRuns(out.layoutRuns, padding.left, padding.top);
    }
    if (out.runtimeResult != nullptr && i < matrices.size()) {
      matrices[i].invert(&out.runtimeResult->inverseMatrix);
    }
    auto& textResult = ResultOf(context, *text);
    textResult.preferredX = out.bounds.x;
    textResult.preferredY = out.bounds.y;
    textResult.preferredWidth = out.bounds.width;
    textResult.preferredHeight = out.bounds.height;
    // Reset layoutWidth/Height so layoutBounds() falls back to preferred values. This is necessary
    // because Group::updateLayout may have called setLayoutSize(NAN,NAN) on this Text before
    // TextBox re-typesets it, leaving stale layoutWidth/Height from the old preferred size.
    textResult.layoutWidth = NAN;
    textResult.layoutHeight = NAN;
  }
}

}  // namespace pagx
