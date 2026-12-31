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

#pragma once

#include <memory>
#include "tgfx/gpu/Device.h"

#if defined(TGFX_USE_METAL) || defined(TGFX_USE_D3D12)
#define PAG_TEST_HAS_SHARED_GLYPH_ATLAS 1
#define PAG_TEST_DEFAULT_DEVICE_IS_SHARED 1
#elif defined(TGFX_USE_OPENGL) && !defined(PAG_BUILD_FOR_WEB)
#define PAG_TEST_HAS_SHARED_GLYPH_ATLAS 1
#define PAG_TEST_DEFAULT_DEVICE_IS_SHARED 0
#else
#define PAG_TEST_HAS_SHARED_GLYPH_ATLAS 0
#define PAG_TEST_DEFAULT_DEVICE_IS_SHARED 0
#endif

namespace pag {
/**
 * Thread-local test-only device cache. Kept backend-agnostic: the device is obtained through
 * pag::Devices::MakeDefault() so the same fixture code works on any tgfx backend compiled in.
 * Backends whose Devices::MakeDefault() returns a shared device refresh this reference on every
 * Make() to follow default-device replacement. Desktop OpenGL creates a new device per
 * MakeDefault() call, so it keeps the first device shared across tests and isolates its glyph
 * atlas between pixel comparisons.
 */
class DevicePool {
 public:
  static std::shared_ptr<tgfx::Device> Make();

#if PAG_TEST_HAS_SHARED_GLYPH_ATLAS
  /**
   * Clears the shared glyph atlas and strike cache between independent pixel comparisons. Call only
   * after all previous CPU rendering tasks have finished, without holding a device lock. The lock is
   * released before returning, so callers can render normally. Returns false if the test device
   * cannot be created or locked. Available only for backends with a shared glyph atlas.
   */
  [[nodiscard]] static bool ResetAtlasForComparison();
#endif
};
}  // namespace pag
