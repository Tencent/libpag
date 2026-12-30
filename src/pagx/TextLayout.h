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
#include <string_view>
#include <unordered_map>
#include <vector>
#include "pagx/FontConfig.h"
#include "pagx/TextLayoutParams.h"
#include "pagx/nodes/Text.h"
#include "pagx/types/Rect.h"
#include "tgfx/core/Font.h"
#include "tgfx/core/Matrix.h"
#include "tgfx/core/Point.h"
#include "tgfx/core/RSXform.h"
#include "tgfx/core/TextBlob.h"

namespace pagx {

/**
 * Byte range [start, end) in a layout's shape source text identifying one HarfBuzz cluster.
 */
struct TextLayoutSourceSpan {
  uint32_t start = 0;
  uint32_t end = 0;
};

/**
 * A run of positioned glyphs with the same font, produced by the text layout engine.
 * Coordinates are in the layout coordinate system: TextBox coordinates for TextBox children,
 * Text local coordinates for standalone Text. GlyphIDs reference the original (source) font.
 */
struct TextLayoutGlyphRun {
  tgfx::Font font = {};
  std::vector<tgfx::GlyphID> glyphs = {};
  std::vector<tgfx::Point> positions = {};
  std::vector<tgfx::RSXform> xforms = {};
  // Per-glyph HarfBuzz cluster byte range [start, end) in the shape source text, parallel to
  // glyphs; zero when unknown.
  std::vector<uint32_t> clusterStarts = {};
  std::vector<uint32_t> clusterEnds = {};
  // Explicit missing-glyph source spans [start, end), sorted and disjoint. Middle gaps belong to
  // the following visible cluster and leading/trailing gaps, only when visible layout confirms
  // them, to the first/last visible cluster. Stored on the owning run; glyph spans stay unchanged.
  std::vector<TextLayoutSourceSpan> gapSpans = {};
  // Compact run-local UTF-8 source built from clusterStarts/clusterEnds, explicit gapSpans, and
  // legal gap whitespace owned by the following cluster; empty when cluster metadata is
  // unavailable.
  std::string clusterText = {};
  // Per-glyph UTF-8 byte offsets into clusterText, parallel to glyphs; monotonic in glyph order
  // and repeating for glyphs that share one cluster.
  std::vector<uint32_t> clusterOffsets = {};
};

/**
 * Immutable index of the visible glyph source spans of one layout source text. The index borrows
 * `sourceText`, so the caller must keep it alive while the index is in use. Prepare once per Text
 * layout and share it across horizontal/vertical runs and embedded font splits.
 */
class LayoutGlyphSourceIndex {
 public:
  /**
   * Validates `sourceText` and `allGlyphSpans` and stores their normalized, sorted, disjoint
   * global spans. An empty `allGlyphSpans` is valid and lets BuildLayoutGlyphRunClusterText derive
   * the global spans from the selected run glyphs. Returns false with an invalid index when
   * `sourceText` is empty or too large for byte offsets, any span is not a valid UTF-8 source
   * range, or normalized global spans overlap.
   */
  bool prepare(const std::string& sourceText,
               const std::vector<TextLayoutSourceSpan>& allGlyphSpans);

  bool isValid() const {
    return valid;
  }

  std::string_view getSourceText() const {
    return sourceText;
  }

  const std::vector<TextLayoutSourceSpan>& getGlobalSpans() const {
    return globalSpans;
  }

