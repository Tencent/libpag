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
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/utils/TextureFilterUtils.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <system_error>
#include "pagx/PAGXDefaults.h"
#include "pagx/nodes/TextureFilter.h"

namespace pagx {

static float NormalizeTextureParam(float value, float fallback) {
  if (!std::isfinite(value)) {
    return fallback;
  }
  return std::clamp(value, 0.0f, 100.0f);
}

NormalizedTextureFilterParams NormalizeTextureFilterParams(float sizeX, float sizeY, float radius) {
  const auto& defaults = Default<TextureFilter>();
  return {NormalizeTextureParam(sizeX, defaults.sizeX),
          NormalizeTextureParam(sizeY, defaults.sizeY),
          NormalizeTextureParam(radius, defaults.radius)};
}

TextureFilterValidation ValidateTextureFilterParams(float sizeX, float sizeY, float radius) {
  TextureFilterValidation result = {};
  result.params = NormalizeTextureFilterParams(sizeX, sizeY, radius);
  result.sizeXClamped = sizeX != result.params.sizeX;
  result.sizeYClamped = sizeY != result.params.sizeY;
  result.radiusClamped = radius != result.params.radius;
  return result;
}

bool IsTextureFilterIdentity(float sizeX, float sizeY, float radius) {
  auto normalized = NormalizeTextureFilterParams(sizeX, sizeY, radius);
  return normalized.sizeX <= 0.0f || normalized.sizeY <= 0.0f || normalized.radius <= 0.0f;
}

bool ParseTextureSeed(const std::string& text, uint32_t* seed) {
  if (seed == nullptr || text.empty()) {
    return false;
  }
  const auto* begin = text.data();
  const auto* end = begin + text.size();
  auto result = std::from_chars(begin, end, *seed, 10);
  return result.ec == std::errc() && result.ptr == end;
}

}  // namespace pagx
