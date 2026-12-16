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
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <string>
#include <unordered_map>
#include "pagx/types/Rect.h"

namespace pagx {

class Layer;
class PAGXDocument;
class HTMLWriterContext;

struct BakedTextureLayer {
  std::string imageSrc;
  Rect bounds = {};
};

/**
 * Rasterizes self-contained layers carrying an effective TextureFilter through the native tgfx
 * renderer. Identity filters and layers whose subtree samples the backdrop stay on the HTML
 * approximation path. Alpha and luminance mask roots are also rendered when they own an effective
 * TextureFilter. The resulting image contains the layer's local content, styles, filters, mask and
 * scrollRect; the HTML writer keeps the outer position, transform, alpha and blend mode.
 */
class HTMLTextureFilterRenderer {
 public:
  // Records layers whose effective TextureFilter falls back to the HTML approximation because
  // live content animation can outgrow static runtime bounds.
  static void CollectAnimatedTextureLayers(const PAGXDocument& document,
                                           HTMLWriterContext* context);
  static void RenderAll(PAGXDocument& document, HTMLWriterContext* context, float rasterScale,
                        std::unordered_map<const Layer*, BakedTextureLayer>* out);
};

}  // namespace pagx
