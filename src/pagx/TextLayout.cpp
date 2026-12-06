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

#include "TextLayout.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include "LayoutContext.h"
#include "TextLayoutParams.h"
#include "base/utils/MathUtil.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/BidiResolver.h"
#include "renderer/LineBreaker.h"
#include "renderer/PunctuationSquash.h"
#include "renderer/TextShaper.h"
#include "renderer/VerticalTextUtils.h"
#include "tgfx/core/Font.h"
#include "tgfx/core/PathEffect.h"
#include "tgfx/core/TextBlob.h"
#include "tgfx/core/UTF.h"

namespace pagx {

using pag::DegreesToRadians;
using pag::FloatNearlyEqual;

static tgfx::Matrix ComputeGroupMatrix(const Group* group) {
  auto matrix = tgfx::Matrix::I();
  matrix.postTranslate(-group->anchor.x, -group->anchor.y);
  matrix.postScale(group->scale.x, group->scale.y);
  if (group->skew != 0.0f) {
    float skewRad = DegreesToRadians(-group->skew);
    float axisRad = DegreesToRadians(group->skewAxis);
    float u = cosf(axisRad);
    float v = sinf(axisRad);
    float w = tanf(skewRad);
    tgfx::Matrix temp = {};
    temp.setAll(u, -v, 0, v, u, 0);
    matrix.postConcat(temp);
    temp.setAll(1, w, 0, 0, 1, 0);
    matrix.postConcat(temp);
    temp.setAll(u, v, 0, -v, u, 0);
    matrix.postConcat(temp);
  }
  matrix.postRotate(group->rotation);
  auto pos = group->renderPosition();
  matrix.postTranslate(pos.x, pos.y);
  return matrix;
}

static bool CompareByCluster(const ShapedGlyph& a, const ShapedGlyph& b) {
  return a.cluster < b.cluster;
}

// Returns true when the typeface's own style already provides an italic/oblique slant. fauxItalic
// is a synthesis axis meant for upright faces only: applying it on top of a real italic design
// double-slants the glyphs, both when embedding glyph paths and when rendering.
static bool TypefaceHasItalicSlant(const std::shared_ptr<tgfx::Typeface>& typeface) {
  if (typeface == nullptr) {
    return false;
  }
  auto style = typeface->fontStyle();
  for (auto& c : style) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return style.find("italic") != std::string::npos || style.find("oblique") != std::string::npos;
}

static size_t DecodeUTF8Char(const char* data, size_t remaining, int32_t* unichar) {
  const char* ptr = data;
  const char* end = data + remaining;
  int32_t ch = tgfx::UTF::NextUTF8(&ptr, end);
  if (ch < 0) {
    return 0;
  }
  *unichar = ch;
  return static_cast<size_t>(ptr - data);
}

// Build context that maintains state during text layout
class TextLayoutContext {
 public:
  explicit TextLayoutContext(LayoutContext* context) : layoutContext_(context) {
  }

  friend class TextLayout;

 private:
  // Single glyph information for multi-line layout.
  struct GlyphInfo {
    tgfx::GlyphID glyphID = 0;
    tgfx::Font font = {};
    float advance = 0;
    // The advance the glyph actually occupies after CJK punctuation squash. Squash shrinks the
    // space next to a punctuation glyph without changing `advance`, which line breaking and
    // justification are computed from. Measured bounds have to use this one so that a text block
    // measures exactly as wide as its squashed line.
    float squashedAdvance = 0;
    float xPosition = 0;
    int32_t unichar = 0;
    float fontSize = 0;
    float ascent = 0;
    float descent = 0;
    float fontLineHeight = 0;
    float letterSpacing = 0;
    Text* sourceText = nullptr;
    uint32_t cluster = 0;
    float xOffset = 0;
    float yOffset = 0;
    uint8_t bidiLevel = 0;
  };

  struct LineInfo {
    std::vector<GlyphInfo> glyphs = {};
    float width = 0;
    float maxAscent = 0;
    float maxDescent = 0;
    float maxLineHeight = 0;
    float metricsHeight = 0;
    float roundingRatio = 1.0f;
    // True when the line ends with a forced break, i.e. the next line starts a new paragraph.
    bool endsWithForcedBreak = false;
  };

  // Vertical glyph group with layout metrics. Usually contains a single glyph, but consecutive
  // rotated-group characters (Latin letters, digits, etc.) are collected into one group and rendered
  // as a horizontal run rotated 90 degrees (tate-chu-yoko).
  struct VerticalGlyphInfo {
    std::vector<GlyphInfo> glyphs = {};
    VerticalOrientation orientation = VerticalOrientation::Upright;
    float height = 0;
    float width = 0;
    float leadingSquash = 0;
    bool canBreakBefore = false;
  };

  // Column of vertical text, containing glyphs arranged top to bottom.
  struct ColumnInfo {
    std::vector<VerticalGlyphInfo> glyphs = {};
    float height = 0;
    float maxColumnWidth = 0;
    // True when the column ends with a forced break, i.e. the next column starts a new paragraph.
    bool endsWithForcedBreak = false;
  };

  // Shaped text information for a single Text element.
  struct ShapedInfo {
    Text* text = nullptr;
    float totalWidth = 0;
    std::vector<GlyphInfo> allGlyphs = {};
    bool paragraphRTL = false;
  };

  // A segment of text split by newlines and tabs for shaping.
  struct TextSegment {
    size_t start = 0;
    size_t length = 0;
    bool isNewline = false;
    bool isTab = false;
    uint8_t bidiLevel = 0;
  };

  // Returns font metrics with browser-compatible adjustments applied. On macOS, Chromium and Safari
  // increase the ascent of Helvetica, Times, and Courier by 15% of (ascent + descent) to align
  // their vertical metrics with the Microsoft counterparts (Arial, Times New Roman, Courier New)
  // that are the de facto web standard. Without this adjustment, text in these fonts appears
  // shifted upward within the linebox compared to browser rendering.
  // Reference: https://issues.chromium.org/issues/41150386
  static tgfx::FontMetrics GetFontMetrics(const tgfx::Font& font) {
    auto metrics = font.getMetrics();
#ifdef __APPLE__
    auto typeface = font.getTypeface();
    if (typeface != nullptr) {
      auto family = typeface->fontFamily();
      if (family == "Helvetica" || family == "Times" || family == "Courier") {
        float ascent = roundf(fabsf(metrics.ascent));
        float descent = roundf(metrics.descent);
        float adjustment = floorf((ascent + descent) * 0.15f + 0.5f);
        metrics.ascent -= adjustment;
      }
    }
#endif
    return metrics;
  }

  // Splits a text range into segments by newlines and tabs, appending to the output vector.
  static void SplitTextSegments(const std::string& content, size_t rangeStart, size_t rangeLength,
                                uint8_t bidiLevel, std::vector<TextSegment>& segments) {
    size_t rangeEnd = rangeStart + rangeLength;
    size_t pos = rangeStart;
    while (pos < rangeEnd) {
      int32_t ch = 0;
      size_t charLen = DecodeUTF8Char(content.data() + pos, rangeEnd - pos, &ch);
      if (charLen == 0) {
        pos++;
        continue;
      }
      if (ch == '\n') {
        TextSegment seg = {};
        seg.start = pos;
        seg.length = charLen;
        seg.isNewline = true;
        segments.push_back(seg);
        pos += charLen;
      } else if (ch == '\t') {
        TextSegment seg = {};
        seg.start = pos;
        seg.length = charLen;
        seg.isTab = true;
        segments.push_back(seg);
        pos += charLen;
      } else {
        size_t segStart = pos;
        pos += charLen;
        while (pos < rangeEnd) {
          int32_t nextCh = 0;
          size_t nextLen = DecodeUTF8Char(content.data() + pos, rangeEnd - pos, &nextCh);
          if (nextLen == 0) {
            pos++;
            break;
          }
          if (nextCh == '\n' || nextCh == '\t') {
            break;
          }
          pos += nextLen;
        }
        TextSegment seg = {};
        seg.start = segStart;
        seg.length = pos - segStart;
        seg.bidiLevel = bidiLevel;
        segments.push_back(seg);
      }
    }
  }

  static GlyphInfo CreateNewlineGlyph(Text* text, const tgfx::Font& font) {
    auto metrics = GetFontMetrics(font);
    GlyphInfo gi = {};
    gi.unichar = '\n';
    gi.fontSize = font.getSize();
    gi.ascent = metrics.ascent;
    gi.descent = metrics.descent;
    gi.fontLineHeight = std::max(0.0f, fabsf(metrics.ascent) + metrics.descent + metrics.leading);
    gi.sourceText = text;
    return gi;
  }

  static GlyphInfo CreateTabGlyph(Text* text, const tgfx::Font& font, float tabWidth,
                                  float xPosition) {
    float nextTabStop = 0;
    if (tabWidth > 0) {
      nextTabStop = ceilf((xPosition + 1.0f) / tabWidth) * tabWidth;
    }
    float tabAdvance = nextTabStop - xPosition;
    if (tabAdvance < 0) {
      tabAdvance = 0;
    }
    auto metrics = GetFontMetrics(font);
    GlyphInfo gi = {};
    gi.unichar = '\t';
    gi.advance = tabAdvance;
    gi.xPosition = xPosition;
    gi.fontSize = font.getSize();
    gi.ascent = metrics.ascent;
    gi.descent = metrics.descent;
    gi.fontLineHeight = std::max(0.0f, fabsf(metrics.ascent) + metrics.descent + metrics.leading);
    gi.sourceText = text;
    return gi;
  }

  static void CollectTextElementsWithMatrices(const std::vector<Element*>& elements,
                                              std::vector<Text*>& outText,
                                              std::vector<tgfx::Matrix>& outMatrices,
                                              const tgfx::Matrix& parentMatrix) {
    for (auto* element : elements) {
      if (element->nodeType() == NodeType::Text) {
        auto* text = static_cast<Text*>(element);
        auto textMatrix = parentMatrix;
        textMatrix.postTranslate(text->position.x, text->position.y);
        outText.push_back(text);
        outMatrices.push_back(textMatrix);
      } else if (element->nodeType() == NodeType::Group ||
                 element->nodeType() == NodeType::TextBox) {
        auto* group = static_cast<Group*>(element);
        auto groupMatrix = parentMatrix;
        groupMatrix.preConcat(ComputeGroupMatrix(group));
        CollectTextElementsWithMatrices(group->elements, outText, outMatrices, groupMatrix);
      }
    }
  }

  // Legacy box typesetting metrics (spec 6.5.6 Typesetting legacy).
  struct LegacyBoxMetrics {
    bool active = false;
    float pitch = 0.0f;
    float firstBaseline = 0.0f;
  };

