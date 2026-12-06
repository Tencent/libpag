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
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "platform/cocoa/pagx/MetalLayerDrawable.h"

#if defined(PAG_BUILD_PAGX) && defined(TGFX_USE_METAL)

#include <cmath>
#include "tgfx/core/Surface.h"
#include "tgfx/gpu/Context.h"
#include "tgfx/gpu/metal/MetalDevice.h"
#include "tgfx/gpu/metal/MetalWindow.h"

namespace pagx {

std::shared_ptr<MetalLayerDrawable> MetalLayerDrawable::MakeFrom(
    CAMetalLayer* layer, std::shared_ptr<tgfx::MetalDevice> device) {
  if (layer == nil || device == nullptr) {
    return nullptr;
  }
  return std::shared_ptr<MetalLayerDrawable>(new MetalLayerDrawable(layer, std::move(device)));
}

MetalLayerDrawable::MetalLayerDrawable(CAMetalLayer* layer,
                                       std::shared_ptr<tgfx::MetalDevice> device)
    : metalLayer(layer), sharedDevice(std::move(device)) {
  updateSize();
}

MetalLayerDrawable::~MetalLayerDrawable() {
  // The MetalWindow is referenced by the tgfx::Surface created from it; drop the surface before
  // releasing the window.
  surface = nullptr;
  window = nullptr;
}

int MetalLayerDrawable::width() const {
  return _width;
}

int MetalLayerDrawable::height() const {
  return _height;
}

std::shared_ptr<tgfx::Device> MetalLayerDrawable::getDevice() {
  return sharedDevice;
}

std::shared_ptr<tgfx::Surface> MetalLayerDrawable::getSurface(tgfx::Context* context) {
  if (surface != nullptr) {
    return surface;
  }
  if (window == nullptr || context == nullptr) {
    return nullptr;
  }
  surface = tgfx::Surface::MakeFrom(context, window);
  return surface;
}

void MetalLayerDrawable::freeSurface() {
  surface = nullptr;
}

void MetalLayerDrawable::present(tgfx::Context* context) {
  if (context != nullptr) {
    context->flushAndSubmit();
  }
}

void MetalLayerDrawable::updateSize() {
  auto drawableSize = metalLayer.drawableSize;
  if (drawableSize.width <= 0 || drawableSize.height <= 0) {
    // drawableSize can be zero before the layer has been laid out (first frame). Fall back to
    // bounds * contentsScale so callers still see a sensible size.
    auto bounds = metalLayer.bounds;
    auto scale = metalLayer.contentsScale;
    drawableSize.width = bounds.size.width * scale;
    drawableSize.height = bounds.size.height * scale;
  }
  _width = static_cast<int>(roundf(drawableSize.width));
  _height = static_cast<int>(roundf(drawableSize.height));
  // The cached surface is sized for the previous layer dimensions; drop it so the next
  // getSurface() call reallocates against the new size.
  freeSurface();
}

tgfx::Context* MetalLayerDrawable::lockContext() {
  if (window == nullptr) {
    window = tgfx::MetalWindow::MakeFrom(metalLayer, sharedDevice);
  }
  return window != nullptr ? window->lockContext() : nullptr;
}

void MetalLayerDrawable::unlock() {
  if (window != nullptr) {
    window->unlock();
  }
}

}  // namespace pagx

#endif  // PAG_BUILD_PAGX && TGFX_USE_METAL
