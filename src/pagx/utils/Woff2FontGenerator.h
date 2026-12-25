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

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "pagx/utils/AllocationBudget.h"
#include "tgfx/core/Path.h"

namespace pagx {

class Font;
class PathData;

using Woff2UnicodeMap = std::map<uint32_t, uint16_t>;

struct Woff2FontResult {
  std::vector<uint8_t> woff2Data;
  std::shared_ptr<AllocationReservation> storage = nullptr;
  std::string familyName;
  std::string relativeUrl;
  // Exported OpenType unitsPerEm read back from the generated SFNT head table.
  uint16_t unitsPerEm = 0;
  // Scale applied to PAGX font design values before writing them into the generated font.
  float designScale = 1.0f;
  // Unicode mappings actually written to the generated cmap in addition to the PUA fallback,
  // covering valid BMP and supplementary-plane entries.
  std::unordered_map<uint32_t, uint16_t> unicodeToGlyph = {};
  std::unordered_map<uint16_t, uint32_t> glyphToUnicode = {};
};

/**
 * Builds a WOFF2 font file from a PAGX Font node containing vector outlines or bitmap glyphs.
 * Returns an empty result if the font has no glyphs or contains incompatible glyph data.
 * When `unicodeToGlyph` is supplied, its valid Unicode entries are added to the cmap alongside
 * the PUA fallback; invalid, reserved or private-use entries are ignored. BMP mappings stay in
 * the format 4 subtable, and any valid supplementary-plane entry emits an additional Windows
 * Unicode full repertoire (format 12) subtable covering the complete mapping.
 */
Woff2FontResult BuildWoff2FromFont(const Font* font, const std::string& fontId,
                                   const Woff2UnicodeMap* unicodeToGlyph = nullptr);

/**
 * Resolves a winding-filled glyph path into a non-overlapping CFF outline. Returns std::nullopt
 * when the boolean operation fails; an empty path is a successfully resolved empty fill.
 */
std::optional<tgfx::Path> ResolveWoff2GlyphPath(const PathData& path);

/**
 * Builds the Type 2 charstring used for a vector glyph. Exposed separately so callers can validate
 * generated outline programs without depending on a platform font loader's WOFF2 support.
 */
std::vector<uint8_t> BuildWoff2GlyphCharString(const PathData& path, float designScale = 1.0f);

}  // namespace pagx
