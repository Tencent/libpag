/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2021 Tencent. All rights reserved.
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

#include <fstream>
#include "base/utils/TimeUtil.h"
#include "pag/file.h"
#include "rendering/caches/RenderCache.h"
#include "rendering/filters/FilterModifier.h"
#include "rendering/filters/MotionBlurFilter.h"
#include "rendering/filters/MotionTileFilter.h"
#include "rendering/graphics/Shape.h"
#include "rendering/layers/PAGStage.h"
#include "tgfx/core/PictureRecorder.h"
#include "tgfx/core/Surface.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wdeprecated-literal-operator"
#include "nlohmann/json.hpp"
#pragma clang diagnostic pop
#include "utils/TestUtils.h"

namespace pag {
using nlohmann::json;

/**
 * 用例描述: CornerPin用例
 */
PAG_PIXEL_TEST(PAGFilterTest, CornerPin) {
  auto pagFile = LoadPAGFile("resources/filter/cornerpin.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(1000000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/CornerPin"));
}

/**
 * 用例描述: Bulge效果测试
 */
PAG_PIXEL_TEST(PAGFilterTest, Bulge) {
  auto pagFile = LoadPAGFile("resources/filter/Bulge.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(300000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/Bulge"));
}

/**
 * 用例描述: MotionTile效果测试
 */
PAG_PIXEL_TEST(PAGFilterTest, MotionTile) {
  auto pagFile = LoadPAGFile("resources/filter/motiontile.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(1000000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/MotionTile"));
}

/**
 * 用例描述: MotionBlur效果测试
 */
PAG_PIXEL_TEST(PAGFilterTest, MotionBlur) {
  auto pagFile = LoadPAGFile("resources/filter/MotionBlur.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(200000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/MotionBlur_200000"));

  pagFile->setCurrentTime(600000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/MotionBlur_600000"));
}

static std::shared_ptr<PAGFile> MakeOversizedMotionTileFile(int outputHeight, bool motionBlur,
                                                            bool withMosaic, int layerHeight,
                                                            bool withStroke) {
  auto composition = new VectorComposition();
  composition->id = 1;
  composition->width = 720;
  composition->height = 1280;
  composition->frameRate = 24;
  composition->duration = 48;

  auto layer = new SolidLayer();
  layer->id = 2;
  layer->duration = composition->duration;
  layer->containingComposition = composition;
  layer->width = 640;
  layer->height = layerHeight;
  layer->solidColor = {15, 150, 220};
  layer->motionBlur = motionBlur;
  layer->transform = Transform2D::MakeDefault().release();
  layer->transform->anchorPoint->value = Point::Make(320, layerHeight / 2);
  delete layer->transform->position;
  auto keyframe = new Keyframe<Point>();
  keyframe->startTime = 0;
  keyframe->endTime = 47;
  keyframe->interpolationType = KeyframeInterpolationType::Linear;
  keyframe->startValue = Point::Make(360, 400);
  keyframe->endValue = Point::Make(360, 880);
  layer->transform->position = new AnimatableProperty<Point>({keyframe});

  auto tile = new MotionTileEffect();
  tile->effectOpacity = new Property<Opacity>(255);
  tile->tileCenter = new Property<Point>(Point::Make(320, layerHeight / 2));
  tile->tileWidth = new Property<float>(100);
  tile->tileHeight = new Property<float>(100);
  tile->outputWidth = new Property<float>(100);
  tile->outputHeight = new Property<float>(outputHeight);
  tile->mirrorEdges = new Property<bool>(false);
  tile->phase = new Property<float>(0);
  tile->horizontalPhaseShift = new Property<bool>(false);
  layer->effects.push_back(tile);

  if (withMosaic) {
    auto mosaic = new MosaicEffect();
    mosaic->effectOpacity = new Property<Opacity>(255);
    mosaic->horizontalBlocks = new Property<uint16_t>(8);
    mosaic->verticalBlocks = new Property<uint16_t>(8);
    mosaic->sharpColors = new Property<bool>(false);
    layer->effects.push_back(mosaic);
  }
  if (withStroke) {
    auto stroke = new StrokeStyle();
    stroke->blendMode = new Property<BlendMode>(BlendMode::Normal);
    stroke->color = new Property<Color>(Color{255, 0, 0});
    stroke->size = new Property<float>(1);
    stroke->opacity = new Property<Opacity>(255);
    stroke->position = new Property<StrokePosition>(StrokePosition::Outside);
    layer->layerStyles.push_back(stroke);
  }
  composition->layers.push_back(layer);

  auto file = Codec::VerifyAndMake({composition}, {});
  if (file == nullptr) {
    return nullptr;
  }
  auto bytes = Codec::Encode(file);
  if (bytes == nullptr) {
    return nullptr;
  }
  return PAGFile::Load(bytes->data(), bytes->length());
}

