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

#include <memory>
#include <unordered_map>
#include <vector>
#include "pagx/TextLayout.h"
#include "tgfx/core/Matrix.h"
#include "tgfx/core/TextBlob.h"
#include "tgfx/core/Typeface.h"

namespace pagx {

class GlyphRun;
class Font;
class Text;
struct TextLayoutGlyphRun;

/**
 * GlyphRunRenderer converts glyph run data (in layout coordinate system) into tgfx::TextBlob
 * (in Text local coordinate system) by applying the inverse transform matrix. This is a render-time
 * operation — the layout engine produces glyph runs in a unified coordinate system, and the
 * renderer converts them to Text-local TextBlobs just before building the tgfx layer tree.
 *
 * Two input formats are supported:
 * - TextLayoutGlyphRun: runtime layout output with source fonts (tgfx::Font).
 * - pagx::GlyphRun: embedded/precomposed format with embedded fonts (pagx::Font).
 */
class GlyphRunRenderer {
 public:
  /**
   * Per-build typeface cache. An entry with a null value records a failed build so pathological
   * fonts are not retried, matching the node-level render cache semantics without writing into
   * the shared Font node.
   */
  using TypefaceCache = std::unordered_map<const Font*, std::shared_ptr<tgfx::Typeface>>;

  struct BuildResult {
    TextLayoutStatus status = TextLayoutStatus::Failed;
    std::shared_ptr<tgfx::TextBlob> textBlob = nullptr;
    std::vector<tgfx::Point> anchors = {};
  };

  /**
   * Builds embedded runs atomically without modifying Text. A null cache uses the Font render
   * cache; export callers supply a private cache. ValidEmpty is distinct from a failed build.
   */
  static BuildResult BuildTextBlob(const Text* text, const tgfx::Matrix& inverseMatrix,
                                   TypefaceCache* typefaceCache = nullptr);

  /**
   * Builds layout runs atomically in Text-local coordinates. Invalid fonts, placement data and
   * blob allocation reject the entire result rather than returning partial glyphs.
   */
  static BuildResult BuildTextBlobFromLayoutRuns(const std::vector<TextLayoutGlyphRun>& runs,
                                                 const tgfx::Matrix& inverseMatrix);

 private:
  static std::shared_ptr<tgfx::Typeface> BuildTypefaceFromFont(Font* fontNode,
                                                               TypefaceCache* typefaceCache);

  static std::shared_ptr<tgfx::Typeface> BuildTypefaceUncached(Font* fontNode);
};

}  // namespace pagx