  // Runs the legacy sizing pass: derives the fixed pitch and font box from the glyph metrics,
  // shrinks the font one pixel at a time until every line fits, then positions the first baseline
  // (or centers the block by line slots). Vertical mode lays the text out in the legacy frame
  // rotated by 90 degrees: the inline extent is the box height, the block extent is the box width,
  // and firstBaseLine is the distance from the box's right edge. Re-shapes allGlyphs when the font
  // shrinks.
  void PrepareLegacyBox(const std::vector<TextElement>& textElements, TextLayoutParams* params,
                        std::vector<GlyphInfo>* allGlyphs, bool* paragraphRTL,
                        LegacyBoxMetrics* metrics) {
    float fontSize = 0.0f;
    for (const auto& element : textElements) {
      if (!element.glyph.text.empty()) {
        fontSize = element.glyph.fontSize * params->textScale;
        break;
      }
    }
    if (fontSize <= 0.0f || allGlyphs->empty()) {
      return;
    }
    float minAscent = 0.0f;
    float maxDescent = 0.0f;
    for (const auto& glyph : *allGlyphs) {
      minAscent = std::min(minAscent, glyph.ascent);
      maxDescent = std::max(maxDescent, glyph.descent);
    }
    if (maxDescent - minAscent <= 0.0f) {
      return;
    }
    auto fontLineHeight = fontSize * 1.2f;
    auto fontBottom = (maxDescent / (maxDescent - minAscent)) * fontLineHeight;
    auto fontTop = fontBottom - fontLineHeight;
    auto pitch = params->lineHeight > 0.0f ? params->lineHeight : roundf(fontLineHeight);
    if (pitch <= 0.0f) {
      return;
    }
    auto vertical = params->writingMode == WritingMode::Vertical;
    float blockExtent = vertical ? params->boxWidth : params->boxHeight;
    auto firstBaseline = std::isnan(params->firstBaseLine) ? 0.0f : params->firstBaseLine;
    auto slots = static_cast<int>(floorf((blockExtent - firstBaseline) / pitch)) + 1;
    if (slots < 1) {
      slots = 1;
    }
    auto visibleTop = firstBaseline + fontTop;
    auto visibleBottom = firstBaseline + pitch * static_cast<float>(slots - 1) + fontBottom;
    // Every advance scales uniformly, so probing with the inline extent divided by the candidate
    // scale yields the same breaks as laying out the shrunk text.
    auto scale = 1.0f;
    int totalLines = 0;
    auto size = fontSize;
    while (size > 5.0f) {
      scale = size / fontSize;
      auto probe = *params;
      if (vertical) {
        probe.boxHeight = params->boxHeight / scale;
      } else {
        probe.boxWidth = params->boxWidth / scale;
      }
      auto probeLineCount = vertical ? layoutColumns(*allGlyphs, probe, true).size()
                                     : layoutLines(*allGlyphs, probe, true).size();
      auto baseline = visibleTop - fontTop * scale;
      bool canFit = true;
      for (size_t i = 0; i < probeLineCount; i++) {
        if (baseline + fontBottom * scale > visibleBottom || baseline > blockExtent) {
          canFit = false;
          break;
        }
        baseline += pitch * scale;
      }
      if (canFit) {
        totalLines = static_cast<int>(probeLineCount);
        break;
      }
      size -= 1.0f;
    }
    if (totalLines == 0) {
      return;
    }
    if (scale < 1.0f) {
      shapeElements(textElements, *params, params->textScale * scale, allGlyphs, paragraphRTL);
      metrics->firstBaseline = visibleTop - fontTop * scale;
      if (totalLines == 1) {
        metrics->firstBaseline += (1.0f - scale) * 0.5f * pitch;
      }
      metrics->pitch = pitch * scale;
    } else {
      metrics->firstBaseline = firstBaseline;
      metrics->pitch = pitch;
      if (totalLines < slots) {
        metrics->firstBaseline += static_cast<float>(slots - totalLines) * pitch * 0.5f;
      }
    }
    if (vertical) {
      // The vertical builder positions the first column from this distance to the box's right
      // edge; horizontal baselines are consumed straight from the metrics.
      params->firstBaseLine = metrics->firstBaseline;
    }
    metrics->active = true;
  }

  // Shapes every Text element and concatenates the glyphs for unified layout within the TextBox.
  void shapeElements(const std::vector<TextElement>& textElements, const TextLayoutParams& params,
                     float textScale, std::vector<GlyphInfo>* allGlyphs, bool* paragraphRTL) {
    allGlyphs->clear();
    size_t estimatedGlyphCount = 0;
    for (const auto& element : textElements) {
      estimatedGlyphCount += element.glyph.text.size();
    }
    allGlyphs->reserve(estimatedGlyphCount);
    float totalWidth = 0;
    bool directionResolved = false;
    for (const auto& element : textElements) {
      auto* text = element.node;
      glyphContent_[text] = element.glyph.text;
      ShapedInfo info = {};
      info.text = text;
      if (!element.glyph.text.empty()) {
        // Box text keeps the HarfBuzz advances: the legacy box renderer's shrink-to-fit already
        // matches through the TextBox runtime path, and swapping in hinted advances shifts the
        // rendered line by a pixel there. Point text has no box pass, so hinted advances (what
        // the legacy layout and renderer use) are needed to match it.
        bool legacyAdvance = params.typesetting == Typesetting::Legacy &&
                             (std::isnan(params.boxWidth) || params.legacyPathText);
        shapeText(text, element.glyph, info, params.writingMode == WritingMode::Vertical, textScale,
                  legacyAdvance);
        if (!directionResolved) {
          *paragraphRTL = info.paragraphRTL;
          directionResolved = true;
        }
      }
      for (auto& g : info.allGlyphs) {
        if (g.unichar != '\n') {
          g.xPosition += totalWidth;
        }
      }
      allGlyphs->insert(allGlyphs->end(), info.allGlyphs.begin(), info.allGlyphs.end());
      totalWidth += info.totalWidth;
    }
  }

  TextLayoutResult processTextWithLayout(const std::vector<TextElement>& textElements,
                                         const TextLayoutParams& params) {
    std::vector<GlyphInfo> allGlyphs = {};
    bool paragraphRTL = false;
    shapeElements(textElements, params, params.textScale, &allGlyphs, &paragraphRTL);
    TextLayoutResult result = {};
    if (allGlyphs.empty()) {
      return result;
    }
    // Legacy box typesetting sizes the text before the layout branches (spec 6.5.6 Typesetting):
    // the scale it finds re-shapes the glyphs and the metrics it derives place the baselines.
    TextLayoutParams layoutParams = params;
    LegacyBoxMetrics legacy = {};
    // Legacy typesetting also applies to point text: the legacy renderer never compresses CJK
    // punctuation and always lays glyphs out in logical order, while the box-only behaviors
    // (fixed pitch, shrink-to-fit, slot centering) need a concrete box size.
    bool legacyTypesetting = params.typesetting == Typesetting::Legacy;
    if (legacyTypesetting && !std::isnan(params.boxWidth) && !std::isnan(params.boxHeight)) {
      PrepareLegacyBox(textElements, &layoutParams, &allGlyphs, &paragraphRTL, &legacy);
    }
    const auto& layout = layoutParams;
    if (layout.writingMode == WritingMode::Vertical) {
      auto columns = layoutColumns(allGlyphs, layout, legacyTypesetting);
      if (legacy.active) {
        // Legacy column spacing is the fixed line pitch, not the natural column width.
        for (auto& column : columns) {
          column.maxColumnWidth = legacy.pitch;
        }
      }
      buildTextBlobVertical(layout, columns, result, legacy);
      float totalColumnWidth = 0;
      float maxColumnHeight = 0;
      for (auto& col : columns) {
        totalColumnWidth += col.maxColumnWidth;
        maxColumnHeight = std::max(maxColumnHeight, col.height);
      }
      // Compute anchor offset for standalone Text in vertical mode (no explicit box).
      float anchorY = 0;
      if (std::isnan(layout.boxHeight)) {
        switch (layout.textAlign) {
          case TextAlign::Start:
            break;
          case TextAlign::Center:
            anchorY = -maxColumnHeight / 2;
            break;
          case TextAlign::End:
            anchorY = -maxColumnHeight;
            break;
          default:
            break;
        }
      }
      result.bounds = Rect::MakeXYWH(0, anchorY, totalColumnWidth, maxColumnHeight);
    } else {
      auto lines = layoutLines(allGlyphs, layout, legacyTypesetting);
      buildTextBlobWithLayout(layout, lines, result, paragraphRTL, legacy);
      float maxLineWidth = 0;
      float totalHeight = 0;
      for (auto& line : lines) {
        maxLineWidth = std::max(maxLineWidth, line.width);
        totalHeight += line.maxLineHeight;
      }
      // Compute anchor offset for standalone Text (no explicit box) so bounds reflect
      // the text origin based on textAlign. When boxWidth is set, bounds start at (0,0).
      float anchorX = 0;
      if (std::isnan(layout.boxWidth)) {
        switch (layout.textAlign) {
          case TextAlign::Start:
            break;
          case TextAlign::Center:
            anchorX = -maxLineWidth / 2;
            break;
          case TextAlign::End:
            anchorX = -maxLineWidth;
            break;
          default:
            break;
        }
      }
      result.bounds = Rect::MakeXYWH(anchorX, 0, maxLineWidth, totalHeight);
    }
    // Build layoutGlyphRuns from positioned glyph data, grouping consecutive same-font glyphs.
    BuildLayoutGlyphRuns(result);
    return result;
  }

  void shapeText(Text* text, const TextGlyphParams& glyph, ShapedInfo& info, bool vertical = false,
                 float textScale = 1.0f, bool legacyAdvance = false) {
    auto primaryTypeface = findTypeface(glyph.fontFamily, glyph.fontStyle);

    // When the primary typeface is not found, find a fallback typeface for font metrics used by
    // special characters (newline, tab) that do not go through per-character glyph fallback.
    auto metricsTypeface = primaryTypeface;
    if (metricsTypeface == nullptr && layoutContext_ != nullptr) {
      metricsTypeface = layoutContext_->fallbackTypeface('A', nullptr);
    }

    float effectiveFontSize = glyph.fontSize * textScale;
    bool typefaceIsItalic = TypefaceHasItalicSlant(primaryTypeface);
    tgfx::Font primaryFont(primaryTypeface, effectiveFontSize);
    primaryFont.setFauxBold(glyph.fauxBold);
    primaryFont.setFauxItalic(glyph.fauxItalic && !typefaceIsItalic);
    tgfx::Font metricsFont(metricsTypeface, effectiveFontSize);
    metricsFont.setFauxBold(glyph.fauxBold);
    metricsFont.setFauxItalic(glyph.fauxItalic && !typefaceIsItalic);
    float currentX = 0;
    const std::string& content = glyph.text;
    // Legacy point text mirrors the legacy text renderer: tracking rounds to whole pixels and is
    // scaled afterwards, and per-glyph advances come from the hinted font rather than HarfBuzz,
    // so fractional advances do not accumulate along a line.
    float tracking = glyph.tracking * glyph.fontSize / 1000.0f;
    if (legacyAdvance) {
      tracking = roundf(tracking);
    }
    float effectiveLetterSpacing = (glyph.letterSpacing + tracking) * textScale;
    bool hasLetterSpacing = !FloatNearlyEqual(effectiveLetterSpacing, 0.0f);

    // Collect newline and tab positions, then shape non-special segments.
    std::vector<TextSegment> segments = {};

    // Use BiDi resolver to split text into directional runs, then further split by newlines/tabs.
    auto bidiResult = BidiResolver::Resolve(content);
    info.paragraphRTL = bidiResult.isRTL;
    for (auto& run : bidiResult.runs) {
      SplitTextSegments(content, run.start, run.length, run.level, segments);
    }

    std::shared_ptr<tgfx::Typeface> currentTypeface = nullptr;
    float tabWidth = effectiveFontSize * 4;

    for (auto& seg : segments) {
      if (seg.isNewline) {
        info.allGlyphs.push_back(CreateNewlineGlyph(text, metricsFont));
        currentX = 0;
        currentTypeface = nullptr;
        continue;
      }

      if (seg.isTab) {
        auto tabGlyph = CreateTabGlyph(text, metricsFont, tabWidth, currentX);
        currentX += tabGlyph.advance;
        info.allGlyphs.push_back(std::move(tabGlyph));
        currentTypeface = nullptr;
        continue;
      }

      // Shape this text segment with HarfBuzz.
      auto substring = content.substr(seg.start, seg.length);
      bool rtl = seg.bidiLevel & 1;
      auto shapedGlyphs = TextShaper::Shape(substring, primaryFont, *layoutContext_, vertical, rtl);

      // HarfBuzz returns RTL glyphs in visual order (left-to-right). Sort them by cluster
      // to restore logical order so that allGlyphs is always in logical order. Simple reverse
      // is insufficient because HarfBuzz places neutral characters (spaces, punctuation) at
      // visual positions that don't correspond to a simple reversal of the logical sequence.
      // Visual reordering is done later via the UAX#9 L2 algorithm when building the TextBlob.
      if (rtl) {
        std::sort(shapedGlyphs.begin(), shapedGlyphs.end(), CompareByCluster);
      }

      for (auto& sg : shapedGlyphs) {
        if (sg.glyphID == 0) {
          continue;
        }

        auto glyphTypeface = sg.font.getTypeface();
        if (currentTypeface == nullptr || glyphTypeface != currentTypeface) {
          currentTypeface = glyphTypeface;
        }

        auto metrics = GetFontMetrics(sg.font);
        // Decode the unichar at this cluster position for line breaking and other logic.
        int32_t unichar = 0;
        size_t clusterByteOffset = seg.start + sg.cluster;
        if (clusterByteOffset < content.size()) {
          DecodeUTF8Char(content.data() + clusterByteOffset, content.size() - clusterByteOffset,
                         &unichar);
        }

        // Legacy glyphs are shaped at the authored font size and their advances scaled by the
        // typesetting factor afterwards, so the hinted advance must come from a full-size font;
        // measuring at the already-scaled size would pick a different shrink step.
        auto advance = sg.xAdvance;
        if (legacyAdvance && !vertical) {
          tgfx::Font legacyFont(sg.font.getTypeface(), glyph.fontSize);
          legacyFont.setFauxBold(glyph.fauxBold);
          legacyFont.setFauxItalic(glyph.fauxItalic);
          advance = legacyFont.getAdvance(sg.glyphID) * textScale;
        }
        GlyphInfo gi = {};
        gi.glyphID = sg.glyphID;
        gi.font = sg.font;
        gi.advance = advance;
        gi.squashedAdvance = advance;
        gi.xPosition = currentX;
        gi.unichar = unichar;
        gi.fontSize = effectiveFontSize;
        gi.ascent = metrics.ascent;
        gi.descent = metrics.descent;
        gi.fontLineHeight =
            std::max(0.0f, fabsf(metrics.ascent) + metrics.descent + metrics.leading);
        gi.sourceText = text;
        gi.cluster = static_cast<uint32_t>(seg.start) + sg.cluster;
        gi.xOffset = sg.xOffset;
        gi.yOffset = sg.yOffset;
        gi.letterSpacing = effectiveLetterSpacing;
        gi.bidiLevel = seg.bidiLevel;
        info.allGlyphs.push_back(gi);

        currentX += advance + effectiveLetterSpacing;
      }
    }

    // Remove the extra letterSpacing after the last glyph.
    if (hasLetterSpacing && currentX > 0) {
      currentX -= effectiveLetterSpacing;
    }
    info.totalWidth = currentX;
  }