/**
 * 用例描述: 超大 Motion Tile 叠加其他滤镜时限制中间纹理尺寸
 */
static void CheckOversizedMotionTile(int outputHeight, bool motionBlur, bool withMosaic,
                                     int layerHeight, float scale) {
  SCOPED_TRACE(testing::Message() << "outputHeight=" << outputHeight << " motionBlur=" << motionBlur
                                  << " mosaic=" << withMosaic << " scale=" << scale);
  auto pagFile =
      MakeOversizedMotionTileFile(outputHeight, motionBlur, withMosaic, layerHeight, false);
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(720, 1280);
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->setMatrix(Matrix::MakeScale(scale, scale));
  pagPlayer->setProgress((24 + 0.1) / 48.0);
  pagPlayer->flush();
  std::vector<uint8_t> pixels(720 * 1280 * 4, 0);
  ASSERT_TRUE(pagSurface->readPixels(ColorType::RGBA_8888, AlphaType::Unpremultiplied,
                                     pixels.data(), 720 * 4));
  for (int y : {200, 640}) {
    auto pixel = &pixels[(y * 720 + 360) * 4];
    EXPECT_EQ(pixel[3], 255) << "y=" << y;
    EXPECT_EQ(pixel[0], 15) << "y=" << y;
    EXPECT_EQ(pixel[1], 150) << "y=" << y;
    EXPECT_EQ(pixel[2], 220) << "y=" << y;
  }
}

PAG_TEST(PAGFilterTest, OversizedMotionTile) {
  ASSERT_NO_FATAL_FAILURE(CheckOversizedMotionTile(3201, true, false, 512, 1));
  ASSERT_NO_FATAL_FAILURE(CheckOversizedMotionTile(3201, false, true, 512, 1));
  ASSERT_NO_FATAL_FAILURE(CheckOversizedMotionTile(3201, false, false, 512, 1));
}

/** Verifies that source pixel rounding cannot make a tiled intermediate texture exceed the limit. */
PAG_TEST(PAGFilterTest, MotionTileRoundedSourceLimit) {
  int maxTextureSize = 0;
  {
    DeviceLockScope lock;
    ASSERT_TRUE(static_cast<bool>(lock));
    maxTextureSize = lock.context()->gpu()->limits()->maxTextureDimension2D;
  }
  ASSERT_GT(maxTextureSize, 0);
  auto outputHeight = static_cast<int>(maxTextureSize * 100.0f / (32 * 0.95f)) - 10;
  ASSERT_NO_FATAL_FAILURE(CheckOversizedMotionTile(outputHeight, false, true, 32, 0.95f));
  auto motionBlurHeight = static_cast<int>(maxTextureSize * 100.0f / (512 * 0.95f)) - 1;
  ASSERT_NO_FATAL_FAILURE(CheckOversizedMotionTile(motionBlurHeight, true, false, 512, 0.95f));
  ASSERT_NO_FATAL_FAILURE(CheckOversizedMotionTile(outputHeight, false, false, 32, 0.95f));
  ASSERT_NO_FATAL_FAILURE(CheckOversizedMotionTile(maxTextureSize * 100 / 32, false, true, 32, 1));
  ASSERT_NO_FATAL_FAILURE(
      CheckOversizedMotionTile((maxTextureSize - 2) * 100 / 32, false, true, 32, 1));
}

