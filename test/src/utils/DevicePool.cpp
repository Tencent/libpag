/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2023 Tencent. All rights reserved.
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

#include "DevicePool.h"
#include "rendering/gpu/Devices.h"

namespace pag {
thread_local std::shared_ptr<tgfx::Device> cachedDevice = nullptr;

std::shared_ptr<tgfx::Device> DevicePool::Make() {
#if PAG_TEST_HAS_SHARED_GLYPH_ATLAS && PAG_TEST_DEFAULT_DEVICE_IS_SHARED
  // Device-removal tests can replace the shared default. Keep reset and rendering on that device.
  cachedDevice = Devices::MakeDefault();
#else
  if (cachedDevice == nullptr) {
    cachedDevice = Devices::MakeDefault();
  }
#endif
  return cachedDevice;
}
}  // namespace pag
