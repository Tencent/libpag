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

#include "FontEmbedder.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include "base/utils/Log.h"
#include "base/utils/MathUtil.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/types/Data.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Path.h"

namespace pagx {

static constexpr int VectorFontUnitsPerEm = 1000;
static constexpr float MinFontSize = 0.001f;

static void PathToPathData(const tgfx::Path& path, PathData* pathData) {
  for (const auto& segment : path) {
    switch (segment.verb) {
      case tgfx::PathVerb::Move:
        pathData->moveTo(std::round(segment.points[0].x), std::round(segment.points[0].y));
        break;
      case tgfx::PathVerb::Line:
        pathData->lineTo(std::round(segment.points[1].x), std::round(segment.points[1].y));
        break;
      case tgfx::PathVerb::Quad:
        pathData->quadTo(std::round(segment.points[1].x), std::round(segment.points[1].y),
                         std::round(segment.points[2].x), std::round(segment.points[2].y));
        break;
      case tgfx::PathVerb::Cubic:
        pathData->cubicTo(std::round(segment.points[1].x), std::round(segment.points[1].y),
                          std::round(segment.points[2].x), std::round(segment.points[2].y),
                          std::round(segment.points[3].x), std::round(segment.points[3].y));
        break;
      case tgfx::PathVerb::Close:
        pathData->close();
        break;
      default:
        break;
    }
  }
}

struct GlyphKey {
  const tgfx::Typeface* typeface = nullptr;
  tgfx::GlyphID glyphID = 0;