/** Verifies visible one-pixel lines retain their coverage when the full shape exceeds GPU limits. */
PAG_TEST(PAGFilterTest, VisibleAreaFilterPreservesDetail) {
  DeviceLockScope lock;
  ASSERT_TRUE(static_cast<bool>(lock));
  auto stage = PAGStage::Make(64, 64);
  RenderCache cache(stage.get());
  cache.attachToContext(lock.context(), false);
  cache.setSnapshotEnabled(false);
  VectorComposition composition;
  composition.width = 64;
  composition.height = 64;
  composition.frameRate = 24;
  composition.duration = 1;
  ShapeLayer layer;
  layer.containingComposition = &composition;
  layer.duration = 1;
  layer.transform = Transform2D::MakeDefault().release();
  auto effect = new BrightnessContrastEffect();
  effect->effectOpacity = new Property<Opacity>(255);
  effect->brightness = new Property<float>(0);
  effect->contrast = new Property<float>(0);
  effect->useOldVersion = new Property<bool>(false);
  layer.effects.push_back(effect);
  auto modifier = FilterModifier::Make(&layer, 0);
  ASSERT_NE(modifier, nullptr);
  auto width = lock.context()->gpu()->limits()->maxTextureDimension2D * 4;
  tgfx::Path path;
  path.addRect(tgfx::Rect::MakeXYWH(32, 0, 1, 64));
  path.addRect(tgfx::Rect::MakeXYWH(width, 0, 1, 64));
  auto graphic = Shape::MakeFrom(UniqueID::Next(), path, tgfx::Color::Red());
  auto surface = tgfx::Surface::Make(lock.context(), 64, 64);
  ASSERT_NE(surface, nullptr);
  Canvas canvas(surface.get(), &cache);
  canvas.clipRect(tgfx::Rect::MakeWH(64, 64));
  modifier->applyToGraphic(&canvas, graphic);
  tgfx::Bitmap bitmap(64, 64, false, false);
  tgfx::Pixmap pixels(bitmap);
  ASSERT_TRUE(surface->readPixels(pixels.info(), pixels.writablePixels()));
  auto bytes = static_cast<const uint8_t*>(pixels.pixels());
  for (int x : {31, 32, 33}) {
    auto pixel = bytes + 32 * pixels.rowBytes() + x * 4;
    EXPECT_EQ(pixel[3], x == 32 ? 255 : 0) << "x=" << x;
  }
  cache.detachFromContext();
}

/** Verifies distant intermediate origins do not reduce visible one-pixel detail. */
PAG_TEST(PAGFilterTest, TranslatedFilterPreservesDetail) {
  DeviceLockScope lock;
  ASSERT_TRUE(static_cast<bool>(lock));
  auto stage = PAGStage::Make(100, 100);
  RenderCache cache(stage.get());
  cache.attachToContext(lock.context(), false);
  cache.setSnapshotEnabled(false);
  VectorComposition composition;
  composition.width = 100;
  composition.height = 100;
  composition.frameRate = 24;
  composition.duration = 1;
  auto distance = lock.context()->gpu()->limits()->maxTextureDimension2D * 4;
  ASSERT_GT(distance, 0);
  tgfx::Path path;
  path.addRect(tgfx::Rect::MakeXYWH(48, 0, 1, 100));
  path.addRect(tgfx::Rect::MakeXYWH(0, 48, 100, 1));
  auto graphic = Shape::MakeFrom(UniqueID::Next(), path, tgfx::Color::Red());
  ASSERT_NE(graphic, nullptr);
  for (auto translation :
       {Point::Make(0, 0), Point::Make(distance, 0), Point::Make(-distance, 0),
        Point::Make(0, distance), Point::Make(0, -distance), Point::Make(distance, -distance)}) {
    SCOPED_TRACE(testing::Message() << "x=" << translation.x << " y=" << translation.y);
    SolidLayer layer;
    layer.containingComposition = &composition;
    layer.duration = 1;
    layer.width = 100;
    layer.height = 100;
    layer.transform = Transform2D::MakeDefault().release();
    auto cornerPin = new CornerPinEffect();
    cornerPin->effectOpacity = new Property<Opacity>(255);
    cornerPin->upperLeft = new Property<Point>(translation);
    cornerPin->upperRight = new Property<Point>(Point::Make(translation.x + 100, translation.y));
    cornerPin->lowerLeft = new Property<Point>(Point::Make(translation.x, translation.y + 100));
    cornerPin->lowerRight =
        new Property<Point>(Point::Make(translation.x + 100, translation.y + 100));
    layer.effects.push_back(cornerPin);
    auto brightness = new BrightnessContrastEffect();
    brightness->effectOpacity = new Property<Opacity>(255);
    brightness->brightness = new Property<float>(10);
    brightness->contrast = new Property<float>(0);
    brightness->useOldVersion = new Property<bool>(false);
    layer.effects.push_back(brightness);
    auto modifier = FilterModifier::Make(&layer, 0);
    ASSERT_NE(modifier, nullptr);
    auto surface = tgfx::Surface::Make(lock.context(), 100, 100);
    ASSERT_NE(surface, nullptr);
    Canvas canvas(surface.get(), &cache);
    canvas.clipRect(tgfx::Rect::MakeWH(100, 100));
    canvas.translate(-translation.x, -translation.y);
    modifier->applyToGraphic(&canvas, graphic);
    tgfx::Bitmap bitmap(100, 100, false, false);
    tgfx::Pixmap pixels(bitmap);
    ASSERT_TRUE(surface->readPixels(pixels.info(), pixels.writablePixels()));
    auto bytes = static_cast<const uint8_t*>(pixels.pixels());
    for (int coordinate : {47, 48, 49}) {
      auto vertical = bytes + 50 * pixels.rowBytes() + coordinate * 4;
      auto horizontal = bytes + coordinate * pixels.rowBytes() + 50 * 4;
      EXPECT_EQ(vertical[3], coordinate == 48 ? 255 : 0) << "x=" << coordinate;
      EXPECT_EQ(horizontal[3], coordinate == 48 ? 255 : 0) << "y=" << coordinate;
      if (coordinate == 48) {
        EXPECT_GT(vertical[1], 0);
        EXPECT_GT(horizontal[1], 0);
      }
    }
  }
  cache.detachFromContext();
}

