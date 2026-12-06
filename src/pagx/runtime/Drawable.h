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

#pragma once

#include <memory>
#include "tgfx/core/Surface.h"
#include "tgfx/gpu/Device.h"

namespace pagx {

/**
 * Drawable is the platform-extension point that PAGSurface uses to talk to the underlying GPU
 * backend. Subclasses adapt platform-specific render targets (offscreen pixel buffers, web
 * canvases, native windows, hardware buffers, etc.) into the (Device, Surface) pair that the
 * tgfx renderer needs.
 *
 * This header lives inside the pagx implementation tree: public API only sees Drawable through
 * an opaque forward declaration in PAGSurface.h. Subclass authors must include this header to
 * implement the protocol; callers must obtain Drawable instances from each subclass's factory
 * (e.g. GPUDrawable::FromCanvasID on web).
 */
class Drawable {
 public:
  virtual ~Drawable() = default;

  /**
   * Creates a Drawable that renders into the given tgfx::Surface on the given tgfx::Device. The
   * device must be the one the surface was created from. Both are kept alive for the lifetime of
   * the Drawable. Returns nullptr if either is null or the surface belongs to a different device.
   */
  static std::shared_ptr<Drawable> MakeFrom(std::shared_ptr<tgfx::Device> device,
                                            std::shared_ptr<tgfx::Surface> surface);

  virtual int width() const {
    return surface ? surface->width() : 0;
  }
  virtual int height() const {
    return surface ? surface->height() : 0;
  }

  virtual std::shared_ptr<tgfx::Device> getDevice() {
    return device;
  }

  virtual std::shared_ptr<tgfx::Surface> getSurface(tgfx::Context* context) {
    // A surface wrapped by pagx::MakeFrom(device, surface) must only be used with its original
    // context, including when pagx::Record() is called with a caller-supplied context.
    if (surface && context != nullptr && surface->getContext() != context) {
      return nullptr;
    }
    return surface;
  }

  /**
   * Locks the device for drawing into this drawable and returns a context to record with. The
   * default implementation locks the device returned by getDevice(). Subclasses that render into
   * a native window created from a shared device must override this method so that the window's
   * own surface becomes the one the context draws into; locking the device directly would bind
   * the idle surface instead. Returns nullptr when the context cannot be locked, in which case
   * unlock() must not be called.
   */
  virtual tgfx::Context* lockContext();

  /**
   * Unlocks the device after a successful call to lockContext(). Lock and unlock must be paired
   * on the same thread. The default implementation unlocks the device returned by getDevice().
   */
  virtual void unlock();

  virtual void freeSurface() {
    surface = nullptr;
  }
  virtual void present(tgfx::Context* /*context*/) {
  }
  virtual void updateSize() {
  }

 protected:
  Drawable() = default;
  Drawable(std::shared_ptr<tgfx::Device> device, std::shared_ptr<tgfx::Surface> surface)
      : device(std::move(device)), surface(std::move(surface)) {
  }

  std::shared_ptr<tgfx::Device> device = nullptr;
  std::shared_ptr<tgfx::Surface> surface = nullptr;
};

}  // namespace pagx
