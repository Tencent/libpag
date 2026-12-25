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

#include <cstring>
#include <limits>
#include "pagx/PAGXDocument.h"
#include "pagx/SVGExporter.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/tgfx.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/RasterUtils.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Canvas.h"
#include "tgfx/core/Paint.h"
#include "tgfx/core/Surface.h"
#include "tgfx/layers/vectors/ImagePattern.h"
#include "utils/TestUtils.h"

namespace pag {

static tgfx::Bitmap MakeResourceBitmap(int width, int height, const tgfx::Color& color,
                                       std::shared_ptr<tgfx::ColorSpace> colorSpace = nullptr) {
  tgfx::Bitmap bitmap(width, height, false, false, std::move(colorSpace));
  tgfx::Pixmap pixmap(bitmap);
  auto pixel = tgfx::ImageInfo::Make(1, 1, tgfx::ColorType::RGBA_8888,
                                     tgfx::AlphaType::Unpremultiplied, 0, pixmap.colorSpace());
  uint8_t rgba[] = {static_cast<uint8_t>(color.red * 255), static_cast<uint8_t>(color.green * 255),
                    static_cast<uint8_t>(color.blue * 255),
                    static_cast<uint8_t>(color.alpha * 255)};
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      pixmap.writePixels(pixel, rgba, x, y);
    }
  }
  return bitmap;
}

static std::shared_ptr<pagx::Data> ResourceEncodedData(const tgfx::Bitmap& bitmap,
                                                       tgfx::EncodedFormat format) {
  auto data = bitmap.encode(format, 100);
  if (data == nullptr) {
    return nullptr;
  }
  return pagx::Data::MakeWithCopy(data->bytes(), data->size());
}

static tgfx::Bitmap ResourcePixels(const pagx::ResourceResult& result) {
  auto codec = tgfx::ImageCodec::MakeFrom(result.encodedData);
  if (codec == nullptr) {
    return {};
  }
  tgfx::Bitmap bitmap(codec->width(), codec->height(), false, false, codec->colorSpace());
  tgfx::Pixmap pixmap(bitmap);
  if (!codec->readPixels(pixmap.info(), pixmap.writablePixels())) {
    return {};
  }
  return bitmap;
}

static tgfx::Bitmap ReferencePatternPixels(tgfx::Context* context,
                                           const pagx::ImagePattern* pattern,
                                           const pagx::ResourceResult& resource,
                                           const tgfx::Rect& innerBounds,
                                           const tgfx::Rect& outputBounds, int pixelScale) {
  auto runtime = tgfx::ImagePattern::Make(
      resource.decodedImage, pagx::ToTGFX(pattern->tileModeX), pagx::ToTGFX(pattern->tileModeY),
      tgfx::SamplingOptions(pagx::ToTGFX(pattern->filterMode), pagx::ToTGFX(pattern->mipmapMode)));
  runtime->setMatrix(pagx::ToTGFX(pattern->matrix));
  runtime->setScaleMode(pagx::ToTGFX(pattern->scaleMode));
  auto shader = runtime->getShader();
  if (runtime->fitsToGeometry()) {
    shader = shader->makeWithMatrix(runtime->getFitMatrix(innerBounds));
  }
  auto width = static_cast<int>(outputBounds.width()) * pixelScale;
  auto height = static_cast<int>(outputBounds.height()) * pixelScale;
  auto surface =
      tgfx::Surface::Make(context, width, height, false, 1, false, 0, resource.colorSpace);
  if (surface == nullptr) {
    return {};
  }
  auto canvas = surface->getCanvas();
  canvas->scale(pixelScale, pixelScale);
  canvas->translate(-outputBounds.left, -outputBounds.top);
  tgfx::Paint paint;
  paint.setShader(std::move(shader));
  canvas->drawRect(outputBounds, paint);
  tgfx::Bitmap bitmap(width, height, false, false, resource.colorSpace);
  tgfx::Pixmap pixmap(bitmap);
  if (!surface->readPixels(pixmap.info(), pixmap.writablePixels())) {
    return {};
  }
  return bitmap;
}