/** Verifies separate distant shadows do not downsample the visible source image. */
PAG_TEST(PAGFilterTest, DistantShadowPreservesDetail) {
  DeviceLockScope lock;
  ASSERT_TRUE(static_cast<bool>(lock));
  auto stage = PAGStage::Make(100, 100);
  RenderCache cache(stage.get());
  cache.attachToContext(lock.context(), false);
  cache.setSnapshotEnabled(false);
  VectorComposition composition;
  composition.width = 100;
  composition.height = 100;
  composition.frameRate = 24;
  composition.duration = 1;
  auto distance = lock.context()->gpu()->limits()->maxTextureDimension2D * 4;
  ASSERT_GT(distance, 0);
  tgfx::Path path;
  path.addRect(tgfx::Rect::MakeXYWH(48, 0, 1, 100));
  path.addRect(tgfx::Rect::MakeXYWH(0, 48, 100, 1));
  auto graphic = Shape::MakeFrom(UniqueID::Next(), path, tgfx::Color::Red());
  ASSERT_NE(graphic, nullptr);
  for (int angle : {0, 90, 180, 270}) {
    SCOPED_TRACE(angle);
    SolidLayer layer;
    layer.containingComposition = &composition;
    layer.duration = 1;
    layer.width = 100;
    layer.height = 100;
    layer.transform = Transform2D::MakeDefault().release();
    auto brightness = new BrightnessContrastEffect();
    brightness->effectOpacity = new Property<Opacity>(255);
    brightness->brightness = new Property<float>(10);
    brightness->contrast = new Property<float>(0);
    brightness->useOldVersion = new Property<bool>(false);
    layer.effects.push_back(brightness);
    auto shadow = new DropShadowStyle();
    shadow->blendMode = new Property<BlendMode>(BlendMode::Normal);
    shadow->color = new Property<Color>(Color{0, 0, 0});
    shadow->opacity = new Property<Opacity>(255);
    shadow->angle = new Property<float>(angle);
    shadow->distance = new Property<float>(distance);
    shadow->size = new Property<float>(0);
    shadow->spread = new Property<Percent>(0);
    layer.layerStyles.push_back(shadow);
    auto modifier = FilterModifier::Make(&layer, 0);
    ASSERT_NE(modifier, nullptr);
    auto surface = tgfx::Surface::Make(lock.context(), 100, 100);
    ASSERT_NE(surface, nullptr);
    Canvas canvas(surface.get(), &cache);
    canvas.clipRect(tgfx::Rect::MakeWH(100, 100));
    modifier->applyToGraphic(&canvas, graphic);
    tgfx::Bitmap bitmap(100, 100, false, false);
    tgfx::Pixmap pixels(bitmap);
    ASSERT_TRUE(surface->readPixels(pixels.info(), pixels.writablePixels()));
    auto bytes = static_cast<const uint8_t*>(pixels.pixels());
    for (int coordinate : {47, 48, 49}) {
      auto vertical = bytes + 50 * pixels.rowBytes() + coordinate * 4;
      auto horizontal = bytes + coordinate * pixels.rowBytes() + 50 * 4;
      EXPECT_EQ(vertical[3], coordinate == 48 ? 255 : 0) << "x=" << coordinate;
      EXPECT_EQ(horizontal[3], coordinate == 48 ? 255 : 0) << "y=" << coordinate;
      if (coordinate == 48) {
        EXPECT_GT(vertical[1], 0);
        EXPECT_GT(horizontal[1], 0);
      }
    }
  }
  cache.detachFromContext();
}

