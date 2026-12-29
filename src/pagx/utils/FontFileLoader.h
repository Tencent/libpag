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

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tgfx {
class Typeface;
}

namespace pagx {

class FontConfig;

/**
 * Creates a typeface from a font file path or a base64 data URI. TrueType/OpenType fonts and collections are opened
 * by path, while a WOFF2 file is decoded to its SFNT form in memory first, since the font backends
 * only read SFNT containers. Returns nullptr when the file cannot be read or has no face at
 * ttcIndex.
 */
std::shared_ptr<tgfx::Typeface> MakeTypefaceFromFile(const std::string& path, int ttcIndex = 0);

/**
 * Creates a typeface from in-memory font bytes, decoding WOFF2 data to SFNT first. Returns nullptr
 * when the bytes hold no usable face at ttcIndex.
 */
std::shared_ptr<tgfx::Typeface> MakeTypefaceFromBytes(const void* bytes, size_t length,
                                                      int ttcIndex = 0);

/**
 * Returns the number of faces SFNT font bytes hold: the count a TrueType collection records in its
 * `ttcf` header (bounded, since a malformed header may claim any number), or 1 for any other font.
 * Returns 0 when the bytes are too short to tell. WOFF2 data has to be decoded first. The font
 * backend cannot be asked instead: the CoreGraphics backend ignores the face index and returns the
 * first face for every one of them.
 */
int CountFontFaces(const void* bytes, size_t length);

/** Loads shared font bytes without copying their buffer into each face's typeface. */
std::shared_ptr<tgfx::Typeface> MakeTypefaceFromSharedBytes(
    std::shared_ptr<const std::vector<std::uint8_t>> bytes, int ttcIndex);

/**
 * Loads every face of a font file path or base64 data URI in face-index order: a single entry for a plain font, one per
 * face for a collection. A WOFF2 file is decoded once and shared by all of its faces. Returns an
 * empty list when the file cannot be read.
 */
std::vector<std::shared_ptr<tgfx::Typeface>> MakeTypefacesFromFile(const std::string& path);

/**
 * Loads every face of in-memory font bytes the way MakeTypefacesFromFile loads a file. The bytes
 * are copied (or decoded, for WOFF2) once and shared by all faces. Returns an empty list when the
 * bytes hold no usable font.
 */
std::vector<std::shared_ptr<tgfx::Typeface>> MakeTypefacesFromBytes(const void* bytes,
                                                                    size_t length);

/** Registers an already loaded face and its fallback entry without copying or decoding it. */
struct FontFileLoader {
  static void RegisterFace(FontConfig& config, const std::shared_ptr<tgfx::Typeface>& face,
                           const std::string& family, const std::string& style);
};

}  // namespace pagx
