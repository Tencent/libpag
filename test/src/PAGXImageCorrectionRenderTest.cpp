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
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>
#include "base/PAGTest.h"
#include "imagecorrection/ImageColorCorrectionEffect.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Canvas.h"
#include "tgfx/core/Color.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Image.h"
#include "tgfx/core/ImageFilter.h"
#include "tgfx/core/ImageInfo.h"
#include "tgfx/core/Pixmap.h"
#include "tgfx/core/Surface.h"
#include "utils/TestUtils.h"

namespace pag {
namespace {

constexpr int IMAGE_SIZE = 8;
constexpr size_t PIXEL_COUNT = IMAGE_SIZE * IMAGE_SIZE;

struct RGB {
  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;
};

/**
 * The correction pipeline only ever runs on non-active parameters through the early return, so
 * every case below has to pass at least one non-zero value.
 */
pagx::ColorCorrection MakeCorrection(float exposure, float contrast, float saturation) {
  auto correction = pagx::ColorCorrection();
  correction.exposure = exposure;
  correction.contrast = contrast;
  correction.saturation = saturation;
  return correction;
}

#ifdef PAG_TEST_ACCESS_PRIVATE
class FailingColorCorrectionEffect final : public tgfx::RuntimeEffect {
 public:
  bool onDraw(tgfx::CommandEncoder* encoder,
              const std::vector<std::shared_ptr<tgfx::Texture>>& inputTextures,
              std::shared_ptr<tgfx::Texture> outputTexture, const tgfx::Point&) const override {
    return pagx::ImageColorCorrectionEffect::DrawOriginal(encoder, inputTextures,
                                                          std::move(outputTexture));
  }
};
#endif

std::shared_ptr<tgfx::Image> MakeImage(const std::vector<RGB>& pixels, uint8_t alpha = 255) {
  std::vector<uint8_t> bytes(PIXEL_COUNT * 4);
  for (size_t i = 0; i < pixels.size(); ++i) {
    bytes[i * 4 + 0] = static_cast<uint8_t>((pixels[i].r * alpha + 127) / 255);
    bytes[i * 4 + 1] = static_cast<uint8_t>((pixels[i].g * alpha + 127) / 255);
    bytes[i * 4 + 2] = static_cast<uint8_t>((pixels[i].b * alpha + 127) / 255);
    bytes[i * 4 + 3] = alpha;
  }
  auto info = tgfx::ImageInfo::Make(IMAGE_SIZE, IMAGE_SIZE, tgfx::ColorType::RGBA_8888,
                                    tgfx::AlphaType::Premultiplied);
  auto data = tgfx::Data::MakeWithCopy(bytes.data(), bytes.size());
  if (data == nullptr) {
    return nullptr;
  }
  return tgfx::Image::MakeFrom(info, data);
}

std::vector<RGB> MakeSolid(uint8_t r, uint8_t g, uint8_t b) {
  return std::vector<RGB>(PIXEL_COUNT, RGB{r, g, b});
}

/// The four quadrant colours, far enough apart that a small exposure change cannot move a pixel
/// closer to a different one.
constexpr RGB QUADRANT_COLORS[4] = {{230, 30, 30}, {30, 220, 30}, {30, 30, 220}, {235, 235, 235}};

/**
 * Four differently coloured quadrants. Identifying each corner by its nearest reference colour
 * keeps the assertion independent of the row order the backend reports, while any flip or rotation
 * maps a corner onto a different reference and fails.
 */
std::vector<RGB> MakeQuadrants() {
  std::vector<RGB> pixels(PIXEL_COUNT);
  for (int y = 0; y < IMAGE_SIZE; ++y) {
    const bool top = y < IMAGE_SIZE / 2;
    for (int x = 0; x < IMAGE_SIZE; ++x) {
      const bool left = x < IMAGE_SIZE / 2;
      const int index = top ? (left ? 0 : 1) : (left ? 2 : 3);
      pixels[static_cast<size_t>(y * IMAGE_SIZE + x)] = QUADRANT_COLORS[index];
    }
  }
  return pixels;
}

/**
 * Draws the image 1:1 onto a fresh surface and reads the result back as RGBA8888. Returns an empty
 * vector when the surface or the readback is unavailable, which the callers treat as a hard error
 * rather than a silent pass.
 */
std::vector<uint8_t> Render(const std::shared_ptr<tgfx::Image>& image, tgfx::Context* context) {
  if (image == nullptr || context == nullptr) {
    return {};
  }
  const int width = image->width();
  const int height = image->height();
  auto surface = tgfx::Surface::Make(context, width, height);
  if (surface == nullptr) {
    return {};
  }
  surface->getCanvas()->clear(tgfx::Color::Transparent());
  surface->getCanvas()->drawImage(image, 0.0f, 0.0f);
  auto bitmap = tgfx::Bitmap(width, height, false, false);
  tgfx::Pixmap pixmap(bitmap);
  if (!surface->readPixels(pixmap.info(), pixmap.writablePixels())) {
    return {};
  }
  auto info = tgfx::ImageInfo::Make(width, height, tgfx::ColorType::RGBA_8888,
                                    tgfx::AlphaType::Premultiplied);
  std::vector<uint8_t> bytes(static_cast<size_t>(width * height) * 4);
  if (!pixmap.readPixels(info, bytes.data())) {
    return {};
  }
  return bytes;
}

int ChannelAt(const std::vector<uint8_t>& pixels, int width, int x, int y, int channel) {
  return pixels[static_cast<size_t>((y * width + x) * 4 + channel)];
}

/// Index of the closest quadrant colour, so callers can compare corners between two renders.
int NearestQuadrantColor(int r, int g, int b) {
  int best = 0;
  int bestDistance = 0;
  for (int i = 0; i < 4; ++i) {
    const int dr = r - QUADRANT_COLORS[i].r;
    const int dg = g - QUADRANT_COLORS[i].g;
    const int db = b - QUADRANT_COLORS[i].b;
    const int distance = dr * dr + dg * dg + db * db;
    if (i == 0 || distance < bestDistance) {
      best = i;
      bestDistance = distance;
    }
  }
  return best;
}

}  // namespace

/**
 * Test case: a correction derived from a host texture must stay a healthy image. The source chain
 * ends in a TextureImage, which cannot provide mipmaps, and the factory used to hand back a
 * non-null rasterized image with an empty source that crashed on the first width() dispatch.
 */
PAG_TEST(PAGXImageCorrectionRenderTest, TextureBackedSourceStaysUsable) {
  pag::DeviceLockScope deviceLock;
  if (!static_cast<bool>(deviceLock)) {
    GTEST_SKIP() << "no GPU device available on this platform";
  }
  auto* context = deviceLock.context();

  auto source = MakeImage(MakeSolid(128, 128, 128));
  ASSERT_TRUE(source != nullptr);
  auto surface = tgfx::Surface::Make(context, IMAGE_SIZE, IMAGE_SIZE);
  ASSERT_TRUE(surface != nullptr);
  surface->getCanvas()->drawImage(source, 0.0f, 0.0f);
  auto textureBacked = surface->makeImageSnapshot();
  ASSERT_TRUE(textureBacked != nullptr);
  if (!textureBacked->isTextureBacked()) {
    GTEST_SKIP() << "the backend did not hand back a texture backed snapshot";
  }

  auto corrected = pagx::ApplyColorCorrection(textureBacked, MakeCorrection(0.5f, 0, 0));
  ASSERT_TRUE(corrected != nullptr);
  // This is what LayerBuilder asks for. A texture backed chain cannot build a mip chain, so the
  // call has to report that instead of returning a broken image.
  EXPECT_TRUE(corrected->makeMipmapped(true) == nullptr);
  // The pre-fix bug surfaced exactly here: an empty source crashed on the first width() dispatch.
  EXPECT_EQ(corrected->width(), IMAGE_SIZE);
  EXPECT_EQ(corrected->height(), IMAGE_SIZE);

  auto base = Render(textureBacked, context);
  auto brightened = Render(corrected, context);
  ASSERT_FALSE(base.empty());
  ASSERT_FALSE(brightened.empty());
  const int x = IMAGE_SIZE / 2;
  const int y = IMAGE_SIZE / 2;
  EXPECT_EQ(ChannelAt(brightened, IMAGE_SIZE, x, y, 3), 255);
  EXPECT_GT(ChannelAt(brightened, IMAGE_SIZE, x, y, 0), ChannelAt(base, IMAGE_SIZE, x, y, 0) + 40);
}

/**
 * Test case: the corrected render keeps the orientation of the source. A wrong UV origin shows up
 * as quadrants swapping their dominant channel, which is the cheapest signal that survives
 * platform differences in tone curves.
 */
PAG_TEST(PAGXImageCorrectionRenderTest, CorrectionKeepsOrientation) {
  pag::DeviceLockScope deviceLock;
  if (!static_cast<bool>(deviceLock)) {
    GTEST_SKIP() << "no GPU device available on this platform";
  }
  auto* context = deviceLock.context();

  auto source = MakeImage(MakeQuadrants());
  ASSERT_TRUE(source != nullptr);
  auto corrected = pagx::ApplyColorCorrection(source, MakeCorrection(0.1f, 0, 0));
  ASSERT_TRUE(corrected != nullptr);

  auto original = Render(source, context);
  auto rendered = Render(corrected, context);
  ASSERT_FALSE(original.empty());
  ASSERT_FALSE(rendered.empty());

  const int half = IMAGE_SIZE / 2;
  const int centers[4][2] = {{half / 2, half / 2},
                             {half + half / 2, half / 2},
                             {half / 2, half + half / 2},
                             {half + half / 2, half + half / 2}};
  for (const auto& center : centers) {
    const int x = center[0];
    const int y = center[1];
    EXPECT_EQ(NearestQuadrantColor(ChannelAt(original, IMAGE_SIZE, x, y, 0),
                                   ChannelAt(original, IMAGE_SIZE, x, y, 1),
                                   ChannelAt(original, IMAGE_SIZE, x, y, 2)),
              NearestQuadrantColor(ChannelAt(rendered, IMAGE_SIZE, x, y, 0),
                                   ChannelAt(rendered, IMAGE_SIZE, x, y, 1),
                                   ChannelAt(rendered, IMAGE_SIZE, x, y, 2)))
        << "quadrant centred at " << x << "," << y << " landed on a different source colour";
  }
}

/**
 * Test case: saturation = -1 replaces every channel with the luminance, so a saturated colour must
 * come out neutral. A shader that never runs, or a parameter that never reaches the uniform block,
 * leaves the original saturation untouched and fails this.
 */
PAG_TEST(PAGXImageCorrectionRenderTest, SaturationMinusOneProducesGray) {
  pag::DeviceLockScope deviceLock;
  if (!static_cast<bool>(deviceLock)) {
    GTEST_SKIP() << "no GPU device available on this platform";
  }
  auto* context = deviceLock.context();

  auto source = MakeImage(MakeSolid(200, 60, 30));
  ASSERT_TRUE(source != nullptr);
  auto corrected = pagx::ApplyColorCorrection(source, MakeCorrection(0, 0, -1.0f));
  ASSERT_TRUE(corrected != nullptr);
  auto rendered = Render(corrected, context);
  ASSERT_FALSE(rendered.empty());

  const int r = ChannelAt(rendered, IMAGE_SIZE, IMAGE_SIZE / 2, IMAGE_SIZE / 2, 0);
  const int g = ChannelAt(rendered, IMAGE_SIZE, IMAGE_SIZE / 2, IMAGE_SIZE / 2, 1);
  const int b = ChannelAt(rendered, IMAGE_SIZE, IMAGE_SIZE / 2, IMAGE_SIZE / 2, 2);
  const int lowest = std::min(r, std::min(g, b));
  const int highest = std::max(r, std::max(g, b));
  EXPECT_LE(highest - lowest, 3) << "expected a neutral gray, got r=" << r << " g=" << g
                                 << " b=" << b;
}

/**
 * Test case: a positive exposure brightens the image. This catches the whole class of "the pass
 * never ran" failures, including the pipeline creation errors that used to be logged and dropped.
 */
PAG_TEST(PAGXImageCorrectionRenderTest, PositiveExposureBrightens) {
  pag::DeviceLockScope deviceLock;
  if (!static_cast<bool>(deviceLock)) {
    GTEST_SKIP() << "no GPU device available on this platform";
  }
  auto* context = deviceLock.context();

  auto source = MakeImage(MakeSolid(128, 128, 128));
  ASSERT_TRUE(source != nullptr);
  auto base = Render(source, context);
  ASSERT_FALSE(base.empty());
  auto corrected = pagx::ApplyColorCorrection(source, MakeCorrection(0.5f, 0, 0));
  ASSERT_TRUE(corrected != nullptr);
  auto brightened = Render(corrected, context);
  ASSERT_FALSE(brightened.empty());

  // Opaque mid gray, so every channel carries the same value and either can be compared.
  const int baseValue = ChannelAt(base, IMAGE_SIZE, IMAGE_SIZE / 2, IMAGE_SIZE / 2, 0);
  const int correctedValue = ChannelAt(brightened, IMAGE_SIZE, IMAGE_SIZE / 2, IMAGE_SIZE / 2, 0);
  EXPECT_GT(correctedValue, baseValue + 40)
      << "exposure +0.5 must brighten mid gray, got " << baseValue << " -> " << correctedValue;
}

#ifdef PAG_TEST_ACCESS_PRIVATE
/**
 * Test case: a failed correction draw records the original image as its output. The test effect
 * forces the failure path while using the exact fallback used by ImageColorCorrectionEffect.
 */
PAG_TEST(PAGXImageCorrectionRenderTest, FailedDrawFallsBackToOriginal) {
  pag::DeviceLockScope deviceLock;
  if (!static_cast<bool>(deviceLock)) {
    GTEST_SKIP() << "no GPU device available on this platform";
  }
  auto* context = deviceLock.context();

  auto source = MakeImage(MakeQuadrants());
  ASSERT_TRUE(source != nullptr);
  auto effect = std::make_shared<FailingColorCorrectionEffect>();
  auto filtered = source->makeWithFilter(tgfx::ImageFilter::Runtime(effect));
  ASSERT_TRUE(filtered != nullptr);
  auto rasterized = filtered->makeRasterized();
  ASSERT_TRUE(rasterized != nullptr);

  auto original = Render(source, context);
  auto fallback = Render(rasterized, context);
  ASSERT_FALSE(original.empty());
  ASSERT_EQ(fallback.size(), original.size());
  for (size_t offset = 0; offset < original.size(); offset += 4) {
    ASSERT_EQ(fallback[offset + 3], original[offset + 3]);
    for (size_t channel = 0; channel < 3; ++channel) {
      EXPECT_NEAR(fallback[offset + channel], original[offset + channel], 2)
          << "fallback differs at pixel " << offset / 4 << " channel " << channel;
    }
  }
}
#endif

/**
 * Test case: an encoded source executes the same saturation math without losing alpha. The source
 * must contain chromatic pixels, otherwise an already-gray fixture could pass without running the
 * shader. Alpha checks also reject a transparent output, whose zero RGB channels look gray.
 */
PAG_TEST(PAGXImageCorrectionRenderTest, EncodedSourceRunsCorrection) {
  pag::DeviceLockScope deviceLock;
  if (!static_cast<bool>(deviceLock)) {
    GTEST_SKIP() << "no GPU device available on this platform";
  }
  auto* context = deviceLock.context();

  auto data = ReadFile("resources/apitest/imageReplacement.png");
  ASSERT_TRUE(data != nullptr);
  auto source = tgfx::Image::MakeFromEncoded(data);
  ASSERT_TRUE(source != nullptr);
  auto corrected = pagx::ApplyColorCorrection(source, MakeCorrection(0, 0, -1.0f));
  ASSERT_TRUE(corrected != nullptr);
  auto original = Render(source, context);
  auto rendered = Render(corrected, context);
  ASSERT_FALSE(original.empty());
  ASSERT_EQ(rendered.size(), original.size());

  bool hasChromaticPixel = false;
  for (size_t offset = 0; offset < original.size(); offset += 4) {
    if (original[offset + 3] == 0) {
      continue;
    }
    const int r = original[offset];
    const int g = original[offset + 1];
    const int b = original[offset + 2];
    if (std::max(r, std::max(g, b)) - std::min(r, std::min(g, b)) > 16) {
      hasChromaticPixel = true;
      break;
    }
  }
  ASSERT_TRUE(hasChromaticPixel);

  for (size_t offset = 0; offset < rendered.size(); offset += 4) {
    ASSERT_EQ(rendered[offset + 3], original[offset + 3]);
    if (original[offset + 3] == 0) {
      continue;
    }
    const int r = rendered[offset];
    const int g = rendered[offset + 1];
    const int b = rendered[offset + 2];
    ASSERT_LE(std::max(r, std::max(g, b)) - std::min(r, std::min(g, b)), 3)
        << "encoded source did not become gray at pixel " << offset / 4;
  }
}

/**
 * Test case: positive exposure remains monotonic on premultiplied low-alpha inputs. This catches
 * unpremultiply precision failures that turn quantized color channels into dark speckles.
 */
PAG_TEST(PAGXImageCorrectionRenderTest, LowAlphaPremultipliedInputStaysStable) {
  pag::DeviceLockScope deviceLock;
  if (!static_cast<bool>(deviceLock)) {
    GTEST_SKIP() << "no GPU device available on this platform";
  }
  auto* context = deviceLock.context();

  constexpr uint8_t alphas[] = {16, 32, 64};
  for (auto alpha : alphas) {
    SCOPED_TRACE(static_cast<int>(alpha));
    auto source = MakeImage(MakeQuadrants(), alpha);
    ASSERT_TRUE(source != nullptr);
    auto corrected = pagx::ApplyColorCorrection(source, MakeCorrection(0.5f, 0, 0));
    ASSERT_TRUE(corrected != nullptr);
    auto original = Render(source, context);
    auto rendered = Render(corrected, context);
    ASSERT_FALSE(original.empty());
    ASSERT_EQ(rendered.size(), original.size());

    bool hasBrightenedChannel = false;
    for (size_t offset = 0; offset < rendered.size(); offset += 4) {
      ASSERT_EQ(rendered[offset + 3], alpha);
      for (size_t channel = 0; channel < 3; ++channel) {
        const int before = original[offset + channel];
        const int after = rendered[offset + channel];
        EXPECT_GE(after + 2, before) << "a positive exposure darkened channel " << channel;
        hasBrightenedChannel = hasBrightenedChannel || after > before + 1;
      }
    }
    EXPECT_TRUE(hasBrightenedChannel);
  }
}

}  // namespace pag