#ifdef PAG_TEST_ACCESS_PRIVATE
class ScaleTrackingGraphic final : public Graphic {
 public:
  ScaleTrackingGraphic(std::shared_ptr<Graphic> content, float* scale)
      : content(std::move(content)), scale(scale) {
  }

  void measureBounds(tgfx::Rect* bounds) const override {
    content->measureBounds(bounds);
  }
  bool hitTest(RenderCache* cache, float x, float y) override {
    return content->hitTest(cache, x, y);
  }
  GraphicType type() const override {
    return content->type();
  }
  bool getPath(tgfx::Path* path) const override {
    return content->getPath(path);
  }
  void prepare(RenderCache* cache) const override {
    content->prepare(cache);
  }
  void draw(Canvas* canvas) const override {
    *scale = canvas->getMatrix().getScaleX();
    content->draw(canvas);
  }

 private:
  std::shared_ptr<Graphic> content;
  float* scale = nullptr;
};

/** Verifies the selected source scale allows full GPU locking of motion blur before layer styles. */
PAG_TEST(PAGFilterTest, MotionBlurStyleTextureLimit) {
  DeviceLockScope lock;
  ASSERT_TRUE(static_cast<bool>(lock));
  auto maxTextureSize = lock.context()->gpu()->limits()->maxTextureDimension2D;
  ASSERT_GT(maxTextureSize, 0);
  auto pagFile = MakeOversizedMotionTileFile(maxTextureSize * 100 / 32, true, false, 32, true);
  ASSERT_NE(pagFile, nullptr);
  auto layer = pagFile->getLayerAt(0)->layer;
  auto modifier = FilterModifier::Make(layer, 24);
  ASSERT_NE(modifier, nullptr);
  auto stage = PAGStage::Make(720, 1280);
  RenderCache cache(stage.get());
  cache.attachToContext(lock.context(), false);
  cache.setSnapshotEnabled(false);
  tgfx::Path path;
  path.addRect(tgfx::Rect::MakeWH(640, 32));
  auto content = Shape::MakeFrom(UniqueID::Next(), path, tgfx::Color::Red());
  ASSERT_NE(content, nullptr);
  float scale = 0;
  auto graphic = std::make_shared<ScaleTrackingGraphic>(content, &scale);
  tgfx::PictureRecorder recorder;
  Canvas canvas(recorder.beginRecording(), &cache);
  canvas.clipRect(tgfx::Rect::MakeWH(720, 1280));
  modifier->applyToGraphic(&canvas, graphic);
  ASSERT_GT(scale, 0);
  ASSERT_LE(scale, 1);

  tgfx::PictureRecorder sourceRecorder;
  Canvas sourceCanvas(sourceRecorder.beginRecording(), &cache);
  sourceCanvas.scale(scale, scale);
  content->draw(&sourceCanvas);
  auto sourceBounds = tgfx::Rect::MakeWH(640, 32);
  sourceBounds.scale(scale, scale);
  sourceBounds.roundOut();
  auto source = tgfx::Image::MakeFrom(sourceRecorder.finishRecordingAsPicture(),
                                      static_cast<int>(sourceBounds.width()),
                                      static_cast<int>(sourceBounds.height()));
  ASSERT_NE(source, nullptr);
  auto bounds = tgfx::Rect::MakeWH(640, 32);
  auto offset = tgfx::Point::Zero();
  auto tile = MotionTileFilter::Apply(source, &cache, layer->effects[0], 24, bounds, &offset);
  ASSERT_NE(tile, nullptr);
  layer->effects[0]->transformBounds(ToPAG(&bounds), Point::Make(1, 1), 24);
  bounds.roundOut();
  auto motionBlur = MotionBlurFilter::Apply(tile, &cache, layer, 24, bounds, &offset);
  ASSERT_NE(motionBlur, nullptr);
  ASSERT_LE(motionBlur->width(), maxTextureSize);
  ASSERT_LE(motionBlur->height(), maxTextureSize);
  auto texture = motionBlur->makeTextureImage(lock.context());
  ASSERT_NE(texture, nullptr);
  ASSERT_TRUE(texture->getBackendTexture(lock.context()).isValid());
  cache.detachFromContext();
}
#endif

