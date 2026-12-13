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

#include "platform/ios/pagx/PAGXRuntime.h"

#ifdef PAG_BUILD_PAGX

#import <TargetConditionals.h>
#if TARGET_OS_IOS
#import <UIKit/UIKit.h>
#endif

#ifdef TGFX_USE_METAL
#include "tgfx/gpu/Context.h"
#include "tgfx/gpu/metal/MetalDevice.h"
#endif

namespace pagx {

namespace {

constexpr int64_t IdleDeviceTimeoutSeconds = 30;
const void* RenderQueueKey = &RenderQueueKey;

}  // namespace

PAGXRuntime& PAGXRuntime::Get() {
  static PAGXRuntime runtime;
  return runtime;
}

PAGXRuntime::PAGXRuntime() {
  auto attributes =
      dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0);
  queue = dispatch_queue_create("org.libpag.pagx.render", attributes);
  dispatch_queue_set_specific(queue, RenderQueueKey, const_cast<void*>(RenderQueueKey), nullptr);
#if TARGET_OS_IOS
  // The flag is set from the notification thread so that a draw already queued on the render
  // queue cannot slip a Metal submission in after the app entered the background.
  [[NSNotificationCenter defaultCenter]
      addObserverForName:UIApplicationDidEnterBackgroundNotification
                  object:nil
                   queue:[NSOperationQueue mainQueue]
              usingBlock:^(__unused NSNotification* notification) {
                PAGXRuntime::Get().setBackgrounded(true);
              }];
#endif
}

dispatch_queue_t PAGXRuntime::renderQueue() const {
  return queue;
}

bool PAGXRuntime::isRenderQueue() const {
  return dispatch_get_specific(RenderQueueKey) != nullptr;
}

void PAGXRuntime::setTestForceDeviceFailure(bool value) {
  testForceDeviceFailure.store(value);
}

#ifdef TGFX_USE_METAL

std::shared_ptr<tgfx::MetalDevice> PAGXRuntime::acquireDevice() {
  if (testForceDeviceFailure.load()) {
    return nullptr;
  }
  std::lock_guard<std::mutex> guard(lock);
  if (device == nullptr) {
    device = tgfx::MetalDevice::Make();
    if (device != nullptr) {
      createdDevices++;
    }
  }
  if (device == nullptr) {
    return nullptr;
  }
  windowCount++;
  return device;
}

void PAGXRuntime::releaseDevice() {
  {
    std::lock_guard<std::mutex> guard(lock);
    if (windowCount > 0) {
      windowCount--;
    }
  }
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW,
                               static_cast<int64_t>(IdleDeviceTimeoutSeconds) * NSEC_PER_SEC),
                 queue, ^{
                   PAGXRuntime::Get().releaseIdleDevice();
                 });
}

#endif  // TGFX_USE_METAL

void PAGXRuntime::releaseIdleDevice() {
  std::lock_guard<std::mutex> guard(lock);
  if (windowCount == 0) {
#ifdef TGFX_USE_METAL
    device = nullptr;
#endif
  }
}

void PAGXRuntime::trimMemory() {
#ifdef TGFX_USE_METAL
  std::shared_ptr<tgfx::MetalDevice> current = nullptr;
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
#endif
}

int PAGXRuntime::createdDeviceCount() const {
  std::lock_guard<std::mutex> guard(lock);
  return createdDevices;
}

int PAGXRuntime::attachedWindowCount() const {
  std::lock_guard<std::mutex> guard(lock);
  return windowCount;
}

}  // namespace pagx

#endif  // PAG_BUILD_PAGX
