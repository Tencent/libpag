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

#include "PAGXRuntime.h"

#ifdef PAG_BUILD_PAGX

#include <algorithm>
#include "WindowDrawable.h"
#include "tgfx/gpu/Context.h"
#include "tgfx/gpu/opengl/egl/EGLDevice.h"

namespace pagx {

PAGXRuntime& PAGXRuntime::Get() {
  static PAGXRuntime runtime;
  return runtime;
}

std::shared_ptr<tgfx::EGLDevice> PAGXRuntime::currentDevice() {
  std::lock_guard<std::mutex> guard(lock);
  if (device == nullptr) {
    device = tgfx::EGLDevice::MakeShared();
    if (device != nullptr) {
      createdDevices++;
    }
  }
  return device;
}

void PAGXRuntime::setTestForceDeviceFailure(bool value) {
  testForceDeviceFailure.store(value);
}

std::shared_ptr<tgfx::EGLDevice> PAGXRuntime::acquireDevice() {
  if (testForceDeviceFailure.load()) {
    return nullptr;
  }
  std::shared_ptr<tgfx::EGLDevice> current = nullptr;
  {
    std::lock_guard<std::mutex> guard(lock);
    if (device == nullptr) {
      device = tgfx::EGLDevice::MakeShared();
      if (device != nullptr) {
        createdDevices++;
      }
    }
    if (device == nullptr) {
      return nullptr;
    }
    windowCount++;
    current = device;
  }
  return current;
}

void PAGXRuntime::releaseDevice() {
  std::lock_guard<std::mutex> guard(lock);
  if (windowCount > 0) {
    windowCount--;
  }
}

void PAGXRuntime::releaseIdleDevice() {
  std::lock_guard<std::mutex> guard(lock);
  if (windowCount == 0) {
    device = nullptr;
  }
}

void PAGXRuntime::trimMemory() {
  std::shared_ptr<tgfx::EGLDevice> current = nullptr;
  {
    std::lock_guard<std::mutex> guard(lock);
    if (windowCount == 0) {
      device = nullptr;
      return;
    }
    current = device;
  }
  if (current == nullptr) {
    return;
  }
  auto context = current->lockContext();
  if (context != nullptr) {
    context->purgeResourcesUntilMemoryTo(0);
    current->unlock();
  }
}

void PAGXRuntime::handleContextLost() {
  std::vector<WindowDrawable*> attachedWindows = {};
  {
    std::lock_guard<std::mutex> guard(lock);
    if (device == nullptr) {
      return;
    }
    device = nullptr;
    deviceGeneration++;
    attachedWindows = windows;
  }
  // The windows are only touched on the render thread, which is also the only caller of this
  // method.
  for (auto window : attachedWindows) {
    window->invalidate();
  }
}

bool PAGXRuntime::recoverLostDevice() {
  std::shared_ptr<tgfx::EGLDevice> current = nullptr;
  {
    std::lock_guard<std::mutex> guard(lock);
    current = device;
  }
  if (current == nullptr) {
    return false;
  }
  auto context = current->lockContext();
  if (context != nullptr) {
    current->unlock();
    return false;
  }
  handleContextLost();
  return true;
}

int PAGXRuntime::createdDeviceCount() const {
  std::lock_guard<std::mutex> guard(lock);
  return createdDevices;
}

int PAGXRuntime::attachedWindowCount() const {
  std::lock_guard<std::mutex> guard(lock);
  return windowCount;
}

void PAGXRuntime::registerWindow(WindowDrawable* window) {
  if (window == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> guard(lock);
  if (std::find(windows.begin(), windows.end(), window) == windows.end()) {
    windows.push_back(window);
  }
}

void PAGXRuntime::unregisterWindow(WindowDrawable* window) {
  std::lock_guard<std::mutex> guard(lock);
  auto result = std::find(windows.begin(), windows.end(), window);
  if (result != windows.end()) {
    windows.erase(result);
  }
}

}  // namespace pagx

#endif  // PAG_BUILD_PAGX
