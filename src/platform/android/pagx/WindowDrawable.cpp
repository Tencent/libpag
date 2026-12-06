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

#include "WindowDrawable.h"

#ifdef PAG_BUILD_PAGX

#include "PAGXRuntime.h"
#include "tgfx/core/Surface.h"
#include "tgfx/gpu/Context.h"
#include "tgfx/gpu/opengl/egl/EGLDevice.h"
#include "tgfx/gpu/opengl/egl/EGLWindow.h"

namespace pagx {

std::shared_ptr<WindowDrawable> WindowDrawable::MakeFrom(ANativeWindow* window,
                                                         std::shared_ptr<tgfx::EGLDevice> device) {
  if (window == nullptr || device == nullptr) {
    return nullptr;
  }
  ANativeWindow_acquire(window);
  return std::shared_ptr<WindowDrawable>(new WindowDrawable(window, std::move(device)));
}

WindowDrawable::WindowDrawable(ANativeWindow* window, std::shared_ptr<tgfx::EGLDevice> device)
    : nativeWindow(window), sharedDevice(std::move(device)) {
  cachedWidth = ANativeWindow_getWidth(nativeWindow);
  cachedHeight = ANativeWindow_getHeight(nativeWindow);
  deviceGeneration = PAGXRuntime::Get().generation();
  PAGXRuntime::Get().registerWindow(this);
}

WindowDrawable::~WindowDrawable() {
  PAGXRuntime::Get().unregisterWindow(this);
  // The EGLWindow owns the window surface, while the base class may still hold a tgfx::Surface
  // created from it. Drop the surface first so the window can destroy its EGLSurface safely.
  surface = nullptr;
  window = nullptr;
  if (nativeWindow != nullptr) {
    ANativeWindow_release(nativeWindow);
    nativeWindow = nullptr;
  }
}

int WindowDrawable::width() const {
  return nativeWindow != nullptr ? ANativeWindow_getWidth(nativeWindow) : 0;
}

int WindowDrawable::height() const {
  return nativeWindow != nullptr ? ANativeWindow_getHeight(nativeWindow) : 0;
}

std::shared_ptr<tgfx::Device> WindowDrawable::getDevice() {
  return sharedDevice;
}

std::shared_ptr<tgfx::Surface> WindowDrawable::getSurface(tgfx::Context* context) {
  if (surface != nullptr) {
    return surface;
  }
  if (window == nullptr || context == nullptr) {
    return nullptr;
  }
  surface = tgfx::Surface::MakeFrom(context, window);
  return surface;
}

void WindowDrawable::freeSurface() {
  surface = nullptr;
}

void WindowDrawable::present(tgfx::Context* context) {
  if (context != nullptr) {
    context->flushAndSubmit();
  }
}

void WindowDrawable::updateSize() {
  resize(ANativeWindow_getWidth(nativeWindow), ANativeWindow_getHeight(nativeWindow));
}

void WindowDrawable::resize(int width, int height) {
  if (width <= 0 || height <= 0) {
    return;
  }
  // The cached surface is sized for the previous window dimensions; drop it so the next
  // getSurface() call reallocates against the new size.
  freeSurface();
  if (width == cachedWidth && height == cachedHeight) {
    return;
  }
  // The window surface was created from the native window at the previous size. It cannot be
  // resized in place, so update the buffer geometry and drop the window; the next lockContext()
  // creates a new surface for the new dimensions.
  ANativeWindow_setBuffersGeometry(nativeWindow, width, height, 0);
  window = nullptr;
  cachedWidth = width;
  cachedHeight = height;
}

void WindowDrawable::invalidate() {
  surface = nullptr;
  window = nullptr;
  needsRedraw = true;
}

bool WindowDrawable::consumeRedraw() {
  auto result = needsRedraw;
  needsRedraw = false;
  return result;
}

tgfx::Context* WindowDrawable::lockContext() {
  auto& runtime = PAGXRuntime::Get();
  if (deviceGeneration != runtime.generation()) {
    // The shared device was replaced after a context loss. The surface and the window belong to
    // the old device, so both have to be recreated from the new one.
    freeSurface();
    window = nullptr;
    sharedDevice = runtime.currentDevice();
    deviceGeneration = runtime.generation();
  }
  if (window == nullptr && sharedDevice != nullptr) {
    window = tgfx::EGLWindow::MakeFrom(nativeWindow, sharedDevice);
  }
  return window != nullptr ? window->lockContext() : nullptr;
}

void WindowDrawable::unlock() {
  if (window != nullptr) {
    window->unlock();
  }
}

}  // namespace pagx

#endif  // PAG_BUILD_PAGX
