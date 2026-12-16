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

#pragma once

#include <cstdint>
#include <string>

namespace pagx {

struct NormalizedTextureFilterParams {
  float sizeX = 0;
  float sizeY = 0;
  float radius = 0;
};

struct TextureFilterValidation {
  NormalizedTextureFilterParams params = {};
  bool sizeXClamped = false;
  bool sizeYClamped = false;
  bool radiusClamped = false;
};

/**
 * Clamps finite TextureFilter values to [0, 100] and replaces non-finite values with the PAGX
 * defaults.
 */
NormalizedTextureFilterParams NormalizeTextureFilterParams(float sizeX, float sizeY, float radius);

/**
 * Normalizes TextureFilter values and reports which inputs had to be replaced or clamped. Importers
 * reject non-finite values before calling this, so the flags identify range violations there.
 */
TextureFilterValidation ValidateTextureFilterParams(float sizeX, float sizeY, float radius);

/**
 * Returns true when normalized TextureFilter parameters are a visual identity operation.
 */
bool IsTextureFilterIdentity(float sizeX, float sizeY, float radius);

/**
 * Parses an unsigned decimal Texture seed without accepting signs, prefixes, whitespace, overflow,
 * or trailing characters.
 */
bool ParseTextureSeed(const std::string& text, uint32_t* seed);

}  // namespace pagx