  std::vector<LineInfo> layoutLines(const std::vector<GlyphInfo>& allGlyphs,
                                    const TextLayoutParams& params,
                                    bool legacyTypesetting = false) {
    std::vector<LineInfo> lines = {};
    lines.emplace_back();
    auto* currentLine = &lines.back();
    float currentLineWidth = 0;
    int lastBreakIndex = -1;
    bool doWrap = params.wordWrap && !std::isnan(params.boxWidth) && params.boxWidth > 0;
    // Tracks the fontLineHeight of the \n that created the current line.
    // Used as the fallback height for empty lines (e.g. consecutive \n\n).
    float pendingNewlineFontLineHeight = 0.0f;

    for (size_t i = 0; i < allGlyphs.size(); i++) {
      auto& glyph = allGlyphs[i];

      if (glyph.unichar == '\n') {
        currentLine->endsWithForcedBreak = true;
        FinishLine(currentLine, params.lineHeight, pendingNewlineFontLineHeight);
        lines.emplace_back();
        currentLine = &lines.back();
        currentLineWidth = 0;
        lastBreakIndex = -1;
        pendingNewlineFontLineHeight = glyph.fontLineHeight;
        continue;
      }

      float letterSpacing = glyph.letterSpacing;
      // Legacy breaking is greedy per glyph: a line ends right after the glyph whose successor no
      // longer fits, ignoring word boundaries and punctuation rules.
      if (legacyTypesetting) {
        GlyphInfo adjusted = glyph;
        adjusted.xPosition = currentLineWidth;
        currentLine->glyphs.push_back(adjusted);
        currentLineWidth += glyph.advance + letterSpacing;
        float nextAdvance = i + 1 < allGlyphs.size() ? allGlyphs[i + 1].advance : 0.0f;
        if (doWrap && i + 1 < allGlyphs.size() &&
            currentLineWidth + letterSpacing + nextAdvance > params.boxWidth) {
          FinishLine(currentLine, params.lineHeight, 0.0f);
          lines.emplace_back();
          currentLine = &lines.back();
          currentLineWidth = 0;
        }
        continue;
      }
      float glyphEndX = currentLineWidth + glyph.advance;

      // CSS hanging whitespace rule: a trailing space/tab at end of line does NOT trigger wrap
      // even when it exceeds boxWidth. The wrap only fires when the next non-whitespace glyph
      // pushes the line past boxWidth. Matches Chromium / WebKit / Gecko behaviour so HTML
      // exporter output aligns with PAGX native rendering without any browser-specific
      // workarounds. U+3000 (CJK IDEOGRAPHIC SPACE) is excluded because CSS treats it as a
      // regular glyph that *does* contribute to overflow.
      bool currentIsHangableWhitespace = (glyph.unichar == ' ' || glyph.unichar == '\t');

      // Auto-wrap check
      if (doWrap && !currentLine->glyphs.empty() && glyphEndX > params.boxWidth &&
          !currentIsHangableWhitespace) {
        if (lastBreakIndex >= 0) {
          // Split at break point: move glyphs after lastBreakIndex to new line
          std::vector<GlyphInfo> overflow(currentLine->glyphs.begin() + lastBreakIndex + 1,
                                          currentLine->glyphs.end());
          currentLine->glyphs.resize(lastBreakIndex + 1);
          // Trim trailing whitespace from current line
          while (!currentLine->glyphs.empty() &&
                 LineBreaker::IsWhitespace(currentLine->glyphs.back().unichar)) {
            currentLine->glyphs.pop_back();
          }
          FinishLine(currentLine, params.lineHeight, 0.0f);
          lines.emplace_back();
          currentLine = &lines.back();
          // Skip leading whitespace in overflow
          size_t skipCount = 0;
          while (skipCount < overflow.size() &&
                 LineBreaker::IsWhitespace(overflow[skipCount].unichar)) {
            skipCount++;
          }
          // Recalculate positions for overflow glyphs
          currentLineWidth = 0;
          for (size_t j = skipCount; j < overflow.size(); j++) {
            overflow[j].xPosition = currentLineWidth;
            float ls = overflow[j].letterSpacing;
            currentLineWidth += overflow[j].advance + ls;
            currentLine->glyphs.push_back(overflow[j]);
          }
          // Add current glyph
          GlyphInfo adjusted = glyph;
          adjusted.xPosition = currentLineWidth;
          currentLineWidth += glyph.advance + letterSpacing;
          currentLine->glyphs.push_back(adjusted);
          // Re-scan break opportunities among glyphs on the new line.
          lastBreakIndex = -1;
          for (size_t j = 0; j + 1 < currentLine->glyphs.size(); j++) {
            auto& prev = currentLine->glyphs[j];
            auto& next = currentLine->glyphs[j + 1];
            bool sameCluster =
                (prev.cluster != 0 || next.cluster != 0) && prev.cluster == next.cluster;
            if (!sameCluster && LineBreaker::CanBreakBetween(prev.unichar, next.unichar)) {
              lastBreakIndex = static_cast<int>(j);
            }
          }
          // Also check break between the last glyph and the next unprocessed glyph.
          if (i + 1 < allGlyphs.size() && allGlyphs[i + 1].unichar != '\n') {
            bool sameCluster = (glyph.cluster != 0 || allGlyphs[i + 1].cluster != 0) &&
                               glyph.cluster == allGlyphs[i + 1].cluster;
            if (!sameCluster &&
                LineBreaker::CanBreakBetween(glyph.unichar, allGlyphs[i + 1].unichar)) {
              lastBreakIndex = static_cast<int>(currentLine->glyphs.size()) - 1;
            }
          }
          continue;
        } else {
          // No break point found - force break before current glyph
          if (!currentLine->glyphs.empty()) {
            FinishLine(currentLine, params.lineHeight, 0.0f);
            lines.emplace_back();
            currentLine = &lines.back();
          }
          GlyphInfo adjusted = glyph;
          adjusted.xPosition = 0;
          currentLine->glyphs.push_back(adjusted);
          currentLineWidth = glyph.advance + letterSpacing;
        }
        lastBreakIndex = -1;
        continue;
      }

      GlyphInfo adjusted = glyph;
      adjusted.xPosition = currentLineWidth;
      currentLine->glyphs.push_back(adjusted);
      currentLineWidth += glyph.advance + letterSpacing;

      // Update break opportunity
      if (i + 1 < allGlyphs.size() && allGlyphs[i + 1].unichar != '\n') {
        // Cluster-aware breaking: never break within the same HarfBuzz cluster.
        bool sameCluster = (glyph.cluster != 0 || allGlyphs[i + 1].cluster != 0) &&
                           glyph.cluster == allGlyphs[i + 1].cluster;
        if (!sameCluster && LineBreaker::CanBreakBetween(glyph.unichar, allGlyphs[i + 1].unichar)) {
          lastBreakIndex = static_cast<int>(currentLine->glyphs.size()) - 1;
        }
      }
    }

    FinishLine(currentLine, params.lineHeight, pendingNewlineFontLineHeight);

    // Legacy typesetting packs punctuation with its own per-glyph metrics; the box's squash rules
    // do not apply there.
    if (!legacyTypesetting) {
      ApplyPunctuationSquashToLines(lines);
    }

    return lines;
  }

