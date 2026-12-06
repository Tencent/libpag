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

#include "tgfx/gpu/Context.h"
#include "tgfx/gpu/opengl/egl/EGLDevice.h"

namespace pagx {

PAGXRuntime& PAGXRuntime::Get() {
  static PAGXRuntime runtime;
  return runtime;
}

std::shared_ptr<tgfx::EGLDevice> PAGXRuntime::acquireDevice() {
  std::lock_guard<std::mutex> guard(lock);
  if (device == nullptr) {
    device = tgfx::EGLDevice::MakeShared();
  }
  if (device == nullptr) {
    return nullptr;
  }
  windowCount++;
  return device;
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

}  // namespace pagx

#endif  // PAG_BUILD_PAGX
