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

#include "GlyphRunRenderer.h"
#include <cmath>
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include "base/utils/MathUtil.h"
#include "pagx/PAGXDocument.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/FontRenderCache.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/Text.h"
#include "pagx/utils/Base64.h"
#include "renderer/BidiResolver.h"
#include "renderer/LineBreaker.h"
#include "renderer/ToTGFX.h"
#include "renderer/UTF8Utils.h"
#include "tgfx/core/CustomTypeface.h"
#include "tgfx/core/Font.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/RSXform.h"
#include "tgfx/core/TextBlobBuilder.h"

namespace pagx {

using GlyphUnicodeSequenceMap = std::unordered_map<tgfx::GlyphID, std::string>;

struct UTF8Codepoint {
  const char* data = nullptr;
  size_t length = 0;
  tgfx::Unichar unichar = 0;
};

// DecodeUTF8 reports invalid sequences as one-byte U+FFFD, which stays distinguishable from a
// valid three-byte literal U+FFFD.
static bool ParseUTF8Codepoints(const std::string& text, std::vector<UTF8Codepoint>* codepoints) {
  size_t offset = 0;
  while (offset < text.size()) {
    int32_t decoded = 0;
    size_t consumed = DecodeUTF8(text.data() + offset, text.size() - offset, &decoded);
    if (consumed == 0 || (decoded == 0xFFFD && consumed == 1)) {
      return false;
    }
    UTF8Codepoint codepoint = {};
    codepoint.data = text.data() + offset;
    codepoint.length = consumed;
    codepoint.unichar = static_cast<tgfx::Unichar>(decoded);
    codepoints->push_back(codepoint);
    offset += consumed;
  }
  return true;
}

static bool IsValidUTF8Text(const std::string& text) {
  if (text.empty()) {
    return false;
  }
  size_t offset = 0;
  while (offset < text.size()) {
    int32_t decoded = 0;
    size_t consumed = DecodeUTF8(text.data() + offset, text.size() - offset, &decoded);
    if (consumed == 0 || (decoded == 0xFFFD && consumed == 1)) {
      return false;
    }
    offset += consumed;
  }
  return true;
}

// Validates run-local cluster metadata against the TextBlobBuilder contract.
static bool HasValidGlyphRunClusters(const std::string& clusterText,
                                     const std::vector<uint32_t>& clusterOffsets,
                                     size_t glyphCount) {
  if (glyphCount == 0 || clusterText.empty() ||
      clusterText.size() > static_cast<size_t>(UINT32_MAX) || clusterOffsets.size() != glyphCount ||
      !IsValidUTF8Text(clusterText)) {
    return false;
  }
  bool nonDecreasing = true;
  bool nonIncreasing = true;
  uint32_t minOffset = UINT32_MAX;
  for (size_t i = 0; i < glyphCount; i++) {
    const auto offset = clusterOffsets[i];
    if (static_cast<size_t>(offset) >= clusterText.size() ||
        (static_cast<uint8_t>(clusterText[offset]) & 0xC0) == 0x80) {
      return false;
    }
    if (offset < minOffset) {
      minOffset = offset;
    }
    if (i > 0) {
      const auto previous = clusterOffsets[i - 1];
      if (offset < previous) {
        nonDecreasing = false;
      } else if (offset > previous) {
        nonIncreasing = false;
      }
    }
  }
  return minOffset == 0 && (nonDecreasing || nonIncreasing);
}

// Returns true if the matrix can be represented as an RSXform (uniform scale + rotation +
// translation), i.e. the matrix has the form [scos, -ssin, tx; ssin, scos, ty; 0, 0, 1].
static bool IsRSXformCompatible(const tgfx::Matrix& matrix) {
  return pag::FloatNearlyEqual(matrix.getScaleX(), matrix.getScaleY()) &&
         pag::FloatNearlyEqual(matrix.getSkewX(), -matrix.getSkewY());
}

// Positioning modes for TextBlob runs, ordered from most compact to most general.
enum class GlyphPositionMode { Point, RSXform, Matrix };

// Returns the minimum positioning mode that can represent the given matrix.
static GlyphPositionMode ClassifyMatrix(const tgfx::Matrix& matrix) {
  if (matrix.isTranslate()) {
    return GlyphPositionMode::Point;
  }
  if (IsRSXformCompatible(matrix)) {
    return GlyphPositionMode::RSXform;
  }
  return GlyphPositionMode::Matrix;
}

// Promotes the mode to the more general of the two.
static GlyphPositionMode PromoteMode(GlyphPositionMode a, GlyphPositionMode b) {
  return a > b ? a : b;
}

static void WriteGlyphsWithMode(tgfx::TextBlobBuilder& builder, const tgfx::Font& font,
                                const tgfx::GlyphID* glyphs, size_t count,
                                const std::vector<tgfx::Matrix>& glyphMatrices,
                                GlyphPositionMode mode, const std::string& legacyText,
                                const std::string* clusterText = nullptr,
                                const std::vector<uint32_t>* clusterOffsets = nullptr) {
  const bool hasClusterText = clusterText != nullptr && clusterOffsets != nullptr &&
                              HasValidGlyphRunClusters(*clusterText, *clusterOffsets, count);
  const std::string_view text =
      hasClusterText ? std::string_view(*clusterText) : std::string_view();
  const std::vector<uint32_t> emptyOffsets = {};
  const auto& offsets = hasClusterText ? *clusterOffsets : emptyOffsets;
  const tgfx::TextBlobBuilder::RunBuffer* buffer = nullptr;
  if (mode == GlyphPositionMode::Matrix) {
    auto& runBuffer = builder.allocRunMatrix(font, count, text, offsets);
    buffer = &runBuffer;
    memcpy(runBuffer.glyphs, glyphs, count * sizeof(tgfx::GlyphID));
    for (size_t i = 0; i < count; i++) {
      auto& m = glyphMatrices[i];
      size_t offset = i * 6;
      runBuffer.positions[offset + 0] = m.getScaleX();
      runBuffer.positions[offset + 1] = m.getSkewX();
      runBuffer.positions[offset + 2] = m.getTranslateX();
      runBuffer.positions[offset + 3] = m.getSkewY();
      runBuffer.positions[offset + 4] = m.getScaleY();
      runBuffer.positions[offset + 5] = m.getTranslateY();
    }
  } else if (mode == GlyphPositionMode::RSXform) {
    auto& runBuffer = builder.allocRunRSXform(font, count, text, offsets);
    buffer = &runBuffer;
    memcpy(runBuffer.glyphs, glyphs, count * sizeof(tgfx::GlyphID));
    auto* xforms = reinterpret_cast<tgfx::RSXform*>(runBuffer.positions);
    for (size_t i = 0; i < count; i++) {
      auto& m = glyphMatrices[i];
      xforms[i] =
          tgfx::RSXform::Make(m.getScaleX(), m.getSkewY(), m.getTranslateX(), m.getTranslateY());
    }
  } else {
    auto& runBuffer = builder.allocRunPos(font, count, text, offsets);
    buffer = &runBuffer;
    memcpy(runBuffer.glyphs, glyphs, count * sizeof(tgfx::GlyphID));
    auto* positions = reinterpret_cast<tgfx::Point*>(runBuffer.positions);
    for (size_t i = 0; i < count; i++) {
      positions[i] =
          tgfx::Point::Make(glyphMatrices[i].getTranslateX(), glyphMatrices[i].getTranslateY());
    }
  }
  if (!hasClusterText) {
    buffer->text->assign(legacyText);
  }
}

static std::string_view GetGlyphUnicodeSequence(const GlyphUnicodeSequenceMap* sequences,
                                                size_t glyphIndex) {
  if (sequences == nullptr) {
    return {};
  }
  auto it = sequences->find(static_cast<tgfx::GlyphID>(glyphIndex + 1));
  if (it == sequences->end()) {
    return {};
  }
  return std::string_view(it->second);
}

static std::shared_ptr<tgfx::Typeface> BuildTypefaceInternal(
    Font* fontNode, const GlyphUnicodeSequenceMap* unicodeSequences) {
  if (fontNode == nullptr || fontNode->glyphs.empty()) {
    return nullptr;
  }
  bool hasPath = false;
  bool hasImage = false;
  for (const auto& glyph : fontNode->glyphs) {
    if (glyph->path != nullptr) {
      hasPath = true;
    }
    if (glyph->image != nullptr) {
      hasImage = true;
    }
  }
  if (hasPath == hasImage) {
    return nullptr;
  }

  std::shared_ptr<tgfx::Typeface> typeface = nullptr;
  if (hasPath) {
    tgfx::PathTypefaceBuilder builder(fontNode->unitsPerEm);
    for (size_t i = 0; i < fontNode->glyphs.size(); i++) {
      const auto& glyph = fontNode->glyphs[i];
      auto sequence = GetGlyphUnicodeSequence(unicodeSequences, i);
      tgfx::GlyphID builderID = 0;
      if (glyph->path != nullptr) {
        auto path = ToTGFX(*glyph->path);
        if (glyph->offset.x != 0 || glyph->offset.y != 0) {
          path.transform(tgfx::Matrix::MakeTrans(glyph->offset.x, glyph->offset.y));
        }
        builderID = unicodeSequences != nullptr ? builder.addGlyph(path, glyph->advance, sequence)
                                                : builder.addGlyph(path, glyph->advance);
      } else {
        builderID = unicodeSequences != nullptr
                        ? builder.addGlyph(tgfx::Path(), glyph->advance, sequence)
                        : builder.addGlyph(tgfx::Path(), glyph->advance);
      }
      if (builderID == 0 && unicodeSequences != nullptr) {
        return nullptr;
      }
    }
    typeface = builder.detach();
  } else {
    tgfx::ImageTypefaceBuilder builder(fontNode->unitsPerEm);
    for (size_t i = 0; i < fontNode->glyphs.size(); i++) {
      const auto& glyph = fontNode->glyphs[i];
      if (glyph->image == nullptr) {
        if (unicodeSequences != nullptr) {
          return nullptr;
        }
        continue;
      }
      std::shared_ptr<tgfx::ImageCodec> codec = nullptr;
      auto imageNode = glyph->image;
      if (imageNode->data != nullptr) {
        codec = tgfx::ImageCodec::MakeFrom(ToTGFXData(imageNode->data));
      } else if (IsDataUri(imageNode->filePath)) {
        auto data = DecodeBase64DataURI(imageNode->filePath);
        if (data) {
          codec = tgfx::ImageCodec::MakeFrom(ToTGFXData(data));
        }
      } else if (!imageNode->filePath.empty()) {
        codec = tgfx::ImageCodec::MakeFrom(imageNode->filePath);
      }
      if (!codec) {
        if (unicodeSequences != nullptr) {
          return nullptr;
        }
        continue;
      }
      auto sequence = GetGlyphUnicodeSequence(unicodeSequences, i);
      auto builderID =
          unicodeSequences != nullptr
              ? builder.addGlyph(codec, ToTGFX(glyph->offset), glyph->advance, sequence)
              : builder.addGlyph(codec, ToTGFX(glyph->offset), glyph->advance);
      if (builderID == 0 && unicodeSequences != nullptr) {
        return nullptr;
      }
    }
    typeface = builder.detach();
  }
  return typeface;
}

static std::shared_ptr<tgfx::Typeface> BuildTypefaceWithMapping(
    Font* fontNode, const GlyphUnicodeSequenceMap& unicodeSequences) {
  if (fontNode == nullptr) {
    return nullptr;
  }
  return BuildTypefaceInternal(fontNode, &unicodeSequences);
}

std::shared_ptr<tgfx::Typeface> GlyphRunRenderer::BuildTypefaceFromFont(Font* fontNode) {
  if (fontNode == nullptr) {
    return nullptr;
  }
  if (fontNode->renderCache == nullptr) {
    fontNode->renderCache = std::make_unique<FontRenderCache>();
  }
  auto& cache = *fontNode->renderCache;
  if (cache.built) {
    return cache.typeface;
  }

  // Mark the build as attempted up-front so that pathological Fonts (empty glyphs, mixed
  // path+image, or builders that fail to detach) are not retried on every render call.
  cache.built = true;
  auto typeface = BuildTypefaceInternal(fontNode, nullptr);
  cache.typeface = typeface;
  return typeface;
}

struct ResolvedGlyphRun {
  std::shared_ptr<tgfx::Typeface> typeface = nullptr;
  std::string actualText = {};
};

struct EmbeddedGlyphMapping {
  Font* font = nullptr;
  tgfx::GlyphID glyphID = 0;
  std::string unicodeSequence = {};
};

struct FontMappingState {
  GlyphUnicodeSequenceMap glyphToUnicode = {};
  bool valid = true;
};

static void AccumulateFontMappingState(std::unordered_map<Font*, FontMappingState>* fontStates,
                                       const std::vector<EmbeddedGlyphMapping>& entries) {
  for (const auto& entry : entries) {
    if (entry.font == nullptr) {
      continue;
    }
    auto& state = (*fontStates)[entry.font];
    if (entry.glyphID == 0 || entry.glyphID > entry.font->glyphs.size()) {
      state.valid = false;
      continue;
    }
    auto inserted = state.glyphToUnicode.emplace(entry.glyphID, entry.unicodeSequence);
    if (!inserted.second && inserted.first->second != entry.unicodeSequence) {
      state.valid = false;
    }
  }
}

static bool IsGlyphRunSeparator(const UTF8Codepoint& codepoint) {
  return codepoint.length == 1 && (codepoint.data[0] == '\n' || codepoint.data[0] == '\t');
}

// Static font mappings describe one glyph's confirmed UTF-8 scalar sequence; attached layout
// separators and invalid scalar encodings stay unknown.
static bool IsValidStaticUnicodeSequence(const std::string& sequence) {
  if (sequence.empty()) {
    return false;
  }
  size_t offset = 0;
  while (offset < sequence.size()) {
    int32_t decoded = 0;
    size_t consumed = DecodeUTF8(sequence.data() + offset, sequence.size() - offset, &decoded);
    if (consumed == 0 || decoded <= 0 || (decoded == 0xFFFD && consumed == 1) || decoded == '\t' ||
        decoded == '\n' || decoded == '\r') {
      return false;
    }
    offset += consumed;
  }
  return true;
}

// Rejects code points that LineBreaker classifies as combining marks or emoji components, whose
// glyph order or one-to-one source slot mapping cannot be verified from the slot-consuming PAGX
// contract.
static bool IsUnsafeMappingCodepoint(tgfx::Unichar unichar) {
  return LineBreaker::GetLineBreakClass(unichar) == LineBreakClass::CM;
}

static bool HasUnsafeEmbeddedBidi(const std::string& text) {
  if (text.empty()) {
    return false;
  }
  auto bidi = BidiResolver::Resolve(text);
  if (bidi.isRTL) {
    return true;
  }
  for (const auto& run : bidi.runs) {
    if (run.level != 0) {
      return true;
    }
  }
  return false;
}

static bool ConsumeEmbeddedCodepoint(const std::vector<UTF8Codepoint>& codepoints,
                                     size_t* codepointIndex, std::string* pendingSeparators,
                                     UTF8Codepoint* codepoint) {
  while (*codepointIndex < codepoints.size() && IsGlyphRunSeparator(codepoints[*codepointIndex])) {
    const auto& separator = codepoints[*codepointIndex];
    pendingSeparators->append(separator.data, separator.length);
    (*codepointIndex)++;
  }
  if (*codepointIndex >= codepoints.size()) {
    return false;
  }
  *codepoint = codepoints[*codepointIndex];
  (*codepointIndex)++;
  return true;
}

static void FlushPendingSeparators(std::string* pendingSeparators, std::string* actualText) {
  if (pendingSeparators->empty()) {
    return;
  }
  actualText->append(*pendingSeparators);
  pendingSeparators->clear();
}

static bool CollectEmbeddedRunTexts(const GlyphRun& run,
                                    const std::vector<UTF8Codepoint>& codepoints,
                                    size_t* codepointIndex, std::string* pendingSeparators,
                                    ResolvedGlyphRun* resolved,
                                    std::vector<EmbeddedGlyphMapping>* mappings) {
  for (size_t i = 0; i < run.glyphs.size(); i++) {
    UTF8Codepoint codepoint = {};
    if (!ConsumeEmbeddedCodepoint(codepoints, codepointIndex, pendingSeparators, &codepoint)) {
      return false;
    }
    FlushPendingSeparators(pendingSeparators, &resolved->actualText);
    if (run.glyphs[i] != 0) {
      resolved->actualText.append(codepoint.data, codepoint.length);
      if (mappings != nullptr) {
        EmbeddedGlyphMapping mapping = {};
        mapping.font = run.font;
        mapping.glyphID = run.glyphs[i];
        mapping.unicodeSequence.assign(codepoint.data, codepoint.length);
        mappings->push_back(mapping);
      }
    }
  }
  return true;
}

static bool ComputeEmbeddedMappingEligibility(const Text& text,
                                              std::vector<UTF8Codepoint>* codepoints) {
  bool sourceValid = ParseUTF8Codepoints(text.text, codepoints);
  size_t sourceSlotCount = 0;
  bool unsafeSource = false;
  if (sourceValid) {
    for (const auto& codepoint : *codepoints) {
      if (IsGlyphRunSeparator(codepoint)) {
        continue;
      }
      sourceSlotCount++;
      if (!unsafeSource && IsUnsafeMappingCodepoint(codepoint.unichar)) {
        unsafeSource = true;
      }
    }
    if (!unsafeSource) {
      unsafeSource = HasUnsafeEmbeddedBidi(text.text);
    }
  }
  size_t glyphSlotCount = 0;
  for (const auto* run : text.glyphRuns) {
    if (run == nullptr || run->glyphs.empty()) {
      continue;
    }
    glyphSlotCount += run->glyphs.size();
  }
  return sourceValid && !unsafeSource && sourceSlotCount == glyphSlotCount;
}

static bool CollectEmbeddedMappingEntries(const Text& text,
                                          std::vector<EmbeddedGlyphMapping>* entries) {
  std::vector<UTF8Codepoint> codepoints = {};
  if (!ComputeEmbeddedMappingEligibility(text, &codepoints)) {
    return false;
  }
  size_t codepointIndex = 0;
  std::string pendingSeparators = {};
  for (const auto* run : text.glyphRuns) {
    if (run == nullptr || run->glyphs.empty()) {
      continue;
    }
    ResolvedGlyphRun resolved = {};
    if (!CollectEmbeddedRunTexts(*run, codepoints, &codepointIndex, &pendingSeparators, &resolved,
                                 entries)) {
      return false;
    }
  }
  return true;
}

static bool HasExplicitGlyphRunMetadata(const Text& text) {
  for (const auto* run : text.glyphRuns) {
    if (run != nullptr && (!run->clusterText.empty() || !run->clusterOffsets.empty() ||
                           !run->glyphUnicodeSequences.empty())) {
      return true;
    }
  }
  return false;
}

static void CollectExplicitRunMappingEntries(const GlyphRun& run,
                                             std::vector<EmbeddedGlyphMapping>* entries) {
  if (run.glyphs.empty() || run.glyphUnicodeSequences.size() != run.glyphs.size()) {
    return;
  }
  for (size_t i = 0; i < run.glyphs.size(); i++) {
    if (run.glyphs[i] == 0 || !IsValidStaticUnicodeSequence(run.glyphUnicodeSequences[i])) {
      continue;
    }
    EmbeddedGlyphMapping mapping = {};
    mapping.font = run.font;
    mapping.glyphID = run.glyphs[i];
    mapping.unicodeSequence = run.glyphUnicodeSequences[i];
    entries->push_back(mapping);
  }
}

static bool CollectTextMappingEntries(const Text& text,
                                      std::vector<EmbeddedGlyphMapping>* entries) {
  if (!HasExplicitGlyphRunMetadata(text)) {
    if (!text.allowLegacyGlyphTextInference) {
      return false;
    }
    return CollectEmbeddedMappingEntries(text, entries);
  }
  for (const auto* run : text.glyphRuns) {
    if (run == nullptr || run->glyphs.empty()) {
      continue;
    }
    CollectExplicitRunMappingEntries(*run, entries);
  }
  return true;
}

static bool MappingCoversState(const GlyphRunMappingTable::Entry& entry,
                               const FontMappingState& state) {
  for (const auto& glyphEntry : state.glyphToUnicode) {
    auto it = entry.glyphToUnicode.find(glyphEntry.first);
    if (it == entry.glyphToUnicode.end() || it->second != glyphEntry.second) {
      return false;
    }
  }
  return true;
}

static std::shared_ptr<tgfx::Typeface> BuildMappedTypeface(
    Font* fontNode, const GlyphUnicodeSequenceMap& glyphToUnicode) {
  return BuildTypefaceWithMapping(fontNode, glyphToUnicode);
}

static std::shared_ptr<tgfx::Typeface> ResolveMappedTypeface(Font* fontNode,
                                                             const FontMappingState& state,
                                                             GlyphRunMappingTable* mappingTable) {
  if (mappingTable != nullptr) {
    auto it = mappingTable->fonts.find(fontNode);
    if (it != mappingTable->fonts.end() && MappingCoversState(it->second, state)) {
      auto& entry = it->second;
      if (!entry.built) {
        entry.built = true;
        entry.typeface = BuildMappedTypeface(fontNode, entry.glyphToUnicode);
      }
      return entry.typeface;
    }
  }
  return BuildMappedTypeface(fontNode, state.glyphToUnicode);
}

std::shared_ptr<GlyphRunMappingTable> GlyphRunRenderer::BuildMappingTable(
    const PAGXDocument& document) {
  auto table = std::make_shared<GlyphRunMappingTable>();
  std::unordered_set<Font*> conflictedFonts = {};
  for (const auto& node : document.nodes) {
    if (node == nullptr || node->nodeType() != NodeType::Text) {
      continue;
    }
    const auto* text = static_cast<const Text*>(node.get());
    std::vector<EmbeddedGlyphMapping> entries = {};
    if (!CollectTextMappingEntries(*text, &entries) || entries.empty()) {
      continue;
    }
    std::unordered_map<Font*, FontMappingState> fontStates = {};
    AccumulateFontMappingState(&fontStates, entries);
    for (const auto& stateEntry : fontStates) {
      auto* fontNode = stateEntry.first;
      const auto& state = stateEntry.second;
      if (!state.valid || state.glyphToUnicode.empty() ||
          conflictedFonts.find(fontNode) != conflictedFonts.end()) {
        continue;
      }
      auto& tableEntry = table->fonts[fontNode];
      bool conflict = false;
      for (const auto& glyphEntry : state.glyphToUnicode) {
        auto inserted = tableEntry.glyphToUnicode.emplace(glyphEntry.first, glyphEntry.second);
        if (!inserted.second && inserted.first->second != glyphEntry.second) {
          conflict = true;
          break;
        }
      }
      if (conflict) {
        conflictedFonts.insert(fontNode);
        table->fonts.erase(fontNode);
      }
    }
  }
  return table;
}

static void SkipEmbeddedRunSource(size_t glyphCount, const std::vector<UTF8Codepoint>& codepoints,
                                  size_t* codepointIndex, std::string* pendingSeparators) {
  for (size_t i = 0; i < glyphCount; i++) {
    UTF8Codepoint codepoint = {};
    if (!ConsumeEmbeddedCodepoint(codepoints, codepointIndex, pendingSeparators, &codepoint)) {
      break;
    }
  }
}

static void AppendTrailingEmbeddedSource(const std::vector<UTF8Codepoint>& codepoints,
                                         size_t* codepointIndex, std::string* pendingSeparators,
                                         ResolvedGlyphRun* resolved) {
  FlushPendingSeparators(pendingSeparators, &resolved->actualText);
  while (*codepointIndex < codepoints.size()) {
    const auto& codepoint = codepoints[*codepointIndex];
    (*codepointIndex)++;
    resolved->actualText.append(codepoint.data, codepoint.length);
  }
}

void GlyphRunRenderer::BuildTextBlob(Text* text, const tgfx::Matrix& inverseMatrix,
                                     GlyphRunMappingTable* mappingTable) {
  if (text == nullptr || text->glyphData == nullptr) {
    return;
  }

  const bool hasExplicitMetadata = HasExplicitGlyphRunMetadata(*text);
  const bool allowLegacyInference = !hasExplicitMetadata && text->allowLegacyGlyphTextInference;
  std::vector<UTF8Codepoint> codepoints = {};
  bool mappingEligible = hasExplicitMetadata;
  if (allowLegacyInference) {
    mappingEligible = ComputeEmbeddedMappingEligibility(*text, &codepoints);
  }

  std::vector<ResolvedGlyphRun> resolvedRuns(text->glyphRuns.size());
  std::vector<EmbeddedGlyphMapping> mappingEntries = {};
  std::string pendingSeparators = {};
  size_t codepointIndex = 0;
  size_t lastOutputRun = 0;
  bool hasOutputRun = false;

  // Resolves legacy run text before writing the blob so leftover source can be appended to the
  // last written run. Explicit metadata or disabled legacy inference skip legacy resolution.
  for (size_t runIndex = 0; runIndex < text->glyphRuns.size(); runIndex++) {
    const auto* run = text->glyphRuns[runIndex];
    if (run == nullptr || run->glyphs.empty()) {
      continue;
    }
    auto typeface = BuildTypefaceFromFont(run->font);
    if (typeface == nullptr) {
      if (allowLegacyInference) {
        SkipEmbeddedRunSource(run->glyphs.size(), codepoints, &codepointIndex, &pendingSeparators);
      }
      continue;
    }
    auto& resolved = resolvedRuns[runIndex];
    resolved.typeface = std::move(typeface);
    if (hasExplicitMetadata) {
      CollectExplicitRunMappingEntries(*run, &mappingEntries);
    } else if (allowLegacyInference &&
               !CollectEmbeddedRunTexts(*run, codepoints, &codepointIndex, &pendingSeparators,
                                        &resolved, &mappingEntries)) {
      mappingEligible = false;
    }
    lastOutputRun = runIndex;
    hasOutputRun = true;
  }

  if (hasOutputRun && allowLegacyInference) {
    AppendTrailingEmbeddedSource(codepoints, &codepointIndex, &pendingSeparators,
                                 &resolvedRuns[lastOutputRun]);
  }

  std::unordered_map<Font*, std::shared_ptr<tgfx::Typeface>> mappedTypefaces = {};
  if (mappingEligible && !mappingEntries.empty()) {
    std::unordered_map<Font*, FontMappingState> fontStates = {};
    AccumulateFontMappingState(&fontStates, mappingEntries);
    for (const auto& stateEntry : fontStates) {
      auto* fontNode = stateEntry.first;
      const auto& state = stateEntry.second;
      if (!state.valid || state.glyphToUnicode.empty()) {
        continue;
      }
      auto mappedTypeface = ResolveMappedTypeface(fontNode, state, mappingTable);
      if (mappedTypeface != nullptr) {
        mappedTypefaces[fontNode] = std::move(mappedTypeface);
      }
    }
  }

  tgfx::TextBlobBuilder builder = {};
  builder.setEmitPdfText(text->emitPdfText);
  std::vector<tgfx::Point> anchors = {};
  for (size_t runIndex = 0; runIndex < text->glyphRuns.size(); runIndex++) {
    const auto* run = text->glyphRuns[runIndex];
    if (run == nullptr || run->glyphs.empty()) {
      continue;
    }
    const auto& resolved = resolvedRuns[runIndex];
    if (resolved.typeface == nullptr) {
      continue;
    }

    auto typeface = resolved.typeface;
    auto mapped = mappedTypefaces.find(run->font);
    if (mapped != mappedTypefaces.end()) {
      typeface = mapped->second;
    }
    tgfx::Font font(typeface, run->fontSize);
    font.setFauxBold(text->fauxBold);
    font.setFauxItalic(text->fauxItalic);
    size_t count = run->glyphs.size();

    // Collect anchors for each glyph in this run.
    if (!run->anchors.empty()) {
      for (size_t i = 0; i < count; i++) {
        if (i < run->anchors.size()) {
          anchors.push_back(tgfx::Point::Make(run->anchors[i].x, run->anchors[i].y));
        } else {
          anchors.push_back(tgfx::Point::Zero());
        }
      }
    }

    // Step 1: Compute the final matrix for each glyph (source transform × inverseMatrix).
    bool hasTransforms = !run->scales.empty() || !run->rotations.empty() || !run->skews.empty();
    std::vector<tgfx::Matrix> glyphMatrices(count);
    float currentX = run->x;
    for (size_t i = 0; i < count; i++) {
      float posX = 0;
      float posY = 0;
      if (i < run->positions.size()) {
        posX = run->x + run->positions[i].x;
        posY = run->y + run->positions[i].y;
        if (i < run->xOffsets.size()) {
          posX += run->xOffsets[i];
        }
      } else if (i < run->xOffsets.size()) {
        posX = run->x + run->xOffsets[i];
        posY = run->y;
      } else {
        posX = currentX;
        posY = run->y;
        currentX += font.getAdvance(run->glyphs[i]);
      }

      if (hasTransforms) {
        float sx = (i < run->scales.size()) ? run->scales[i].x : 1.0f;
        float sy = (i < run->scales.size()) ? run->scales[i].y : 1.0f;
        float rotation = (i < run->rotations.size()) ? run->rotations[i] : 0.0f;
        float skew = (i < run->skews.size()) ? run->skews[i] : 0.0f;

        float anchorX = font.getAdvance(run->glyphs[i]) * 0.5f;
        float anchorY = 0.0f;
        if (i < run->anchors.size()) {
          anchorX += run->anchors[i].x;
          anchorY += run->anchors[i].y;
        }

        auto matrix = tgfx::Matrix::I();
        matrix.preTranslate(-anchorX, -anchorY);
        if (sx != 1.0f || sy != 1.0f) {
          matrix.preScale(sx, sy);
        }
        if (skew != 0.0f) {
          float skewRadians = skew * static_cast<float>(M_PI) / 180.0f;
          auto skewMatrix = tgfx::Matrix::I();
          skewMatrix.setSkewX(-std::tan(skewRadians));
          matrix.preConcat(skewMatrix);
        }
        if (rotation != 0.0f) {
          matrix.preRotate(rotation);
        }
        matrix.preTranslate(anchorX, anchorY);
        matrix.preTranslate(posX, posY);
        matrix.postConcat(inverseMatrix);
        glyphMatrices[i] = matrix;
      } else {
        auto matrix = tgfx::Matrix::MakeTrans(posX, posY);
        matrix.postConcat(inverseMatrix);
        glyphMatrices[i] = matrix;
      }
    }

    // Step 2: Classify all glyph matrices to find the most compact positioning mode.
    auto mode = GlyphPositionMode::Point;
    for (size_t i = 0; i < count; i++) {
      mode = PromoteMode(mode, ClassifyMatrix(glyphMatrices[i]));
      if (mode == GlyphPositionMode::Matrix) {
        break;
      }
    }

    // Step 3: Write glyphs into the TextBlob with the determined mode.
    const bool hasClusterMetadata =
        hasExplicitMetadata &&
        HasValidGlyphRunClusters(run->clusterText, run->clusterOffsets, count);
    WriteGlyphsWithMode(builder, font, run->glyphs.data(), count, glyphMatrices, mode,
                        resolved.actualText, hasClusterMetadata ? &run->clusterText : nullptr,
                        hasClusterMetadata ? &run->clusterOffsets : nullptr);
  }

  text->glyphData->textBlob = builder.build();
  text->glyphData->anchors = std::move(anchors);
}

std::shared_ptr<tgfx::TextBlob> GlyphRunRenderer::BuildTextBlobFromLayoutRuns(
    const std::vector<TextLayoutGlyphRun>& runs, const tgfx::Matrix& inverseMatrix,
    const std::string& actualText, bool emitPdfText) {
  tgfx::TextBlobBuilder builder = {};
  builder.setEmitPdfText(emitPdfText);
  bool hasRunActualText = false;
  for (const auto& run : runs) {
    if (run.glyphs.empty() || run.font.getTypeface() == nullptr) {
      continue;
    }
    if (run.positions.size() < run.glyphs.size()) {
      continue;
    }
    if (!run.actualText.empty() || !run.clusterText.empty() || !run.clusterOffsets.empty()) {
      hasRunActualText = true;
      break;
    }
  }
  bool useFallbackText = !hasRunActualText;

  for (auto& run : runs) {
    if (run.glyphs.empty() || run.font.getTypeface() == nullptr) {
      continue;
    }
    if (run.positions.size() < run.glyphs.size()) {
      continue;
    }
    size_t count = run.glyphs.size();
    bool hasXforms = !run.xforms.empty() && run.xforms.size() >= count;

    // Step 1: Compute the final matrix for each glyph.
    std::vector<tgfx::Matrix> glyphMatrices(count);
    for (size_t i = 0; i < count; i++) {
      tgfx::Matrix matrix;
      if (hasXforms) {
        auto& xf = run.xforms[i];
        matrix.setAll(xf.scos, -xf.ssin, xf.tx, xf.ssin, xf.scos, xf.ty);
      } else {
        auto& pos = run.positions[i];
        matrix = tgfx::Matrix::MakeTrans(pos.x, pos.y);
      }
      matrix.postConcat(inverseMatrix);
      glyphMatrices[i] = matrix;
    }

    // Step 2: Classify all glyph matrices to find the most compact positioning mode.
    auto mode = GlyphPositionMode::Point;
    for (size_t i = 0; i < count; i++) {
      mode = PromoteMode(mode, ClassifyMatrix(glyphMatrices[i]));
      if (mode == GlyphPositionMode::Matrix) {
        break;
      }
    }

    // Step 3: Write glyphs into the TextBlob with the determined mode.
    std::string runText = run.actualText;
    if (useFallbackText) {
      runText = actualText;
      useFallbackText = false;
    }
    const bool hasClusterFields = !run.clusterText.empty() || !run.clusterOffsets.empty();
    const bool hasClusterText =
        hasClusterFields && HasValidGlyphRunClusters(run.clusterText, run.clusterOffsets, count);
    if (hasClusterFields && !hasClusterText) {
      runText.clear();
    }
    WriteGlyphsWithMode(builder, run.font, run.glyphs.data(), count, glyphMatrices, mode, runText,
                        hasClusterText ? &run.clusterText : nullptr,
                        hasClusterText ? &run.clusterOffsets : nullptr);
  }

  return builder.build();
}

}  // namespace pagx