  static void ApplyPunctuationSquashToLines(std::vector<LineInfo>& lines) {
    for (auto& line : lines) {
      if (line.glyphs.empty()) {
        continue;
      }

      auto glyphCount = line.glyphs.size();
      // Leading squash removes whitespace before the glyph face (Opening punctuation).
      // Trailing squash removes whitespace after the glyph face (Closing punctuation).
      std::vector<float> leadingSquash(glyphCount, 0);
      std::vector<float> trailingSquash(glyphCount, 0);

      // Line-start squash: remove leading whitespace of the first non-whitespace glyph.
      // Only Opening punctuation has leading whitespace.
      for (size_t i = 0; i < glyphCount; i++) {
        if (LineBreaker::IsWhitespace(line.glyphs[i].unichar)) {
          continue;
        }
        float fraction = PunctuationSquash::GetLineStartSquash(line.glyphs[i].unichar);
        leadingSquash[i] = line.glyphs[i].advance * fraction;
        break;
      }

      // Line-end squash: remove trailing whitespace of the last non-whitespace glyph.
      // Only Closing punctuation has trailing whitespace.
      for (int i = static_cast<int>(glyphCount) - 1; i >= 0; i--) {
        if (LineBreaker::IsWhitespace(line.glyphs[i].unichar)) {
          continue;
        }
        float fraction = PunctuationSquash::GetLineEndSquash(line.glyphs[i].unichar);
        trailingSquash[i] = line.glyphs[i].advance * fraction;
        break;
      }

      // Adjacent punctuation squash. The squash type depends on where each character's internal
      // whitespace is:
      //   - Opening punctuation: whitespace on the leading (left) side
      //   - Closing punctuation: whitespace on the trailing (right) side
      //   - MiddleDot: whitespace on both sides
      // prevSquash removes the trailing whitespace of prevChar.
      // nextSquash removes the leading whitespace of nextChar.
      for (size_t i = 0; i + 1 < glyphCount; i++) {
        auto result = PunctuationSquash::GetAdjacentSquash(line.glyphs[i].unichar,
                                                           line.glyphs[i + 1].unichar);
        if (result.prevSquash > 0) {
          float amount = line.glyphs[i].advance * result.prevSquash;
          // Both Opening (leading whitespace mapped to trailing squash) and Closing/MiddleDot
          // (trailing whitespace) reduce the effective advance via trailingSquash.
          if (amount > trailingSquash[i]) {
            trailingSquash[i] = amount;
          }
        }
        if (result.nextSquash > 0) {
          float amount = line.glyphs[i + 1].advance * result.nextSquash;
          // All categories (Opening, Closing, MiddleDot) remove leading whitespace of nextChar.
          if (amount > leadingSquash[i + 1]) {
            leadingSquash[i + 1] = amount;
          }
        }
      }

      // Recalculate positions with squash applied.
      // Leading squash shifts the glyph's xPosition backward (removes space before the glyph).
      // Trailing squash reduces the effective advance (removes space after the glyph).
      float xPos = 0;
      for (size_t i = 0; i < glyphCount; i++) {
        line.glyphs[i].xPosition = xPos - leadingSquash[i];
        float effectiveAdvance = line.glyphs[i].advance - leadingSquash[i] - trailingSquash[i];
        line.glyphs[i].squashedAdvance = effectiveAdvance;
        float ls = line.glyphs[i].letterSpacing;
        xPos += effectiveAdvance + ls;
      }

      // Recalculate line width.
      if (!line.glyphs.empty()) {
        auto& lastGlyph = line.glyphs.back();
        float lastEffectiveAdvance =
            lastGlyph.advance - leadingSquash[glyphCount - 1] - trailingSquash[glyphCount - 1];
        line.width = lastGlyph.xPosition + leadingSquash[glyphCount - 1] + lastEffectiveAdvance;
      }
    }
  }

  static void FinishLine(LineInfo* line, float lineHeight, float newlineFontLineHeight) {
    if (line->glyphs.empty()) {
      // Empty line from line breaks: use the newline font metrics for height.
      if (lineHeight > 0) {
        line->maxLineHeight = lineHeight;
        line->roundingRatio = 1.0f;
      } else if (newlineFontLineHeight > 0) {
        line->maxLineHeight = roundf(newlineFontLineHeight);
        line->roundingRatio = line->maxLineHeight / newlineFontLineHeight;
      }
      return;
    }
    auto& lastGlyph = line->glyphs.back();
    line->width = lastGlyph.xPosition + lastGlyph.advance;
    float maxAscent = 0;
    float maxDescent = 0;
    float maxFontLineHeight = 0;
    for (auto& g : line->glyphs) {
      float absAscent = fabsf(g.ascent);
      if (absAscent > maxAscent) {
        maxAscent = absAscent;
      }
      if (g.descent > maxDescent) {
        maxDescent = g.descent;
      }
      if (g.fontLineHeight > maxFontLineHeight) {
        maxFontLineHeight = g.fontLineHeight;
      }
    }
    line->maxAscent = maxAscent;
    line->maxDescent = maxDescent;
    line->metricsHeight = maxFontLineHeight;
    if (lineHeight > 0) {
      line->maxLineHeight = lineHeight;
      line->roundingRatio = 1.0f;
    } else if (line->metricsHeight > 0) {
      line->maxLineHeight = roundf(line->metricsHeight);
      line->roundingRatio = line->maxLineHeight / line->metricsHeight;
    }
  }

  // Build TextLayoutGlyphRun lists from positioned glyph data, grouping consecutive same-font
  // glyphs into runs. This produces the canonical layout output format used by FontEmbedder and
  // GlyphRunRenderer.
  static void BuildLayoutGlyphRuns(TextLayoutResult& result) {
    // Horizontal glyphs: group by (sourceText, font) runs.
    for (auto& [text, glyphs] : result.horizontalGlyphs) {
      if (glyphs.empty()) {
        continue;
      }
      auto& runs = result.layoutGlyphRuns[text];
      size_t runStart = 0;
      while (runStart < glyphs.size()) {
        auto& runFont = glyphs[runStart].font;
        size_t runEnd = runStart + 1;
        while (runEnd < glyphs.size() && glyphs[runEnd].font == runFont) {
          runEnd++;
        }
        TextLayoutGlyphRun run = {};
        run.font = runFont;
        size_t count = runEnd - runStart;
        run.glyphs.reserve(count);
        run.positions.reserve(count);
        for (size_t i = runStart; i < runEnd; i++) {
          run.glyphs.push_back(glyphs[i].glyphID);
          run.positions.push_back(tgfx::Point::Make(glyphs[i].x, glyphs[i].y));
        }
        runs.push_back(std::move(run));
        runStart = runEnd;
      }
    }
    // Vertical glyphs: group by (sourceText, font, useRSXform) runs.
    for (auto& [text, glyphs] : result.verticalGlyphs) {
      if (glyphs.empty()) {
        continue;
      }
      auto& runs = result.layoutGlyphRuns[text];
      size_t runStart = 0;
      while (runStart < glyphs.size()) {
        auto& runFont = glyphs[runStart].font;
        bool runUseRSXform = glyphs[runStart].useRSXform;
        size_t runEnd = runStart + 1;
        while (runEnd < glyphs.size() && glyphs[runEnd].font == runFont &&
               glyphs[runEnd].useRSXform == runUseRSXform) {
          runEnd++;
        }
        TextLayoutGlyphRun run = {};
        run.font = runFont;
        size_t count = runEnd - runStart;
        run.glyphs.reserve(count);
        run.positions.reserve(count);
        if (runUseRSXform) {
          run.xforms.reserve(count);
        }
        for (size_t i = runStart; i < runEnd; i++) {
          run.glyphs.push_back(glyphs[i].glyphID);
          if (runUseRSXform) {
            run.positions.push_back(tgfx::Point::Make(glyphs[i].xform.tx, glyphs[i].xform.ty));
            run.xforms.push_back(glyphs[i].xform);
          } else {
            run.positions.push_back(glyphs[i].position);
          }
        }
        runs.push_back(std::move(run));
        runStart = runEnd;
      }
    }
  }

  // Records per-Text column metadata for vertical layouts. Each ColumnInfo becomes one entry in
  // result.textLines so the PPT exporter can replay columns the same way it replays horizontal
  // lines. baselineY stores -columnX, mapping right-to-left visual order onto the ascending sort
  // contract that downstream consumers (PPT writer's stable_sort by baselineY) already use for
  // top-to-bottom horizontal ordering. Empty ranges (whitespace-only or '\n'-only columns) are
  // skipped because the PPT writer reconstructs '\n' breaks by walking the source byte gap
  // between consecutive non-empty entries.
  void RecordPerTextColumnMetadata(const ColumnInfo& column, float columnX,
                                   TextLayoutResult& result) {
    std::unordered_map<Text*, std::pair<uint32_t, uint32_t>> perTextClusterRange;
    for (const auto& vg : column.glyphs) {
      for (const auto& g : vg.glyphs) {
        if (g.unichar == '\n' || g.unichar == '\t' || g.sourceText == nullptr) {
          continue;
        }
        auto rangeIt = perTextClusterRange.find(g.sourceText);
        if (rangeIt == perTextClusterRange.end()) {
          perTextClusterRange[g.sourceText] = {g.cluster, g.cluster};
        } else {
          rangeIt->second.first = std::min(rangeIt->second.first, g.cluster);
          rangeIt->second.second = std::max(rangeIt->second.second, g.cluster);
        }
      }
    }
    for (auto& [text, range] : perTextClusterRange) {
      uint32_t byteEnd = range.second;
      const std::string& content = glyphContent(text);
      if (byteEnd < content.size()) {
        int32_t dummy = 0;
        size_t charLen = DecodeUTF8Char(content.data() + byteEnd, content.size() - byteEnd, &dummy);
        byteEnd += static_cast<uint32_t>(charLen > 0 ? charLen : 1);
      }
      TextLayoutLineInfo info = {};
      info.baselineY = -columnX;
      // Vertical mode repurposes line metrics for column geometry so writers
      // that emulate the layout (SVG <text>, which can't auto-wrap into
      // columns) have the data they need without re-running the shaper:
      //   * lineWidth  — column.maxColumnWidth (the column's allocated
      //     horizontal slot, derived from font line height — used to centre
      //     the column on its true horizontal midpoint, since maxColumnWidth
      //     ≠ font size when leading is non-zero or fonts mix).
      //   * startX     — column.height (the column's inline-axis extent —
      //     used to anchor inline alignment per-column without relying on
      //     text-anchor, which several SVG renderers ignore in vertical
      //     writing-mode).
      info.startX = column.height;
      info.lineWidth = column.maxColumnWidth;
      info.byteStart = range.first;
      info.byteEnd = byteEnd;
      info.endsWithForcedBreak = column.endsWithForcedBreak;
      result.textLines[text].push_back(info);
    }
  }

  // Records per-Text line metadata (byte ranges and positions) for text export. For each Text
  // element that contributes glyphs to this line, computes the min/max cluster (byte offset in
  // the source UTF-8 string) and stores it together with the line's baseline Y and start X.
  void RecordPerTextLineMetadata(const LineInfo& line, float baselineY, float xOffset,
                                 float lineWidth, TextLayoutResult& result) {
    std::unordered_map<Text*, std::pair<uint32_t, uint32_t>> perTextClusterRange;
    for (auto& g : line.glyphs) {
      if (g.unichar == '\n' || g.unichar == '\t' || g.sourceText == nullptr) {
        continue;
      }
      auto rangeIt = perTextClusterRange.find(g.sourceText);
      if (rangeIt == perTextClusterRange.end()) {
        perTextClusterRange[g.sourceText] = {g.cluster, g.cluster};
      } else {
        rangeIt->second.first = std::min(rangeIt->second.first, g.cluster);
        rangeIt->second.second = std::max(rangeIt->second.second, g.cluster);
      }
    }
    for (auto& [text, range] : perTextClusterRange) {
      uint32_t byteEnd = range.second;
      const std::string& content = glyphContent(text);
      if (byteEnd < content.size()) {
        int32_t dummy = 0;
        size_t charLen = DecodeUTF8Char(content.data() + byteEnd, content.size() - byteEnd, &dummy);
        byteEnd += static_cast<uint32_t>(charLen > 0 ? charLen : 1);
      }
      TextLayoutLineInfo lineInfo = {};
      lineInfo.baselineY = baselineY;
      lineInfo.startX = xOffset;
      lineInfo.lineWidth = lineWidth;
      lineInfo.byteStart = range.first;
      lineInfo.byteEnd = byteEnd;
      lineInfo.endsWithForcedBreak = line.endsWithForcedBreak;
      result.textLines[text].push_back(lineInfo);
    }
  }