PAGX_TEST(PAGXResourceTest, AuthoredBytesStayAuthoritativeForPatternAndGlyphConsumers) {
  auto document = pagx::PAGXDocument::Make(16, 16);
  auto image = document->makeNode<pagx::Image>();
  image->filePath = "runtime-resource";
  auto red = MakeResourceBitmap(2, 2, tgfx::Color::Red());
  image->data = ResourceEncodedData(red, tgfx::EncodedFormat::PNG);
  ASSERT_NE(image->data, nullptr);
  auto blue = MakeResourceBitmap(3, 4, tgfx::Color::Blue());
  auto runtime = pagx::MakeFrom(tgfx::Image::MakeFrom(blue));
  ASSERT_NE(runtime, nullptr);
  ASSERT_TRUE(document->loadFileData(image->filePath, runtime));
  DeviceLockScope lock;
  ASSERT_TRUE(static_cast<bool>(lock));
  pagx::ImageResourceLimits limits = {};
  // A locked context gives ImagePattern the decoded authored view even with a runtime image.
  auto pattern =
      pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, lock.context());
  ASSERT_EQ(pattern.state, pagx::ResourceState::Ready) << pattern.reason;
  EXPECT_EQ(pattern.width, 2);
  EXPECT_EQ(pattern.height, 2);
  EXPECT_EQ(pattern.mimeType, "image/png");
  ASSERT_NE(pattern.encodedData, nullptr);
  ASSERT_NE(pattern.decodedImage, nullptr);
  auto patternPixels = ResourcePixels(pattern);
  ASSERT_FALSE(patternPixels.isEmpty());
  EXPECT_EQ(patternPixels.width(), 2);
  EXPECT_EQ(patternPixels.height(), 2);
  EXPECT_FLOAT_EQ(patternPixels.getColor(1, 1).red, 1);
  EXPECT_FLOAT_EQ(patternPixels.getColor(1, 1).blue, 0);
  EXPECT_NE(pattern.sourceIdentity, 0u);
  auto glyph = pagx::ResolveImageResource(image, pagx::ImageConsumer::BitmapGlyph, limits, nullptr);
  auto vmDefault =
      pagx::ResolveImageResource(image, pagx::ImageConsumer::ViewModelDefault, limits, nullptr);
  ASSERT_EQ(glyph.state, pagx::ResourceState::Ready) << glyph.reason;
  ASSERT_EQ(vmDefault.state, pagx::ResourceState::Ready) << vmDefault.reason;
  EXPECT_EQ(glyph.width, 2);
  EXPECT_EQ(glyph.height, 2);
  EXPECT_EQ(vmDefault.width, 2);
  EXPECT_EQ(vmDefault.height, 2);
  EXPECT_FLOAT_EQ(ResourcePixels(glyph).getColor(0, 0).red, 1);
  EXPECT_FLOAT_EQ(ResourcePixels(vmDefault).getColor(0, 0).red, 1);
  // sourceIdentity hashes the authored encoded stream, so every authored consumer matches.
  EXPECT_NE(glyph.sourceIdentity, 0u);
  EXPECT_NE(vmDefault.sourceIdentity, 0u);
  EXPECT_EQ(glyph.sourceIdentity, pattern.sourceIdentity);
  EXPECT_EQ(vmDefault.sourceIdentity, pattern.sourceIdentity);
  // Without a locked context an ImagePattern keeps the authored bytes as an encoded-only view.
  auto encodedOnly =
      pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  ASSERT_EQ(encodedOnly.state, pagx::ResourceState::Ready) << encodedOnly.reason;
  EXPECT_EQ(encodedOnly.width, 2);
  EXPECT_EQ(encodedOnly.height, 2);
  EXPECT_EQ(encodedOnly.decodedImage, nullptr);
  ASSERT_NE(encodedOnly.encodedData, nullptr);
  EXPECT_EQ(encodedOnly.mimeType, "image/png");
  EXPECT_EQ(encodedOnly.sourceIdentity, pattern.sourceIdentity);
  auto encodedOnlyPixels = ResourcePixels(encodedOnly);
  ASSERT_FALSE(encodedOnlyPixels.isEmpty());
  EXPECT_EQ(encodedOnlyPixels.width(), 2);
  EXPECT_EQ(encodedOnlyPixels.height(), 2);
  EXPECT_FLOAT_EQ(encodedOnlyPixels.getColor(1, 1).red, 1);
  EXPECT_FLOAT_EQ(encodedOnlyPixels.getColor(1, 1).blue, 0);
  // With no authored bytes, ImagePattern falls back to snapshotting the runtime image.
  image->data = nullptr;
  auto runtimePattern =
      pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, lock.context());
  ASSERT_EQ(runtimePattern.state, pagx::ResourceState::Ready) << runtimePattern.reason;
  EXPECT_EQ(runtimePattern.width, 3);
  EXPECT_EQ(runtimePattern.height, 4);
  EXPECT_EQ(runtimePattern.mimeType, "image/png");
  ASSERT_NE(runtimePattern.encodedData, nullptr);
  ASSERT_NE(runtimePattern.decodedImage, nullptr);
  EXPECT_NE(runtimePattern.sourceIdentity, 0u);
  EXPECT_NE(runtimePattern.sourceIdentity, pattern.sourceIdentity);
  auto runtimePixels = ResourcePixels(runtimePattern);
  ASSERT_FALSE(runtimePixels.isEmpty());
  EXPECT_EQ(runtimePixels.width(), 3);
  EXPECT_EQ(runtimePixels.height(), 4);
  EXPECT_FLOAT_EQ(runtimePixels.getColor(1, 1).blue, 1);
  EXPECT_FLOAT_EQ(runtimePixels.getColor(1, 1).red, 0);
  // A runtime snapshot needs a locked context, so the authored-less no-context path fails.
  auto failed =
      pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  EXPECT_EQ(failed.state, pagx::ResourceState::Failed);
  EXPECT_EQ(failed.encodedData, nullptr);
  EXPECT_EQ(failed.decodedImage, nullptr);
  EXPECT_FALSE(failed.reason.empty());
}

