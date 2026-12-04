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
#if defined(TGFX_USE_D3D12)
#include "rendering/gpu/Devices.h"
#endif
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
#if defined(TGFX_USE_D3D12)
  // The device registry only exists for the D3D12 backend; on every other backend
  // Devices::TrackContextDevice() is an empty function. Guarding the call keeps the pagx-only
  // builds (the WeChat wasm target compiles src/pagx without the pag library) free of a
  // dependency on a no-op.
  pag::Devices::TrackContextDevice(device);
#endif
  return std::shared_ptr<Drawable>(new Drawable(std::move(device), std::move(surface)));
}

}  // namespace pagx