  void buildTextBlobWithLayout(const TextLayoutParams& params, const std::vector<LineInfo>& lines,
                               TextLayoutResult& result, bool paragraphRTL,
                               const LegacyBoxMetrics& legacy) {
    if (lines.empty()) {
      return;
    }

    // Calculate total height using line-box model: each line contributes its full lineHeight.
    float totalHeight = 0;
    for (size_t i = 0; i < lines.size(); i++) {
      totalHeight += lines[i].maxLineHeight;
    }

    // Vertical alignment offset.
    float yOffset = 0;
    if (!std::isnan(params.boxHeight)) {
      switch (params.paragraphAlign) {
        case ParagraphAlign::Near:
          yOffset = 0;
          break;
        case ParagraphAlign::Middle:
          yOffset = (params.boxHeight - totalHeight) / 2;
          break;
        case ParagraphAlign::Far:
          yOffset = params.boxHeight - totalHeight;
          break;
      }
    } else {
      switch (params.paragraphAlign) {
        case ParagraphAlign::Near:
          yOffset = 0;
          break;
        case ParagraphAlign::Middle:
          yOffset = -totalHeight / 2;
          break;
        case ParagraphAlign::Far:
          yOffset = -totalHeight;
          break;
      }
    }

    // Alphabetic baseline: shift so position.y = alphabetic baseline (first line).
    // In the linebox model, the baseline is at halfLeading + ascent from the linebox top.
    // Alphabetic mode subtracts this offset so position.y directly represents the baseline.
    if (params.baseline == TextBaseline::Alphabetic && !lines.empty()) {
      auto& firstLine = lines[0];
      if (firstLine.metricsHeight > 0) {
        float halfLeading = (firstLine.maxLineHeight - firstLine.metricsHeight) / 2;
        yOffset -= (halfLeading + firstLine.maxAscent) * firstLine.roundingRatio;
      }
    }
    // The legacy baselineShift lifts every line's baseline (drawY = baseline - shift).
    yOffset -= params.baselineShift;

    // Use result.horizontalGlyphs to collect positioned glyphs grouped by source Text element.

    bool overflowHidden = params.overflow == Overflow::Hidden;
    float boxBottom = params.boxHeight;
    // Use relative coordinates for baseline calculation, then add params position at the end.
    float relativeTop = 0;
    float baselineY = 0;
    // Track the previous line's relative baseline for the equal-spacing model used by subsequent
    // lines with fixed line height: baseline(n) = baseline(n-1) + lineHeight(n-1).
    float prevRelativeBaseline = 0;
    bool hasPrevBaseline = false;

    // For Bottom and Center alignment, pre-compute baselines from the last line upward so that the
    // last line is anchored at the box bottom and preceding lines are spaced by lineHeight. This
    // ensures correct baseline positions when lines have different heights (mixed font sizes).
    std::vector<float> precomputedBaselines = {};
    if ((params.paragraphAlign == ParagraphAlign::Far ||
         params.paragraphAlign == ParagraphAlign::Middle) &&
        lines.size() > 1) {
      precomputedBaselines.resize(lines.size(), 0);
      // Start from the last content line.
      auto lastIdx = lines.size() - 1;
      auto& lastLine = lines[lastIdx];
      float lastRelBaseline = 0;
      if (!lastLine.glyphs.empty()) {
        float halfLeading = (lastLine.maxLineHeight - lastLine.metricsHeight) / 2;
        lastRelBaseline =
            (totalHeight - lastLine.maxLineHeight + halfLeading + lastLine.maxAscent) *
            lastLine.roundingRatio;
      } else {
        lastRelBaseline = totalHeight * lastLine.roundingRatio;
      }
      precomputedBaselines[lastIdx] = lastRelBaseline;
      // Walk upward: each preceding line's baseline = next line's baseline - next line's lineHeight
      for (int i = static_cast<int>(lastIdx) - 1; i >= 0; i--) {
        precomputedBaselines[i] = precomputedBaselines[i + 1] - lines[i + 1].maxLineHeight;
      }
    }

    std::vector<BackgroundLine> backgroundLines = {};
    for (size_t lineIdx = 0; lineIdx < lines.size(); lineIdx++) {
      auto& line = lines[lineIdx];
      float relativeBaseline = 0;

      if (legacy.active) {
        // Legacy box text places baselines on the fixed pitch from the first baseline; the block
        // alignment it supports is the slot centering already folded into firstBaseline.
        baselineY = legacy.firstBaseline + static_cast<float>(lineIdx) * legacy.pitch -
                    params.baselineShift;
        relativeBaseline = baselineY;
      } else if (line.glyphs.empty()) {
        relativeBaseline = (relativeTop + line.maxLineHeight) * line.roundingRatio;
        baselineY = roundf(relativeBaseline + yOffset);
      } else if (!precomputedBaselines.empty()) {
        // Bottom/Center alignment: use pre-computed baselines anchored from the last line.
        relativeBaseline = precomputedBaselines[lineIdx];
        baselineY = roundf(relativeBaseline + yOffset);
      } else if (hasPrevBaseline && params.lineHeight > 0) {
        // Fixed line height, subsequent lines: baseline = prevBaseline + lineHeight.
        // This produces equal baseline-to-baseline spacing matching Figma's behavior where
        // subsequent lines have their leading added above rather than split above and below.
        relativeBaseline = prevRelativeBaseline + lines[lineIdx - 1].maxLineHeight;
        baselineY = roundf(relativeBaseline + yOffset);
      } else {
        // Auto line height or first content line: use half-leading model. An authored
        // firstBaseLine (box text) anchors the first content line's baseline that many pixels
        // below the box top instead, matching the legacy box-text first-baseline semantics;
        // subsequent lines keep the equal-spacing model through the fixed-lineHeight branch.
        if (lineIdx == 0 && !line.glyphs.empty() && !std::isnan(params.firstBaseLine)) {
          relativeBaseline = params.firstBaseLine;
          baselineY = relativeBaseline + yOffset;
        } else {
          float halfLeading = (line.maxLineHeight - line.metricsHeight) / 2;
          relativeBaseline = (relativeTop + halfLeading + line.maxAscent) * line.roundingRatio;
          baselineY = roundf(relativeBaseline + yOffset);
        }
      }
      prevRelativeBaseline = relativeBaseline;
      hasPrevBaseline = !line.glyphs.empty();
      relativeTop += line.maxLineHeight;

      // Skip lines that overflow below the box bottom. Legacy box text stops at the first
      // baseline below the box edge and tests the baseline before baselineShift moves it, so a
      // shifted block can still draw lines past the box; the line-box model keeps a line whose
      // descender fits.
      if (legacy.active) {
        if (baselineY + params.baselineShift > params.boxHeight) {
          break;
        }
      } else if (overflowHidden && !std::isnan(params.boxHeight)) {
        float lineBottom = baselineY + line.maxDescent;
        if (lineBottom > boxBottom) {
          break;
        }
      }

      // Horizontal alignment. In RTL paragraphs, Start means right-aligned and End means
      // left-aligned. Justify stretches every line except a paragraph's last line, which follows
      // textAlignLast instead.
      auto align = ResolveLineAlign(params.textAlign, params.textAlignLast,
                                    line.endsWithForcedBreak || lineIdx + 1 == lines.size(),
                                    lineIdx + 1 == lines.size());
      bool justifyLine = align == TextAlign::Justify && !std::isnan(params.boxWidth);
      float xOffset = 0;
      float justifyExtraPerGap = 0;
      bool isStartAligned =
          (align == TextAlign::Start && !paragraphRTL) || (align == TextAlign::End && paragraphRTL);
      bool isEndAligned =
          (align == TextAlign::End && !paragraphRTL) || (align == TextAlign::Start && paragraphRTL);
      float effectiveBoxWidth = std::isnan(params.boxWidth) ? 0.0f : params.boxWidth;
      if (isStartAligned) {
        // Left-aligned (LTR Start or RTL End): no offset.
      } else if (align == TextAlign::Center) {
        xOffset += (effectiveBoxWidth - line.width) / 2;
      } else if (isEndAligned) {
        xOffset += effectiveBoxWidth - line.width;
      }

      float justifyOffset = 0;
      // UAX#9 L2: reorder glyphs from logical order to visual order for rendering.
      // Reverse contiguous runs of glyphs whose bidi level >= current level, starting from the
      // maximum level down to 1. After reordering, recalculate xPosition for each glyph.
      auto visualGlyphs = line.glyphs;
      // Legacy layout never reorders glyphs: it lays them out in logical order.
      if (!legacy.active) {
        uint8_t maxLevel = 0;
        for (auto& g : visualGlyphs) {
          if (g.bidiLevel > maxLevel) {
            maxLevel = g.bidiLevel;
          }
        }
        for (uint8_t level = maxLevel; level > 0; level--) {
          size_t idx = 0;
          while (idx < visualGlyphs.size()) {
            if (visualGlyphs[idx].bidiLevel >= level) {
              size_t start = idx;
              while (idx < visualGlyphs.size() && visualGlyphs[idx].bidiLevel >= level) {
                idx++;
              }
              std::reverse(visualGlyphs.begin() + static_cast<ptrdiff_t>(start),
                           visualGlyphs.begin() + static_cast<ptrdiff_t>(idx));
            } else {
              idx++;
            }
          }
        }
        // Recalculate xPosition after visual reordering. Uses the squashed advance so the
        // reordered positions stay in step with the line width and with perTextBounds.
        float xPos = 0;
        for (auto& g : visualGlyphs) {
          g.xPosition = xPos;
          float letterSpacing = g.letterSpacing;
          xPos += g.squashedAdvance + letterSpacing;
        }
      }
      // Compute justify gap count on visual-order glyphs so that counting and application use
      // the same adjacency pairs. This avoids mismatch when BiDi L2 reorder changes neighbors.
      if (justifyLine && visualGlyphs.size() > 1) {
        if (legacy.active) {
          // Legacy spreads the surplus over every adjacent pair instead of UAX#14 break
          // opportunities.
          int gapCount = 0;
          for (auto& g : visualGlyphs) {
            if (g.unichar != '\n' && g.unichar != '\t') {
              gapCount++;
            }
          }
          if (gapCount > 1) {
            justifyExtraPerGap = (params.boxWidth - line.width) / static_cast<float>(gapCount - 1);
          }
        } else {
          int gapCount = 0;
          for (size_t i = 0; i + 1 < visualGlyphs.size(); i++) {
            if (LineBreaker::CanBreakBetween(visualGlyphs[i].unichar,
                                             visualGlyphs[i + 1].unichar)) {
              gapCount++;
            }
          }
          if (gapCount > 0) {
            justifyExtraPerGap = (params.boxWidth - line.width) / static_cast<float>(gapCount);
          }
        }
      }
      // The legacy background band spans the laid-out glyph run (start pen to the last glyph's
      // right edge), which includes the justification gaps, not the natural line width.
      float backgroundLeft = std::numeric_limits<float>::max();
      float backgroundRight = std::numeric_limits<float>::lowest();
      for (size_t gi = 0; gi < visualGlyphs.size(); gi++) {
        auto& g = visualGlyphs[gi];
        // Skip newline and tab glyphs: they only participate in metrics/spacing, not rendering.
        if (g.unichar == '\n' || g.unichar == '\t') {
          continue;
        }
        if (gi > 0 && (legacy.active ||
                       LineBreaker::CanBreakBetween(visualGlyphs[gi - 1].unichar, g.unichar))) {
          justifyOffset += justifyExtraPerGap;
        }
        PositionedGlyph pg = {};
        pg.glyphID = g.glyphID;
        pg.font = g.font;
        pg.x = g.xPosition + xOffset + justifyOffset + g.xOffset;
        pg.y = baselineY - g.yOffset;
        result.horizontalGlyphs[g.sourceText].push_back(pg);
        // Update per-Text linebox bounds in layout coordinate system. Uses the squashed advance
        // so the bounds agree with the line width the TextBox was measured with.
        float glyphRight = pg.x + g.squashedAdvance;
        backgroundLeft = std::min(backgroundLeft, pg.x);
        backgroundRight = std::max(backgroundRight, glyphRight);
        float lineTop = relativeTop - line.maxLineHeight + yOffset;
        float lineBottom = relativeTop + yOffset;
        auto it = result.perTextBounds.find(g.sourceText);
        if (it == result.perTextBounds.end()) {
          result.perTextBounds[g.sourceText] =
              Rect::MakeXYWH(pg.x, lineTop, g.squashedAdvance, lineBottom - lineTop);
        } else {
          auto& tb = it->second;
          float left = std::min(tb.x, pg.x);
          float top = std::min(tb.y, lineTop);
          float right = std::max(tb.x + tb.width, glyphRight);
          float bottom = std::max(tb.y + tb.height, lineBottom);
          tb = Rect::MakeXYWH(left, top, right - left, bottom - top);
        }
      }

      RecordPerTextLineMetadata(line, baselineY, xOffset, line.width, result);
      if (!line.glyphs.empty()) {
        auto bgLine = BackgroundLine();
        bgLine.left = backgroundLeft < backgroundRight ? backgroundLeft : xOffset;
        bgLine.baseline = baselineY;
        bgLine.width =
            backgroundLeft < backgroundRight ? backgroundRight - backgroundLeft : line.width;
        bgLine.fontSize = line.glyphs.front().fontSize;
        // The legacy background band uses the glyphs' INK bounds (min top / max bottom), not the
        // font metrics ascent/descent, which are taller than the actual ink for most fonts.
        for (auto& g : line.glyphs) {
          if (g.unichar == '\n' || g.unichar == '\t') {
            continue;
          }
          auto ink = g.font.getBounds(g.glyphID);
          bgLine.ascent = std::max(bgLine.ascent, -ink.top);
          bgLine.descent = std::max(bgLine.descent, ink.bottom);
        }
        backgroundLines.push_back(bgLine);
      }
    }
    BuildTextBackgroundPath(backgroundLines, params, &result);
  }

