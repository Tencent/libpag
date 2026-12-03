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
//  either express or implied. see the License for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "MotionBlurLayerFilter.h"
#include "LegacyFilterBounds.h"
#include "rendering/filters/MotionBlurFilter.h"
#include "rendering/filters/utils/FilterHelper.h"
#include "tgfx/core/ImageFilter.h"
#include "tgfx/core/MapDirection.h"
#include "tgfx/core/Point.h"

namespace pagx {

namespace {
// The legacy filter expands its output by 20 percent so the streak has room on both sides.
constexpr float MOTION_BLUR_SCALE_FACTOR = 1.2f;
}  // namespace

std::shared_ptr<MotionBlurLayerFilter> MotionBlurLayerFilter::Make() {
  return std::shared_ptr<MotionBlurLayerFilter>(new MotionBlurLayerFilter());
}

void MotionBlurLayerFilter::setMatrices(const tgfx::Matrix& previous, const tgfx::Matrix& current) {
  if (_previousMatrix == previous && _currentMatrix == current) {
    return;
  }
  _previousMatrix = previous;
  _currentMatrix = current;
  invalidateFilter();
}

std::shared_ptr<tgfx::Image> MotionBlurLayerFilter::onFilterImage(
    std::shared_ptr<tgfx::Image> input, float scale, const tgfx::Rect& contentBounds,
    tgfx::Point* offset, const tgfx::Point& inputOrigin) {
  if (input == nullptr || contentBounds.isEmpty() || scale <= 0.0f || shouldSkip()) {
    return input;
  }
  // Mirrors the legacy MotionBlurFilter::Apply: the layer transform is pre-translated by the
  // content origin, then normalized into the uv space the shader samples.
  // The legacy filter normalizes by the effect-expanded content bounds, which equal the input
  // image's layer-local size. A preceding filter (e.g. MotionTile) can enlarge the input beyond
  // the layer's own content bounds while contentBounds keeps describing the layer; using the
  // input size keeps the uv velocity identical to the legacy shader.
  auto width = static_cast<int>(input->width() / scale);
  auto height = static_cast<int>(input->height() / scale);
  if (width <= 0 || height <= 0) {
    return input;
  }
  auto previous = _previousMatrix;
  auto current = _currentMatrix;
  previous.preTranslate(inputOrigin.x, inputOrigin.y);
  current.preTranslate(inputOrigin.x, inputOrigin.y);
  auto previousTexture = pag::ToTextureMatrix(previous, width, height, tgfx::ImageOrigin::TopLeft);
  auto currentTexture = pag::ToTextureMatrix(current, width, height, tgfx::ImageOrigin::TopLeft);
  auto filter = std::make_shared<pag::MotionBlurFilter>(nullptr, previousTexture, currentTexture);
  return input->makeWithFilter(tgfx::ImageFilter::Runtime(std::move(filter)), offset);
}

tgfx::Rect MotionBlurLayerFilter::filterBounds(const tgfx::Rect& srcRect, float,
                                               tgfx::MapDirection direction) {
  if (direction == tgfx::MapDirection::Reverse) {
    // The shader samples the whole content texture like the legacy renderer, which always fed it
    // the full layer raster; shrinking the input to the visible region would rescale the streak.
    return LegacyWholeSourceBounds(srcRect);
  }
  if (shouldSkip()) {
    return srcRect;
  }
  auto width = srcRect.width() * MOTION_BLUR_SCALE_FACTOR;
  auto height = srcRect.height() * MOTION_BLUR_SCALE_FACTOR;
  auto x = srcRect.x() + (srcRect.width() - width) * 0.5f;
  auto y = srcRect.y() + (srcRect.height() - height) * 0.5f;
  return tgfx::Rect::MakeXYWH(x, y, width, height);
}

}  // namespace pagx
