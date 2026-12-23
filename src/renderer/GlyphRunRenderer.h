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
#include <unordered_map>
#include <vector>
#include "tgfx/core/Matrix.h"
#include "tgfx/core/TextBlob.h"
#include "tgfx/core/Typeface.h"

namespace pagx {

class GlyphRun;
class Font;
class PAGXDocument;
class Text;
struct TextLayoutGlyphRun;

// Document-wide mapped typefaces for embedded GlyphRuns. Fonts whose Texts agree on one
// GlyphID-to-UTF-8 Unicode sequence mapping share one mapped typeface (same tgfx builder ID and
// glyph cache); conflicting Fonts are omitted and fall back to per-Text mapped typefaces.
struct GlyphRunMappingTable {
  struct Entry {
    std::unordered_map<tgfx::GlyphID, std::string> glyphToUnicode = {};
    std::shared_ptr<tgfx::Typeface> typeface = nullptr;
    bool built = false;
  };
  std::unordered_map<Font*, Entry> fonts = {};
};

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
   * Builds a TextBlob from a Text element's embedded GlyphRuns (pagx::GlyphRun), applying the
   * inverse matrix to convert from layout coordinates to Text local coordinates. Writes the
   * resulting TextBlob and per-glyph anchors directly into text->glyphData. Valid run-local
   * clusterText/clusterOffsets become TextBlob run cluster metadata; embedded Fonts receive
   * GlyphID-to-UTF-8 sequence mappings from explicit glyphUnicodeSequences, or from validated
   * source slots when the Text has no explicit run metadata. Mapped typefaces stay out of the Font
   * render cache and mappingTable lets Texts with a consistent Font mapping share one typeface.
   * The built TextBlob's PDF text policy follows text->emitPdfText.
   *
   * Side effect: lazily caches a built tgfx::Typeface on each referenced pagx::Font node, so
   * concurrent calls touching overlapping Font nodes are not safe; callers must serialize per
   * PAGXDocument.
   */
  static void BuildTextBlob(Text* text, const tgfx::Matrix& inverseMatrix,
                            GlyphRunMappingTable* mappingTable = nullptr);

  /**
   * Aggregates embedded GlyphRun mappings across the document's Text nodes so consistent Fonts can
   * share one mapped typeface during a layer build.
   */
  static std::shared_ptr<GlyphRunMappingTable> BuildMappingTable(const PAGXDocument& document);

  /**
   * Builds a TextBlob from runtime layout glyph runs (TextLayoutGlyphRun), applying the inverse
   * matrix to convert from layout coordinates to Text local coordinates. Valid run-local
   * clusterText/clusterOffsets are forwarded to TextBlob; otherwise each written run stores its
   * own actualText in TextBlob text.
   *
   * @param actualText Fallback text assigned to the first written run when no written run carries
   * actualText.
   * @param emitPdfText True to generate selectable PDF text for the built TextBlob.
   */
  static std::shared_ptr<tgfx::TextBlob> BuildTextBlobFromLayoutRuns(
      const std::vector<TextLayoutGlyphRun>& runs, const tgfx::Matrix& inverseMatrix,
      const std::string& actualText, bool emitPdfText = true);

 private:
  static std::shared_ptr<tgfx::Typeface> BuildTypefaceFromFont(Font* fontNode);
};

}  // namespace pagx
