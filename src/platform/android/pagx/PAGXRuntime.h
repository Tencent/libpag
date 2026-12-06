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

#pragma once

#ifdef PAG_BUILD_PAGX

#include <memory>
#include <mutex>

namespace tgfx {
class EGLDevice;
}  // namespace tgfx

namespace pagx {

/**
 * PAGXRuntime owns the EGL device shared by every PAGX window of the process. The render thread
 * acquires the device when a window is attached and releases it when the window is detached; the
 * device itself is destroyed only after the last window has been gone for a while, so reopening a
 * page does not recreate the shader and glyph caches.
 *
 * The device is created and released on the render thread. All methods must be called from that
 * thread except the JNI entry points, which post their work to it.
 */
class PAGXRuntime {
 public:
  static PAGXRuntime& Get();

  /**
   * Returns the shared device, creating it on first use. Each successful call must be paired with
   * releaseDevice(). Returns nullptr if no EGL context can be created on the calling thread.
   */
  std::shared_ptr<tgfx::EGLDevice> acquireDevice();

  /**
   * Releases one window's reference to the shared device. The device stays alive until
   * releaseIdleDevice() observes that no window is attached.
   */
  void releaseDevice();

  /**
   * Destroys the shared device if no window is attached. Called after the last window has been
   * detached for a while.
   */
  void releaseIdleDevice();

  /**
   * Drops cached GPU resources. The device is destroyed immediately when no window is attached.
   */
  void trimMemory();

 private:
  PAGXRuntime() = default;

  std::mutex lock = {};
  std::shared_ptr<tgfx::EGLDevice> device = nullptr;
  int windowCount = 0;
};

}  // namespace pagx

#endif  // PAG_BUILD_PAGX