PAGX_TEST(PAGXResourceTest, OwnedBytesAndDimensionsSurviveAuthoredSourceReplacement) {
  auto document = pagx::PAGXDocument::Make(16, 16);
  auto image = document->makeNode<pagx::Image>();
  auto red = MakeResourceBitmap(2, 3, tgfx::Color::Red());
  image->data = ResourceEncodedData(red, tgfx::EncodedFormat::PNG);
  ASSERT_NE(image->data, nullptr);
  auto original = image->data;
  pagx::ImageResourceLimits limits = {};
  auto result =
      pagx::ResolveImageResource(image, pagx::ImageConsumer::BitmapGlyph, limits, nullptr);
  ASSERT_EQ(result.state, pagx::ResourceState::Ready) << result.reason;
  EXPECT_NE(result.encodedData->bytes(), original->bytes());
  image->data =
      ResourceEncodedData(MakeResourceBitmap(5, 6, tgfx::Color::Blue()), tgfx::EncodedFormat::PNG);
  original.reset();
  document.reset();
  EXPECT_EQ(result.width, 2);
  EXPECT_EQ(result.height, 3);
  EXPECT_FLOAT_EQ(ResourcePixels(result).getColor(1, 1).red, 1);
  EXPECT_EQ(result.decodedImage->width(), result.width);
  EXPECT_EQ(result.decodedImage->height(), result.height);
}

PAGX_TEST(PAGXResourceTest, DataURIUsesDecodedBytesForMimeAndDimensions) {
  auto document = pagx::PAGXDocument::Make(16, 16);
  auto image = document->makeNode<pagx::Image>();
  auto bytes =
      ResourceEncodedData(MakeResourceBitmap(4, 2, tgfx::Color::Green()), tgfx::EncodedFormat::PNG);
  ASSERT_NE(bytes, nullptr);
  image->filePath = "DATA:image/jpeg;base64," + pagx::Base64Encode(bytes->bytes(), bytes->size());
  pagx::ImageResourceLimits limits = {};
  auto result =
      pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  ASSERT_EQ(result.state, pagx::ResourceState::Ready) << result.reason;
  EXPECT_EQ(result.mimeType, "image/png");
  EXPECT_EQ(result.width, 4);
  EXPECT_EQ(result.height, 2);
  EXPECT_EQ(result.encodedData->size(), bytes->size());
  EXPECT_FLOAT_EQ(ResourcePixels(result).getColor(0, 0).green, 1);
  auto copied = pagx::GetImageData(image);
  ASSERT_NE(copied, nullptr);
  EXPECT_EQ(copied->size(), bytes->size());
  limits.maxEncodedBytes = bytes->size() - 1;
  result = pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  EXPECT_EQ(result.state, pagx::ResourceState::Failed);
  EXPECT_EQ(result.encodedData, nullptr);
  image->filePath = "data:image/png;base64,AA==AAAA";
  limits = {};
  result = pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  EXPECT_EQ(result.state, pagx::ResourceState::Invalid);
}

