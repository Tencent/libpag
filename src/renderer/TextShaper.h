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

#pragma once

#ifdef PAG_USE_HARFBUZZ

#include <cstdint>
#include <string>
#include <vector>
#include "pagx/utils/AllocationBudget.h"
#include "tgfx/core/Font.h"

namespace pagx {

class LayoutContext;

struct ShapedGlyph {
  tgfx::GlyphID glyphID = 0;
  uint32_t cluster = 0;
  float xAdvance = 0;
  float yAdvance = 0;
  float xOffset = 0;
  float yOffset = 0;
  tgfx::Font font = {};
};

struct ShapingResult {
  bool success = false;
  std::vector<ShapedGlyph> glyphs = {};
  std::shared_ptr<AllocationReservation> storage = nullptr;
};

class TextShaper {
 public:
  /**
   * Shapes UTF-8 text with character-level fallback. Any failed font or shaping run rejects the
   * entire result instead of returning partial glyphs; empty text succeeds without glyphs.
   */
  static ShapingResult Shape(const std::string& text, const tgfx::Font& primaryFont,
                             LayoutContext& layoutContext, bool vertical = false, bool rtl = false);

  /**
   * Purges internal HarfBuzz font caches.
   */
  static void PurgeCaches();
};

}  // namespace pagx

#endif