/**
 * 用例描述: GaussBlur效果测试
 */
PAG_PIXEL_TEST(PAGFilterTest, GaussBlur) {
  auto pagFile = LoadPAGFile("resources/filter/fastblur.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(1000000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/GaussBlur_FastBlur"));

  pagFile = LoadPAGFile("resources/filter/fastblur_norepeat.pag");
  ASSERT_NE(pagFile, nullptr);
  pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(1000000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/GaussBlur_FastBlur_NoRepeat"));
}

/**
 * 用例描述: Glow效果测试
 */
PAG_PIXEL_TEST(PAGFilterTest, Glow) {
  auto pagFile = LoadPAGFile("resources/filter/Glow.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(200000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/Glow"));
}

/**
 * 用例描述: DropShadow效果测试
 */

PAG_PIXEL_TEST(PAGFilterTest, DropShadow) {
  auto pagFile = LoadPAGFile("resources/filter/DropShadow.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(1000000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/DropShadow"));
}

/**
 * 用例描述: DisplacementMap
 */
PAG_PIXEL_TEST(PAGFilterTest, DisplacementMap) {
  auto pagFile = LoadPAGFile("resources/filter/DisplacementMap.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(600000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/DisplacementMap"));
}

/**
 * 用例描述: DisplacementMap特殊用例测试，包含：缩放，模糊
 */
PAG_PIXEL_TEST(PAGFilterTest, DisplacementMap_Scale) {
  auto pagFile = LoadPAGFile("resources/filter/displement_map_video_scale.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(3632520);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/DisplacementMap_Scale"));
}

/**
 * 用例描述: GaussBlur_Static
 */
PAG_PIXEL_TEST(PAGFilterTest, GaussBlur_Static) {
  auto pagFile = LoadPAGFile("resources/filter/GaussBlur_Static.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(0);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/GaussBlur_Static"));
}

/**
 * 用例描述: GaussianBlur_NoRepeat_Clip
 */
PAG_PIXEL_TEST(PAGFilterTest, GaussianBlur_NoRepeat_Clip) {
  auto pagFile = LoadPAGFile("resources/filter/GaussianBlur_NoRepeat_Clip.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(0);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/GaussianBlur_NoRepeat_Clip"));
}

/**
 * 用例描述: RadialBlur
 */
PAG_PIXEL_TEST(PAGFilterTest, RadialBlur) {
  auto pagFile = LoadPAGFile("resources/filter/RadialBlur.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(1000000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/RadialBlur"));
}

/**
 * 用例描述: Mosaic
 */
PAG_PIXEL_TEST(PAGFilterTest, Mosaic) {
  auto pagFile = LoadPAGFile("resources/filter/MosaicChange.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(0);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/Mosaic"));
}

/**
 * 用例描述: 多滤镜混合效果测试
 */
PAG_PIXEL_TEST(PAGFilterTest, MultiFilter) {
  auto pagFile = LoadPAGFile("resources/filter/cornerpin-bulge.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(1000000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/MultiFilter_CornerPin_Bulge"));

  pagFile = LoadPAGFile("resources/filter/motiontile_blur.pag");
  ASSERT_NE(pagFile, nullptr);
  pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);

  pagFile->setCurrentTime(400000);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/MultiFilter_Motiontile_Blur"));
}

