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

#include "pagx/utils/TextUtils.h"
#include <cmath>
#include <cstdio>
#include <limits>
#include "base/utils/MathUtil.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/PathData.h"
#include "renderer/ToTGFX.h"
#include "renderer/UTF8Utils.h"

namespace pagx {

const TextBox* FindModifierTextBox(const std::vector<Element*>& elements) {
  for (auto* e : elements) {
    if (e->nodeType() == NodeType::TextBox) {
      auto* tb = static_cast<const TextBox*>(e);
      if (tb->elements.empty()) {
        return tb;
      }
    }
  }
  return nullptr;
}

GlyphRunPlacement ResolveGlyphRunPlacement(const GlyphRun& run, size_t index, float advance,
                                           float cursorX) {
  GlyphRunPlacement placement = {};
  placement.position = {cursorX, run.y};
  if (index < run.positions.size()) {
    placement.position = {run.x + run.positions[index].x, run.y + run.positions[index].y};
    if (index < run.xOffsets.size()) {
      placement.position.x += run.xOffsets[index];
    }
  } else if (index < run.xOffsets.size()) {
    placement.position.x = run.x + run.xOffsets[index];
  }
  if (index < run.anchors.size()) {
    placement.anchorOffset = run.anchors[index];
  }
  placement.anchor = {advance * 0.5f + placement.anchorOffset.x, placement.anchorOffset.y};
  bool hasRotation = index < run.rotations.size() && run.rotations[index] != 0;
  bool hasSkew = index < run.skews.size() && run.skews[index] != 0;
  bool hasScale =
      index < run.scales.size() && (run.scales[index].x != 1 || run.scales[index].y != 1);
  if (!hasRotation && !hasSkew && !hasScale) {
    placement.transform = Matrix::Translate(placement.position.x, placement.position.y);
    return placement;
  }
  auto matrix = tgfx::Matrix::MakeTrans(placement.position.x + placement.anchor.x,
                                        placement.position.y + placement.anchor.y);
  if (index < run.rotations.size()) {
    matrix.preRotate(run.rotations[index]);
  }
  if (index < run.skews.size()) {
    auto shear = tgfx::Matrix::I();
    shear.setSkewX(-std::tan(pag::DegreesToRadians(run.skews[index])));
    matrix.preConcat(shear);
  }
  if (index < run.scales.size()) {
    matrix.preScale(run.scales[index].x, run.scales[index].y);
  }
  matrix.preTranslate(-placement.anchor.x, -placement.anchor.y);
  placement.transform = FromTGFX(matrix);
  return placement;
}

namespace {

struct PositionedGlyph {
  const Glyph* glyph = nullptr;
  Matrix transform;
  size_t glyphIndex = 0;
};

// Shared per-glyph walker — both ComputeGlyphPaths (vector outlines) and
// ComputeGlyphImages (bitmap glyphs) need exactly the same positioning logic
// (positions / xOffsets / per-glyph anchor + rotation / skew / scale) and only
// differ in which glyph kind they emit. Keeping the math in one place ensures
// path glyphs and image glyphs in the same GlyphRun stay perfectly aligned.
//
// Returns every non-zero glyph in document order with the layer-space glyph
// matrix already composed. Callers filter for the kind they need (path vs.
// image) instead of the walker knowing about either.
static std::vector<PositionedGlyph> WalkGlyphs(const Text& text, float textPosX, float textPosY) {
  auto placements = ComputeGlyphPlacements(text, textPosX, textPosY);
  std::vector<PositionedGlyph> result;
  result.reserve(placements.size());
  for (const auto& placement : placements) {
    result.push_back({placement.glyph, placement.transform, placement.glyphIndex});
  }
  return result;
}

// Turns a PositionedGlyph into a GlyphImage entry if the glyph carries a
// bitmap, applying the design-space offset so pixel (0,0) maps to the image's
// top-left in layer space. Kept separate from the walker so ComputeGlyphImages
// and the combined API share identical image-placement math.
static bool TryMakeGlyphImage(const Glyph* glyph, const Matrix& transform, GlyphImage* out) {
  if (!glyph->image) {
    return false;
  }
  Matrix imageMatrix = transform;
  if (glyph->offset.x != 0 || glyph->offset.y != 0) {
    imageMatrix = imageMatrix * Matrix::Translate(glyph->offset.x, glyph->offset.y);
  }
  *out = {imageMatrix, glyph->image};
  return true;
}

static bool TryMakeGlyphPath(const Glyph* glyph, const Matrix& transform, GlyphPath* out) {
  if (!glyph->path || glyph->path->isEmpty()) {
    return false;
  }
  auto pathMatrix = transform * Matrix::Translate(glyph->offset.x, glyph->offset.y);
  *out = {pathMatrix, glyph->path};
  return true;
}

}  // namespace

std::vector<GlyphPlacement> ComputeGlyphPlacements(
    const Text& text, float textPosX, float textPosY,
    const std::vector<GlyphTransformOverride>& transforms) {
  std::vector<GlyphPlacement> result;
  size_t totalGlyphs = 0;
  for (const auto* run : text.glyphRuns) {
    if (run == nullptr || run->glyphs.size() > std::numeric_limits<size_t>::max() - totalGlyphs) {
      return {};
    }
    totalGlyphs += run->glyphs.size();
  }
  result.reserve(totalGlyphs);
  size_t glyphIndex = 0;
  for (const auto* run : text.glyphRuns) {
    if (!run->font || run->font->unitsPerEm <= 0 || run->glyphs.empty()) {
      glyphIndex += run->glyphs.size();
      continue;
    }
    float scale = run->fontSize / static_cast<float>(run->font->unitsPerEm);
    float currentX = run->x;
    for (size_t i = 0; i < run->glyphs.size(); i++) {
      size_t currentGlyphIndex = glyphIndex++;
      uint16_t glyphID = run->glyphs[i];
      if (glyphID == 0) {
        continue;
      }
      auto glyphIndexInFont = static_cast<size_t>(glyphID) - 1;
      if (glyphIndexInFont >= run->font->glyphs.size()) {
        continue;
      }
      auto* glyph = run->font->glyphs[glyphIndexInFont];
      if (!glyph) {
        continue;
      }
      float advance = glyph->advance * scale;
      auto placement = ResolveGlyphRunPlacement(*run, i, advance, currentX);
      currentX += advance;
      auto transform =
          Matrix::Translate(textPosX, textPosY) * placement.transform * Matrix::Scale(scale, scale);
      if (currentGlyphIndex < transforms.size() && transforms[currentGlyphIndex].valid) {
        transform = transforms[currentGlyphIndex].transform;
      }
      Point anchor = {};
      if (scale != 0) {
        anchor = {placement.anchor.x / scale, placement.anchor.y / scale};
      }
      result.push_back({glyph, transform, anchor, advance, currentGlyphIndex});
    }
  }
  return result;
}

void ComputeGlyphPathsAndImages(const Text& text, float textPosX, float textPosY,
                                std::vector<GlyphPath>* paths, std::vector<GlyphImage>* images) {
  if (paths == nullptr && images == nullptr) {
    return;
  }
  auto positioned = WalkGlyphs(text, textPosX, textPosY);
  if (paths) {
    paths->reserve(paths->size() + positioned.size());
  }
  if (images) {
    images->reserve(images->size() + positioned.size());
  }
  for (const auto& entry : positioned) {
    if (paths) {
      GlyphPath path = {};
      if (TryMakeGlyphPath(entry.glyph, entry.transform, &path)) {
        paths->push_back(path);
      }
    }
    if (images) {
      GlyphImage image = {};
      if (TryMakeGlyphImage(entry.glyph, entry.transform, &image)) {
        images->push_back(image);
      }
    }
  }
}

std::vector<GlyphPath> ComputeGlyphPaths(const Text& text, float textPosX, float textPosY) {
  std::vector<GlyphPath> result;
  ComputeGlyphPathsAndImages(text, textPosX, textPosY, &result, nullptr);
  return result;
}

std::vector<GlyphImage> ComputeGlyphImages(const Text& text, float textPosX, float textPosY) {
  std::vector<GlyphImage> result;
  ComputeGlyphPathsAndImages(text, textPosX, textPosY, nullptr, &result);
  return result;
}

std::vector<GlyphDrawItem> ComputeGlyphDrawItems(const Text& text, float textPosX, float textPosY) {
  return ComputeGlyphDrawItems(text, textPosX, textPosY, {});
}

std::vector<GlyphDrawItem> ComputeGlyphDrawItems(
    const Text& text, float textPosX, float textPosY,
    const std::vector<GlyphTransformOverride>& transforms) {
  auto placements = ComputeGlyphPlacements(text, textPosX, textPosY, transforms);
  std::vector<GlyphDrawItem> result = {};
  result.reserve(placements.size());
  for (const auto& placement : placements) {
    GlyphPath path = {};
    if (TryMakeGlyphPath(placement.glyph, placement.transform, &path)) {
      GlyphDrawItem item = {};
      item.transform = path.transform;
      item.pathData = path.pathData;
      item.glyphIndex = placement.glyphIndex;
      result.push_back(item);
    }
    GlyphImage image = {};
    if (TryMakeGlyphImage(placement.glyph, placement.transform, &image)) {
      GlyphDrawItem item = {};
      item.transform = image.transform;
      item.image = image.image;
      item.glyphIndex = placement.glyphIndex;
      result.push_back(item);
    }
  }
  return result;
}

size_t TextGlyphCount(const Text& text) {
  size_t count = 0;
  for (const auto* run : text.glyphRuns) {
    if (run != nullptr) {
      count += run->glyphs.size();
    }
  }
  return count;
}

Rect ComputeGlyphRunTextBounds(const Text& text) {
  // Horizontal span: walk the pen exactly like WalkGlyphs (same positions /
  // xOffsets / advance-accumulator fallback and the same missing-glyph skips),
  // tracking each rendered glyph's pen origin and its advance edge. This yields
  // the advance-width span that TextLayout records in perTextBounds, rather than
  // the ink-only width, so start/centre/end anchoring reproduces the interactive
  // layout. Per-glyph rotation / skew / scale doesn't move the pen and is
  // intentionally ignored here (it only reshapes the glyph, not its advance).
  float minX = std::numeric_limits<float>::max();
  float maxX = std::numeric_limits<float>::lowest();
  bool hasGlyph = false;
  for (const auto* run : text.glyphRuns) {
    if (run == nullptr || !run->font || run->font->unitsPerEm <= 0 || run->glyphs.empty()) {
      continue;
    }
    float scale = run->fontSize / static_cast<float>(run->font->unitsPerEm);
    float currentX = run->x;
    for (size_t i = 0; i < run->glyphs.size(); i++) {
      uint16_t glyphID = run->glyphs[i];
      if (glyphID == 0) {
        continue;
      }
      auto glyphIndex = static_cast<size_t>(glyphID) - 1;
      if (glyphIndex >= run->font->glyphs.size()) {
        continue;
      }
      auto* glyph = run->font->glyphs[glyphIndex];
      if (!glyph) {
        continue;
      }
      float advance = glyph->advance * scale;
      auto placement = ResolveGlyphRunPlacement(*run, i, advance, currentX);
      currentX += advance;
      minX = std::min(minX, placement.position.x);
      maxX = std::max(maxX, placement.position.x + advance);
      hasGlyph = true;
    }
  }
  if (!hasGlyph) {
    return {};
  }
  float width = std::max(0.0f, maxX - minX);

  // Vertical extent: the authored linebox height on the first GlyphRun that
  // carries bounds is the value layout produced, so prefer it. Its top is at
  // bounds.y (in the same local space) so we keep that offset. Fall back to the
  // union of glyph path ink heights only when no authored bounds exist (e.g. a
  // hand-authored document that never went through the layout/embed pass).
  float top = std::numeric_limits<float>::max();
  float bottom = std::numeric_limits<float>::lowest();
  for (const auto* run : text.glyphRuns) {
    if (run == nullptr) {
      continue;
    }
    if (run->bounds.height > 0) {
      top = run->bounds.y;
      bottom = run->bounds.y + run->bounds.height;
      break;
    }
  }
  if (bottom <= top) {
    top = std::numeric_limits<float>::max();
    bottom = std::numeric_limits<float>::lowest();
    auto paths = ComputeGlyphPaths(text, 0.0f, 0.0f);
    for (const auto& gp : paths) {
      if (!gp.pathData || gp.pathData->isEmpty()) {
        continue;
      }
      auto pb = const_cast<PathData*>(gp.pathData)->getBounds();
      const Point corners[4] = {{pb.x, pb.y},
                                {pb.x + pb.width, pb.y},
                                {pb.x, pb.y + pb.height},
                                {pb.x + pb.width, pb.y + pb.height}};
      for (const auto& corner : corners) {
        Point p = gp.transform.mapPoint(corner);
        top = std::min(top, p.y);
        bottom = std::max(bottom, p.y);
      }
    }
  }
  if (bottom <= top) {
    // Bitmap glyphs may carry neither authored GlyphRun bounds nor vector
    // outlines. Keep their authoritative horizontal pen span even though the
    // vertical extent is unknown so editable-text exporters can still recover
    // an inline run's absolute X position from positions[].
    return Rect::MakeXYWH(minX, 0.0f, width, 0.0f);
  }
  return Rect::MakeXYWH(minX, top, width, bottom - top);
}

bool HasNonASCII(const std::string& str) {
  for (unsigned char c : str) {
    if (c > 127) {
      return true;
    }
  }
  return false;
}

namespace {

// Visitor used by DetectTextLang. Stores the first non-ASCII script tag
// encountered so the caller can return the early-exit result. Defined as a
// struct (not a lambda) per project convention.
struct DetectLangVisitor {
  const char* result = nullptr;
  bool operator()(uint32_t cp) {
    if ((cp >= 0x3040 && cp <= 0x30FF) ||    // Hiragana + Katakana
        (cp >= 0x3400 && cp <= 0x4DBF) ||    // CJK Extension A
        (cp >= 0x4E00 && cp <= 0x9FFF) ||    // CJK Unified Ideographs
        (cp >= 0xAC00 && cp <= 0xD7A3) ||    // Hangul Syllables
        (cp >= 0xF900 && cp <= 0xFAFF) ||    // CJK Compatibility Ideographs
        (cp >= 0xFF00 && cp <= 0xFFEF) ||    // Halfwidth / fullwidth forms
        (cp >= 0x20000 && cp <= 0x2FFFF)) {  // CJK Extensions B..F + suppl.
      result = "zh-CN";
      return false;
    }
    if (cp >= 0x0590 && cp <= 0x05FF) {  // Hebrew
      result = "he-IL";
      return false;
    }
    if ((cp >= 0x0600 && cp <= 0x06FF) ||  // Arabic
        (cp >= 0x0750 && cp <= 0x077F) ||  // Arabic Supplement
        (cp >= 0x08A0 && cp <= 0x08FF) ||  // Arabic Extended-A
        (cp >= 0xFB50 && cp <= 0xFDFF) ||  // Arabic Presentation Forms-A
        (cp >= 0xFE70 && cp <= 0xFEFF)) {  // Arabic Presentation Forms-B
      result = "ar-SA";
      return false;
    }
    return true;
  }
};

}  // namespace

// Heuristic classification of a text run into an OOXML xml:lang tag. PowerPoint
// paints a spellcheck squiggle under any run whose declared language doesn't
// match its glyphs, so emitting "en-US" for CJK/Hebrew/Arabic text yields
// visible red underlines on a correctly rendered document. We walk the UTF-8
// bytes and pick the first non-ASCII script encountered: CJK -> "zh-CN",
// Hebrew -> "he-IL", Arabic -> "ar-SA"; runs with no recognised non-ASCII
// script stay on "en-US", matching PowerPoint's own default.
std::string DetectTextLang(const std::string& utf8) {
  DetectLangVisitor visitor;
  IterateUTF8Codepoints(utf8, visitor);
  return visitor.result ? std::string(visitor.result) : "en-US";
}

namespace {

// Visitor used by HasRTLParagraphBase. Reports the first strong-directional
// character it sees through `result` (true = RTL, false = LTR) and stops the
// walk. Codepoints with weak / neutral directionality leave `decided` false so
// the caller falls back to the default LTR.
struct ParagraphBaseDirectionVisitor {
  bool decided = false;
  bool result = false;
  bool operator()(uint32_t cp) {
    // Strong RTL: Hebrew, Arabic, Syriac, Thaana, NKo, and the Arabic
    // presentation forms. Covers the common cases the PAGX exporter sees.
    if ((cp >= 0x0590 && cp <= 0x05FF) ||  // Hebrew
        (cp >= 0x0600 && cp <= 0x06FF) ||  // Arabic
        (cp >= 0x0700 && cp <= 0x074F) ||  // Syriac
        (cp >= 0x0750 && cp <= 0x077F) ||  // Arabic Supplement
        (cp >= 0x0780 && cp <= 0x07BF) ||  // Thaana
        (cp >= 0x07C0 && cp <= 0x07FF) ||  // NKo
        (cp >= 0x08A0 && cp <= 0x08FF) ||  // Arabic Extended-A
        (cp >= 0xFB1D && cp <= 0xFDFF) ||  // Hebrew / Arabic Presentation Forms-A
        (cp >= 0xFE70 && cp <= 0xFEFF)) {  // Arabic Presentation Forms-B
      decided = true;
      result = true;
      return false;
    }
    // Strong LTR: ASCII letters, Latin-1 letters, Greek / Cyrillic / Armenian,
    // and the common CJK blocks reused above. Anything identified here halts
    // the scan with an LTR result.
    if ((cp >= 0x0041 && cp <= 0x005A) ||    // A-Z
        (cp >= 0x0061 && cp <= 0x007A) ||    // a-z
        (cp >= 0x00C0 && cp <= 0x024F) ||    // Latin-1 Suppl + Extended-A/B
        (cp >= 0x0370 && cp <= 0x03FF) ||    // Greek
        (cp >= 0x0400 && cp <= 0x04FF) ||    // Cyrillic
        (cp >= 0x0530 && cp <= 0x058F) ||    // Armenian
        (cp >= 0x3040 && cp <= 0x30FF) ||    // Hiragana + Katakana
        (cp >= 0x3400 && cp <= 0x4DBF) ||    // CJK Extension A
        (cp >= 0x4E00 && cp <= 0x9FFF) ||    // CJK Unified Ideographs
        (cp >= 0xAC00 && cp <= 0xD7A3) ||    // Hangul Syllables
        (cp >= 0xF900 && cp <= 0xFAFF) ||    // CJK Compatibility Ideographs
        (cp >= 0x20000 && cp <= 0x2FFFF)) {  // CJK Extensions B..F + suppl.
      decided = true;
      result = false;
      return false;
    }
    return true;
  }
};

}  // namespace

// Paragraph base direction per UBA rules P2/P3: scan code points in order,
// take the direction of the first strong-directional character. Hebrew and
// Arabic code points in the RTL blocks are strong-R (or strong-AL for Arabic).
// ASCII letters and CJK are strong-L. Everything else (digits, punctuation,
// whitespace) is weak/neutral and does not determine the base direction. If
// no strong character is found the paragraph defaults to LTR.
bool HasRTLParagraphBase(const std::string& utf8) {
  ParagraphBaseDirectionVisitor visitor;
  IterateUTF8Codepoints(utf8, visitor);
  return visitor.decided ? visitor.result : false;
}

std::string UTF8ToUTF16BEHex(const std::string& utf8) {
  std::string hex;
  hex.reserve(utf8.size() * 6);
  size_t i = 0;
  while (i < utf8.size()) {
    uint32_t cp = 0;
    auto c = static_cast<unsigned char>(utf8[i]);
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
    for (size_t j = 1; j < bytes && (i + j) < utf8.size(); j++) {
      cp = (cp << 6) | (static_cast<unsigned char>(utf8[i + j]) & 0x3Fu);
    }
    i += bytes;
    char buf[9];
    if (cp <= 0xFFFF) {
      snprintf(buf, sizeof(buf), "%04X", cp);
    } else {
      cp -= 0x10000;
      snprintf(buf, sizeof(buf), "%04X%04X", 0xD800 + (cp >> 10), 0xDC00 + (cp & 0x3FF));
    }
    hex += buf;
  }
  return hex;
}

// The layout pass already resolved the authored priority order, so final output must read that
// result instead of re-deriving it. A modifier-only TextBox keeps its authored size as a
// measurement input, but its percentage or dual-edge axis only counts once layout assigned it.
float EffectiveTextBoxWidth(const TextBox* box) {
  float resolved = box->resolvedLayoutSize().width;
  if (!box->elements.empty()) {
    return resolved;
  }
  bool constrained =
      !std::isnan(box->percentWidth) || (!std::isnan(box->left) && !std::isnan(box->right));
  if (constrained) {
    return resolved;
  }
  if (std::isnan(box->width)) {
    return NAN;
  }
  return std::isnan(resolved) ? box->width : resolved;
}

float EffectiveTextBoxHeight(const TextBox* box) {
  float resolved = box->resolvedLayoutSize().height;
  if (!box->elements.empty()) {
    return resolved;
  }
  bool constrained =
      !std::isnan(box->percentHeight) || (!std::isnan(box->top) && !std::isnan(box->bottom));
  if (constrained) {
    return resolved;
  }
  if (std::isnan(box->height)) {
    return NAN;
  }
  return std::isnan(resolved) ? box->height : resolved;
}

TextLayoutParams MakeTextBoxParams(const TextBox* box) {
  bool hasPadding = !box->padding.isZero();
  float boxW = EffectiveTextBoxWidth(box);
  float boxH = EffectiveTextBoxHeight(box);
  if (hasPadding) {
    if (!std::isnan(boxW)) {
      boxW = std::max(0.0f, boxW - box->padding.left - box->padding.right);
    }
    if (!std::isnan(boxH)) {
      boxH = std::max(0.0f, boxH - box->padding.top - box->padding.bottom);
    }
  }
  TextLayoutParams params = {};
  params.boxWidth = boxW;
  params.boxHeight = boxH;
  params.textAlign = box->textAlign;
  params.paragraphAlign = box->paragraphAlign;
  params.writingMode = box->writingMode;
  params.lineHeight = box->lineHeight;
  params.wordWrap = box->wordWrap;
  params.overflow = box->overflow;
  return params;
}

TextLayoutParams MakeStandaloneParams(const Text* text) {
  TextLayoutParams params = {};
  params.baseline = text->baseline;
  switch (text->textAnchor) {
    case TextAnchor::Start:
      params.textAlign = TextAlign::Start;
      break;
    case TextAnchor::Center:
      params.textAlign = TextAlign::Center;
      break;
    case TextAnchor::End:
      params.textAlign = TextAlign::End;
      break;
  }
  // Forward the textScale applied by LayoutNode::setLayoutSize when fitting the Text into a
  // dual-axis constraint (e.g. left+right, width="100%"). Without this, re-running TextLayout
  // here uses the authored fontSize while WriteSharedTextAttrs emits the scaled renderFontSize(),
  // so baselineY/lineWidth are computed at the wrong scale and the exported text overflows its
  // container. renderFontSize() is the public mirror of fontSize*textScale; derive the scale from
  // it so we don't need to expose Text::textScale.
  if (text->fontSize > 0.0f) {
    params.textScale = text->renderFontSize() / text->fontSize;
  }
  return params;
}

static std::shared_ptr<AllocationReservation> ReserveGlyphStrings(const std::string& text,
                                                                  const std::string& family,
                                                                  const std::string& style) {
  auto budget = GetAllocationBudget();
  size_t bytes = 3;
  for (const auto* value : {&text, &family, &style}) {
    if (value->size() > std::numeric_limits<size_t>::max() - bytes) {
      budget->reject("glyph attribute string allocation size overflow");
      return nullptr;
    }
    bytes += value->size();
  }
  size_t characters = 0;
  for (size_t position = 0; position < text.size();) {
    if (characters >= budget->remaining(AllocationKind::Glyphs)) {
      budget->reject("source allocation budget exceeded: glyph attribute input");
      return nullptr;
    }
    position += UTF8CharLength(text.data() + position, text.size() - position);
    ++characters;
  }
  auto storage = std::make_shared<AllocationReservation>(budget, AllocationKind::WorkingBytes);
  return storage->resize(bytes) ? storage : nullptr;
}

TextGlyphParams MakeGlyphParams(const Text* text) {
  TextGlyphParams params = {};
  if (text == nullptr) {
    params.valid = false;
    return params;
  }
  params.storage = ReserveGlyphStrings(text->text, text->fontFamily, text->fontStyle);
  if (params.storage == nullptr) {
    params.valid = false;
    return params;
  }
  params.text = text->text;
  params.fontFamily = text->fontFamily;
  params.fontStyle = text->fontStyle;
  params.fontSize = text->fontSize;
  params.letterSpacing = text->letterSpacing;
  params.fauxBold = text->fauxBold;
  params.fauxItalic = text->fauxItalic;
  return params;
}

TextGlyphParams CopyGlyphParams(const TextGlyphParams& glyph) {
  TextGlyphParams result = {};
  auto storage =
      glyph.valid ? ReserveGlyphStrings(glyph.text, glyph.fontFamily, glyph.fontStyle) : nullptr;
  if (storage == nullptr) {
    result.valid = false;
    return result;
  }
  result = glyph;
  result.storage = std::move(storage);
  return result;
}

bool SetGlyphParamsString(TextGlyphParams& glyph, const std::string& channel,
                          const std::string& value) {
  auto* field = channel == "text"         ? &glyph.text
                : channel == "fontFamily" ? &glyph.fontFamily
                : channel == "fontStyle"  ? &glyph.fontStyle
                                          : nullptr;
  if (field == nullptr) {
    return false;
  }
  auto storage = ReserveGlyphStrings(channel == "text" ? value : glyph.text,
                                     channel == "fontFamily" ? value : glyph.fontFamily,
                                     channel == "fontStyle" ? value : glyph.fontStyle);
  if (storage == nullptr) {
    return false;
  }
  *field = value;
  glyph.storage = std::move(storage);
  glyph.valid = true;
  return true;
}

std::string StripQuotes(const std::string& s) {
  if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
    return s.substr(1, s.size() - 2);
  }
  return s;
}

}  // namespace pagx
