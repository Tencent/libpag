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
//  license is distributed on an "AS IS" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include "tgfx/core/Rect.h"

namespace pagx {

// Reverse filter-bounds mapping for the layer filters that reuse legacy RuntimeFilter shaders
// working in uv fractions of the whole layer content (the legacy effects whose
// processVisibleAreaOnly() is false: MotionTile, CornerPin, Bulge, Mosaic) and for the gradient
// overlay style, whose gradient spans the whole content raster. The legacy renderer
// always fed those shaders the full content texture, while tgfx shrinks a layer
// filter's input to the reverse-mapped clip, which would rescale the shader geometry to the
// visible part only. Requesting an unbounded source makes the layer intersect it with its own
// content bounds, so the input is always the whole content. An empty rect stays empty because
// tgfx probes the pure filter outset with one.
inline tgfx::Rect LegacyWholeSourceBounds(const tgfx::Rect& srcRect) {
  if (srcRect.isEmpty()) {
    return srcRect;
  }
  constexpr float Unbounded = 1.0e9f;
  return tgfx::Rect::MakeLTRB(-Unbounded, -Unbounded, Unbounded, Unbounded);
}

}  // namespace pagx
