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
//  either express or implied. See the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#if defined(PAG_BUILD_PAGX) && defined(TGFX_USE_METAL)

#import <QuartzCore/QuartzCore.h>
#include <memory>
#include "pagx/runtime/Drawable.h"

namespace tgfx {
class MetalDevice;
class MetalWindow;
}  // namespace tgfx

namespace pagx {

/**
 * MetalLayerDrawable renders a PAGScene into a CAMetalLayer through a MetalWindow created from a
 * shared MetalDevice. The layer is not retained; the caller keeps it alive for the lifetime of
 * the drawable. Drawing must go through lockContext()/unlock() so that the window's drawable is
 * the one the shared device renders into.
 */
class MetalLayerDrawable : public Drawable {
 public:
  /**
   * Creates a MetalLayerDrawable for the given layer and shared device. Returns nullptr if either
   * argument is null.
   */
  static std::shared_ptr<MetalLayerDrawable> MakeFrom(CAMetalLayer* layer,
                                                      std::shared_ptr<tgfx::MetalDevice> device);

  ~MetalLayerDrawable() override;

  int width() const override;
  int height() const override;

  std::shared_ptr<tgfx::Device> getDevice() override;
  std::shared_ptr<tgfx::Surface> getSurface(tgfx::Context* context) override;
  void freeSurface() override;
  void present(tgfx::Context* context) override;
  void updateSize() override;

  tgfx::Context* lockContext() override;
  void unlock() override;

 private:
  MetalLayerDrawable(CAMetalLayer* layer, std::shared_ptr<tgfx::MetalDevice> device);

  CAMetalLayer* metalLayer = nil;
  std::shared_ptr<tgfx::MetalDevice> sharedDevice = nullptr;
  std::shared_ptr<tgfx::MetalWindow> window = nullptr;
  int _width = 0;
  int _height = 0;
};

}  // namespace pagx

#endif  // PAG_BUILD_PAGX && TGFX_USE_METAL
