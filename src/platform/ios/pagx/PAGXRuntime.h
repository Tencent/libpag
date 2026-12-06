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
//  either express or implied. see the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#ifdef PAG_BUILD_PAGX

#import <dispatch/dispatch.h>
#include <memory>
#include <mutex>

namespace tgfx {
#ifdef TGFX_USE_METAL
class MetalDevice;
#endif
}  // namespace tgfx

namespace pagx {

/**
 * PAGXRuntime owns the serial render queue and the Metal device shared by every PAGX window of
 * the process. Scenes are advanced and drawn on the render queue; the device is acquired when a
 * window is attached and destroyed only after the last window has been gone for a while.
 */
class PAGXRuntime {
 public:
  static PAGXRuntime& Get();

  /**
   * Returns the serial queue every PAGX scene is driven on.
   */
  dispatch_queue_t renderQueue() const;

  /**
   * Returns true when the calling thread is running on the render queue. Callers use this to run
   * work inline instead of dispatching to the queue they are already on.
   */
  bool isRenderQueue() const;

#ifdef TGFX_USE_METAL
  /**
   * Returns the shared Metal device, creating it on first use. Each successful call must be
   * paired with releaseDevice(). Returns nullptr if Metal is unavailable.
   */
  std::shared_ptr<tgfx::MetalDevice> acquireDevice();

  /**
   * Releases one window's reference to the shared device. The device stays alive until
   * releaseIdleDevice() observes that no window is attached.
   */
  void releaseDevice();
#endif

  /**
   * Destroys the shared device if no window is attached. Called after the last window has been
   * detached for a while.
   */
  void releaseIdleDevice();

  /**
   * Drops cached GPU resources. The device is destroyed immediately when no window is attached.
   * Must be called on the render queue.
   */
  void trimMemory();

 private:
  PAGXRuntime();

  dispatch_queue_t queue = nullptr;
  std::mutex lock = {};
#ifdef TGFX_USE_METAL
  std::shared_ptr<tgfx::MetalDevice> device = nullptr;
#endif
  int windowCount = 0;
};

}  // namespace pagx

#endif  // PAG_BUILD_PAGX
