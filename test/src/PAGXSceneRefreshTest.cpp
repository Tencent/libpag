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

#include <memory>
#include <string>
#include "pagx/PAGAnimation.h"
#include "pagx/PAGComposition.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/layers/Layer.h"
#include "utils/TestUtils.h"

namespace pag {

#ifdef PAG_TEST_ACCESS_PRIVATE

namespace {

struct RefreshAlphaCompositionFixture {
  pagx::Composition* comp = nullptr;
  std::string animationId;
  pagx::Animation* animation = nullptr;
  pagx::Layer* childLayer = nullptr;
  pagx::SolidColor* solid = nullptr;
  pagx::TypedChannel<float>* alphaChannel = nullptr;
};

// Builds a Composition with a child Layer driven by an alpha animation from 0 to 1.
RefreshAlphaCompositionFixture MakeRefreshAlphaComposition(pagx::PAGXDocument* doc,
                                                           const std::string& compId,
                                                           const std::string& animId,
                                                           const std::string& childLayerId) {
  RefreshAlphaCompositionFixture fx = {};
  fx.comp = doc->makeNode<pagx::Composition>(compId);
  fx.comp->width = 50;
  fx.comp->height = 50;

  fx.childLayer = doc->makeNode<pagx::Layer>(childLayerId);
  fx.childLayer->width = 50;
  fx.childLayer->height = 50;
  fx.comp->layers.push_back(fx.childLayer);

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 50;
  rect->size.height = 50;
  fx.childLayer->contents.push_back(rect);

  fx.solid = doc->makeNode<pagx::SolidColor>();
  fx.solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = fx.solid;
  fx.childLayer->contents.push_back(fill);

  auto* anim = doc->makeNode<pagx::Animation>(animId);
  anim->duration = 60;
  anim->frameRate = 60;
  fx.comp->animations.push_back(anim);
  fx.animationId = animId;
  fx.animation = anim;

  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = childLayerId;
  anim->objects.push_back(obj);

  auto* alphaProp = doc->makeNode<pagx::TypedChannel<float>>();
  alphaProp->name = "alpha";
  alphaProp->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alphaProp->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  obj->channels.push_back(alphaProp);
  fx.alphaChannel = alphaProp;

  return fx;
}

}  // namespace

/**
 * Test case: editing a Channel keeps the existing timeline instance and its playback time. The
 * edited keyframes are re-evaluated at the preserved time on the next apply instead of restarting
 * from frame zero.
 */
PAGX_TEST(PAGXSceneRefreshTest, NotifyChangeKeepsTimelineOnChannelEdit) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);
  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  anim->objects.push_back(object);
  auto* alphaChannel = doc->makeNode<pagx::TypedChannel<float>>();
  alphaChannel->name = "alpha";
  alphaChannel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alphaChannel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(alphaChannel);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_TRUE(tgfxLayer != nullptr);

  // Advance to frame 30: the linear ramp writes alpha = 0.5.
  timeline->advance(500'000);
  timeline->apply(1.0f);
  EXPECT_NEAR(tgfxLayer->alpha(), 0.5f, 1.0e-3f);
  auto timeBeforeEdit = timeline->currentTime();

  // Move both ends so the value at frame 30 differs from the old value and from the start value.
  alphaChannel->keyframes[0].value = 0.2f;
  alphaChannel->keyframes[1].value = 0.6f;
  doc->notifyChange({alphaChannel}, true);

  EXPECT_EQ(scene->getDefaultTimeline().get(), timeline.get());
  EXPECT_EQ(timeline->currentTime(), timeBeforeEdit);

  // At the preserved frame 30 the edited curve evaluates to 0.2 + (0.6 - 0.2) * 0.5 = 0.4.
  timeline->apply(1.0f);
  EXPECT_NEAR(tgfxLayer->alpha(), 0.4f, 1.0e-3f);
}

/**
 * Test case: removing a Channel keeps the timeline alive with its playback time, and a replacement
 * Channel re-resolves on the next apply so the old channel is no longer driven.
 */
