/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//      https://opensource.org/licenses/BSD-3-Clause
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
 * Rasterizes layers that contain TextureFilter through the native tgfx renderer. The resulting
 * image contains the layer's local content, styles, filters, mask and scrollRect; the HTML writer
 * keeps the outer position, transform, alpha and blend mode.
 */
class HTMLTextureFilterRenderer {
 public:
  static void RenderAll(PAGXDocument& document, HTMLWriterContext* context, float rasterScale,
                        std::unordered_map<const Layer*, BakedTextureLayer>* out);
};

}  // namespace pagx