  // A content line's geometry for the text background: the visual left edge (alignment
  // offset), the baseline, the line width, the line's ascent/descent, and the source font size.
  struct BackgroundLine {
    float left = 0;
    float baseline = 0;
    float width = 0;
    float ascent = 0;
    float descent = 0;
    float fontSize = 0;
  };

  // The legacy text background (TextRenderer RenderBackgroundPath): one rectangle per line (a
  // uniform ink band across all lines), outset by fontSize * 0.4. Consecutive rectangles separated
  // by a gap each grow by half of it towards the next one (the following line inherits the
  // growth on its facing edge, and the last line keeps the previous growth), so a ragged
  // paragraph forms a staircase rather than one bounding box; vertical columns run right to left
  // and grow along x. Edges are rounded, corners rounded by min(whole-path min(w, h) / 3, 25).
  // The renderer paints the path below the glyphs. The legacy margin also grows to the text
  // stroke width when that is wider; the layout does not see painters, so that term is dropped
  // (no corpus sample combines a stroke wider than 40 percent of the font size with a background).
  static void BuildTextBackgroundPath(const std::vector<BackgroundLine>& lines,
                                      const TextLayoutParams& params, TextLayoutResult* result) {
    if (lines.empty() || params.backgroundAlpha <= 0.0f ||
        params.writingMode != WritingMode::Horizontal) {
      return;
    }
    float maxAscent = 0.0f;
    float maxDescent = 0.0f;
    float fontSize = 0.0f;
    for (auto& line : lines) {
      maxAscent = std::max(maxAscent, line.ascent);
      maxDescent = std::max(maxDescent, line.descent);
      fontSize = std::max(fontSize, line.fontSize);
    }
    std::vector<tgfx::Rect> rects = {};
    for (auto& line : lines) {
      rects.push_back(tgfx::Rect::MakeLTRB(line.left, line.baseline - maxAscent,
                                           line.left + line.width, line.baseline + maxDescent));
    }
    BuildBackgroundPathFromRects(std::move(rects), false, fontSize * 0.4f, result);
  }

  static void BuildBackgroundPathFromRects(std::vector<tgfx::Rect> rects, bool vertical,
                                           float margin, TextLayoutResult* result) {
    if (rects.empty()) {
      return;
    }
    auto path = std::make_shared<tgfx::Path>();
    float topInset = 0.0f;
    float bottomInset = 0.0f;
    float leftInset = 0.0f;
    float rightInset = 0.0f;
    for (auto& rect : rects) {
      rect.outset(margin, margin);
    }
    for (size_t i = 0; i < rects.size(); i++) {
      auto rect = rects[i];
      if (i + 1 < rects.size()) {
        auto& next = rects[i + 1];
        if (vertical) {
          leftInset = rect.left > next.right ? (rect.left - next.right) * 0.5f : 0.0f;
        } else {
          bottomInset = rect.bottom < next.top ? (next.top - rect.bottom) * 0.5f : 0.0f;
        }
      }
      rect.left -= leftInset;
      rect.right += rightInset;
      rect.top -= topInset;
      rect.bottom += bottomInset;
      topInset = bottomInset;
      rightInset = leftInset;
      path->addRect(tgfx::Rect::MakeLTRB(roundf(rect.left), roundf(rect.top), roundf(rect.right),
                                         roundf(rect.bottom)));
    }
    auto bounds = path->getBounds();
    float maxRadius = std::min(std::min(bounds.width(), bounds.height()) / 3.0f, 25.0f);
    if (maxRadius > 0.0f) {
      auto effect = tgfx::PathEffect::MakeCorner(maxRadius);
      if (effect) {
        effect->filterPath(path.get());
      }
    }
    result->backgroundPath = path;
  }

  static void RemoveTrailingLetterSpacing(std::vector<VerticalGlyphInfo>& glyphs) {
    if (glyphs.empty()) {
      return;
    }
    auto& lastVG = glyphs.back();
    if (lastVG.glyphs.empty()) {
      return;
    }
    float ls = lastVG.glyphs.front().letterSpacing;
    if (ls != 0) {
      lastVG.height -= ls;
    }
  }

  static void FinishColumn(ColumnInfo* column, float lineHeight, float newlineFontLineHeight) {
    if (column->glyphs.empty()) {
      if (lineHeight > 0) {
        column->maxColumnWidth = lineHeight;
      } else if (newlineFontLineHeight > 0) {
        column->maxColumnWidth = roundf(newlineFontLineHeight);
      }
      return;
    }
    float height = 0;
    float maxFontLineHeight = 0;
    for (auto& vg : column->glyphs) {
      height += vg.height;
      if (!vg.glyphs.empty() && vg.glyphs.front().fontLineHeight > maxFontLineHeight) {
        maxFontLineHeight = vg.glyphs.front().fontLineHeight;
      }
    }
    column->height = height;
    // Auto column width uses font metrics height (ascent + descent + leading) to match
    // horizontal layout behavior where auto lineHeight = metricsHeight. This ensures rotated
    // Latin glyphs fit within the column width.
    column->maxColumnWidth = (lineHeight > 0) ? lineHeight : roundf(maxFontLineHeight);
  }

  std::vector<ColumnInfo> layoutColumns(const std::vector<GlyphInfo>& allGlyphs,
                                        const TextLayoutParams& params, bool legacyTypesetting) {
    // Phase 1: Build VerticalGlyphInfo list with orientation, metrics, and break marks.
    // Consecutive rotated-group characters are collected into a single VerticalGlyphInfo.
    std::vector<VerticalGlyphInfo> vgList = {};
    vgList.reserve(allGlyphs.size());
    for (size_t i = 0; i < allGlyphs.size(); i++) {
      auto& glyph = allGlyphs[i];
      if (glyph.unichar == '\n') {
        VerticalGlyphInfo vg = {};
        vg.glyphs.push_back(glyph);
        vgList.push_back(std::move(vg));
        continue;
      }

      float letterSpacing = glyph.letterSpacing;
      auto orientation = VerticalTextUtils::GetOrientation(glyph.unichar);

      {
        // Each glyph gets its own VerticalGlyphInfo entry.
        VerticalGlyphInfo vg = {};
        vg.glyphs.push_back(glyph);
        vg.orientation = orientation;
        if (orientation == VerticalOrientation::Rotated) {
          // Use horizontal advance from font metrics; HarfBuzz TTB xAdvance may be 0.
          float hAdvance = glyph.font.getAdvance(glyph.glyphID);
          vg.height = hAdvance + letterSpacing;
          vg.width = glyph.fontSize;
        } else {
          // For upright characters, use the vertical advance from font metrics.
          float vertAdvance = glyph.font.getAdvance(glyph.glyphID, true);
          vg.height = vertAdvance + letterSpacing;
          vg.width = glyph.fontSize;
        }

        if (i > 0 && allGlyphs[i - 1].unichar != '\n') {
          bool sameCluster = (glyph.cluster != 0 || allGlyphs[i - 1].cluster != 0) &&
                             glyph.cluster == allGlyphs[i - 1].cluster;
          vg.canBreakBefore =
              !sameCluster && LineBreaker::CanBreakBetween(allGlyphs[i - 1].unichar, glyph.unichar);
        }
        vgList.push_back(std::move(vg));
      }
    }

    // Phase 2: Split into columns using break marks.
    std::vector<ColumnInfo> columns = {};
    columns.emplace_back();
    auto* currentColumn = &columns.back();
    float currentColumnHeight = 0;
    bool doWrap = params.wordWrap && !std::isnan(params.boxHeight) && params.boxHeight > 0;
    int lastBreakIndex = -1;
    // Tracks the fontLineHeight of the \n that created the current column.
    // Used as the fallback width for empty columns (e.g. consecutive \n\n).
    float pendingNewlineFontLineHeight = 0.0f;

    for (size_t i = 0; i < vgList.size(); i++) {
      auto& vg = vgList[i];

      if (vg.glyphs.front().unichar == '\n') {
        currentColumn->endsWithForcedBreak = true;
        RemoveTrailingLetterSpacing(currentColumn->glyphs);
        // Trim trailing whitespace from current column.
        while (!currentColumn->glyphs.empty() &&
               LineBreaker::IsWhitespace(currentColumn->glyphs.back().glyphs.front().unichar)) {
          currentColumn->glyphs.pop_back();
        }
        FinishColumn(currentColumn, params.lineHeight, pendingNewlineFontLineHeight);
        columns.emplace_back();
        currentColumn = &columns.back();
        currentColumnHeight = 0;
        lastBreakIndex = -1;
        pendingNewlineFontLineHeight = vg.glyphs.front().fontLineHeight;
        continue;
      }

      // Legacy breaking is greedy per glyph: a column ends right after the glyph whose successor
      // no longer fits, ignoring word boundaries and punctuation rules.
      if (legacyTypesetting) {
        currentColumnHeight += vg.height;
        currentColumn->glyphs.push_back(std::move(vg));
        bool nextIsBreak = i + 1 < vgList.size() && vgList[i + 1].glyphs.front().unichar != '\n';
        if (doWrap && i + 1 < vgList.size() && nextIsBreak &&
            currentColumnHeight + vgList[i + 1].height > params.boxHeight) {
          FinishColumn(currentColumn, params.lineHeight, 0.0f);
          columns.emplace_back();
          currentColumn = &columns.back();
          currentColumnHeight = 0;
        }
        continue;
      }

      if (vg.canBreakBefore) {
        lastBreakIndex = static_cast<int>(currentColumn->glyphs.size());
      }

      if (doWrap && !currentColumn->glyphs.empty() &&
          currentColumnHeight + vg.height > params.boxHeight) {
        if (lastBreakIndex >= 0) {
          std::vector<VerticalGlyphInfo> overflow(currentColumn->glyphs.begin() + lastBreakIndex,
                                                  currentColumn->glyphs.end());
          currentColumn->glyphs.resize(static_cast<size_t>(lastBreakIndex));
          RemoveTrailingLetterSpacing(currentColumn->glyphs);
          // Trim trailing whitespace from current column.
          while (!currentColumn->glyphs.empty() &&
                 LineBreaker::IsWhitespace(currentColumn->glyphs.back().glyphs.front().unichar)) {
            currentColumn->glyphs.pop_back();
          }
          FinishColumn(currentColumn, params.lineHeight, 0.0f);
          columns.emplace_back();
          currentColumn = &columns.back();
          // Skip leading whitespace in overflow.
          size_t skipCount = 0;
          while (skipCount < overflow.size() &&
                 LineBreaker::IsWhitespace(overflow[skipCount].glyphs.front().unichar)) {
            skipCount++;
          }
          for (size_t j = skipCount; j < overflow.size(); j++) {
            if (j == skipCount) {
              overflow[j].canBreakBefore = false;
            }
            currentColumn->glyphs.push_back(std::move(overflow[j]));
          }
          currentColumnHeight = 0;
          for (auto& g : currentColumn->glyphs) {
            currentColumnHeight += g.height;
          }
          // Re-scan break opportunities among glyphs on the new column.
          lastBreakIndex = -1;
          for (size_t j = 1; j < currentColumn->glyphs.size(); j++) {
            if (currentColumn->glyphs[j].canBreakBefore) {
              lastBreakIndex = static_cast<int>(j);
            }
          }
        } else {
          RemoveTrailingLetterSpacing(currentColumn->glyphs);
          FinishColumn(currentColumn, params.lineHeight, 0.0f);
          columns.emplace_back();
          currentColumn = &columns.back();
          currentColumnHeight = 0;
          lastBreakIndex = -1;
        }
      }

      if (vg.canBreakBefore) {
        lastBreakIndex = static_cast<int>(currentColumn->glyphs.size());
      }
      currentColumnHeight += vg.height;
      currentColumn->glyphs.push_back(std::move(vg));
    }

    RemoveTrailingLetterSpacing(currentColumn->glyphs);

    FinishColumn(currentColumn, params.lineHeight, pendingNewlineFontLineHeight);

    // Legacy typesetting packs punctuation with its own per-glyph metrics; the box's squash rules
    // do not apply there.
    if (!legacyTypesetting) {
      ApplyPunctuationSquashToColumns(columns);
    }

    return columns;
  }

