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
                                GlyphPositionMode mode, const std::string* clusterText = nullptr,
                                const std::vector<uint32_t>* clusterOffsets = nullptr) {
  const bool hasClusterText = clusterText != nullptr && clusterOffsets != nullptr &&
                              HasValidGlyphRunClusters(*clusterText, *clusterOffsets, count);
  const std::string_view text =
      hasClusterText ? std::string_view(*clusterText) : std::string_view();
  const std::vector<uint32_t> emptyOffsets = {};
  const auto& offsets = hasClusterText ? *clusterOffsets : emptyOffsets;
  if (mode == GlyphPositionMode::Matrix) {
    auto& runBuffer = builder.allocRunMatrix(font, count, text, offsets);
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
    memcpy(runBuffer.glyphs, glyphs, count * sizeof(tgfx::GlyphID));
    auto* xforms = reinterpret_cast<tgfx::RSXform*>(runBuffer.positions);
    for (size_t i = 0; i < count; i++) {
      auto& m = glyphMatrices[i];
      xforms[i] =
          tgfx::RSXform::Make(m.getScaleX(), m.getSkewY(), m.getTranslateX(), m.getTranslateY());
    }
  } else {
    auto& runBuffer = builder.allocRunPos(font, count, text, offsets);
    memcpy(runBuffer.glyphs, glyphs, count * sizeof(tgfx::GlyphID));
    auto* positions = reinterpret_cast<tgfx::Point*>(runBuffer.positions);
    for (size_t i = 0; i < count; i++) {
      positions[i] =
          tgfx::Point::Make(glyphMatrices[i].getTranslateX(), glyphMatrices[i].getTranslateY());
    }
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

static void CollectTextMappingEntries(const Text& text,
                                      std::vector<EmbeddedGlyphMapping>* entries) {
  for (const auto* run : text.glyphRuns) {
    if (run == nullptr || run->glyphs.empty()) {
      continue;
    }
    CollectExplicitRunMappingEntries(*run, entries);
  }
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
    CollectTextMappingEntries(*text, &entries);
    if (entries.empty()) {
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

void GlyphRunRenderer::BuildTextBlob(Text* text, const tgfx::Matrix& inverseMatrix,
                                     GlyphRunMappingTable* mappingTable) {
  if (text == nullptr || text->glyphData == nullptr) {
    return;
  }

  std::vector<std::shared_ptr<tgfx::Typeface>> resolvedRuns(text->glyphRuns.size());
  std::vector<EmbeddedGlyphMapping> mappingEntries = {};
  for (size_t runIndex = 0; runIndex < text->glyphRuns.size(); runIndex++) {
    const auto* run = text->glyphRuns[runIndex];
    if (run == nullptr || run->glyphs.empty()) {
      continue;
    }
    auto typeface = BuildTypefaceFromFont(run->font);
    if (typeface == nullptr) {
      continue;
    }
    resolvedRuns[runIndex] = std::move(typeface);
    CollectExplicitRunMappingEntries(*run, &mappingEntries);
  }

  std::unordered_map<Font*, std::shared_ptr<tgfx::Typeface>> mappedTypefaces = {};
  if (!mappingEntries.empty()) {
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
    const auto& resolvedTypeface = resolvedRuns[runIndex];
    if (resolvedTypeface == nullptr) {
      continue;
    }

    auto typeface = resolvedTypeface;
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
        HasValidGlyphRunClusters(run->clusterText, run->clusterOffsets, count);
    WriteGlyphsWithMode(builder, font, run->glyphs.data(), count, glyphMatrices, mode,
                        hasClusterMetadata ? &run->clusterText : nullptr,
                        hasClusterMetadata ? &run->clusterOffsets : nullptr);
  }

  text->glyphData->textBlob = builder.build();
  text->glyphData->anchors = std::move(anchors);
}

std::shared_ptr<tgfx::TextBlob> GlyphRunRenderer::BuildTextBlobFromLayoutRuns(
    const std::vector<TextLayoutGlyphRun>& runs, const tgfx::Matrix& inverseMatrix,
    bool emitPdfText) {
  tgfx::TextBlobBuilder builder = {};
  builder.setEmitPdfText(emitPdfText);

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
    const bool hasClusterText =
        HasValidGlyphRunClusters(run.clusterText, run.clusterOffsets, count);
    WriteGlyphsWithMode(builder, run.font, run.glyphs.data(), count, glyphMatrices, mode,
                        hasClusterText ? &run.clusterText : nullptr,
                        hasClusterText ? &run.clusterOffsets : nullptr);
  }

  return builder.build();
}

}  // namespace pagx