PAGX_TEST(PAGXResourceTest, MissingInvalidEmptyAndFailedRemainDistinct) {
  pagx::ImageResourceLimits limits = {};
  auto result =
      pagx::ResolveImageResource(nullptr, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  EXPECT_EQ(result.state, pagx::ResourceState::ValidEmpty);
  auto document = pagx::PAGXDocument::Make(16, 16);
  auto image = document->makeNode<pagx::Image>();
  result = pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  EXPECT_EQ(result.state, pagx::ResourceState::Missing);
  image->filePath = "missing-resource-file";
  result = pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  EXPECT_EQ(result.state, pagx::ResourceState::Missing);
  image->data = pagx::Data::MakeWithCopy("invalid", 7);
  result = pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  EXPECT_EQ(result.state, pagx::ResourceState::Invalid);
  image->data =
      ResourceEncodedData(MakeResourceBitmap(4, 4, tgfx::Color::Red()), tgfx::EncodedFormat::PNG);
  ASSERT_NE(image->data, nullptr);
  limits.maxPixels = 15;
  result = pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  EXPECT_EQ(result.state, pagx::ResourceState::Failed);
  EXPECT_EQ(result.decodedImage, nullptr);
  EXPECT_EQ(result.encodedData, nullptr);
  EXPECT_FALSE(result.reason.empty());
}

PAGX_TEST(PAGXResourceTest, PNGJPEGWebPDecodeAndMalformedStreamsNeverBecomeReady) {
  auto document = pagx::PAGXDocument::Make(16, 16);
  auto image = document->makeNode<pagx::Image>();
  pagx::ImageResourceLimits limits = {};
  auto bitmap = MakeResourceBitmap(4, 4, tgfx::Color::Red());
  const tgfx::EncodedFormat formats[] = {tgfx::EncodedFormat::PNG, tgfx::EncodedFormat::JPEG,
                                         tgfx::EncodedFormat::WEBP};
  const size_t truncatedSizes[] = {24, 11, 16};
  for (size_t index = 0; index < 3; ++index) {
    image->data = ResourceEncodedData(bitmap, formats[index]);
    ASSERT_NE(image->data, nullptr);
    auto result =
        pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
    ASSERT_EQ(result.state, pagx::ResourceState::Ready) << result.reason;
    EXPECT_EQ(result.width, 4);
    EXPECT_EQ(result.height, 4);
    auto prefix = image->data;
    ASSERT_GT(prefix->size(), truncatedSizes[index]);
    image->data = pagx::Data::MakeWithCopy(prefix->bytes(), prefix->size() - 2);
    result = pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
    EXPECT_EQ(result.state, pagx::ResourceState::Invalid) << index << " " << result.reason;
    image->data = pagx::Data::MakeWithCopy(prefix->bytes(), truncatedSizes[index]);
    result = pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
    EXPECT_EQ(result.state, pagx::ResourceState::Invalid) << index << " " << result.reason;
    EXPECT_EQ(result.encodedData, nullptr);
  }
  const uint8_t malformedGIF[] = {'G', 'I', 'F', '8', '9', 'a', 4, 0, 4, 0, 0, 0, 0};
  image->data = pagx::Data::MakeWithCopy(malformedGIF, sizeof(malformedGIF));
  auto result =
      pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  EXPECT_EQ(result.state, pagx::ResourceState::Invalid);
}

PAGX_TEST(PAGXResourceTest, GIFAndLocalFileResourcesDecodeWithoutRuntimeSubstitution) {
  auto document = pagx::PAGXDocument::Make(16, 16);
  auto image = document->makeNode<pagx::Image>();
  const uint8_t gif[] = {'G', 'I', 'F', '8', '9', 'a', 1,   0,    1, 0, 0x80, 0,
                         0,   0,   0,   0,   255, 255, 255, 0x2C, 0, 0, 0,    0,
                         1,   0,   1,   0,   0,   2,   2,   0x44, 1, 0, 0x3B};
  image->data = pagx::Data::MakeWithCopy(gif, sizeof(gif));
  pagx::ImageResourceLimits limits = {};
  auto result =
      pagx::ResolveImageResource(image, pagx::ImageConsumer::BitmapGlyph, limits, nullptr);
  ASSERT_EQ(result.state, pagx::ResourceState::Ready) << result.reason;
  EXPECT_EQ(result.mimeType, "image/gif");
  EXPECT_EQ(result.width, 1);
  EXPECT_EQ(result.height, 1);
  image->data = nullptr;
  image->filePath = ProjectPath::Absolute("resources/apitest/imageReplacement.png");
  result = pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  ASSERT_EQ(result.state, pagx::ResourceState::Ready) << result.reason;
  auto codec = tgfx::ImageCodec::MakeFrom(result.encodedData);
  ASSERT_NE(codec, nullptr);
  EXPECT_EQ(result.width, codec->width());
  EXPECT_EQ(result.height, codec->height());
  EXPECT_EQ(result.mimeType, "image/png");
  limits.maxEncodedBytes = result.encodedData->size() - 1;
  result = pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  EXPECT_EQ(result.state, pagx::ResourceState::Failed);
  EXPECT_EQ(result.encodedData, nullptr);
}

PAGX_TEST(PAGXResourceTest, CheckedPixelAndPNGUpperBoundsRejectBeforeRuntimeReadback) {
  pagx::ImageResourceLimits limits = {};
  EXPECT_FALSE(pagx::CheckImageResourceBudget(0, 1, limits, false));
  EXPECT_FALSE(pagx::CheckImageResourceBudget(-1, 1, limits, false));
  EXPECT_FALSE(pagx::CheckImageResourceBudget(std::numeric_limits<int>::max(),
                                              std::numeric_limits<int>::max(), limits, true));
  auto image = tgfx::Image::MakeFrom(MakeResourceBitmap(4, 4, tgfx::Color::Blue()));
  ASSERT_NE(image, nullptr);
  limits.maxPixelBytes = 63;
  auto result = pagx::SnapshotImageResource(image, limits, nullptr);
  EXPECT_EQ(result.state, pagx::ResourceState::Failed);
  EXPECT_EQ(result.reason, "Runtime image snapshot budget exceeded.");
  limits = {};
  limits.maxEncodedBytes = 63;
  result = pagx::SnapshotImageResource(image, limits, nullptr);
  EXPECT_EQ(result.state, pagx::ResourceState::Failed);
  EXPECT_EQ(result.reason, "Runtime image snapshot budget exceeded.");
}

PAGX_TEST(PAGXResourceTest, PNGEncodingBoundIncludesFilteredRowsChunksAndGeneratedICC) {
  size_t bound = 0;
  ASSERT_TRUE(pagx::GetImagePNGEncodingBound(4, 4, &bound));
  EXPECT_EQ(bound, 868u);
  EXPECT_FALSE(pagx::GetImagePNGEncodingBound(0, 1, &bound));
  EXPECT_FALSE(pagx::GetImagePNGEncodingBound(1, 1, nullptr));
  EXPECT_FALSE(pagx::GetImagePNGEncodingBound(std::numeric_limits<int>::max(),
                                              std::numeric_limits<int>::max(), &bound));
  pagx::ImageResourceLimits limits = {};
  limits.maxEncodedBytes = std::numeric_limits<size_t>::max();
  limits.maxPixels = std::numeric_limits<size_t>::max();
  limits.maxPixelBytes = std::numeric_limits<size_t>::max();
  EXPECT_TRUE(pagx::CheckImageResourceBudget(4, 4, limits, true));
  EXPECT_FALSE(pagx::CheckImageResourceBudget(std::numeric_limits<int>::max(), 1, limits, false));
  EXPECT_FALSE(pagx::CheckImageResourceBudget(1, std::numeric_limits<int>::max(), limits, true));
  bound = std::numeric_limits<size_t>::max();
  EXPECT_FALSE(pagx::GetImagePNGEncodingBound(std::numeric_limits<int>::max(), 1, &bound));
  EXPECT_EQ(bound, std::numeric_limits<size_t>::max());
  EXPECT_FALSE(pagx::GetImagePNGEncodingBound(1, std::numeric_limits<int>::max(), &bound));
  EXPECT_EQ(bound, std::numeric_limits<size_t>::max());
  ASSERT_TRUE(pagx::GetImagePNGEncodingBound(4, 4, &bound));
  limits.maxEncodedBytes = bound - 1;
  EXPECT_FALSE(pagx::CheckImageResourceBudget(4, 4, limits, true));
  limits.maxEncodedBytes = bound;
  EXPECT_TRUE(pagx::CheckImageResourceBudget(4, 4, limits, true));
  const std::shared_ptr<tgfx::ColorSpace> spaces[] = {
      tgfx::ColorSpace::SRGB(), tgfx::ColorSpace::DisplayP3(),
      tgfx::ColorSpace::DisplayP3()->makeLinearGamma()};
  DeviceLockScope lock;
  ASSERT_TRUE(static_cast<bool>(lock));
  for (const auto& space : spaces) {
    auto profile = space->toICCProfile();
    ASSERT_NE(profile, nullptr);
    EXPECT_LE(profile->size(), 528u);
    auto image = tgfx::Image::MakeFrom(MakeResourceBitmap(4, 4, tgfx::Color::Red(), space));
    auto result = pagx::SnapshotImageResource(image, limits, lock.context());
    ASSERT_EQ(result.state, pagx::ResourceState::Ready) << result.reason;
    ASSERT_NE(result.encodedData, nullptr);
    EXPECT_LE(result.encodedData->size(), bound);
  }
}

PAGX_TEST(PAGXResourceTest, GPUOnlyReadbackRequiresTheImagesOwnContext) {
  DeviceLockScope lock;
  ASSERT_TRUE(static_cast<bool>(lock));
  auto surface = tgfx::Surface::Make(lock.context(), 3, 2);
  ASSERT_NE(surface, nullptr);
  surface->getCanvas()->clear(tgfx::Color::Blue());
  auto image = surface->makeImageSnapshot();
  ASSERT_NE(image, nullptr);
  ASSERT_TRUE(image->isTextureBacked());
  pagx::ImageResourceLimits limits = {};
  auto failed = pagx::SnapshotImageResource(image, limits, nullptr);
  EXPECT_EQ(failed.state, pagx::ResourceState::Failed);
  EXPECT_EQ(failed.encodedData, nullptr);
  auto result = pagx::SnapshotImageResource(image, limits, lock.context());
  ASSERT_EQ(result.state, pagx::ResourceState::Ready) << result.reason;
  EXPECT_EQ(result.width, 3);
  EXPECT_EQ(result.height, 2);
  EXPECT_FLOAT_EQ(ResourcePixels(result).getColor(1, 1).blue, 1);
#ifdef TGFX_USE_OPENGL
  auto otherDevice = Devices::MakeForSharedContext(nullptr);
  ASSERT_NE(otherDevice, nullptr);
  DeviceLockScope otherLock(otherDevice);
  ASSERT_TRUE(static_cast<bool>(otherLock));
  failed = pagx::SnapshotImageResource(image, limits, otherLock.context());
  EXPECT_EQ(failed.state, pagx::ResourceState::Failed);
  EXPECT_EQ(failed.reason, "Runtime image context is incompatible.");
  EXPECT_EQ(failed.encodedData, nullptr);
#endif
}

PAGX_TEST(PAGXResourceTest, SnapshotPreservesColorSpaceAndReturnsIndependentPixels) {
  auto colorSpace = tgfx::ColorSpace::DisplayP3();
  auto bitmap = MakeResourceBitmap(3, 2, tgfx::Color::Red(), colorSpace);
  auto image = tgfx::Image::MakeFrom(bitmap);
  ASSERT_NE(image, nullptr);
  DeviceLockScope lock;
  ASSERT_TRUE(static_cast<bool>(lock));
  pagx::ImageResourceLimits limits = {};
  auto result = pagx::SnapshotImageResource(image, limits, lock.context());
  ASSERT_EQ(result.state, pagx::ResourceState::Ready) << result.reason;
  ASSERT_NE(result.colorSpace, nullptr);
  tgfx::ColorMatrix33 actualGamut = {};
  tgfx::ColorMatrix33 expectedGamut = {};
  ASSERT_TRUE(result.colorSpace->toXYZD50(&actualGamut));
  ASSERT_TRUE(colorSpace->toXYZD50(&expectedGamut));
  for (size_t row = 0; row < 3; ++row) {
    for (size_t column = 0; column < 3; ++column) {
      EXPECT_NEAR(actualGamut.values[row][column], expectedGamut.values[row][column], 1.0f / 65536);
    }
  }
  auto pixels = ResourcePixels(result);
  EXPECT_TRUE(tgfx::ColorSpace::Equals(pixels.colorSpace().get(), result.colorSpace.get()));
  bitmap.clear();
  EXPECT_FLOAT_EQ(pixels.getColor(1, 1).red, 1);
}

PAGX_TEST(PAGXResourceTest, TiledPatternUsesSourceMatrixSamplingTilesAndGeometryFit) {
  auto document = pagx::PAGXDocument::Make(16, 16);
  auto image = document->makeNode<pagx::Image>();
  auto bitmap = MakeResourceBitmap(4, 2, tgfx::Color::Red());
  {
    // A Pixmap over a Bitmap holds its pixel lock, so the encode below must run after it is gone.
    tgfx::Pixmap pixmap(bitmap);
    auto blue = MakeResourceBitmap(2, 2, tgfx::Color::Blue());
    tgfx::Pixmap bluePixels(blue);
    ASSERT_TRUE(pixmap.writePixels(bluePixels.info(), bluePixels.pixels(), 2, 0));
  }
  image->data = ResourceEncodedData(bitmap, tgfx::EncodedFormat::PNG);
  ASSERT_NE(image->data, nullptr);
  auto pattern = document->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pagx::ImageResourceLimits limits = {};
  auto resource =
      pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  ASSERT_EQ(resource.state, pagx::ResourceState::Ready) << resource.reason;
  auto innerBounds = tgfx::Rect::MakeXYWH(3, -2, 8, 6);
  auto outputBounds = tgfx::Rect::MakeXYWH(1, -4, 12, 10);
  const pagx::ScaleMode scaleModes[] = {pagx::ScaleMode::None, pagx::ScaleMode::Stretch,
                                        pagx::ScaleMode::LetterBox, pagx::ScaleMode::Zoom};
  const pagx::TileMode tileModes[] = {pagx::TileMode::Repeat, pagx::TileMode::Mirror,
                                      pagx::TileMode::Clamp, pagx::TileMode::Decal};
  const pagx::Matrix matrices[] = {pagx::Matrix::Translate(3, -2),
                                   {2, 1, 1, 2, 3, -2},
                                   {0, 1, -1, 0, 4, 3}};
  DeviceLockScope lock;
  ASSERT_TRUE(static_cast<bool>(lock));
  const pagx::MipmapMode mipmapModes[] = {pagx::MipmapMode::None, pagx::MipmapMode::Nearest,
                                          pagx::MipmapMode::Linear};
  for (size_t index = 0; index < 384; ++index) {
    pattern->scaleMode = scaleModes[index / 96];
    size_t tileIndex = (index / 6) % 16;
    pattern->tileModeX = tileModes[tileIndex % 4];
    pattern->tileModeY = tileModes[tileIndex / 4];
    pattern->filterMode = index / 3 % 2 == 0 ? pagx::FilterMode::Nearest : pagx::FilterMode::Linear;
    pattern->mipmapMode = mipmapModes[index % 3];
    pattern->matrix = matrices[index % 3];
    auto result = pagx::RenderTiledPattern(lock.context(), pattern, resource, innerBounds,
                                           outputBounds, 2, limits);
    ASSERT_EQ(result.state, pagx::ResourceState::Ready) << result.reason;
    EXPECT_EQ(result.width, 24);
    EXPECT_EQ(result.height, 20);
    auto actual = ResourcePixels(result);
    auto expected =
        ReferencePatternPixels(lock.context(), pattern, resource, innerBounds, outputBounds, 2);
    ASSERT_FALSE(actual.isEmpty());
    ASSERT_FALSE(expected.isEmpty());
    for (int y = 0; y < actual.height(); ++y) {
      for (int x = 0; x < actual.width(); ++x) {
        auto actualColor = actual.getColor(x, y);
        auto expectedColor = expected.getColor(x, y);
        EXPECT_NEAR(actualColor.red, expectedColor.red, 1.0f / 255)
            << index << " " << x << " " << y;
        EXPECT_NEAR(actualColor.blue, expectedColor.blue, 1.0f / 255)
            << index << " " << x << " " << y;
        EXPECT_NEAR(actualColor.alpha, expectedColor.alpha, 1.0f / 255)
            << index << " " << x << " " << y;
      }
    }
  }
}

PAGX_TEST(PAGXResourceTest, PatternEmptyInvalidAndBudgetFailureHaveNoEncodedFallback) {
  auto document = pagx::PAGXDocument::Make(16, 16);
  auto image = document->makeNode<pagx::Image>();
  image->data =
      ResourceEncodedData(MakeResourceBitmap(2, 2, tgfx::Color::Red()), tgfx::EncodedFormat::PNG);
  ASSERT_NE(image->data, nullptr);
  auto pattern = document->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pagx::ImageResourceLimits limits = {};
  auto resource =
      pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  ASSERT_EQ(resource.state, pagx::ResourceState::Ready) << resource.reason;
  auto bounds = tgfx::Rect::MakeXYWH(2, 3, 8, 8);
  auto result = pagx::RenderTiledPattern(nullptr, pattern, resource, bounds,
                                         tgfx::Rect::MakeEmpty(), 1, limits);
  EXPECT_EQ(result.state, pagx::ResourceState::ValidEmpty);
  result = pagx::RenderTiledPattern(nullptr, pattern, resource, bounds, bounds,
                                    std::numeric_limits<float>::quiet_NaN(), limits);
  EXPECT_EQ(result.state, pagx::ResourceState::Invalid);
  limits.maxPixels = 63;
  result = pagx::RenderTiledPattern(nullptr, pattern, resource, bounds, bounds, 1, limits);
  EXPECT_EQ(result.state, pagx::ResourceState::Failed);
  EXPECT_EQ(result.reason, "Image pattern raster budget exceeded.");
  EXPECT_EQ(result.encodedData, nullptr);
  limits = {};
  pattern->matrix = pagx::Matrix::Scale(0, 1);
  result = pagx::RenderTiledPattern(nullptr, pattern, resource, bounds, bounds, 1, limits);
  EXPECT_EQ(result.state, pagx::ResourceState::Invalid);
  EXPECT_EQ(result.encodedData, nullptr);
}

// A non-sRGB source image keeps its color space through decode, PNG encoding and the runtime
// snapshot used by the SVG data URI. tgfx writes the ICC profile into the encoded PNG.
PAGX_TEST(PAGXResourceTest, P3ImageKeepsColorSpaceThroughEncodeAndSnapshot) {
  auto document = pagx::PAGXDocument::Make(16, 16);
  auto image = document->makeNode<pagx::Image>();
  auto displayP3 = tgfx::ColorSpace::DisplayP3();
  auto bitmap = MakeResourceBitmap(4, 4, tgfx::Color::Red(), displayP3);
  image->data = ResourceEncodedData(bitmap, tgfx::EncodedFormat::PNG);
  ASSERT_NE(image->data, nullptr);
  pagx::ImageResourceLimits limits = {};
  auto resolved =
      pagx::ResolveImageResource(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  ASSERT_EQ(resolved.state, pagx::ResourceState::Ready) << resolved.reason;
  ASSERT_NE(resolved.colorSpace, nullptr);
  EXPECT_FALSE(resolved.colorSpace->isSRGB());

  auto codec = tgfx::ImageCodec::MakeFrom(resolved.encodedData);
  ASSERT_NE(codec, nullptr);
  ASSERT_NE(codec->colorSpace(), nullptr);
  EXPECT_FALSE(codec->colorSpace()->isSRGB());

  DeviceLockScope lock;
  ASSERT_TRUE(static_cast<bool>(lock));
  auto snapshot = pagx::SnapshotImageResource(resolved.decodedImage, limits, lock.context());
  ASSERT_EQ(snapshot.state, pagx::ResourceState::Ready) << snapshot.reason;
  ASSERT_NE(snapshot.encodedData, nullptr);
  auto snapshotCodec = tgfx::ImageCodec::MakeFrom(snapshot.encodedData);
  ASSERT_NE(snapshotCodec, nullptr);
  ASSERT_NE(snapshotCodec->colorSpace(), nullptr);
  EXPECT_FALSE(snapshotCodec->colorSpace()->isSRGB());
}

// The P3 color space must survive into the SVG data URI, not just the intermediate snapshot.
PAGX_TEST(PAGXResourceTest, SVGImageDataURIPreservesP3ColorSpace) {
  auto document = pagx::PAGXDocument::Make(32, 32);
  auto image = document->makeNode<pagx::Image>();
  image->data = ResourceEncodedData(
      MakeResourceBitmap(4, 4, tgfx::Color::Red(), tgfx::ColorSpace::DisplayP3()),
      tgfx::EncodedFormat::PNG);
  ASSERT_NE(image->data, nullptr);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* rect = document->makeNode<pagx::Rectangle>("rect");
  rect->position = {16, 16};
  rect->size = {24, 24};
  auto* pattern = document->makeNode<pagx::ImagePattern>("pattern");
  pattern->image = image;
  auto* fill = document->makeNode<pagx::Fill>("fill");
  fill->color = pattern;
  layer->contents = {rect, fill};
  document->layers = {layer};

  auto svg = pagx::SVGExporter::ToSVG(*document);
  auto start = svg.find("data:image/png;base64,");
  ASSERT_NE(start, std::string::npos) << svg;
  auto end = svg.find('"', start);
  ASSERT_NE(end, std::string::npos);
  auto bytes = pagx::DecodeBase64DataURI(svg.substr(start, end - start));
  ASSERT_NE(bytes, nullptr);
  auto codec = tgfx::ImageCodec::MakeFrom(tgfx::Data::MakeWithCopy(bytes->bytes(), bytes->size()));
  ASSERT_NE(codec, nullptr);
  ASSERT_NE(codec->colorSpace(), nullptr);
  EXPECT_FALSE(codec->colorSpace()->isSRGB());
}

}  // namespace pag
