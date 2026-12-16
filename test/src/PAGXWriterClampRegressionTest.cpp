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
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include "base/PAGTest.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/filters/NoiseFilter.h"
#include "tgfx/layers/layerstyles/NoiseStyle.h"
#include "tgfx/layers/vectors/Polystar.h"

namespace pag {

#ifdef PAG_TEST_ACCESS_PRIVATE

/**
 * Test case: the Layer alpha writer maps NaN to 0 and saturates both infinities.
 */
PAGX_TEST(PAGXWriterClampRegressionTest, ClampUnitHandlesNaNAndInfinity) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);

  auto* animation = doc->makeNode<pagx::Animation>("a");
  animation->duration = 60;
  animation->frameRate = 60.0f;
  doc->animations.push_back(animation);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  animation->objects.push_back(object);
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = "alpha";
  channel->keyframes.push_back(
      {0, std::numeric_limits<float>::quiet_NaN(), pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back(
      {10, std::numeric_limits<float>::infinity(), pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back({20,
                                -std::numeric_limits<float>::infinity(),
                                pagx::KeyframeInterpolationType::Linear,
                                {},
                                {}});
  object->channels.push_back(channel);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto timeline = scene->getAnimation("a");
  ASSERT_NE(timeline, nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_NE(tgfxLayer, nullptr);

  timeline->setCurrentTime(0);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 0.0f);

  timeline->setCurrentTime(200'000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 1.0f);

  timeline->setCurrentTime(500'000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 0.0f);
}

/**
 * Test case: the non-negative writer maps every non-finite value to zero instead of letting NaN
 * reach the rasterizer.
 */
PAGX_TEST(PAGXWriterClampRegressionTest, ClampNonNegativeMapsNonFiniteToZero) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 100;
  layer->height = 100;
  doc->layers.push_back(layer);
  auto* group = doc->makeNode<pagx::Group>();
  auto* star = doc->makeNode<pagx::Polystar>("star");
  star->position = {50.0f, 50.0f};
  star->pointCount = 5.0f;
  star->outerRadius = 40.0f;
  star->innerRadius = 10.0f;
  group->elements.push_back(star);
  layer->contents.push_back(group);

  auto* animation = doc->makeNode<pagx::Animation>("a");
  animation->duration = 60;
  animation->frameRate = 60.0f;
  doc->animations.push_back(animation);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "star";
  animation->objects.push_back(object);
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = "innerRadius";
  channel->keyframes.push_back(
      {0, std::numeric_limits<float>::quiet_NaN(), pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back(
      {10, std::numeric_limits<float>::infinity(), pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back({20,
                                std::numeric_limits<float>::infinity(),
                                pagx::KeyframeInterpolationType::Linear,
                                {},
                                {}});
  object->channels.push_back(channel);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto timeline = scene->getAnimation("a");
  ASSERT_NE(timeline, nullptr);
  auto tgfxStar = scene->mutableBinding()->get<tgfx::Polystar>(star);
  ASSERT_NE(tgfxStar, nullptr);

  timeline->setCurrentTime(0);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxStar->innerRadius(), 0.0f);

  timeline->setCurrentTime(200'000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxStar->innerRadius(), 0.0f);

  timeline->setCurrentTime(500'000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxStar->innerRadius(), 0.0f);
}

static pagx::AnimationObject* AddNoiseChannels(pagx::PAGXDocument* doc, pagx::Animation* animation,
                                               const std::string& target) {
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = target;
  animation->objects.push_back(object);

  auto* size = doc->makeNode<pagx::TypedChannel<float>>();
  size->name = "size";
  size->keyframes.push_back({0, -5.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  size->keyframes.push_back({30,
                             std::numeric_limits<float>::quiet_NaN(),
                             pagx::KeyframeInterpolationType::Linear,
                             {},
                             {}});
  object->channels.push_back(size);

  auto* density = doc->makeNode<pagx::TypedChannel<float>>();
  density->name = "density";
  density->keyframes.push_back(
      {0, std::numeric_limits<float>::quiet_NaN(), pagx::KeyframeInterpolationType::Hold, {}, {}});
  density->keyframes.push_back({30,
                                std::numeric_limits<float>::infinity(),
                                pagx::KeyframeInterpolationType::Linear,
                                {},
                                {}});
  object->channels.push_back(density);
  return object;
}

/**
 * Test case: NoiseStyle and NoiseFilter size writes clamp non-positive and non-finite values to a
 * small positive floor, and density writes stay inside [0, 1].
 */
PAGX_TEST(PAGXWriterClampRegressionTest, NoiseSizeAndDensityClampWrites) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 100;
  layer->height = 100;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {80, 80};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 1.0f, 1.0f, 1.0f};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);

  auto* style = doc->makeNode<pagx::NoiseStyle>("noiseStyle");
  style->mode = pagx::NoiseMode::Mono;
  style->size = 4.0f;
  style->density = 0.5f;
  style->color = {0.0f, 0.0f, 0.0f, 1.0f};
  layer->styles.push_back(style);
  auto* filter = doc->makeNode<pagx::NoiseFilter>("noiseFilter");
  filter->mode = pagx::NoiseMode::Mono;
  filter->size = 4.0f;
  filter->density = 0.5f;
  filter->color = {0.0f, 0.0f, 0.0f, 1.0f};
  layer->filters.push_back(filter);
  doc->layers.push_back(layer);

  auto* animation = doc->makeNode<pagx::Animation>("a");
  animation->duration = 60;
  animation->frameRate = 60.0f;
  doc->animations.push_back(animation);
  AddNoiseChannels(doc.get(), animation, "noiseStyle");
  AddNoiseChannels(doc.get(), animation, "noiseFilter");

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto timeline = scene->getAnimation("a");
  ASSERT_NE(timeline, nullptr);
  auto tgfxStyle = scene->mutableBinding()->get<tgfx::NoiseStyle>(style);
  auto tgfxFilter = scene->mutableBinding()->get<tgfx::NoiseFilter>(filter);
  ASSERT_NE(tgfxStyle, nullptr);
  ASSERT_NE(tgfxFilter, nullptr);

  timeline->setCurrentTime(0);
  timeline->apply(1.0f);
  EXPECT_TRUE(std::isfinite(tgfxStyle->size()));
  EXPECT_GT(tgfxStyle->size(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxStyle->size(), 1.0e-4f);
  EXPECT_FLOAT_EQ(tgfxStyle->density(), 0.0f);
  EXPECT_TRUE(std::isfinite(tgfxFilter->size()));
  EXPECT_GT(tgfxFilter->size(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxFilter->size(), 1.0e-4f);
  EXPECT_FLOAT_EQ(tgfxFilter->density(), 0.0f);

  timeline->setCurrentTime(500'000);
  timeline->apply(1.0f);
  EXPECT_TRUE(std::isfinite(tgfxStyle->size()));
  EXPECT_FLOAT_EQ(tgfxStyle->size(), 1.0e-4f);
  EXPECT_FLOAT_EQ(tgfxStyle->density(), 1.0f);
  EXPECT_TRUE(std::isfinite(tgfxFilter->size()));
  EXPECT_FLOAT_EQ(tgfxFilter->size(), 1.0e-4f);
  EXPECT_FLOAT_EQ(tgfxFilter->density(), 1.0f);
}

#endif  // PAG_TEST_ACCESS_PRIVATE

}  // namespace pag