/**
 * 用例描述: LevelsIndividualFilter
 */
PAG_PIXEL_TEST(PAGFilterTest, LevelsIndividualFilter) {
  auto pagFile = LoadPAGFile("resources/filter/LevelsIndividualFilter.pag");
  ASSERT_NE(pagFile, nullptr);
  pagFile->replaceImage(0, MakePAGImage("assets/rotation.jpg"));
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->setProgress(0.7);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/LevelsIndividualFilter"));
}

/**
 * 用例描述: GradientOverlayFilter
 */
PAG_PIXEL_TEST(PAGFilterTest, GradientOverlayFilter) {
  auto pagFile = LoadPAGFile("resources/filter/GradientOverlay.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->setProgress(0.7);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/GradientOverlayFilter"));
}

/**
 * 用例描述: GradientOverlayFilter_Star
 */
PAG_PIXEL_TEST(PAGFilterTest, GradientOverlayFilter_Star) {
  auto pagFile = LoadPAGFile("resources/filter/GradientOverlayStar.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->setProgress(0.0);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/GradientOverlayFilter_Star"));
}

/**
 * 用例描述: GradientOverlayFilter_Scale
 */
PAG_PIXEL_TEST(PAGFilterTest, GradientOverlayFilter_Scale) {
  auto pagFile = LoadPAGFile("resources/filter/GradientOverlayScale.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->setProgress(0.0);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/GradientOverlayFilter_Scale"));
}

/**
 * 用例描述: FeatherMask
 */
PAG_PIXEL_TEST(PAGFilterTest, FeatherMask) {
  auto pagFile = LoadPAGFile("resources/filter/FeatherMask.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->setProgress(0.7);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/FeatherMask"));
}

/**
 * 用例描述: Corner Pin 缩放
 */
PAG_PIXEL_TEST(PAGFilterTest, CornerPinScale) {
  auto pagFile = LoadPAGFile("resources/filter/corner_pin_scale.pag");
  ASSERT_NE(pagFile, nullptr);
  pagFile->replaceImage(0, MakePAGImage("resources/apitest/rotation.jpg"));
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/CornerPinScale"));
}

/**
 * 用例描述: HueSaturation
 */
PAG_PIXEL_TEST(PAGFilterTest, HueSaturation) {
  auto pagFile = LoadPAGFile("resources/filter/HueSaturation.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->setProgress(0.7);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/HueSaturation"));
}

/**
 * 用例描述: BrightnessContrast
 */
PAG_PIXEL_TEST(PAGFilterTest, BrightnessContrast) {
  auto pagFile = LoadPAGFile("resources/filter/BrightnessContrast.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->setProgress(0.7);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/BrightnessContrast"));
}

/**
 * 用例描述: Logo with mipmap
 */
PAG_PIXEL_TEST(PAGFilterTest, LogoMipmap) {
  auto pagFile = LoadPAGFile("resources/filter/LogoMipmap.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->setProgress(0.5);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/LogoMipmap"));
}

/**
 * 用例描述: OuterGlow
 */
PAG_PIXEL_TEST(PAGFilterTest, OuterGlow) {
  auto pagFile = LoadPAGFile("resources/filter/outerglow.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->setProgress(0.7);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/OuterGlow"));
}

/**
 * 用例描述: Stroke
 */
PAG_PIXEL_TEST(PAGFilterTest, Stroke) {
  auto pagFile = LoadPAGFile("resources/filter/stroke.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->setProgress(0.7);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/Stroke"));
}

/**
 * 用例描述: Default feather mask color
 */
PAG_PIXEL_TEST(PAGFilterTest, DefaultFeatherMask) {
  auto pagFile = LoadPAGFile("resources/filter/DefaultFeatherMask.pag");
  ASSERT_NE(pagFile, nullptr);
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_NE(pagSurface, nullptr);
  auto pagPlayer = std::make_shared<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->setProgress(0.7);
  pagPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGFilterTest/DefaultFeatherMask"));
}

}  // namespace pag
