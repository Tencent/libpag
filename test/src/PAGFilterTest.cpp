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
                                                            bool withMosaic) {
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
  layer->height = 512;
  layer->solidColor = {15, 150, 220};
  layer->motionBlur = motionBlur;
  layer->transform = Transform2D::MakeDefault().release();
  layer->transform->anchorPoint->value = Point::Make(320, 256);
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
  tile->tileCenter = new Property<Point>(Point::Make(320, 256));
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
PAG_TEST(PAGFilterTest, OversizedMotionTile) {
  auto checkLayerVisible = [](int outputHeight, bool motionBlur, bool withMosaic) {
    auto pagFile = MakeOversizedMotionTileFile(outputHeight, motionBlur, withMosaic);
    ASSERT_NE(pagFile, nullptr);
    auto pagSurface = PAGSurface::MakeOffscreen(720, 1280);
    ASSERT_NE(pagSurface, nullptr);
    auto pagPlayer = std::make_shared<PAGPlayer>();
    pagPlayer->setSurface(pagSurface);
    pagPlayer->setComposition(pagFile);
    pagPlayer->setProgress((24 + 0.1) / 48.0);
    pagPlayer->flush();
    std::vector<uint8_t> pixels(720 * 1280 * 4, 0);
    ASSERT_TRUE(pagSurface->readPixels(ColorType::RGBA_8888, AlphaType::Unpremultiplied,
                                       pixels.data(), 720 * 4));
    auto center = &pixels[(640 * 720 + 360) * 4];
    EXPECT_EQ(center[3], 255);
    EXPECT_EQ(center[0], 15);
    EXPECT_EQ(center[1], 150);
    EXPECT_EQ(center[2], 220);
  };

  checkLayerVisible(3201, true, false);
  checkLayerVisible(3201, false, true);
  checkLayerVisible(3201, false, false);
}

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
