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

#include "pagx/runtime/OffscreenDrawable.h"
#include "rendering/gpu/Devices.h"

namespace pagx {

std::shared_ptr<OffscreenDrawable> OffscreenDrawable::Make(int width, int height) {
  return Make(pag::Devices::MakeDefault(), width, height);
}

std::shared_ptr<OffscreenDrawable> OffscreenDrawable::Make(std::shared_ptr<tgfx::Device> device,
                                                           int width, int height) {
  if (width <= 0 || height <= 0 || device == nullptr) {
    return nullptr;
  }
  return std::shared_ptr<OffscreenDrawable>(
      new OffscreenDrawable(width, height, std::move(device)));
}

OffscreenDrawable::OffscreenDrawable(int width, int height, std::shared_ptr<tgfx::Device> device)
    : Drawable(std::move(device), nullptr), _width(width), _height(height) {
}

std::shared_ptr<tgfx::Surface> OffscreenDrawable::getSurface(tgfx::Context* context) {
  // A cached surface belongs to the context that created it. Drawing into it after that context
  // is gone records operations on a render target without a context, so it is rebuilt instead.
  if (surface != nullptr && surface->getContext() != context) {
    surface = nullptr;
  }
  if (surface == nullptr) {
    if (context == nullptr) {
      return nullptr;
    }
    surface = tgfx::Surface::Make(context, _width, _height);
  }
  return surface;
}

}  // namespace pagx
