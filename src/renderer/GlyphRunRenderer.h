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
// glyph cache); conflicting Fonts stay out of `fonts` and keep per-Text verified mappings.
struct GlyphRunMappingTable {
  struct Entry {
    std::unordered_map<tgfx::GlyphID, std::string> glyphToUnicode = {};
    std::shared_ptr<tgfx::Typeface> typeface = nullptr;
    bool built = false;
  };

  // Lazily built mapped typeface for one verified (Font, mapping) pair that cannot use `fonts`.
  struct LocalEntry {
    Font* font = nullptr;
    std::unordered_map<tgfx::GlyphID, std::string> glyphToUnicode = {};
    std::shared_ptr<tgfx::Typeface> typeface = nullptr;
    bool built = false;
  };

  // Sparse plan for a scanned Text. Each entry resolves one Font via `fonts` or one index in
  // `localMappings`, so per-run lookup is keyed by Font* and identical (Font, mapping) demands
  // share one local entry.
  struct TextPlan {
    struct FontRef {
      bool shared = false;
      size_t localIndex = 0;
    };

    std::unordered_map<Font*, FontRef> fontRefs = {};
  };

  std::unordered_map<Font*, Entry> fonts = {};
  std::vector<LocalEntry> localMappings = {};
  // Buckets `localMappings` by (Font, order-independent mapping fingerprint); candidate entries
  // are still verified by full structural comparison to guard fingerprint collisions.
  std::unordered_map<Font*, std::unordered_map<uint64_t, std::vector<size_t>>> localMappingBuckets =
      {};
  // Texts absent from `texts` keep per-Text validation and MappingCoversState fallback. A global
  // Font mapping never stands in for an unverified Text's own glyph sequences because the same
  // Font can carry different glyph semantics for Texts outside the scan.
  std::unordered_map<const Text*, TextPlan> texts = {};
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
   * resulting TextBlob and per-glyph anchors directly into text->glyphData. Complete run-local
   * clusterText/clusterOffsets pairs are forwarded to the TextBlob builder, which validates run
   * source metadata once and discards invalid metadata while keeping the glyphs. Embedded Fonts
   * receive GlyphID-to-UTF-8 sequence mappings only from explicit glyphUnicodeSequences; mapped
   * typefaces stay out of the Font render cache and mappingTable lets Texts with a consistent Font
   * mapping share one typeface.
   *
   * Side effect: lazily caches a built tgfx::Typeface on each referenced pagx::Font node, so
   * concurrent calls touching overlapping Font nodes are not safe; callers must serialize per
   * PAGXDocument.
   */
  static void BuildTextBlob(Text* text, const tgfx::Matrix& inverseMatrix,
                            GlyphRunMappingTable* mappingTable = nullptr);

  // Runtime builds keep blobs and anchors local to each scene.
  static void BuildTextBlob(const Text* text, const tgfx::Matrix& inverseMatrix,
                            std::shared_ptr<tgfx::TextBlob>& outBlob,
                            std::vector<tgfx::Point>& outAnchors,
                            GlyphRunMappingTable* mappingTable = nullptr);

  /**
   * Collects explicit glyphUnicodeSequences mappings across the document's Text nodes so consistent
   * Fonts can share one mapped typeface during a layer build. Records each scanned Text's verified
   * font plan so BuildTextBlob can reuse it without rescanning runs.
   */
  static std::shared_ptr<GlyphRunMappingTable> BuildMappingTable(const PAGXDocument& document);

  /**
   * Builds a TextBlob from runtime layout glyph runs (TextLayoutGlyphRun), applying the inverse
   * matrix to convert from layout coordinates to Text local coordinates. Complete run-local
   * clusterText/clusterOffsets pairs are forwarded to the TextBlob builder, which validates them
   * once and discards invalid metadata while keeping the glyphs.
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
