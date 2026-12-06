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

#ifdef PAG_BUILD_PAGX

#include <android/native_window.h>
#include <cstdint>
#include <memory>
#include "pagx/runtime/Drawable.h"

namespace tgfx {
class EGLDevice;
class EGLWindow;
}  // namespace tgfx

namespace pagx {

/**
 * WindowDrawable renders a PAGScene into an ANativeWindow through an EGLWindow created from a
 * shared EGLDevice. The window owns only its EGLSurface; the device and its context are shared by
 * every window of the process. Drawing must go through lockContext()/unlock() so that the
 * window's surface is the one the shared context draws into.
 */
class WindowDrawable : public Drawable {
 public:
  /**
   * Creates a WindowDrawable for the given native window. The window is acquired and released
   * when the drawable is destroyed. Returns nullptr if either argument is null.
   */
  static std::shared_ptr<WindowDrawable> MakeFrom(ANativeWindow* window,
                                                  std::shared_ptr<tgfx::EGLDevice> device);

  ~WindowDrawable() override;

  int width() const override;
  int height() const override;

  std::shared_ptr<tgfx::Device> getDevice() override;
  std::shared_ptr<tgfx::Surface> getSurface(tgfx::Context* context) override;
  void freeSurface() override;
  void present(tgfx::Context* context) override;
  void updateSize() override;

  /**
   * Resizes the window to the given dimensions. The next frame recreates the window surface at
   * the new size. The dimensions come from the platform surface, which may update its buffer
   * geometry asynchronously and therefore cannot always be queried from the native window.
   */
  void resize(int width, int height);

  /**
   * Drops the cached window surface after the shared device has been replaced. The next
   * lockContext() creates a surface from the new device.
   */
  void invalidate();

  /**
   * Returns true when the window was invalidated and has not redrawn since.
   */
  bool consumeRedraw();

  tgfx::Context* lockContext() override;
  void unlock() override;

 private:
  WindowDrawable(ANativeWindow* window, std::shared_ptr<tgfx::EGLDevice> device);

  ANativeWindow* nativeWindow = nullptr;
  std::shared_ptr<tgfx::EGLDevice> sharedDevice = nullptr;
  std::shared_ptr<tgfx::EGLWindow> window = nullptr;
  uint32_t deviceGeneration = 0;
  bool needsRedraw = false;
  int cachedWidth = 0;
  int cachedHeight = 0;
};

}  // namespace pagx

#endif  // PAG_BUILD_PAGX