 private:
  std::string_view sourceText = {};
  std::vector<TextLayoutSourceSpan> globalSpans = {};
  bool valid = false;
};

/**
 * Builds compact run-local UTF-8 source text and per-glyph UTF-8 byte offsets from a prepared
 * `sourceIndex` and HarfBuzz cluster spans. `run.gapSpans` supplies confirmed missing-glyph ranges
 * for this run's owned clusters; each range is emitted only by the selected fragment that owns
 * its cluster. `glyphIndices` selects glyphs from `run`; null encodes all glyphs. Returns false
 * with cleared outputs on an invalid index, invalid, overlapping, unmatched, or
 * shared-cluster-split spans, non-monotonic offsets, or invalid UTF-8. Embedded font sequences
 * must slice the raw source span of one unique single-glyph cluster, not clusterText.
 */
bool BuildLayoutGlyphRunClusterText(const LayoutGlyphSourceIndex& sourceIndex,
                                    const TextLayoutGlyphRun& run,
                                    const std::vector<size_t>* glyphIndices,
                                    std::string* clusterText,
                                    std::vector<uint32_t>* clusterOffsets);

/**
 * Convenience overload that prepares a temporary LayoutGlyphSourceIndex from `sourceText` and
 * `allGlyphSpans` and delegates to the index overload.
 */
bool BuildLayoutGlyphRunClusterText(const std::string& sourceText,
                                    const std::vector<TextLayoutSourceSpan>& allGlyphSpans,
                                    const TextLayoutGlyphRun& run,
                                    const std::vector<size_t>* glyphIndices,
                                    std::string* clusterText,
                                    std::vector<uint32_t>* clusterOffsets);

struct Text::GlyphData {
  std::shared_ptr<tgfx::TextBlob> textBlob = nullptr;
  std::vector<tgfx::Point> anchors = {};
  std::vector<TextLayoutGlyphRun> layoutRuns = {};
};

class Element;
class LayoutContext;
struct TextLayoutParams;
class TextLayoutContext;

/**
 * Pairs a Text node with the shaping attributes to use for it. The node acts as the identity key
 * for looking up per-Text results (bounds, glyph runs, line metadata); the glyph attributes drive
 * shaping and may differ from the node's document fields when a runtime holder applies overrides.
 */
struct TextElement {
  Text* node = nullptr;
  TextGlyphParams glyph = {};
};

/**
 * Offsets every glyph position and RSXform translation in the runs by (paddingLeft, paddingTop).
 * Used by TextBox layout and runtime text reshaping so a reshaped TextBox child stays aligned with
 * the box inset without duplicating the offset loop at each call site.
 */
void ApplyPaddingToRuns(std::vector<TextLayoutGlyphRun>& runs, float paddingLeft, float paddingTop);

struct PositionedGlyph {
  tgfx::GlyphID glyphID = 0;
  tgfx::Font font = {};
  float x = 0;
  float y = 0;
  uint32_t clusterStart = 0;
  uint32_t clusterEnd = 0;
  uint8_t bidiLevel = 0;
};

struct VerticalPositionedGlyph {
  tgfx::GlyphID glyphID = 0;
  tgfx::Font font = {};
  bool useRSXform = false;
  tgfx::Point position = {};
  tgfx::RSXform xform = {};
  uint32_t clusterStart = 0;
  uint32_t clusterEnd = 0;
};

/**
 * Line-level metadata for a single Text element within a layout. Records the baseline position,
 * alignment-adjusted x offset, and byte range in the source Text::text string.
 */
struct TextLayoutLineInfo {
  float baselineY = 0;
  float startX = 0;
  float lineWidth = 0;
  uint32_t byteStart = 0;
  uint32_t byteEnd = 0;
};

class TextLayoutResult {
 public:
  Rect bounds = {};

  /**
   * Returns the linebox bounds for a specific Text element in the layout coordinate system.
   * For TextBox layouts, this is in TextBox coordinates (before inverse matrix transform).
   * For standalone Text, this is in Text local coordinates.
   */
  Rect getTextBounds(Text* text) const;

  /**
   * Returns the layout glyph runs for a specific Text element. Runs are in layout coordinate
   * system and grouped by font. GlyphIDs reference the original (source) font.
   */
  const std::vector<TextLayoutGlyphRun>* getGlyphRuns(Text* text) const;

