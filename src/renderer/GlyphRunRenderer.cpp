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
#include <limits>
#include "base/utils/MathUtil.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/FontRenderCache.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/Text.h"
#include "pagx/utils/AllocationBudget.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/CustomTypeface.h"
#include "tgfx/core/Font.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/RSXform.h"
#include "tgfx/core/TextBlobBuilder.h"

namespace pagx {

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

static bool WriteGlyphsWithMode(tgfx::TextBlobBuilder& builder, const tgfx::Font& font,
                                const tgfx::GlyphID* glyphs, size_t count,
                                const std::vector<tgfx::Matrix>& glyphMatrices,
                                GlyphPositionMode mode) {
  if (count > glyphMatrices.size() ||
      count > std::numeric_limits<size_t>::max() / (6 * sizeof(float) + sizeof(tgfx::GlyphID))) {
    return false;
  }
  if (mode == GlyphPositionMode::Matrix) {
    auto& buffer = builder.allocRunMatrix(font, count);
    if (buffer.glyphs == nullptr || buffer.positions == nullptr) {
      return false;
    }
    memcpy(buffer.glyphs, glyphs, count * sizeof(tgfx::GlyphID));
    for (size_t i = 0; i < count; i++) {
      auto& m = glyphMatrices[i];
      size_t offset = i * 6;
      buffer.positions[offset + 0] = m.getScaleX();
      buffer.positions[offset + 1] = m.getSkewX();
      buffer.positions[offset + 2] = m.getTranslateX();
      buffer.positions[offset + 3] = m.getSkewY();
      buffer.positions[offset + 4] = m.getScaleY();
      buffer.positions[offset + 5] = m.getTranslateY();
    }
  } else if (mode == GlyphPositionMode::RSXform) {
    auto& buffer = builder.allocRunRSXform(font, count);
    if (buffer.glyphs == nullptr || buffer.positions == nullptr) {
      return false;
    }
    memcpy(buffer.glyphs, glyphs, count * sizeof(tgfx::GlyphID));
    auto* xforms = reinterpret_cast<tgfx::RSXform*>(buffer.positions);
    for (size_t i = 0; i < count; i++) {
      auto& m = glyphMatrices[i];
      xforms[i] =
          tgfx::RSXform::Make(m.getScaleX(), m.getSkewY(), m.getTranslateX(), m.getTranslateY());
    }
  } else {
    auto& buffer = builder.allocRunPos(font, count);
    if (buffer.glyphs == nullptr || buffer.positions == nullptr) {
      return false;
    }
    memcpy(buffer.glyphs, glyphs, count * sizeof(tgfx::GlyphID));
    auto* positions = reinterpret_cast<tgfx::Point*>(buffer.positions);
    for (size_t i = 0; i < count; i++) {
      positions[i] =
          tgfx::Point::Make(glyphMatrices[i].getTranslateX(), glyphMatrices[i].getTranslateY());
    }
  }
  return true;
}

std::shared_ptr<tgfx::Typeface> GlyphRunRenderer::BuildTypefaceFromFont(
    Font* fontNode, TypefaceCache* typefaceCache) {
  if (fontNode == nullptr) {
    return nullptr;
  }
  if (typefaceCache != nullptr) {
    auto it = typefaceCache->find(fontNode);
    if (it != typefaceCache->end()) {
      return it->second;
    }
    auto typeface = BuildTypefaceUncached(fontNode);
    (*typefaceCache)[fontNode] = typeface;
    return typeface;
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
  cache.typeface = BuildTypefaceUncached(fontNode);
  return cache.typeface;
}

std::shared_ptr<tgfx::Typeface> GlyphRunRenderer::BuildTypefaceUncached(Font* fontNode) {
  if (fontNode->glyphs.empty() ||
      fontNode->glyphs.size() > std::numeric_limits<tgfx::GlyphID>::max()) {
    return nullptr;
  }

  bool hasPath = false;
  bool hasImage = false;
  for (const auto* glyph : fontNode->glyphs) {
    if (glyph == nullptr || !std::isfinite(glyph->advance) || !std::isfinite(glyph->offset.x) ||
        !std::isfinite(glyph->offset.y)) {
      return nullptr;
    }
    if (glyph->path != nullptr) {
      hasPath = true;
    }
    if (glyph->image != nullptr) {
      hasImage = true;
    }
  }
  if (hasPath && hasImage) {
    return nullptr;
  }

  auto budget = GetAllocationBudget();
  AllocationReservation glyphs(budget, AllocationKind::Glyphs);
  auto storage = std::make_shared<AllocationReservation>(budget, AllocationKind::WorkingBytes);
  size_t bytes = 0;
  if (!glyphs.resize(fontNode->glyphs.size()) ||
      !CheckedAllocationSize(fontNode->glyphs.size(), 256, &bytes) || !storage->resize(bytes)) {
    return nullptr;
  }
  std::shared_ptr<tgfx::Typeface> typeface = nullptr;
  if (!hasImage) {
    tgfx::PathTypefaceBuilder builder;
    for (const auto& glyph : fontNode->glyphs) {
      if (glyph->path != nullptr) {
        for (const auto& point : glyph->path->points()) {
          if (!std::isfinite(point.x + glyph->offset.x) ||
              !std::isfinite(point.y + glyph->offset.y)) {
            return nullptr;
          }
        }
        AllocationReservation geometry(budget, AllocationKind::GeometryPoints);
        size_t pathBytes = 0;
        if (!geometry.resize(glyph->path->countPoints()) ||
            !CheckedAllocationSize(glyph->path->countPoints(), 4 * sizeof(tgfx::Point),
                                   &pathBytes) ||
            !storage->grow(pathBytes)) {
          return nullptr;
        }
        auto path = ToTGFX(*glyph->path);
        geometry.commit();
        if (glyph->offset.x != 0 || glyph->offset.y != 0) {
          path.transform(tgfx::Matrix::MakeTrans(glyph->offset.x, glyph->offset.y));
        }
        if (builder.addGlyph(path, glyph->advance) == 0) {
          return nullptr;
        }
      } else if (builder.addGlyph(tgfx::Path(), glyph->advance) == 0) {
        return nullptr;
      }
    }
    typeface = builder.detach();
  } else {
    tgfx::ImageTypefaceBuilder builder;
    for (const auto& glyph : fontNode->glyphs) {
      if (glyph->image == nullptr) {
        return nullptr;
      }
      std::shared_ptr<tgfx::ImageCodec> codec = nullptr;
      auto imageNode = glyph->image;
      auto resources = ScopedImageResourceCache::Current();
      if (resources != nullptr) {
        ImageResourceLimits limits = {};
        auto resource = resources->resolve(imageNode, ImageConsumer::BitmapGlyph, limits, nullptr,
                                           ScopedImageResourceCache::CurrentDocument());
        if (resource->state != ResourceState::Ready) {
          return nullptr;
        }
        codec = resource->decodedCodec;
      } else if (imageNode->data != nullptr) {
        codec = tgfx::ImageCodec::MakeFrom(ToTGFXData(imageNode->data));
      } else if (imageNode->filePath.find("data:") == 0) {
        auto data = DecodeBase64DataURI(imageNode->filePath);
        if (data) {
          codec = tgfx::ImageCodec::MakeFrom(ToTGFXData(data));
        }
      } else if (!imageNode->filePath.empty()) {
        codec = tgfx::ImageCodec::MakeFrom(imageNode->filePath);
      }
      if (codec == nullptr || codec->width() <= 0 || codec->height() <= 0 ||
          builder.addGlyph(codec, ToTGFX(glyph->offset), glyph->advance) == 0) {
        return nullptr;
      }
    }
    typeface = builder.detach();
  }

  if (typeface != nullptr) {
    glyphs.commit();
    typeface = RetainAllocation(std::move(typeface), std::move(storage));
  }
  return typeface;
}
// Typeface and TextBlob internals are foreign providers; their bounded visible inputs are reserved.
static std::shared_ptr<AllocationReservation> ReserveGlyphBlobStorage(
    const std::shared_ptr<AllocationBudget>& budget, size_t count) {
  constexpr size_t GLYPH_STORAGE_BYTES =
      sizeof(tgfx::GlyphID) + 6 * sizeof(float) + sizeof(tgfx::Point) + 128;
  size_t bytes = 0;
  if (!CheckAllocationCount(budget, AllocationKind::Glyphs, count) ||
      !CheckedAllocationSize(count, GLYPH_STORAGE_BYTES, &bytes)) {
    budget->reject("glyph blob allocation size is invalid");
    return nullptr;
  }
  auto storage = std::make_shared<AllocationReservation>(budget, AllocationKind::WorkingBytes);
  return storage->resize(bytes) ? storage : nullptr;
}

GlyphRunRenderer::BuildResult GlyphRunRenderer::BuildTextBlob(const Text* text,
                                                              const tgfx::Matrix& inverseMatrix,
                                                              TypefaceCache* typefaceCache) {
  if (text == nullptr || !inverseMatrix.isFinite() || inverseMatrix.hasPerspective()) {
    return {};
  }
  BuildResult result = {};
  bool hasAnchors = false;
  size_t glyphCount = 0;
  for (const auto* run : text->glyphRuns) {
    if (run == nullptr || run->glyphs.size() > std::numeric_limits<size_t>::max() - glyphCount) {
      return {};
    }
    glyphCount += run->glyphs.size();
    hasAnchors = hasAnchors || (!run->glyphs.empty() && !run->anchors.empty());
  }
  auto budget = GetAllocationBudget();
  ScopedAllocationBudget allocationScope(budget);
  auto storage = ReserveGlyphBlobStorage(budget, glyphCount);
  if (storage == nullptr) {
    return {};
  }
  if (hasAnchors) {
    result.anchors.reserve(glyphCount);
  }
  tgfx::TextBlobBuilder builder = {};
  bool hasGlyphs = false;
  for (const auto* run : text->glyphRuns) {
    if (run->glyphs.empty()) {
      continue;
    }
    if (run->font == nullptr || run->font->unitsPerEm <= 0 || !std::isfinite(run->fontSize) ||
        run->fontSize < 0) {
      return {};
    }
    auto typeface = BuildTypefaceFromFont(run->font, typefaceCache);
    if (typeface == nullptr) {
      return {};
    }
    float fontSizeForTypeface = run->fontSize / static_cast<float>(run->font->unitsPerEm);
    tgfx::Font font(typeface, fontSizeForTypeface);
    font.setFauxBold(text->fauxBold);
    font.setFauxItalic(text->fauxItalic);
    size_t count = run->glyphs.size();
    std::vector<tgfx::Matrix> glyphMatrices(count);
    float currentX = run->x;
    auto mode = GlyphPositionMode::Point;
    for (size_t i = 0; i < count; ++i) {
      auto advance = font.getAdvance(run->glyphs[i]);
      auto placement = ResolveGlyphRunPlacement(*run, i, advance, currentX);
      currentX += advance;
      auto matrix = ToTGFX(placement.transform);
      matrix.postConcat(inverseMatrix);
      if (!matrix.isFinite() || !std::isfinite(currentX) ||
          !std::isfinite(placement.anchorOffset.x) || !std::isfinite(placement.anchorOffset.y)) {
        return {};
      }
      glyphMatrices[i] = matrix;
      mode = PromoteMode(mode, ClassifyMatrix(matrix));
      if (hasAnchors) {
        result.anchors.push_back(ToTGFX(placement.anchorOffset));
      }
    }
    AllocationReservation glyphs(budget, AllocationKind::Glyphs);
    if (!glyphs.resize(count) ||
        !WriteGlyphsWithMode(builder, font, run->glyphs.data(), count, glyphMatrices, mode)) {
      return {};
    }
    glyphs.commit();
    hasGlyphs = true;
  }
  if (!hasGlyphs) {
    result.status = TextLayoutStatus::ValidEmpty;
    return result;
  }
  result.textBlob = RetainAllocation(builder.build(), std::move(storage));
  if (result.textBlob == nullptr) {
    return {};
  }
  result.status = TextLayoutStatus::Ready;
  return result;
}

GlyphRunRenderer::BuildResult GlyphRunRenderer::BuildTextBlobFromLayoutRuns(
    const std::vector<TextLayoutGlyphRun>& runs, const tgfx::Matrix& inverseMatrix) {
  if (!inverseMatrix.isFinite() || inverseMatrix.hasPerspective()) {
    return {};
  }
  BuildResult result = {};
  size_t glyphCount = 0;
  for (const auto& run : runs) {
    if (run.glyphs.size() > std::numeric_limits<size_t>::max() - glyphCount) {
      return {};
    }
    glyphCount += run.glyphs.size();
  }
  auto budget = GetAllocationBudget();
  ScopedAllocationBudget allocationScope(budget);
  auto storage = ReserveGlyphBlobStorage(budget, glyphCount);
  if (storage == nullptr) {
    return {};
  }
  tgfx::TextBlobBuilder builder = {};
  bool hasGlyphs = false;
  for (const auto& run : runs) {
    if (run.glyphs.empty()) {
      continue;
    }
    size_t count = run.glyphs.size();
    bool hasXforms = !run.xforms.empty();
    if (run.font.getTypeface() == nullptr || !std::isfinite(run.font.getSize()) ||
        (hasXforms ? run.xforms.size() < count : run.positions.size() < count)) {
      return {};
    }
    std::vector<tgfx::Matrix> glyphMatrices(count);
    auto mode = GlyphPositionMode::Point;
    for (size_t i = 0; i < count; ++i) {
      tgfx::Matrix matrix;
      if (hasXforms) {
        const auto& xf = run.xforms[i];
        matrix.setAll(xf.scos, -xf.ssin, xf.tx, xf.ssin, xf.scos, xf.ty);
      } else {
        const auto& pos = run.positions[i];
        matrix = tgfx::Matrix::MakeTrans(pos.x, pos.y);
      }
      matrix.postConcat(inverseMatrix);
      if (!matrix.isFinite()) {
        return {};
      }
      glyphMatrices[i] = matrix;
      mode = PromoteMode(mode, ClassifyMatrix(matrix));
    }
    AllocationReservation glyphs(budget, AllocationKind::Glyphs);
    if (!glyphs.resize(count) ||
        !WriteGlyphsWithMode(builder, run.font, run.glyphs.data(), count, glyphMatrices, mode)) {
      return {};
    }
    glyphs.commit();
    hasGlyphs = true;
  }
  if (!hasGlyphs) {
    result.status = TextLayoutStatus::ValidEmpty;
    return result;
  }
  result.textBlob = RetainAllocation(builder.build(), std::move(storage));
  if (result.textBlob == nullptr) {
    return {};
  }
  result.status = TextLayoutStatus::Ready;
  return result;
}

}  // namespace pagx