  static bool IsSquashable(const VerticalGlyphInfo& vg) {
    return vg.orientation == VerticalOrientation::Upright;
  }

  static void ApplyPunctuationSquashToColumns(std::vector<ColumnInfo>& columns) {
    for (auto& column : columns) {
      if (column.glyphs.empty()) {
        continue;
      }

      auto glyphCount = column.glyphs.size();
      // In vertical layout, "leading" = top (before glyph face), "trailing" = bottom (after glyph
      // face). Opening punctuation has leading (top) whitespace, Closing has trailing (bottom).
      // Only apply squash to upright glyphs. Rotated glyphs have their whitespace axis changed after
      // rotation, so horizontal punctuation squash rules do not apply.
      std::vector<float> leadingSquash(glyphCount, 0);
      std::vector<float> trailingSquash(glyphCount, 0);

      // Column-start squash: remove leading whitespace of the first non-whitespace glyph.
      for (size_t i = 0; i < glyphCount; i++) {
        if (LineBreaker::IsWhitespace(column.glyphs[i].glyphs.front().unichar)) {
          continue;
        }
        if (!IsSquashable(column.glyphs[i])) {
          break;
        }
        float fraction =
            PunctuationSquash::GetLineStartSquash(column.glyphs[i].glyphs.front().unichar);
        leadingSquash[i] = column.glyphs[i].height * fraction;
        break;
      }

      // Column-end squash: remove trailing whitespace of the last non-whitespace glyph.
      for (int i = static_cast<int>(glyphCount) - 1; i >= 0; i--) {
        if (LineBreaker::IsWhitespace(column.glyphs[i].glyphs.front().unichar)) {
          continue;
        }
        if (!IsSquashable(column.glyphs[i])) {
          break;
        }
        float fraction =
            PunctuationSquash::GetLineEndSquash(column.glyphs[i].glyphs.front().unichar);
        trailingSquash[i] = column.glyphs[i].height * fraction;
        break;
      }

      // Adjacent punctuation squash (only between upright glyphs).
      for (size_t i = 0; i + 1 < glyphCount; i++) {
        if (!IsSquashable(column.glyphs[i]) || !IsSquashable(column.glyphs[i + 1])) {
          continue;
        }
        auto result = PunctuationSquash::GetAdjacentSquash(
            column.glyphs[i].glyphs.front().unichar, column.glyphs[i + 1].glyphs.front().unichar);
        if (result.prevSquash > 0) {
          float amount = column.glyphs[i].height * result.prevSquash;
          if (amount > trailingSquash[i]) {
            trailingSquash[i] = amount;
          }
        }
        if (result.nextSquash > 0) {
          float amount = column.glyphs[i + 1].height * result.nextSquash;
          if (amount > leadingSquash[i + 1]) {
            leadingSquash[i + 1] = amount;
          }
        }
      }

      // Apply squash to glyph heights and record leadingSquash for position adjustment.
      float totalHeight = 0;
      for (size_t i = 0; i < glyphCount; i++) {
        column.glyphs[i].leadingSquash = leadingSquash[i];
        column.glyphs[i].height -= leadingSquash[i] + trailingSquash[i];
        totalHeight += column.glyphs[i].height;
      }
      column.height = totalHeight;
    }
  }

  // The legacy vertical background (TextRenderer::RenderBackgroundPath) mirrors the glyph's
  // vertical bounds around the column pen: the band across a column is shared by every glyph and
  // comes from the extents of the whole text (-bounds.right / -bounds.left), not from per-column
  // ink. Vertical bounds cover the glyph ink shifted by the vertical offset; a rotated single
  // character additionally rotates the ink and shifts it left by a quarter of cap plus x height.
  static void AccumulateVerticalBackgroundBand(const VerticalGlyphInfo& vg, float* bandTop,
                                               float* bandBottom) {
    auto& g = vg.glyphs.front();
    if (g.unichar == '\n' || g.unichar == '\t') {
      return;
    }
    auto ink = g.font.getBounds(g.glyphID);
    if (ink.isEmpty()) {
      auto metrics = g.font.getMetrics();
      ink.setLTRB(0, metrics.ascent, g.font.getAdvance(g.glyphID), metrics.descent);
    }
    if (g.unichar == ' ') {
      auto aGlyphID = g.font.getGlyphID("A");
      if (aGlyphID > 0) {
        auto aBounds = g.font.getBounds(aGlyphID);
        ink.top = aBounds.top;
        ink.bottom = aBounds.bottom;
      }
    }
    if (vg.orientation == VerticalOrientation::Rotated) {
      auto metrics = g.font.getMetrics();
      float capOffset = (metrics.capHeight + metrics.xHeight) * 0.25f;
      *bandTop = std::min(*bandTop, ink.top + capOffset);
      *bandBottom = std::max(*bandBottom, ink.bottom + capOffset);
    } else {
      auto offset = g.font.getVerticalOffset(g.glyphID);
      *bandTop = std::min(*bandTop, -(offset.x + ink.right));
      *bandBottom = std::max(*bandBottom, -(offset.x + ink.left));
    }
  }