  /**
   * Extracts layout glyph runs for a specific Text element using move semantics.
   * The runs are removed from this result after extraction.
   */
  std::vector<TextLayoutGlyphRun> extractLayoutRuns(Text* text);

  /**
  * Returns the line-level metadata for a specific Text element. Each entry corresponds to one
  * line of text with baseline position, alignment offset, and byte range in the source string.
  *
  * For horizontal writing mode each entry is a visual line, with baselineY in ascending order
  * matching top-to-bottom source order, and lineWidth being the visual line width.
  * For vertical writing mode each entry is a column; baselineY stores -columnX (the column's
  * left-edge X in content coordinates) so that ascending order maps to right-to-left source order
  * and the PPT exporter can keep its single sort path. lineWidth stores the column's allocated
  * width (column.maxColumnWidth, derived from font line height) and startX stores the column's
  * inline-axis extent (column.height), so writers can position each column on its true horizontal
  * centre and apply per-column inline-axis alignment without re-running the shaper. Columns
  * dropped by overflow="hidden" are excluded (the layout filter runs before recording).
  *
  * Returns nullptr if no line info is available for this text (e.g. embedded glyph runs).
  */
  const std::vector<TextLayoutLineInfo>* getTextLines(Text* text) const;

 private:
  std::unordered_map<Text*, std::vector<PositionedGlyph>> horizontalGlyphs = {};
  std::unordered_map<Text*, std::vector<VerticalPositionedGlyph>> verticalGlyphs = {};
  std::unordered_map<Text*, Rect> perTextBounds = {};
  std::unordered_map<Text*, std::vector<TextLayoutGlyphRun>> layoutGlyphRuns = {};
  std::unordered_map<Text*, std::vector<TextLayoutLineInfo>> textLines = {};
  friend class TextLayoutContext;
};

/**
 * TextLayout performs text shaping and layout, converting Text elements into positioned glyph
 * runs (TextLayoutGlyphRun). It handles font matching, fallback, text shaping, and layout
 * (alignment, line breaking, etc.). Both standalone Text and TextBox share the same code path
 * through TextLayoutParams — a standalone Text is treated as a single-element TextBox with NaN
 * box dimensions. GlyphRunRenderer converts layout results to TextBlob at render time.
 */
class TextLayout {
 public:
  /**
   * Performs text layout and returns TextLayoutResult with bounds and positioned glyph runs.
   * Shapes text, computes line/column breaks, but does not build TextBlob. The caller uses
   * GlyphRunRenderer to convert layout glyph runs to TextBlob with the appropriate inverse matrix.
   *
   * When useEmbeddedGlyphRuns is true (the default), a set of Text elements that all carry
   * pre-shaped GlyphRuns takes the embedded fast path and returns only their authored bounds.
   * Pass false when a caller intentionally needs fresh line-box and baseline metadata from the
   * readable Text content (for example, editable-text export with GlyphRuns explicitly ignored).
   */
  static TextLayoutResult Layout(const std::vector<TextElement>& textElements,
                                 const TextLayoutParams& params, LayoutContext* context,
                                 bool useEmbeddedGlyphRuns = true);

  /**
   * Collects all Text elements from an element list (including nested Groups).
   */
  static void CollectTextElements(const std::vector<Element*>& elements,
                                  std::vector<Text*>& outText);

  /**
   * Collects all Text elements along with their accumulated transformation matrices from root.
   */
  static void CollectTextElements(const std::vector<Element*>& elements,
                                  std::vector<Text*>& outText,
                                  std::vector<tgfx::Matrix>& outMatrices,
                                  LayoutContext* context = nullptr);

  /**
   * Builds TextElement entries from Text nodes, deriving each node's glyph attributes from its
   * document fields. Convenience for callers that shape directly from the document (measure/layout
   * paths) rather than from runtime overrides.
   */
  static std::vector<TextElement> MakeElements(const std::vector<Text*>& textNodes);
};

}  // namespace pagx
