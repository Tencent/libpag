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

#pragma once

#include <memory>
#include "tgfx/core/Image.h"
#include "tgfx/core/Matrix.h"
#include "tgfx/core/Rect.h"
#include "tgfx/layers/filters/LayerFilter.h"

namespace pagx {

// Layer filter for the PAGX Layer motionBlur flag (spec 6.2). Wraps the legacy motion blur
// shader (src/rendering/filters/MotionBlurFilter.cpp) so both pipelines sample the same 37-tap
// streak. The legacy filter queries LayerCache for the layer transform at frame N-1 and N; the
// PAGX runtime feeds the two layer-local matrices in instead, so the effect stays a pure function
// of the evaluated frame with no cross-frame state.
class MotionBlurLayerFilter : public tgfx::LayerFilter {
 public:
  static std::shared_ptr<MotionBlurLayerFilter> Make();

  void setMatrices(const tgfx::Matrix& previous, const tgfx::Matrix& current);

  bool shouldSkip() const {
    return _previousMatrix == _currentMatrix;
  }

 protected:
  std::shared_ptr<tgfx::Image> onFilterImage(std::shared_ptr<tgfx::Image> input, float scale,
                                             const tgfx::Rect& contentBounds, tgfx::Point* offset,
                                             const tgfx::Point& inputOrigin) override;

  tgfx::Rect filterBounds(const tgfx::Rect& srcRect, float contentScale,
                          tgfx::MapDirection direction) override;

 private:
  tgfx::Matrix _previousMatrix = tgfx::Matrix::I();
  tgfx::Matrix _currentMatrix = tgfx::Matrix::I();
};

}  // namespace pagx
