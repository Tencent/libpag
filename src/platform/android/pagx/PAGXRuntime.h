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

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace tgfx {
class EGLDevice;
}  // namespace tgfx

namespace pagx {

class WindowDrawable;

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
   * Makes acquireDevice() fail from now on, so that a test can check how a view reports a GPU that
   * is not available. Only for verification.
   */
  void setTestForceDeviceFailure(bool value);

  /**
   * Returns the shared device without taking another window reference, creating it on first use.
   * Returns nullptr if no EGL context can be created on the calling thread.
   */
  std::shared_ptr<tgfx::EGLDevice> currentDevice();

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

  /**
   * Marks the shared device as lost and invalidates every attached window. The next draw of each
   * window creates a new device and window surface. Does nothing when the device is already gone.
   */
  void handleContextLost();

  /**
   * Probes the shared device and reports a context loss when the device can no longer be locked.
   * Returns true when a new device is needed.
   */
  bool recoverLostDevice();

  /**
   * The number of shared devices created since the process started.
   */
  int createdDeviceCount() const;

  /**
   * The number of windows currently holding a reference to the shared device.
   */
  int attachedWindowCount() const;

  /**
   * Incremented whenever the shared device is replaced after a context loss.
   */
  uint32_t generation() const {
    return deviceGeneration.load();
  }

  void registerWindow(WindowDrawable* window);
  void unregisterWindow(WindowDrawable* window);

 private:
  PAGXRuntime() = default;

  mutable std::mutex lock = {};
  std::shared_ptr<tgfx::EGLDevice> device = nullptr;
  std::vector<WindowDrawable*> windows = {};
  int windowCount = 0;
  int createdDevices = 0;
  std::atomic<uint32_t> deviceGeneration{0};
  std::atomic<bool> testForceDeviceFailure{false};
};

}  // namespace pagx

#endif  // PAG_BUILD_PAGX
