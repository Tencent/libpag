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

#include "pagx/nodes/Text.h"
#include "pagx/LayoutContext.h"
#include "pagx/TextLayout.h"
#include "pagx/TextLayoutParams.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/nodes/LayoutResult.h"
#include "pagx/utils/TextUtils.h"

namespace pagx {

Text::~Text() {
  delete glyphData;
}

Text::Text() : glyphData(new GlyphData()) {
}

void Text::onMeasure(LayoutContext* context) {
  auto& result = ResultOf(context, *this);
  auto out = context != nullptr ? context->textOutput(*this)
                                : TextOutput{textBounds, textScale, glyphData->layoutRuns, nullptr};
  out.scale = 1.0f;
  auto params = MakeStandaloneParams(this, context);
  auto elements =
      context != nullptr ? context->makeTextElements({this}) : TextLayout::MakeElements({this});
  auto layoutOutput = TextLayout::Layout(elements, params, context);
  out.layoutRuns = layoutOutput.extractLayoutRuns(this);
  // The cached TextBlob was shaped from the previous layoutRuns; clear it so a re-layout (e.g. a
  // font or text change applied through applyLayout) re-shapes from the new runs instead of the
  // render-time cache returning the stale blob.
  if (context == nullptr) {
    glyphData->textBlob = nullptr;
  }
  out.bounds = layoutOutput.bounds;
  // position is the text origin (x, baseline); textBounds is relative to position.
  result.preferredX = position.x + out.bounds.x;
  result.preferredY = position.y + out.bounds.y;
  // Preferred size: authored width/height overrides the intrinsic text bounds when present.
  result.preferredWidth = std::isnan(width) ? out.bounds.width : width;
  result.preferredHeight = std::isnan(height) ? out.bounds.height : height;
}

void Text::setLayoutSize(LayoutContext* context, float targetWidth, float targetHeight) {
  auto& result = ResultOf(context, *this);
  auto out = context != nullptr ? context->textOutput(*this)
                                : TextOutput{textBounds, textScale, glyphData->layoutRuns, nullptr};
  // Compute scale based on intrinsic text bounds (pre-scaling) and the requested target. NaN on
  // an axis means the parent did not constrain that axis, so ComputeUniformScale skips it. When
  // both axes are NaN, fall back to the preferred size so an authored width/height still drives
  // scaling without parent constraints.
  float tW = targetWidth;
  float tH = targetHeight;
  if (std::isnan(tW) && std::isnan(tH)) {
    tW = result.preferredWidth;
    tH = result.preferredHeight;
  }
  float scale = LayoutNode::ComputeUniformScale(out.bounds.width, out.bounds.height, tW, tH);
  float origW = out.bounds.width;
  float origH = out.bounds.height;
  if (scale != 1.0f) {
    out.scale = scale;
    auto params = MakeStandaloneParams(this, context);
    params.textScale = scale;
    auto elements =
        context != nullptr ? context->makeTextElements({this}) : TextLayout::MakeElements({this});
    auto layoutOutput = TextLayout::Layout(elements, params, context);
    out.layoutRuns = layoutOutput.extractLayoutRuns(this);
    // Re-shaped runs invalidate the cached TextBlob; clear it so the render-time cache rebuilds.
    if (context == nullptr) {
      glyphData->textBlob = nullptr;
    }
    out.bounds = layoutOutput.bounds;
  }
  // Use mathematically scaled dimensions instead of textBounds from re-typesetting, because font
  // hinting may cause slight differences. renderPosition() compensates via centering.
  result.layoutWidth = origW * scale;
  result.layoutHeight = origH * scale;
}

Point Text::renderPosition() const {
  return renderPosition(static_cast<const LayoutResult&>(*this));
}

Point Text::renderPosition(const LayoutResult& result) const {
  return renderPosition(nullptr, result);
}

Point Text::renderPosition(const LayoutContext* context, const LayoutResult& result) const {
  auto bounds = result.bounds();
  const auto& textBounds = context != nullptr ? context->readTextBounds(*this) : this->textBounds;
  float offsetX = (bounds.width - textBounds.width) * 0.5f;
  float offsetY = (bounds.height - textBounds.height) * 0.5f;
  return {bounds.x + offsetX - textBounds.x, bounds.y + offsetY - textBounds.y};
}

float Text::renderFontSize() const {
  return fontSize * textScale;
}

float Text::renderFontSize(const LayoutContext* context) const {
  return fontSize * (context != nullptr ? context->readTextScale(*this) : textScale);
}

}  // namespace pagx