PAGX_TEST(PAGXSceneRefreshTest, NotifyChangeRemovedChannelKeepsTimeline) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);
  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  anim->objects.push_back(object);
  auto* alphaChannel = doc->makeNode<pagx::TypedChannel<float>>();
  alphaChannel->name = "alpha";
  alphaChannel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alphaChannel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(alphaChannel);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_TRUE(tgfxLayer != nullptr);

  timeline->advance(500'000);
  timeline->apply(1.0f);
  EXPECT_NEAR(tgfxLayer->alpha(), 0.5f, 1.0e-3f);
  auto timeBeforeEdit = timeline->currentTime();

  object->channels.clear();
  doc->notifyChange({alphaChannel}, true);
  EXPECT_EQ(scene->getDefaultTimeline().get(), timeline.get());
  EXPECT_EQ(timeline->currentTime(), timeBeforeEdit);
  timeline->apply(1.0f);

  auto* replacement = doc->makeNode<pagx::TypedChannel<float>>();
  replacement->name = "alpha";
  replacement->keyframes.push_back({0, 0.2f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  replacement->keyframes.push_back({60, 0.6f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(replacement);
  doc->notifyChange({replacement}, true);

  EXPECT_EQ(scene->getDefaultTimeline().get(), timeline.get());
  EXPECT_EQ(timeline->currentTime(), timeBeforeEdit);
  timeline->apply(1.0f);
  EXPECT_NEAR(tgfxLayer->alpha(), 0.4f, 1.0e-3f);
}

/**
 * Test case: a Channel edit inside a nested composition keeps that composition's timeline alive, so
 * reapplying at the preserved time uses the edited keyframes instead of restarting at frame zero.
 */
PAGX_TEST(PAGXSceneRefreshTest, NotifyChangeKeepsNestedTimelineOnChannelEdit) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fx = MakeRefreshAlphaComposition(doc.get(), "comp", "anim", "child");

  auto slot = doc->makeNode<pagx::Layer>("slot");
  slot->composition = fx.comp;
  slot->width = 50;
  slot->height = 50;
  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = fx.animationId;
  driver->playing = true;
  slot->timelines.push_back(std::move(driver));
  doc->layers.push_back(slot);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto& slotTree =
      *static_cast<pagx::PAGComposition*>(scene->rootComposition()->children[0].get())->binding;
  auto tgfxChild = slotTree.get<tgfx::Layer>(fx.childLayer);
  ASSERT_TRUE(tgfxChild != nullptr);

  scene->advanceAndApply(500'000);
  EXPECT_NEAR(tgfxChild->alpha(), 0.5f, 1.0e-3f);

  fx.alphaChannel->keyframes[0].value = 0.2f;
  fx.alphaChannel->keyframes[1].value = 0.6f;
  doc->notifyChange({fx.alphaChannel}, true);

  // No time advance: the edited curve is evaluated at the preserved frame 30.
  scene->advanceAndApply(0);
  EXPECT_NEAR(tgfxChild->alpha(), 0.4f, 1.0e-3f);
}

/**
 * Test case: a notification whose collapsed dirty set is empty still runs output-view validation
 * for a whole-canvas document but skips the runtime-tree refresh and timeline invalidation.
 */
PAGX_TEST(PAGXSceneRefreshTest, EmptyCollapsedNotificationKeepsTimelineAndValidatesOutputView) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 100;
  layer->height = 100;
  doc->layers.push_back(layer);
  // A declared target view rejects documents with animations, so the scene stays whole-canvas.
  auto* animation = doc->makeNode<pagx::Animation>("anim");
  animation->duration = 60;
  animation->frameRate = 60.0f;
  doc->animations.push_back(animation);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  animation->objects.push_back(object);
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = "alpha";
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(channel);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto timeline = scene->getAnimation("anim");
  ASSERT_NE(timeline, nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_NE(tgfxLayer, nullptr);
  timeline->advance(500'000);
  timeline->apply(1.0f);
  EXPECT_NEAR(tgfxLayer->alpha(), 0.5f, 1.0e-3f);
  EXPECT_FALSE(timeline->targetsDirty);
  auto runs = scene->outputViewValidationRuns;
  auto reuses = scene->outputViewValidationReuses;

  // An orphan content node is dropped during Layer collapse, leaving an empty dirty set while the
  // pre-collapse reported set stays non-empty.
  auto* orphan = doc->makeNode<pagx::SolidColor>();
  ASSERT_NE(orphan, nullptr);
  doc->notifyChange({orphan}, false);

  EXPECT_EQ(scene->getOutputViewInfo().status, pagx::OutputViewStatus::None);
  EXPECT_EQ(scene->outputViewValidationRuns, runs + 1);
  EXPECT_EQ(scene->outputViewValidationReuses, reuses);
  EXPECT_FALSE(timeline->targetsDirty);
  EXPECT_EQ(scene->getAnimation("anim").get(), timeline.get());
  EXPECT_EQ(timeline->currentTime(), 500'000);
  EXPECT_NEAR(tgfxLayer->alpha(), 0.5f, 1.0e-3f);
  EXPECT_TRUE(scene->hasContentChanged());
}

#endif  // PAG_TEST_ACCESS_PRIVATE

}  // namespace pag
