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

#include "Drawable.h"
#include "base/utils/Log.h"
#include "tgfx/gpu/Context.h"

namespace pagx {

std::shared_ptr<Drawable> Drawable::MakeFrom(std::shared_ptr<tgfx::Device> device,
                                             std::shared_ptr<tgfx::Surface> surface) {
  if (device == nullptr || surface == nullptr) {
    return nullptr;
  }
  auto context = surface->getContext();
  if (context == nullptr || context->device() != device.get()) {
    LOGE("pagx::Drawable::MakeFrom() requires a surface created on the supplied device.");
    return nullptr;
  }
  return std::shared_ptr<Drawable>(new Drawable(std::move(device), std::move(surface)));
}

tgfx::Context* Drawable::lockContext() {
  auto target = getDevice();
  return target != nullptr ? target->lockContext() : nullptr;
}

void Drawable::unlock() {
  auto target = getDevice();
  if (target != nullptr) {
    target->unlock();
  }
}

}  // namespace pagx
