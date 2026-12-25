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
#include <string>
#include <vector>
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
struct TextBlobBuildResult {
  std::shared_ptr<tgfx::TextBlob> blob = nullptr;
  std::vector<tgfx::Point> anchors = {};
  bool hasSource = false;
};

class GlyphRunRenderer {
 public:
  /**
   * Builds a TextBlob from a Text element's embedded GlyphRuns (pagx::GlyphRun), applying the
   * inverse matrix to convert from layout coordinates to Text local coordinates. Writes the
   * resulting TextBlob and per-glyph anchors into caller-owned outBlob / outAnchors.
   *
   * Side effect: lazily caches a built tgfx::Typeface on each referenced pagx::Font node, so
   * concurrent calls touching overlapping Font nodes are not safe; callers must serialize per
   * PAGXDocument.
   */
  static void BuildTextBlob(const Text* text, const tgfx::Matrix& inverseMatrix,
                            std::shared_ptr<tgfx::TextBlob>& outBlob,
                            std::vector<tgfx::Point>& outAnchors);

  /**
   * Builds a TextBlob from runtime layout glyph runs (TextLayoutGlyphRun), applying the inverse
   * matrix to convert from layout coordinates to Text local coordinates.
   */
  static std::shared_ptr<tgfx::TextBlob> BuildTextBlobFromLayoutRuns(
      const std::vector<TextLayoutGlyphRun>& runs, const tgfx::Matrix& inverseMatrix);

  /**
   * Builds a TextBlob for a Text node, preferring runtime layout runs over embedded GlyphRuns.
   * Embedded glyphs are only used when `requireMatchingText` is false or when `effectiveText`
   * matches the node's source text and is non-empty, so an actively cleared text never revives
   * stale embedded glyphs. hasSource is false when neither source produced a blob.
   */
  static TextBlobBuildResult BuildTextBlobForText(const Text* text,
                                                  const std::vector<TextLayoutGlyphRun>& layoutRuns,
                                                  const std::string& effectiveText,
                                                  const tgfx::Matrix& inverseMatrix,
                                                  bool requireMatchingText);

 private:
  static std::shared_ptr<tgfx::Typeface> BuildTypefaceFromFont(Font* fontNode);
};

}  // namespace pagx
