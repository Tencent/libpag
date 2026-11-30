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
#include <string>
#include <vector>
#include "pagx/TextLayoutParams.h"
#include "pagx/nodes/Element.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/types/Matrix.h"
#include "pagx/utils/ExporterUtils.h"

namespace pagx {

class Image;
class PathData;
class Glyph;
class GlyphRun;

struct GlyphRunPlacement {
  Matrix transform = {};
  Point position = {};
  Point anchor = {};
  Point anchorOffset = {};
};

/**
 * Resolves one glyph's run-local pen, anchor and transform. cursorX is the run origin plus all
 * preceding advances, including glyphs with explicit positions; excess array entries are ignored.
 */
GlyphRunPlacement ResolveGlyphRunPlacement(const GlyphRun& run, size_t index, float advance,
                                           float cursorX);

struct GlyphPath {
  Matrix transform;
  const PathData* pathData = nullptr;
};

struct GlyphImage {
  // Maps the image's pixel-coord rect (0,0,imageWidth,imageHeight) to
  // layer-space coords. The glyph's design-space `offset` is already baked into
  // this matrix so callers don't need to know about it.
  Matrix transform;
  const Image* image = nullptr;
};

/**
 * Returns the first modifier-only <TextBox> in `elements` (i.e. a TextBox with
 * empty `elements`) so its layout / typography parameters can be associated
 * with sibling Text geometry. Container TextBoxes (those with children) are
 * handled separately as scopes by the writers' processVectorScope walks and
 * are NOT returned by this helper. Mirrors the legacy
 * CollectFillStroke().textBox rule that both SVG and PPT exporters share.
 */
const TextBox* FindModifierTextBox(const std::vector<Element*>& elements);

/**
 * Walks `elements` in source order and pairs every Text with its nearest
 * enclosing Fill / Stroke painter. Direct Text children inherit `parentFill` /
 * `parentStroke`; Texts nested inside a Group use that Group's locally-collected
 * Fill / Stroke (falling back to the parent's when the Group supplies none).
 *
 * The Run type must be aggregate-initialisable from `{const Text*, const Fill*, const Stroke*,
 * float, const Matrix&}` where the float is the accumulated Group alpha and the matrix the
 * accumulated Group transform (e.g. `pagx::PPTWriter::RichTextRun` and `SVGRichTextRun`).
 */
template <typename Run>
void CollectRichTextRuns(const std::vector<Element*>& elements, const Fill* parentFill,
                         const Stroke* parentStroke, const Matrix& parentTransform,
                         float parentAlpha, std::vector<Run>& outRuns) {
  for (auto* element : elements) {
    auto type = element->nodeType();
    if (type == NodeType::Text) {
      auto* t = static_cast<const Text*>(element);
      if (!t->text.empty()) {
        outRuns.push_back({t, parentFill, parentStroke, parentAlpha, parentTransform});
      }
    } else if (type == NodeType::Group) {
      auto* g = static_cast<const Group*>(element);
      auto groupFs = CollectFillStroke(g->elements);
      const Fill* effectiveFill = groupFs.fill ? groupFs.fill : parentFill;
      const Stroke* effectiveStroke = groupFs.stroke ? groupFs.stroke : parentStroke;
      auto groupMatrix = parentTransform * BuildGroupMatrix(g);
      CollectRichTextRuns(g->elements, effectiveFill, effectiveStroke, groupMatrix,
                          parentAlpha * g->alpha, outRuns);
    }
  }
}

/**
 * Stable-sort comparator for any line-entry struct that exposes a `baselineY`
 * member. Both SVG and PPT use this to sort entries before grouping by visual
 * line; defining it as a named function (not a lambda) per project convention.
 */
template <typename Entry>
bool LineEntryBaselineYLess(const Entry& a, const Entry& b) {
  return a.baselineY < b.baselineY;
}

/**
 * Converts text glyph runs into a list of vector glyph paths with transform matrices.
 * Image-only glyphs are skipped — use ComputeGlyphImages for those.
 * textPosX/textPosY are the base position for glyph placement.
 */
std::vector<GlyphPath> ComputeGlyphPaths(const Text& text, float textPosX, float textPosY);

/**
 * Converts text glyph runs into a list of bitmap glyphs with transform matrices.
 * Vector glyphs (without an `image`) are skipped — use ComputeGlyphPaths for those.
 * textPosX/textPosY are the base position for glyph placement (same conventions
 * as ComputeGlyphPaths so vector and bitmap glyphs in the same run line up).
 */
std::vector<GlyphImage> ComputeGlyphImages(const Text& text, float textPosX, float textPosY);

/**
 * Computes both vector glyph paths and bitmap glyph images in a single traversal
 * of `text`. Equivalent to calling ComputeGlyphPaths and ComputeGlyphImages in
 * sequence, but walks the glyph runs once — use this when a caller needs both
 * kinds from the same text element.
 */
void ComputeGlyphPathsAndImages(const Text& text, float textPosX, float textPosY,
                                std::vector<GlyphPath>* paths, std::vector<GlyphImage>* images);

/**
 * A single drawable produced by a pre-shaped glyph, in glyph order. A glyph may carry a vector
 * outline, a bitmap, or both; callers must paint the entries in this order because a later bitmap
 * can cover an earlier outline and vice versa.
 */
struct GlyphDrawItem {
  // Layer-space transform: glyph placement for outlines, pixel-rect placement for bitmaps.
  Matrix transform;
  const PathData* pathData = nullptr;
  const Image* image = nullptr;
  // Index of the source glyph across the whole Text, including glyphs that produced no
  // drawable (blank / missing). Selector weights and paint overrides are indexed by this value.
  size_t glyphIndex = 0;
};

/**
 * Optional per-glyph matrix override produced by a TextPath modifier. `valid` distinguishes an
 * unmodified glyph from one whose final matrix happens to be the identity.
 */
struct GlyphTransformOverride {
  Matrix transform = {};
  bool valid = false;
};

/**
 * A glyph's placement in the Text's local space, including the advance and local anchor needed by
 * TextPath layout. Blank glyphs are included so advances and selector indices stay aligned.
 */
struct GlyphPlacement {
  const Glyph* glyph = nullptr;
  Matrix transform = {};
  // The transform includes font scale, so the anchor remains in glyph design coordinates.
  Point anchor = {};
  float advance = 0;
  size_t glyphIndex = 0;
};

/**
 * Walks every valid glyph of `text` in source order, applying the optional per-glyph matrix
 * overrides. `textPosX`/`textPosY` are the Text's render origin.
 */
std::vector<GlyphPlacement> ComputeGlyphPlacements(
    const Text& text, float textPosX, float textPosY,
    const std::vector<GlyphTransformOverride>& transforms = {});

/**
 * Converts text glyph runs into an ordered list of glyph drawables. Unlike
 * ComputeGlyphPathsAndImages (which returns two separate lists), this preserves the relative order
 * of vector and bitmap glyphs within each run.
 * textPosX/textPosY are the base position for glyph placement.
 */
std::vector<GlyphDrawItem> ComputeGlyphDrawItems(const Text& text, float textPosX, float textPosY);

/**
 * Same as above, but uses the per-glyph matrix overrides for glyphs whose `valid` flag is set.
 */
std::vector<GlyphDrawItem> ComputeGlyphDrawItems(
    const Text& text, float textPosX, float textPosY,
    const std::vector<GlyphTransformOverride>& transforms);

/**
 * Computes the bounding box of a Text's pre-shaped GlyphRuns in the Text's local coordinate space
 * (i.e. as if textPos were (0, 0), so callers add renderPosition() themselves). The horizontal span
 * runs from each glyph's pen origin to its advance edge (pen origin + scaled advance), matching the
 * pen-advance span that layout uses and independent of per-glyph rotation / skew / scale. The height
 * prefers the first GlyphRun's authored `bounds.height` (the linebox height written by the layout
 * pass) and falls back to the union of glyph path ink heights when no authored bounds are present.
 * Returns an empty Rect when the text carries no positioned glyphs. This mirrors the advance-width +
 * linebox-height semantics that TextLayout uses to populate perTextBounds, so native-text export
 * (which cannot re-run layout on embedded glyph runs) reproduces the same box the interactive
 * renderer lays out. Bitmap-only glyphs without authored bounds retain their horizontal advance
 * span and return a zero height, allowing callers to combine the authoritative X position with a
 * separately shaped editable-text line box.
 */
Rect ComputeGlyphRunTextBounds(const Text& text);

/**
 * Returns the number of glyphs in `text` across all GlyphRuns. This is the index domain used by
 * TextModifier selectors, so it counts blank and missing glyphs too.
 */
size_t TextGlyphCount(const Text& text);

bool HasNonASCII(const std::string& str);

/**
 * Walks `utf8` codepoint by codepoint and invokes `visitor(uint32_t)` for each.
 * The visitor must return true to continue, false to stop. Skips trailing bytes
 * of a truncated multi-byte sequence (the source must end on a complete code
 * point boundary; if it does not, the trailing partial sequence is dropped).
 * Decoding logic is centralized here so DetectTextLang and HasRTLParagraphBase
 * share the same UTF-8 traversal — match their previous (loop-local) decoder
 * exactly, including the early-exit pattern callers expect. Visitor is taken by
 * forwarding reference so callers can pass either a named local or an rvalue
 * struct without wrapping; functor state stays observable through the lvalue
 * reference path used by the migrated callers.
 */
template <typename Visitor>
void IterateUTF8Codepoints(const std::string& utf8, Visitor&& visitor) {
  size_t i = 0;
  while (i < utf8.size()) {
    auto c = static_cast<unsigned char>(utf8[i]);
    uint32_t cp = 0;
    size_t bytes = 1;
    if (c < 0x80) {
      cp = c;
    } else if (c < 0xE0) {
      cp = c & 0x1Fu;
      bytes = 2;
    } else if (c < 0xF0) {
      cp = c & 0x0Fu;
      bytes = 3;
    } else {
      cp = c & 0x07u;
      bytes = 4;
    }
    if (i + bytes > utf8.size()) {
      break;
    }
    for (size_t k = 1; k < bytes; k++) {
      cp = (cp << 6) | (static_cast<unsigned char>(utf8[i + k]) & 0x3Fu);
    }
    i += bytes;
    if (!visitor(cp)) {
      return;
    }
  }
}

/**
 * Classifies a UTF-8 text run into an OOXML xml:lang tag. Returns "zh-CN" for
 * runs containing CJK code points, "he-IL" / "ar-SA" for runs containing
 * Hebrew / Arabic code points, and "en-US" otherwise. Scans in source order and
 * returns the first non-ASCII script encountered so mixed-script runs still pick
 * up a reasonable dominant language. PowerPoint paints a spellcheck squiggle
 * under any run whose declared language doesn't match its glyphs, so this
 * heuristic keeps the common cases free of red underlines without introducing a
 * dependency on a real language detector.
 */
std::string DetectTextLang(const std::string& utf8);

/**
 * Returns true when the UTF-8 text's paragraph base direction is right-to-left
 * per the Unicode Bidirectional Algorithm rules P2/P3: the direction is taken
 * from the first strong directional character (R, AL, or L). Text that contains
 * no strong directional character returns false (default LTR). Used by the PPT
 * exporter to emit pPr@rtl so PowerPoint runs UBA with the correct base
 * direction and reproduces the same visual ordering as the PAGX renderer.
 */
bool HasRTLParagraphBase(const std::string& utf8);

std::string UTF8ToUTF16BEHex(const std::string& utf8);

/**
 * Returns the effective width/height of a TextBox for typesetting and shape sizing, or NaN when
 * the axis has no valid size. A laid-out container TextBox returns the resolved frame size from
 * the layout pass (a legitimate 0 included), so dual-edge and percentage allocations are not
 * overridden by a lower priority authored width/height. A modifier-only TextBox keeps its authored
 * size as a measurement input, but an authored percentage or dual-edge constraint must have been
 * resolved by layout; otherwise that axis remains NaN. Callers must finish layout before using
 * the result for final output.
 */
float EffectiveTextBoxWidth(const TextBox* box);
float EffectiveTextBoxHeight(const TextBox* box);

/**
 * Builds TextLayoutParams from a TextBox's attributes with padding-adjusted content dimensions.
 */
TextLayoutParams MakeTextBoxParams(const TextBox* box);

/**
 * Builds TextLayoutParams from a standalone Text element's attributes.
 */
TextLayoutParams MakeStandaloneParams(const Text* text);

/**
 * Builds per-Text shaping attributes (text content, font, size, spacing, faux flags) from a Text
 * element's document fields. Used to feed the shaper without reading the Text node directly.
 */
TextGlyphParams MakeGlyphParams(const Text* text);

/** Copies source glyph attributes only after reserving their owned string storage. */
TextGlyphParams CopyGlyphParams(const TextGlyphParams& glyph);

/** Updates a string shaping attribute after reserving the complete replacement storage. */
bool SetGlyphParamsString(TextGlyphParams& glyph, const std::string& channel,
                          const std::string& value);

/**
 * Logical Start / End describe the *paragraph-relative* edges; the physical
 * visual edge a renderer should hit depends on the paragraph base direction
 * (UBA P2/P3). For RTL paragraphs Start sits on the visual right edge and End
 * on the visual left, so swap the two before mapping to the writer-specific
 * anchor / alignment representation. Center and Justify are direction-symmetric.
 * Shared by both the SVG and PPT exporters so logical-to-physical mapping
 * stays consistent across formats.
 */
inline TextAnchor ResolveLogicalAnchor(TextAnchor logical, bool rtl) {
  if (!rtl) {
    return logical;
  }
  if (logical == TextAnchor::Start) {
    return TextAnchor::End;
  }
  if (logical == TextAnchor::End) {
    return TextAnchor::Start;
  }
  return logical;
}

inline TextAlign ResolveLogicalAlign(TextAlign logical, bool rtl) {
  if (!rtl) {
    return logical;
  }
  if (logical == TextAlign::Start) {
    return TextAlign::End;
  }
  if (logical == TextAlign::End) {
    return TextAlign::Start;
  }
  return logical;
}

/**
 * Strips surrounding double-quote characters from a string.
 */
std::string StripQuotes(const std::string& s);

/**
 * Builds the styled typeface name shared by SVG (`font-family` attribute) and
 * PPT (`<a:latin>` typeface) — strips quotes and appends " Bold", " Italic", or
 * " Bold Italic" when `fontStyle` declares a real Bold / Italic face. Returns
 * an empty string when `fontFamily` is empty so callers can skip emission. The
 * suffix lets PowerPoint and Safari/Chromium/CoreText resolve the styled family
 * directly to the matching real face instead of synthesising bold/italic on top
 * of the regular face — see the comments at the call sites for the trade-off
 * against fontconfig-based renderers (LibreOffice, librsvg, Inkscape on Linux).
 */
inline std::string BuildStyledTypeface(const std::string& fontFamily,
                                       const std::string& fontStyle) {
  if (fontFamily.empty()) {
    return std::string();
  }
  bool hasRealBold = fontStyle.find("Bold") != std::string::npos;
  bool hasRealItalic = fontStyle.find("Italic") != std::string::npos;
  std::string typeface = StripQuotes(fontFamily);
  if (hasRealBold && hasRealItalic) {
    typeface += " Bold Italic";
  } else if (hasRealBold) {
    typeface += " Bold";
  } else if (hasRealItalic) {
    typeface += " Italic";
  }
  return typeface;
}

}  // namespace pagx