  bool operator==(const GlyphKey& other) const {
    return typeface == other.typeface && glyphID == other.glyphID;
  }
};

struct GlyphKeyHash {
  size_t operator()(const GlyphKey& key) const {
    size_t h = std::hash<const void*>()(key.typeface);
    h ^= std::hash<uint16_t>()(key.glyphID) << 1;
    return h;
  }
};

using GlyphMapping = std::unordered_map<GlyphKey, tgfx::GlyphID, GlyphKeyHash>;

struct VectorFontBuilder {
  Font* font = nullptr;
  GlyphMapping glyphMapping = {};
};

struct BitmapFontBuilder {
  const tgfx::Typeface* typeface = nullptr;
  int backingSize = 0;
  Font* font = nullptr;
  GlyphMapping glyphMapping = {};
};

static void CollectVectorGlyph(PAGXDocument* document, const tgfx::Font& font,
                               tgfx::GlyphID glyphID,
                               std::unordered_map<GlyphKey, float, GlyphKeyHash>& maxSizes,
                               VectorFontBuilder& builder) {
  GlyphKey key = {font.getTypeface().get(), glyphID};
  float fontSize = font.getSize();

  // Track the maximum font size for each vector glyph, and only collect the path at the largest
  // size to get the best quality when scaling to unitsPerEm space.
  auto [sizeIt, inserted] = maxSizes.emplace(key, fontSize);
  if (!inserted) {
    if (fontSize <= sizeIt->second) {
      return;
    }
    // Found a larger font size. Update the max and re-collect the glyph below.
    sizeIt->second = fontSize;
  }

  tgfx::Path glyphPath = {};
  if (!font.getPath(glyphID, &glyphPath) || glyphPath.isEmpty()) {
    return;
  }
  if (fontSize < MinFontSize) {
    return;
  }
  float scale = static_cast<float>(VectorFontUnitsPerEm) / fontSize;
  glyphPath.transform(tgfx::Matrix::MakeScale(scale, scale));

  if (builder.font == nullptr) {
    builder.font = document->makeNode<Font>();
    builder.font->unitsPerEm = VectorFontUnitsPerEm;
  }

  auto mappingIt = builder.glyphMapping.find(key);
  if (mappingIt != builder.glyphMapping.end()) {
    // Re-collect at a larger font size: replace the existing glyph's path data.
    auto existingGlyph = builder.font->glyphs[mappingIt->second - 1];
    existingGlyph->path = document->makeNode<PathData>();
    PathToPathData(glyphPath, existingGlyph->path);
    existingGlyph->advance = font.getAdvance(glyphID) * scale;
    return;
  }

  auto glyph = document->makeNode<Glyph>();
  glyph->path = document->makeNode<PathData>();
  PathToPathData(glyphPath, glyph->path);
  glyph->advance = font.getAdvance(glyphID) * scale;

  builder.font->glyphs.push_back(glyph);
  builder.glyphMapping[key] = static_cast<tgfx::GlyphID>(builder.font->glyphs.size());
}

static void CollectBitmapGlyph(
    PAGXDocument* document, const tgfx::Font& font, tgfx::GlyphID glyphID,
    std::unordered_map<const tgfx::Typeface*, BitmapFontBuilder>& builders,
    std::vector<const tgfx::Typeface*>* typefaceOrder) {
  auto* typeface = font.getTypeface().get();
  auto& builder = builders[typeface];

  GlyphKey key = {typeface, glyphID};
  if (builder.glyphMapping.count(key)) {
    return;
  }

  tgfx::Matrix imageMatrix = {};
  auto imageCodec = font.getImage(glyphID, nullptr, &imageMatrix);
  if (!imageCodec) {
    return;
  }

  if (builder.backingSize == 0) {
    float scaleX = std::abs(imageMatrix.getScaleX());
    if (scaleX < MinFontSize) {
      return;
    }
    builder.backingSize = static_cast<int>(std::round(font.getSize() / scaleX));
    builder.typeface = typeface;
    builder.font = document->makeNode<Font>();
    builder.font->unitsPerEm = builder.backingSize;
    if (typefaceOrder != nullptr) {
      typefaceOrder->push_back(typeface);
    }
  }

  int width = imageCodec->width();
  int height = imageCodec->height();
  if (width <= 0 || height <= 0) {
    return;
  }

  tgfx::Bitmap bitmap(width, height, false, false);
  if (bitmap.isEmpty()) {
    return;
  }
  auto* pixels = bitmap.lockPixels();
  if (pixels == nullptr) {
    return;
  }
  bool success = imageCodec->readPixels(bitmap.info(), pixels);
  bitmap.unlockPixels();
  if (!success) {
    return;
  }

  auto pngData = bitmap.encode(tgfx::EncodedFormat::PNG, 100);
  if (pngData == nullptr) {
    return;
  }

  float fontSize = font.getSize();
  if (fontSize <= 0) {
    return;
  }

  auto glyph = document->makeNode<Glyph>();
  auto image = document->makeNode<Image>();
  image->data = pagx::Data::MakeWithCopy(pngData->data(), pngData->size());
  glyph->image = image;

  float backingSize = static_cast<float>(builder.backingSize);
  glyph->offset.x = imageMatrix.getTranslateX() / fontSize * backingSize;
  glyph->offset.y = imageMatrix.getTranslateY() / fontSize * backingSize;

  // Get advance in font size space and scale to unitsPerEm (backingSize) space
  float advance = font.getAdvance(glyphID);
  glyph->advance = advance / fontSize * backingSize;

  builder.font->glyphs.push_back(glyph);
  builder.glyphMapping[key] = static_cast<tgfx::GlyphID>(builder.font->glyphs.size());
}

enum class GlyphType {
  Unknown,
  Vector,
  Bitmap,
  Spacing,
};

static GlyphType ClassifyGlyph(const tgfx::Font& font, tgfx::GlyphID glyphID) {
  tgfx::Path glyphPath = {};
  if (font.getPath(glyphID, &glyphPath) && !glyphPath.isEmpty()) {
    return GlyphType::Vector;
  }
  tgfx::Matrix imageMatrix = {};
  if (font.getImage(glyphID, nullptr, &imageMatrix) != nullptr) {
    return GlyphType::Bitmap;
  }
  return GlyphType::Spacing;
}

static void CollectTextFromElements(PAGXDocument* document, const std::vector<Element*>& elements,
                                    std::vector<Text*>& outText) {
  for (auto* element : elements) {
    if (element == nullptr || !document->ownsNode(element)) {
      continue;
    }
    switch (element->nodeType()) {
      case NodeType::Text:
        outText.push_back(static_cast<Text*>(element));
        break;
      case NodeType::Group:
        CollectTextFromElements(document, static_cast<Group*>(element)->elements, outText);
        break;
      case NodeType::TextBox:
        CollectTextFromElements(document, static_cast<TextBox*>(element)->elements, outText);
        break;
      default:
        break;
    }
  }
}

static void CollectTextFromLayer(PAGXDocument* document, Layer* layer,
                                 std::vector<Text*>& outText) {
  if (layer == nullptr || !document->ownsNode(layer)) {
    return;
  }
  CollectTextFromElements(document, layer->contents, outText);
  for (auto* child : layer->children) {
    CollectTextFromLayer(document, child, outText);
  }
}

static std::vector<Text*> CollectAllText(PAGXDocument* document) {
  std::vector<Text*> allText = {};
  for (auto* layer : document->layers) {
    CollectTextFromLayer(document, layer, allText);
  }
  for (auto& node : document->nodes) {
    if (node->nodeType() == NodeType::Composition && !document->isMountedComposition(node.get())) {
      auto* comp = static_cast<Composition*>(node.get());
      for (auto* layer : comp->layers) {
        CollectTextFromLayer(document, layer, allText);
      }
    }
  }
  return allText;
}

// RSXforms rotate about the origin; compensate the pen while preserving the default glyph anchor.
static GlyphRun* CreateGlyphRunFromLayoutRun(PAGXDocument* document,
                                             const TextLayoutGlyphRun& tlRun,
                                             const tgfx::Typeface* typeface, size_t start,
                                             size_t end, Font* embeddedFont,
                                             const GlyphMapping& glyphMapping) {
  bool hasTransforms = !tlRun.xforms.empty();
  if (start >= end || end > tlRun.glyphs.size() || embeddedFont == nullptr ||
      (hasTransforms ? tlRun.xforms.size() < end : tlRun.positions.size() < end)) {
    return nullptr;
  }
  auto glyphRun = document->makeNode<GlyphRun>();
  glyphRun->font = embeddedFont;
  glyphRun->fontSize = tlRun.font.getSize();
  glyphRun->glyphs.reserve(end - start);
  glyphRun->positions.reserve(end - start);
  bool hasNonDefaultScale = false;
  bool hasNonDefaultRotation = false;
  for (size_t index = start; index < end; ++index) {
    GlyphKey key = {typeface, tlRun.glyphs[index]};
    auto mapping = glyphMapping.find(key);
    if (mapping == glyphMapping.end() && tlRun.glyphs[index] != 0) {
      return nullptr;
    }
    glyphRun->glyphs.push_back(mapping != glyphMapping.end() ? mapping->second : 0);
    if (hasTransforms) {
      const auto& transform = tlRun.xforms[index];
      float scale = std::hypot(transform.scos, transform.ssin);
      float rotation =
          std::atan2(transform.ssin, transform.scos) * 180.0f / static_cast<float>(M_PI);
      float center = tlRun.font.getAdvance(tlRun.glyphs[index]) * 0.5f;
      glyphRun->positions.push_back(
          {transform.tx + (transform.scos - 1) * center, transform.ty + transform.ssin * center});
      glyphRun->scales.push_back({scale, scale});
      glyphRun->rotations.push_back(rotation);
      hasNonDefaultScale = hasNonDefaultScale || !pag::FloatNearlyEqual(scale, 1.0f);
      hasNonDefaultRotation = hasNonDefaultRotation || !pag::FloatNearlyZero(rotation);
    } else {
      const auto& position = tlRun.positions[index];
      glyphRun->positions.push_back({position.x, position.y});
    }
  }
  if (!hasNonDefaultScale) {
    glyphRun->scales.clear();
  }
  if (!hasNonDefaultRotation) {
    glyphRun->rotations.clear();
  }
  return glyphRun;
}

// Blank glyphs belong to a vector font: bitmap builders require an actual image for every ID.
static void CollectSpacingGlyph(PAGXDocument* document, const tgfx::Font& font,
                                tgfx::GlyphID glyphID, VectorFontBuilder& vectorBuilder) {
  if (glyphID == 0) {
    return;
  }
  GlyphKey key = {font.getTypeface().get(), glyphID};
  if (vectorBuilder.glyphMapping.count(key) != 0) {
    return;
  }
  if (vectorBuilder.font == nullptr) {
    vectorBuilder.font = document->makeNode<Font>();
    vectorBuilder.font->unitsPerEm = VectorFontUnitsPerEm;
  }
  float runFontSize = font.getSize();
  auto glyph = document->makeNode<Glyph>();
  if (runFontSize > 0) {
    glyph->advance =
        font.getAdvance(glyphID) * static_cast<float>(VectorFontUnitsPerEm) / runFontSize;
  }
  vectorBuilder.font->glyphs.push_back(glyph);
  vectorBuilder.glyphMapping[key] = static_cast<tgfx::GlyphID>(vectorBuilder.font->glyphs.size());
}

struct EmbeddedGlyphSource {
  Font* font = nullptr;
  const GlyphMapping* mapping = nullptr;
};

static EmbeddedGlyphSource FindEmbeddedGlyphSource(
    const GlyphKey& key, const VectorFontBuilder& vectorBuilder,
    const std::unordered_map<const tgfx::Typeface*, BitmapFontBuilder>& bitmapBuilders) {
  if (vectorBuilder.font != nullptr &&
      (key.glyphID == 0 || vectorBuilder.glyphMapping.count(key) != 0)) {
    return {vectorBuilder.font, &vectorBuilder.glyphMapping};
  }
  auto bitmap = bitmapBuilders.find(key.typeface);
  if (bitmap != bitmapBuilders.end() && bitmap->second.font != nullptr &&
      (key.glyphID == 0 || bitmap->second.glyphMapping.count(key) != 0)) {
    return {bitmap->second.font, &bitmap->second.glyphMapping};
  }
  return {};
}

// Generates the next __embed_font_N id that does not collide with an existing user node, so
// setNodeId never silently displaces a user-defined id from the nodeMap. fontIndex is advanced
// across calls so each embedded font gets a distinct sequential id.
static std::string NextEmbedFontId(PAGXDocument* document, int& fontIndex) {
  std::string id;
  do {
    id = "__embed_font_" + std::to_string(fontIndex++);
  } while (document->findNode(id) != nullptr);
  return id;
}

void FontEmbedder::ClearEmbeddedGlyphRuns(PAGXDocument* document) {
  if (document == nullptr) {
    return;
  }
  auto textOrder = CollectAllText(document);
  for (auto* text : textOrder) {
    text->glyphRuns.clear();
  }

  std::unordered_set<Node*> toRemove = {};
  for (auto& node : document->nodes) {
    auto type = node->nodeType();
    if (type == NodeType::Font) {
      auto* font = static_cast<Font*>(node.get());
      for (auto* glyph : font->glyphs) {
        toRemove.insert(glyph);
        if (glyph->path != nullptr) {
          toRemove.insert(glyph->path);
        }
        if (glyph->image != nullptr) {
          toRemove.insert(glyph->image);
        }
      }
      if (!font->file.empty()) {
        font->glyphs.clear();
      } else {
        toRemove.insert(node.get());
      }
    } else if (type == NodeType::GlyphRun) {
      toRemove.insert(node.get());
    }
  }
  document->removeNodes(toRemove);
  document->resetLayoutState();
}

bool FontEmbedder::embed(PAGXDocument* document) {
  if (document == nullptr) {
    return false;
  }
  if (!document->isLayoutApplied()) {
    LOGE("FontEmbedder::embed() called before applyLayout(). Call document->applyLayout() first.");
    DEBUG_ASSERT(false);
    return false;
  }
  auto textOrder = CollectAllText(document);
  for (const auto* text : textOrder) {
    const auto* data = text->glyphData();
    if (data == nullptr || data->layoutStatus == TextLayoutStatus::Failed) {
      return false;
    }
    for (const auto& run : data->layoutRuns) {
      if (!run.glyphs.empty() && (run.font.getTypeface() == nullptr ||
                                  (run.xforms.empty() ? run.positions.size() < run.glyphs.size()
                                                      : run.xforms.size() < run.glyphs.size()))) {
        return false;
      }
    }
  }

  std::unordered_map<GlyphKey, GlyphType, GlyphKeyHash> glyphTypes = {};
  std::unordered_map<GlyphKey, float, GlyphKeyHash> maxFontSizes = {};
  VectorFontBuilder vectorBuilder = {};
  std::unordered_map<const tgfx::Typeface*, BitmapFontBuilder> bitmapBuilders = {};
  std::vector<const tgfx::Typeface*> bitmapTypefaces = {};

  // Classify every glyph up front: the classification decides how the outlines below are baked, and
  // the collection loop then reads it instead of re-probing the font (ClassifyGlyph() asks for both
  // the outline and the image of a glyph, and a document repeats the same glyphs across its texts).
  for (auto* text : textOrder) {
    for (auto& tlRun : text->glyphData()->layoutRuns) {
      auto* typeface = tlRun.font.getTypeface().get();
      if (typeface == nullptr) {
        continue;
      }
      for (auto glyphID : tlRun.glyphs) {
        auto& type = glyphTypes[GlyphKey{typeface, glyphID}];
        if (type == GlyphType::Unknown) {
          type = ClassifyGlyph(tlRun.font, glyphID);
        }
      }
    }
  }

  // A synthesized italic must reach the glyphs exactly once, and its two carriers are mutually
  // exclusive: `Font::getPath()` bakes ITALIC_SKEW into an embedded vector outline, while a bitmap
  // glyph keeps an upright PNG — tgfx rasterizes it without the skew and only slants the placement
  // matrix — and leans on GlyphRunRenderer applying the Text-level flag. That shear covers *every*
  // run of the Text, so an outline the bake already covered would be slanted a second time. Layout
  // clears the run-level flag when the resolved typeface is a real italic face, so only a
  // synthesized run is examined here. The choice is document-wide because an outline is embedded
  // once and shared by every Text that uses the glyph.
  bool needsRenderShear = false;
  for (auto* text : textOrder) {
    if (!text->fauxItalic) {
      continue;
    }
    for (auto& tlRun : text->glyphData()->layoutRuns) {
      if (!tlRun.font.isFauxItalic()) {
        continue;
      }
      auto* typeface = tlRun.font.getTypeface().get();
      for (auto glyphID : tlRun.glyphs) {
        auto typeIt = glyphTypes.find(GlyphKey{typeface, glyphID});
        if (typeIt != glyphTypes.end() && typeIt->second == GlyphType::Bitmap) {
          needsRenderShear = true;
          break;
        }
      }
      if (needsRenderShear) {
        break;
      }
    }
    if (needsRenderShear) {
      break;
    }
  }

  // First pass: collect vector/bitmap/spacing glyph data.
  // Uses TextLayoutGlyphRun populated by applyLayout(). Text nodes without layoutRuns are skipped.
  for (auto* text : textOrder) {
    auto& layoutRuns = text->glyphData()->layoutRuns;
    if (layoutRuns.empty()) {
      continue;
    }
    for (auto& tlRun : layoutRuns) {
      auto* typeface = tlRun.font.getTypeface().get();
      if (typeface == nullptr) {
        continue;
      }
      // When the renderer will apply the slant to the whole Text anyway, the glyph geometry is
      // collected from an unskewed font so that the outline carries no slant of its own. Advances
      // and bitmap glyph data are identical either way: the skew only transforms outlines and
      // placement matrices, never advances.
      tgfx::Font collectFont = tlRun.font;
      if (needsRenderShear) {
        collectFont.setFauxItalic(false);
      }
      for (auto glyphID : tlRun.glyphs) {
        switch (glyphTypes[GlyphKey{typeface, glyphID}]) {
          case GlyphType::Vector:
            CollectVectorGlyph(document, collectFont, glyphID, maxFontSizes, vectorBuilder);
            break;
          case GlyphType::Bitmap:
            CollectBitmapGlyph(document, collectFont, glyphID, bitmapBuilders, &bitmapTypefaces);
            break;
          case GlyphType::Spacing:
            CollectSpacingGlyph(document, collectFont, glyphID, vectorBuilder);
            break;
          default:
            break;
        }
      }
    }
    // Keep the flag for a document whose runs still rely on the render-time shear; drop it when
    // the outlines above were baked instead.
    if (!needsRenderShear) {
      text->fauxItalic = false;
    }
  }

  // Assign sequential IDs to all embedded fonts. Skip any index already taken by a user node to
  // avoid silently displacing it from the nodeMap.
  int fontIndex = 1;
  if (vectorBuilder.font != nullptr) {
    document->setNodeId(vectorBuilder.font, NextEmbedFontId(document, fontIndex));
  }
  for (auto* typeface : bitmapTypefaces) {
    if (typeface == nullptr) {
      continue;
    }
    auto builderIt = bitmapBuilders.find(typeface);
    if (builderIt != bitmapBuilders.end() && builderIt->second.font != nullptr) {
      document->setNodeId(builderIt->second.font, NextEmbedFontId(document, fontIndex));
    }
  }

  // Second pass: create pagx::GlyphRuns for each Text.
  // Uses TextLayoutGlyphRun (direct mapping). Text nodes without layoutRuns produce no GlyphRuns.
  for (auto* text : textOrder) {
    text->glyphRuns.clear();
    auto textBounds = text->textBounds();
    auto& layoutRuns = text->glyphData()->layoutRuns;

    if (!layoutRuns.empty()) {
      // New path: create GlyphRuns directly from TextLayoutGlyphRun.
      for (auto& tlRun : layoutRuns) {
        if (tlRun.glyphs.empty()) {
          continue;
        }
        auto* typeface = tlRun.font.getTypeface().get();
        if (typeface == nullptr) {
          continue;
        }
        size_t start = 0;
        while (start < tlRun.glyphs.size()) {
          auto source = FindEmbeddedGlyphSource({typeface, tlRun.glyphs[start]}, vectorBuilder,
                                                bitmapBuilders);
          if (source.font == nullptr || source.mapping == nullptr) {
            return false;
          }
          size_t end = start + 1;
          while (end < tlRun.glyphs.size()) {
            auto next = FindEmbeddedGlyphSource({typeface, tlRun.glyphs[end]}, vectorBuilder,
                                                bitmapBuilders);
            if (next.font != source.font) {
              break;
            }
            ++end;
          }
          auto* glyphRun = CreateGlyphRunFromLayoutRun(document, tlRun, typeface, start, end,
                                                       source.font, *source.mapping);
          if (glyphRun == nullptr) {
            return false;
          }
          text->glyphRuns.push_back(glyphRun);
          start = end;
        }
      }
    }

    if (!text->glyphRuns.empty() && (textBounds.width > 0 || textBounds.height > 0)) {
      text->glyphRuns.front()->bounds = textBounds;
    }
  }

  return true;
}

}  // namespace pagx
