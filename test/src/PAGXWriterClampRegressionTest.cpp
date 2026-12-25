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
#include <cstdint>
#include <initializer_list>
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
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/utils/NodeLimits.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/filters/NoiseFilter.h"
#include "tgfx/layers/layerstyles/GlassStyle.h"
#include "tgfx/layers/layerstyles/NoiseStyle.h"
#include "tgfx/layers/vectors/Polystar.h"
#include "tgfx/layers/vectors/Repeater.h"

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

static pagx::Animation* AddSceneAnimation(pagx::PAGXDocument* doc) {
  auto* animation = doc->makeNode<pagx::Animation>("a");
  animation->duration = 60;
  animation->frameRate = 60.0f;
  doc->animations.push_back(animation);
  return animation;
}

static pagx::AnimationObject* AddAnimationTarget(pagx::PAGXDocument* doc,
                                                 pagx::Animation* animation,
                                                 const std::string& target) {
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = target;
  animation->objects.push_back(object);
  return object;
}

static void AddHoldFloatChannel(pagx::PAGXDocument* doc, pagx::AnimationObject* object,
                                const std::string& name, std::initializer_list<float> values) {
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = name;
  int frame = 0;
  for (float value : values) {
    channel->keyframes.push_back({frame, value, pagx::KeyframeInterpolationType::Hold, {}, {}});
    frame += 10;
  }
  object->channels.push_back(channel);
}

static void ApplyAtTime(pagx::PAGAnimation* timeline, int64_t microseconds) {
  timeline->setCurrentTime(microseconds);
  timeline->apply(1.0f);
}

static void ExpectStaticRepeaterCopies(float input, float expected) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 100;
  layer->height = 100;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {10, 10};
  auto* repeater = doc->makeNode<pagx::Repeater>("rep");
  repeater->copies = input;
  layer->contents.push_back(rect);
  layer->contents.push_back(repeater);
  doc->layers.push_back(layer);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto tgfxRepeater = scene->mutableBinding()->get<tgfx::Repeater>(repeater);
  ASSERT_NE(tgfxRepeater, nullptr);
  EXPECT_FLOAT_EQ(tgfxRepeater->copies(), expected);
}

static void ExpectStaticPolystarPointCount(float input, float expected) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 100;
  layer->height = 100;
  auto* group = doc->makeNode<pagx::Group>();
  auto* star = doc->makeNode<pagx::Polystar>("star");
  star->position = {50.0f, 50.0f};
  star->pointCount = input;
  star->outerRadius = 40.0f;
  star->innerRadius = 10.0f;
  group->elements.push_back(star);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto tgfxStar = scene->mutableBinding()->get<tgfx::Polystar>(star);
  ASSERT_NE(tgfxStar, nullptr);
  EXPECT_FLOAT_EQ(tgfxStar->pointCount(), expected);

  auto bounds = star->getContentBounds();
  EXPECT_TRUE(std::isfinite(bounds.x));
  EXPECT_TRUE(std::isfinite(bounds.y));
  EXPECT_TRUE(std::isfinite(bounds.width));
  EXPECT_TRUE(std::isfinite(bounds.height));
  EXPECT_GE(bounds.width, 0.0f);
  EXPECT_GE(bounds.height, 0.0f);
  if (expected == 0.0f) {
    EXPECT_TRUE(bounds == pagx::Rect::MakeXYWH(0, 0, 0, 0));
  } else {
    EXPECT_FALSE(bounds.isEmpty());
    EXPECT_LE(bounds.width, 2.0f * star->outerRadius + 0.001f);
    EXPECT_LE(bounds.height, 2.0f * star->outerRadius + 0.001f);
  }
}

/**
 * Test case: polystar roundness writes from overshooting or non-finite values stay within [0, 1]
 * for both the static build and animated channels.
 */