  void buildTextBlobVertical(const TextLayoutParams& params, const std::vector<ColumnInfo>& columns,
                             TextLayoutResult& result, const LegacyBoxMetrics& legacy) {
    if (columns.empty()) {
      return;
    }

    // Calculate total width: all columns use maxColumnWidth (line-box model).
    float totalWidth = 0;
    for (size_t i = 0; i < columns.size(); i++) {
      totalWidth += columns[i].maxColumnWidth;
    }

    // ParagraphAlign controls the block-flow direction (horizontal in vertical mode).
    // Columns go right-to-left, so Near = right-aligned, Far = left-aligned.
    // xStart is where the right edge of the first column starts.
    float xStart = 0;
    if (!std::isnan(params.boxWidth)) {
      switch (params.paragraphAlign) {
        case ParagraphAlign::Near:
          xStart += params.boxWidth;
          break;
        case ParagraphAlign::Middle:
          xStart += (params.boxWidth + totalWidth) / 2;
          break;
        case ParagraphAlign::Far:
          xStart += totalWidth;
          break;
      }
    } else {
      // boxWidth is NaN: no boundary, align relative to position.
      switch (params.paragraphAlign) {
        case ParagraphAlign::Near:
          xStart += totalWidth;
          break;
        case ParagraphAlign::Middle:
          xStart += totalWidth / 2;
          break;
        case ParagraphAlign::Far:
          break;
      }
      // The alphabetic baseline is a line through the first column, so a point text anchors that
      // column's center line at the position (the legacy vertical layout centers it on the origin).
      if (params.baseline == TextBaseline::Alphabetic) {
        xStart = columns.front().maxColumnWidth / 2;
      }
    }

    // The baseline attributes act on the block-flow axis, which points right in vertical mode
    // (the legacy lays vertical text out in a frame rotated by 90 degrees): firstBaseLine is the
    // distance from the box's right edge to the first column's center line, and a positive
    // baselineShift moves every column right.
    if (!std::isnan(params.boxWidth) && !std::isnan(params.firstBaseLine)) {
      xStart = params.boxWidth - params.firstBaseLine + columns.front().maxColumnWidth / 2;
    }
    xStart += params.baselineShift;

    // Use result.verticalGlyphs to collect positioned glyphs grouped by source Text element.

    bool overflowHidden = params.overflow == Overflow::Hidden;
    float boxLeft = 0;
    float columnX = xStart;
    // Text background inputs (see BuildBackgroundPathFromRects): each column's mirrored glyph
    // extent, built like the legacy per-line rectangles (see AccumulateVerticalBackgroundBand).
    std::vector<tgfx::Rect> backgroundColumns = {};
    float bandTop = 0.0f;
    float bandBottom = 0.0f;
    for (auto& column : columns) {
      for (auto& vg : column.glyphs) {
        if (!vg.glyphs.empty()) {
          AccumulateVerticalBackgroundBand(vg, &bandTop, &bandBottom);
        }
      }
    }
    float backgroundFontSize = 0.0f;

    for (size_t colIdx = 0; colIdx < columns.size(); colIdx++) {
      auto& column = columns[colIdx];
      // Move left by this column's allocated width.
      float allocatedWidth = column.maxColumnWidth;
      columnX -= allocatedWidth;

      // Skip columns that overflow beyond the left edge of the box.
      if (overflowHidden && !std::isnan(params.boxWidth) && columnX < boxLeft) {
        break;
      }

      // Record per-Text byte ranges for this visible column so the PPT exporter can emit one
      // <a:t> + <a:br/> per column (mirrors the horizontal getTextLines path). Truncated
      // columns above are excluded for free because we exit the loop before recording.
      RecordPerTextColumnMetadata(column, columnX, result);

      // Center of this column for centering upright glyphs.
      float columnCenterX = columnX + allocatedWidth / 2;

      // The legacy renderer stops at the first column whose baseline (its center line) passes the
      // box's far edge, regardless of the overflow mode. The baseline shift moves the drawn
      // columns without taking part in that check.
      if (legacy.active && columnCenterX - params.baselineShift < 0.0f) {
        break;
      }

      // TextAlign controls the inline direction (vertical in vertical mode). A paragraph's last
      // column follows textAlignLast instead of being justified.
      auto align = ResolveLineAlign(params.textAlign, params.textAlignLast,
                                    column.endsWithForcedBreak || colIdx + 1 == columns.size(),
                                    colIdx + 1 == columns.size());
      float inlineOffset = 0;
      float justifyGap = 0;
      float effectiveBoxHeight = std::isnan(params.boxHeight) ? 0.0f : params.boxHeight;
      switch (align) {
        case TextAlign::Start:
          break;
        case TextAlign::Center:
          inlineOffset = (effectiveBoxHeight - column.height) / 2;
          break;
        case TextAlign::End:
          inlineOffset = effectiveBoxHeight - column.height;
          break;
        case TextAlign::Justify: {
          if (!std::isnan(params.boxHeight)) {
            if (legacy.active) {
              // Legacy spreads the surplus over every adjacent glyph pair.
              if (column.glyphs.size() > 1) {
                justifyGap = (params.boxHeight - column.height) /
                             static_cast<float>(column.glyphs.size() - 1);
              }
            } else {
              // Justify: distribute extra space evenly at word boundaries.
              size_t breakCount = 0;
              for (size_t gi = 0; gi < column.glyphs.size(); gi++) {
                if (column.glyphs[gi].canBreakBefore) {
                  breakCount++;
                }
              }
              if (breakCount > 0) {
                float extraSpace = params.boxHeight - column.height;
                justifyGap = extraSpace / static_cast<float>(breakCount);
              }
            }
          }
          break;
        }
      }

      float currentY = inlineOffset;
      tgfx::Rect columnRect = tgfx::Rect::MakeEmpty();

      for (size_t glyphIdx = 0; glyphIdx < column.glyphs.size(); glyphIdx++) {
        auto& vg = column.glyphs[glyphIdx];

        // Skip tab glyphs: they only occupy space, not rendered.
        if (vg.glyphs.front().unichar == '\t') {
          currentY += vg.height;
          continue;
        }

        if (vg.orientation == VerticalOrientation::Rotated) {
          // Single rotated glyph: rotate 90 degrees CW using RSXform (scos=0, ssin=1).
          auto& g = vg.glyphs.front();
          VerticalPositionedGlyph vpg = {};
          vpg.glyphID = g.glyphID;
          vpg.font = g.font;
          vpg.useRSXform = true;
          // The legacy vertical glyph shifts a rotated single character left by a quarter of the
          // cap plus x height (Glyph's extraMatrix), which also positions it across the column.
          auto metrics = g.font.getMetrics();
          float capOffset = (metrics.capHeight + metrics.xHeight) * 0.25f;
          float tx = columnCenterX - capOffset;
          float ty = currentY - vg.leadingSquash;
          vpg.xform = tgfx::RSXform::Make(0, 1, tx, ty);
          // The legacy rect wraps the unrotated glyph (the advance along the inline axis and the
          // shared band across it) and maps that rect through the 90 degree glyph matrix, so the
          // advance ends up along x and the band along y.
          float advance = g.font.getAdvance(g.glyphID);
          columnRect.join(tgfx::Rect::MakeLTRB(columnCenterX - capOffset - advance, ty - bandBottom,
                                               columnCenterX - capOffset, ty - bandTop));
          result.verticalGlyphs[g.sourceText].push_back(vpg);
        } else {
          // With HarfBuzz vert shaping, use getVerticalOffset() for all upright glyphs.
          // If the font has vert/vrt2 features, HarfBuzz already substituted the glyph.
          auto& g = vg.glyphs.front();
          VerticalPositionedGlyph vpg = {};
          vpg.glyphID = g.glyphID;
          vpg.font = g.font;
          vpg.useRSXform = false;
          auto offset = g.font.getVerticalOffset(g.glyphID);
          float glyphX = columnCenterX + offset.x;
          float glyphY = currentY - vg.leadingSquash + offset.y;
          float advance = g.font.getAdvance(g.glyphID, true);
          if (advance == 0) {
            advance = g.font.getAdvance(g.glyphID);
          }
          columnRect.join(tgfx::Rect::MakeLTRB(glyphX - bandBottom, glyphY, glyphX - bandTop,
                                               glyphY + advance));
          vpg.position = tgfx::Point::Make(glyphX, glyphY);
          result.verticalGlyphs[g.sourceText].push_back(vpg);
        }

        backgroundFontSize = std::max(backgroundFontSize, vg.glyphs.front().fontSize);
        currentY += vg.height;
        // Update per-Text linebox bounds in layout coordinate system for vertical layout.
        auto* sourceText = vg.glyphs.front().sourceText;
        if (sourceText != nullptr) {
          float glyphTop = currentY - vg.height;
          auto it = result.perTextBounds.find(sourceText);
          if (it == result.perTextBounds.end()) {
            result.perTextBounds[sourceText] =
                Rect::MakeXYWH(columnX, glyphTop, allocatedWidth, vg.height);
          } else {
            auto& tb = it->second;
            float left = std::min(tb.x, columnX);
            float top = std::min(tb.y, glyphTop);
            float right = std::max(tb.x + tb.width, columnX + allocatedWidth);
            float bottom = std::max(tb.y + tb.height, currentY);
            tb = Rect::MakeXYWH(left, top, right - left, bottom - top);
          }
        }
        if (justifyGap != 0 && glyphIdx + 1 < column.glyphs.size() &&
            (legacy.active || column.glyphs[glyphIdx + 1].canBreakBefore)) {
          currentY += justifyGap;
        }
      }
      if (!columnRect.isEmpty()) {
        backgroundColumns.push_back(columnRect);
      }
    }
    if (params.backgroundAlpha > 0.0f && !backgroundColumns.empty()) {
      BuildBackgroundPathFromRects(std::move(backgroundColumns), true, backgroundFontSize * 0.4f,
                                   &result);
    }
  }

  std::shared_ptr<tgfx::Typeface> findTypeface(const std::string& fontFamily,
                                               const std::string& fontStyle) {
    return layoutContext_->findTypeface(fontFamily, fontStyle);
  }

  // Returns the shaped text content for a Text element as supplied to processTextWithLayout. Used
  // by line-metadata recording to walk UTF-8 cluster boundaries against the same content that was
  // shaped, which may differ from text->text when a runtime holder overrode the content.
  const std::string& glyphContent(Text* text) const {
    static const std::string EMPTY;
    auto it = glyphContent_.find(text);
    return it != glyphContent_.end() ? it->second : EMPTY;
  }

  LayoutContext* layoutContext_ = nullptr;
  std::unordered_map<Text*, std::string> glyphContent_ = {};
};

Rect TextLayoutResult::getTextBounds(Text* text) const {
  auto it = perTextBounds.find(text);
  if (it != perTextBounds.end()) {
    return it->second;
  }
  return {};
}

const std::vector<TextLayoutLineInfo>* TextLayoutResult::getTextLines(Text* text) const {
  auto it = textLines.find(text);
  if (it != textLines.end()) {
    return &it->second;
  }
  return nullptr;
}

const std::vector<TextLayoutGlyphRun>* TextLayoutResult::getGlyphRuns(Text* text) const {
  auto it = layoutGlyphRuns.find(text);
  if (it != layoutGlyphRuns.end()) {
    return &it->second;
  }
  return nullptr;
}

std::vector<TextLayoutGlyphRun> TextLayoutResult::extractLayoutRuns(Text* text) {
  auto it = layoutGlyphRuns.find(text);
  if (it != layoutGlyphRuns.end()) {
    auto runs = std::move(it->second);
    layoutGlyphRuns.erase(it);
    return runs;
  }
  return {};
}

void TextLayout::CollectTextElements(const std::vector<Element*>& elements,
                                     std::vector<Text*>& outText) {
  for (auto* element : elements) {
    if (element->nodeType() == NodeType::Text) {
      outText.push_back(static_cast<Text*>(element));
    } else if (element->nodeType() == NodeType::Group) {
      CollectTextElements(static_cast<Group*>(element)->elements, outText);
    } else if (element->nodeType() == NodeType::TextBox) {
      CollectTextElements(static_cast<TextBox*>(element)->elements, outText);
    }
  }
}

void TextLayout::CollectTextElements(const std::vector<Element*>& elements,
                                     std::vector<Text*>& outText,
                                     std::vector<tgfx::Matrix>& outMatrices) {
  TextLayoutContext::CollectTextElementsWithMatrices(elements, outText, outMatrices,
                                                     tgfx::Matrix::I());
}

std::vector<TextElement> TextLayout::MakeElements(const std::vector<Text*>& textNodes) {
  std::vector<TextElement> elements = {};
  elements.reserve(textNodes.size());
  for (auto* node : textNodes) {
    elements.push_back({node, MakeGlyphParams(node)});
  }
  return elements;
}

void ApplyPaddingToRuns(std::vector<TextLayoutGlyphRun>& runs, float paddingLeft,
                        float paddingTop) {
  if (paddingLeft == 0.0f && paddingTop == 0.0f) {
    return;
  }
  for (auto& run : runs) {
    for (auto& pos : run.positions) {
      pos.x += paddingLeft;
      pos.y += paddingTop;
    }
    for (auto& xf : run.xforms) {
      xf.tx += paddingLeft;
      xf.ty += paddingTop;
    }
  }
}

static bool AllHaveEmbeddedGlyphRuns(const std::vector<TextElement>& textElements) {
  for (const auto& element : textElements) {
    if (element.node->glyphRuns.empty()) {
      return false;
    }
  }
  return true;
}

static Rect ComputeEmbeddedTextBounds(const Text* text) {
  // The linebox bounds are stored on the first GlyphRun (written by FontEmbedder from layout
  // results). Only the first GlyphRun carries the bounds to avoid double-counting when a Text
  // has multiple GlyphRuns (e.g. vector + bitmap font splits).
  for (auto* glyphRun : text->glyphRuns) {
    if (glyphRun->bounds.width > 0 || glyphRun->bounds.height > 0) {
      return glyphRun->bounds;
    }
  }
  return {};
}

static Rect RectUnion(const Rect& a, const Rect& b) {
  float left = std::min(a.x, b.x);
  float top = std::min(a.y, b.y);
  float right = std::max(a.x + a.width, b.x + b.width);
  float bottom = std::max(a.y + a.height, b.y + b.height);
  return Rect::MakeXYWH(left, top, right - left, bottom - top);
}

static Rect MergeEmbeddedBounds(const std::vector<TextElement>& textElements) {
  Rect totalBounds = {};
  bool hasAny = false;
  for (const auto& element : textElements) {
    auto textBounds = ComputeEmbeddedTextBounds(element.node);
    if (textBounds.width <= 0 && textBounds.height <= 0) {
      continue;
    }
    if (!hasAny) {
      totalBounds = textBounds;
      hasAny = true;
    } else {
      totalBounds = RectUnion(totalBounds, textBounds);
    }
  }
  return totalBounds;
}

TextLayoutResult TextLayout::Layout(const std::vector<TextElement>& textElements,
                                    const TextLayoutParams& params, LayoutContext* context,
                                    bool useEmbeddedGlyphRuns) {
  if (textElements.empty()) {
    return {};
  }
  TextLayoutContext layoutContext(context);
  TextLayoutResult result = {};
  if (useEmbeddedGlyphRuns && AllHaveEmbeddedGlyphRuns(textElements)) {
    // Embedded path: only compute bounds. TextBlob generation is deferred to the caller
    // (TextBox::updateLayout or LayerBuilder) which applies the inverse matrix.
    result.bounds = MergeEmbeddedBounds(textElements);
  } else {
    result = layoutContext.processTextWithLayout(textElements, params);
  }
  return result;
}

}  // namespace pagx