PAGX_TEST(PAGXWriterClampRegressionTest, PolystarRoundnessClampWrites) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 100;
  layer->height = 100;
  auto* group = doc->makeNode<pagx::Group>();
  auto* star = doc->makeNode<pagx::Polystar>("star");
  star->position = {50.0f, 50.0f};
  star->pointCount = 5.0f;
  star->outerRadius = 40.0f;
  star->innerRadius = 10.0f;
  star->outerRoundness = 2.0f;
  star->innerRoundness = -1.0f;
  auto* staticStar = doc->makeNode<pagx::Polystar>();
  staticStar->position = {50.0f, 50.0f};
  staticStar->pointCount = 5.0f;
  staticStar->outerRadius = 40.0f;
  staticStar->innerRadius = 10.0f;
  staticStar->outerRoundness = std::numeric_limits<float>::infinity();
  staticStar->innerRoundness = std::numeric_limits<float>::quiet_NaN();
  group->elements.push_back(star);
  group->elements.push_back(staticStar);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  auto* animation = AddSceneAnimation(doc.get());
  auto* object = AddAnimationTarget(doc.get(), animation, "star");
  AddHoldFloatChannel(
      doc.get(), object, "outerRoundness",
      {1.5f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()});
  AddHoldFloatChannel(
      doc.get(), object, "innerRoundness",
      {-0.5f, -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()});

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto tgfxStar = scene->mutableBinding()->get<tgfx::Polystar>(star);
  ASSERT_NE(tgfxStar, nullptr);
  auto tgfxStaticStar = scene->mutableBinding()->get<tgfx::Polystar>(staticStar);
  ASSERT_NE(tgfxStaticStar, nullptr);
  EXPECT_FLOAT_EQ(tgfxStar->outerRoundness(), 1.0f);
  EXPECT_FLOAT_EQ(tgfxStar->innerRoundness(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxStaticStar->outerRoundness(), 1.0f);
  EXPECT_FLOAT_EQ(tgfxStaticStar->innerRoundness(), 0.0f);

  auto timeline = scene->getAnimation("a");
  ASSERT_NE(timeline, nullptr);
  ApplyAtTime(timeline.get(), 0);
  EXPECT_FLOAT_EQ(tgfxStar->outerRoundness(), 1.0f);
  EXPECT_FLOAT_EQ(tgfxStar->innerRoundness(), 0.0f);
  ApplyAtTime(timeline.get(), 200'000);
  EXPECT_FLOAT_EQ(tgfxStar->outerRoundness(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxStar->innerRoundness(), 0.0f);
  ApplyAtTime(timeline.get(), 500'000);
  EXPECT_FLOAT_EQ(tgfxStar->outerRoundness(), 1.0f);
  EXPECT_FLOAT_EQ(tgfxStar->innerRoundness(), 0.0f);
}

/**
 * Test case: every GlassStyle channel clamps out-of-range, NaN, and infinite writes to its
 * documented range for both static creation and animation writers.
 */
PAGX_TEST(PAGXWriterClampRegressionTest, GlassStyleChannelsClampWrites) {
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

  auto* glass = doc->makeNode<pagx::GlassStyle>("glass");
  glass->refraction = 150.0f;
  glass->depth = 0.0f;
  glass->frost = -5.0f;
  glass->dispersion = 150.0f;
  glass->splay = -5.0f;
  glass->lightAngle = 200.0f;
  glass->lightIntensity = 150.0f;
  layer->styles.push_back(glass);
  doc->layers.push_back(layer);

  auto* animation = AddSceneAnimation(doc.get());
  auto* object = AddAnimationTarget(doc.get(), animation, "glass");
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  AddHoldFloatChannel(doc.get(), object, "refraction", {-5.0f, 150.0f, nan, inf, -inf});
  AddHoldFloatChannel(doc.get(), object, "depth", {0.0f, 150.0f, nan, inf, -inf});
  AddHoldFloatChannel(doc.get(), object, "frost", {-5.0f, 150.0f, nan, inf, -inf});
  AddHoldFloatChannel(doc.get(), object, "dispersion", {-5.0f, 150.0f, nan, inf, -inf});
  AddHoldFloatChannel(doc.get(), object, "splay", {-5.0f, 150.0f, nan, inf, -inf});
  AddHoldFloatChannel(doc.get(), object, "lightAngle", {-200.0f, 200.0f, nan, inf, -inf});
  AddHoldFloatChannel(doc.get(), object, "lightIntensity", {-5.0f, 150.0f, nan, inf, -inf});

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto tgfxGlass = scene->mutableBinding()->get<tgfx::GlassStyle>(glass);
  ASSERT_NE(tgfxGlass, nullptr);
  EXPECT_FLOAT_EQ(tgfxGlass->refraction(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->depth(), 1.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->frost(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->dispersion(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->splay(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->lightAngle(), 180.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->lightIntensity(), 100.0f);

  auto timeline = scene->getAnimation("a");
  ASSERT_NE(timeline, nullptr);
  ApplyAtTime(timeline.get(), 0);
  EXPECT_FLOAT_EQ(tgfxGlass->refraction(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->depth(), 1.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->frost(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->dispersion(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->splay(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->lightAngle(), -179.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->lightIntensity(), 0.0f);
  ApplyAtTime(timeline.get(), 200'000);
  EXPECT_FLOAT_EQ(tgfxGlass->refraction(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->depth(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->frost(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->dispersion(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->splay(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->lightAngle(), 180.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->lightIntensity(), 100.0f);
  ApplyAtTime(timeline.get(), 350'000);
  EXPECT_FLOAT_EQ(tgfxGlass->refraction(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->depth(), 1.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->frost(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->dispersion(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->splay(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->lightAngle(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->lightIntensity(), 0.0f);
  ApplyAtTime(timeline.get(), 550'000);
  EXPECT_FLOAT_EQ(tgfxGlass->refraction(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->depth(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->frost(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->dispersion(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->splay(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->lightAngle(), 180.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->lightIntensity(), 100.0f);
  ApplyAtTime(timeline.get(), 800'000);
  EXPECT_FLOAT_EQ(tgfxGlass->refraction(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->depth(), 1.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->frost(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->dispersion(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->splay(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->lightAngle(), -179.0f);
  EXPECT_FLOAT_EQ(tgfxGlass->lightIntensity(), 0.0f);
}

/**
 * Test case: repeater copies clamp oversized and infinite counts to the shared upper bound, map
 * NaN and zero to a clear, and keep negative values as no-ops.
 */
PAGX_TEST(PAGXWriterClampRegressionTest, RepeaterCopiesClampWrites) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 100;
  layer->height = 100;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {10, 10};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 1.0f, 1.0f, 1.0f};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = solid;
  auto* repeater = doc->makeNode<pagx::Repeater>("rep");
  repeater->copies = 1.0e30f;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->contents.push_back(repeater);
  doc->layers.push_back(layer);

  auto* animation = AddSceneAnimation(doc.get());
  auto* object = AddAnimationTarget(doc.get(), animation, "rep");
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  AddHoldFloatChannel(doc.get(), object, "copies", {1.0e30f, inf, nan, -1.0f, -inf, 0.0f});

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto tgfxRepeater = scene->mutableBinding()->get<tgfx::Repeater>(repeater);
  ASSERT_NE(tgfxRepeater, nullptr);
  EXPECT_FLOAT_EQ(tgfxRepeater->copies(), pagx::detail::MAX_REPEATER_COPIES);

  auto timeline = scene->getAnimation("a");
  ASSERT_NE(timeline, nullptr);
  ApplyAtTime(timeline.get(), 0);
  EXPECT_FLOAT_EQ(tgfxRepeater->copies(), pagx::detail::MAX_REPEATER_COPIES);
  ApplyAtTime(timeline.get(), 200'000);
  EXPECT_FLOAT_EQ(tgfxRepeater->copies(), pagx::detail::MAX_REPEATER_COPIES);
  ApplyAtTime(timeline.get(), 350'000);
  EXPECT_FLOAT_EQ(tgfxRepeater->copies(), 0.0f);
  ApplyAtTime(timeline.get(), 550'000);
  EXPECT_FLOAT_EQ(tgfxRepeater->copies(), -1.0f);
  ApplyAtTime(timeline.get(), 750'000);
  EXPECT_FLOAT_EQ(tgfxRepeater->copies(), -1.0f);
  ApplyAtTime(timeline.get(), 900'000);
  EXPECT_FLOAT_EQ(tgfxRepeater->copies(), 0.0f);

  ExpectStaticRepeaterCopies(1.0e30f, pagx::detail::MAX_REPEATER_COPIES);
  ExpectStaticRepeaterCopies(inf, pagx::detail::MAX_REPEATER_COPIES);
  ExpectStaticRepeaterCopies(nan, 0.0f);
  ExpectStaticRepeaterCopies(-1.0f, -1.0f);
  ExpectStaticRepeaterCopies(-inf, -1.0f);
  ExpectStaticRepeaterCopies(0.0f, 0.0f);
}

/**
 * Test case: polystar pointCount clamps oversized and infinite counts to the shared upper bound
 * and maps non-positive or NaN counts to zero so tgfx never converts them to an unbounded int.
 */
PAGX_TEST(PAGXWriterClampRegressionTest, PolystarPointCountClampWrites) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 100;
  layer->height = 100;
  auto* group = doc->makeNode<pagx::Group>();
  auto* star = doc->makeNode<pagx::Polystar>("star");
  star->position = {50.0f, 50.0f};
  star->pointCount = 5.0f;
  star->outerRadius = 40.0f;
  star->innerRadius = 10.0f;
  group->elements.push_back(star);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  auto* animation = AddSceneAnimation(doc.get());
  auto* object = AddAnimationTarget(doc.get(), animation, "star");
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  AddHoldFloatChannel(doc.get(), object, "pointCount", {1.0e9f, inf, nan, -5.0f, 0.0f});

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto tgfxStar = scene->mutableBinding()->get<tgfx::Polystar>(star);
  ASSERT_NE(tgfxStar, nullptr);
  EXPECT_FLOAT_EQ(tgfxStar->pointCount(), 5.0f);

  auto timeline = scene->getAnimation("a");
  ASSERT_NE(timeline, nullptr);
  ApplyAtTime(timeline.get(), 0);
  EXPECT_FLOAT_EQ(tgfxStar->pointCount(), pagx::detail::MAX_POLYSTAR_POINT_COUNT);
  ApplyAtTime(timeline.get(), 200'000);
  EXPECT_FLOAT_EQ(tgfxStar->pointCount(), pagx::detail::MAX_POLYSTAR_POINT_COUNT);
  ApplyAtTime(timeline.get(), 350'000);
  EXPECT_FLOAT_EQ(tgfxStar->pointCount(), 0.0f);
  ApplyAtTime(timeline.get(), 550'000);
  EXPECT_FLOAT_EQ(tgfxStar->pointCount(), 0.0f);
  ApplyAtTime(timeline.get(), 800'000);
  EXPECT_FLOAT_EQ(tgfxStar->pointCount(), 0.0f);

  ExpectStaticPolystarPointCount(20000.0f, pagx::detail::MAX_POLYSTAR_POINT_COUNT);
  ExpectStaticPolystarPointCount(1.0e9f, pagx::detail::MAX_POLYSTAR_POINT_COUNT);
  ExpectStaticPolystarPointCount(inf, pagx::detail::MAX_POLYSTAR_POINT_COUNT);
  ExpectStaticPolystarPointCount(nan, 0.0f);
  ExpectStaticPolystarPointCount(-5.0f, 0.0f);
  ExpectStaticPolystarPointCount(-inf, 0.0f);
  ExpectStaticPolystarPointCount(0.0f, 0.0f);
}

/**
 * Test case: polystar content bounds treat non-positive and non-finite point counts as empty,
 * clamp infinite and oversized counts to MAX_POLYSTAR_POINT_COUNT, and keep normal vertex bounds
 * unchanged.
 */
PAGX_TEST(PAGXWriterClampRegressionTest, PolystarContentBoundsGuard) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto* normal = doc->makeNode<pagx::Polystar>();
  normal->pointCount = 5.0f;
  normal->outerRadius = 40.0f;
  normal->innerRadius = 10.0f;
  auto normalBounds = normal->getContentBounds();
  EXPECT_NEAR(normalBounds.x, -38.04226f, 1.0e-3f);
  EXPECT_NEAR(normalBounds.y, -40.0f, 1.0e-3f);
  EXPECT_NEAR(normalBounds.width, 76.08452f, 1.0e-3f);
  EXPECT_NEAR(normalBounds.height, 72.36068f, 1.0e-3f);

  auto* maxPointStar = doc->makeNode<pagx::Polystar>();
  maxPointStar->pointCount = pagx::detail::MAX_POLYSTAR_POINT_COUNT;
  maxPointStar->outerRadius = 40.0f;
  maxPointStar->innerRadius = 10.0f;
  auto maxBounds = maxPointStar->getContentBounds();

  auto* huge = doc->makeNode<pagx::Polystar>();
  huge->pointCount = 1.0e9f;
  huge->outerRadius = 40.0f;
  huge->innerRadius = 10.0f;
  auto hugeBounds = huge->getContentBounds();
  EXPECT_TRUE(hugeBounds == maxBounds);

  auto* infinite = doc->makeNode<pagx::Polystar>();
  infinite->pointCount = std::numeric_limits<float>::infinity();
  infinite->outerRadius = 40.0f;
  infinite->innerRadius = 10.0f;
  auto infiniteBounds = infinite->getContentBounds();
  EXPECT_TRUE(infiniteBounds == maxBounds);
  EXPECT_TRUE(std::isfinite(infiniteBounds.width));
  EXPECT_TRUE(std::isfinite(infiniteBounds.height));

  const float emptyCounts[] = {std::numeric_limits<float>::quiet_NaN(), 0.0f, -5.0f,
                               -std::numeric_limits<float>::infinity()};
  for (float pointCount : emptyCounts) {
    auto* empty = doc->makeNode<pagx::Polystar>();
    empty->pointCount = pointCount;
    empty->outerRadius = 40.0f;
    empty->innerRadius = 10.0f;
    auto bounds = empty->getContentBounds();
    EXPECT_TRUE(bounds == pagx::Rect::MakeXYWH(0, 0, 0, 0));
  }

  auto* tiny = doc->makeNode<pagx::Polystar>();
  tiny->outerRadius = 40.0f;
  tiny->innerRadius = 10.0f;
  tiny->pointCount = std::numeric_limits<float>::denorm_min();
  auto denormalBounds = tiny->getContentBounds();
  EXPECT_TRUE(std::isfinite(denormalBounds.x));
  EXPECT_TRUE(std::isfinite(denormalBounds.y));
  EXPECT_TRUE(std::isfinite(denormalBounds.width));
  EXPECT_TRUE(std::isfinite(denormalBounds.height));

  tiny->pointCount = 0.5f;
  auto fractionalBounds = tiny->getContentBounds();
  EXPECT_TRUE(std::isfinite(fractionalBounds.x));
  EXPECT_TRUE(std::isfinite(fractionalBounds.y));
  EXPECT_TRUE(std::isfinite(fractionalBounds.width));
  EXPECT_TRUE(std::isfinite(fractionalBounds.height));

  auto* polygon = doc->makeNode<pagx::Polystar>();
  polygon->type = pagx::PolystarType::Polygon;
  polygon->pointCount = 1.0e9f;
  polygon->outerRadius = 40.0f;
  auto polygonBounds = polygon->getContentBounds();
  EXPECT_TRUE(std::isfinite(polygonBounds.x));
  EXPECT_TRUE(std::isfinite(polygonBounds.y));
  EXPECT_TRUE(std::isfinite(polygonBounds.width));
  EXPECT_TRUE(std::isfinite(polygonBounds.height));
  EXPECT_FALSE(polygonBounds.isEmpty());
}

#endif  // PAG_TEST_ACCESS_PRIVATE

}  // namespace pag
