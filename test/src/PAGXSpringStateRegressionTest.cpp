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
//  Unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <string>
#include "base/PAGTest.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGViewModel.h"
#include "pagx/PAGViewModelValueColor.h"
#include "pagx/PAGViewModelValueNumber.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/DataBind.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/State.h"
#include "pagx/nodes/StateMachine.h"
#include "pagx/nodes/StateMachineInput.h"
#include "pagx/nodes/StateRegion.h"
#include "pagx/nodes/StateTransition.h"
#include "pagx/nodes/TransitionCondition.h"
#include "pagx/nodes/ViewModel.h"
#include "pagx/nodes/ViewModelProperty.h"
#include "pagx/utils/ColorSpaceUtils.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/vectors/Polystar.h"
#include "tgfx/layers/vectors/SolidColor.h"

namespace pag {

#ifdef PAG_TEST_ACCESS_PRIVATE
struct CountingObserver {
  int* count = nullptr;

  void operator()() const {
    if (count != nullptr) {
      ++(*count);
    }
  }
};
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
static pagx::AnimationObject* AddAnimationObject(pagx::PAGXDocument* doc,
                                                 pagx::Animation* animation,
                                                 const std::string& target) {
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = target;
  animation->objects.push_back(object);
  return object;
}

static pagx::TypedChannel<float>* AddFloatChannel(pagx::PAGXDocument* doc,
                                                  pagx::AnimationObject* object,
                                                  const std::string& name) {
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = name;
  object->channels.push_back(channel);
  return channel;
}
#endif

static pagx::StateMachine* AddNumberStateMachine(pagx::PAGXDocument* doc, const std::string& id,
                                                 const std::string& inputName,
                                                 pagx::TransitionConditionOp op, float threshold) {
  auto* sm = doc->makeNode<pagx::StateMachine>(id);
  doc->animations.push_back(sm);
  auto* input = doc->makeNode<pagx::StateMachineInput>();
  input->name = inputName;
  input->type = pagx::StateMachineInputType::Number;
  sm->inputs.push_back(input);
  auto* region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "low";
  auto* low = doc->makeNode<pagx::AnimationState>();
  low->name = "low";
  region->states.push_back(low);
  auto* high = doc->makeNode<pagx::AnimationState>();
  high->name = "high";
  region->states.push_back(high);
  auto* transition = doc->makeNode<pagx::StateTransition>();
  transition->from = "low";
  transition->to = "high";
  transition->duration = 0;
  auto* condition = doc->makeNode<pagx::TransitionCondition>();
  condition->inputName = inputName;
  condition->op = op;
  condition->valueNumber = threshold;
  transition->conditions.push_back(condition);
  region->transitions.push_back(transition);
  sm->regions.push_back(region);
  return sm;
}

static pagx::ViewModelProperty* AddNumberProperty(pagx::PAGXDocument* doc, pagx::ViewModel* vm,
                                                  const std::string& name, float defaultValue) {
  auto* prop = doc->makeNode<pagx::ViewModelProperty>();
  prop->name = name;
  prop->propertyType = pagx::ViewModelPropertyType::Number;
  prop->defaultNumber = defaultValue;
  vm->properties.push_back(prop);
  return prop;
}

static void AddDataBind(pagx::PAGXDocument* doc, const std::string& source,
                        const std::string& target, const std::string& channel,
                        pagx::DataBindDirection direction) {
  auto* bind = doc->makeNode<pagx::DataBind>();
  bind->source = source;
  bind->target = target;
  bind->channel = channel;
  bind->direction = direction;
  doc->dataBinds.push_back(bind);
}

/**
 * Test case: StateMachine number inputs named like renderer channels keep the raw ViewModel
 * number so transition conditions see the business value.
 */
PAGX_TEST(PAGXSpringStateRegressionTest, StateMachineNumberInputKeepsRawValueForRendererNames) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* vm = doc->makeNode<pagx::ViewModel>("testVM");
  AddNumberProperty(doc.get(), vm, "alpha", 0.0f);
  AddNumberProperty(doc.get(), vm, "width", 0.0f);
  doc->viewModel = vm;

  AddNumberStateMachine(doc.get(), "smAlpha", "alpha", pagx::TransitionConditionOp::GreaterThan,
                        50.0f);
  AddNumberStateMachine(doc.get(), "smWidth", "width", pagx::TransitionConditionOp::LessThan,
                        -5.0f);
  AddDataBind(doc.get(), "$vm.alpha", "@smAlpha", "alpha", pagx::DataBindDirection::ToTarget);
  AddDataBind(doc.get(), "$vm.width", "@smWidth", "width", pagx::DataBindDirection::ToTarget);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto alphaMachine = scene->getStateMachineTimeline("smAlpha");
  auto widthMachine = scene->getStateMachineTimeline("smWidth");
  ASSERT_NE(alphaMachine, nullptr);
  ASSERT_NE(widthMachine, nullptr);
  auto vmAlpha = scene->viewModel()->propertyNumber("alpha");
  auto vmWidth = scene->viewModel()->propertyNumber("width");
  ASSERT_NE(vmAlpha, nullptr);
  ASSERT_NE(vmWidth, nullptr);

  vmAlpha->value(60.0f);
  alphaMachine->advance(0);
  EXPECT_EQ(alphaMachine->getCurrentState("main"), "high");

  vmWidth->value(-10.0f);
  widthMachine->advance(0);
  EXPECT_EQ(widthMachine->getCurrentState("main"), "high");
}

/**
 * Test case: an overshooting Bezier sample on alpha is mixed with the current runtime value before
 * the [0, 1] clamp, so a partial mix keeps the expected blend.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringStateRegressionTest, BezierPartialMixAlphaKeepsOvershoot) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);
  auto* animation = doc->makeNode<pagx::Animation>("a");
  animation->duration = 60;
  animation->frameRate = 60.0f;
  doc->animations.push_back(animation);
  auto* object = AddAnimationObject(doc.get(), animation, "L");
  auto* channel = AddFloatChannel(doc.get(), object, "alpha");
  pagx::Keyframe<float> first = {};
  first.time = 0;
  first.value = 0.0f;
  first.interpolation = pagx::KeyframeInterpolationType::Bezier;
  first.bezierOut = {0.5f, 1.5f};
  channel->keyframes.push_back(first);
  pagx::Keyframe<float> second = {};
  second.time = 60;
  second.value = 1.0f;
  second.interpolation = pagx::KeyframeInterpolationType::Linear;
  second.bezierIn = {0.5f, 1.5f};
  channel->keyframes.push_back(second);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto timeline = scene->getAnimation("a");
  ASSERT_NE(timeline, nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_NE(tgfxLayer, nullptr);
  auto evaluated = std::get<float>(channel->evaluateAt(int64_t{500000}, 60.0f));
  EXPECT_NEAR(evaluated, 1.25f, 1.0e-5f);

  tgfxLayer->setAlpha(0.2f);
  timeline->setCurrentTime(500000);
  timeline->apply(0.5f);
  EXPECT_NEAR(tgfxLayer->alpha(), 0.725f, 1.0e-5f);
}
#endif

/**
 * Test case: full-weight Spring alpha overshoot is clamped to [0, 1] at the Layer alpha writer.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringStateRegressionTest, SpringAlphaOvershootClampsToUnitRange) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);
  auto* animation = doc->makeNode<pagx::Animation>("a");
  animation->duration = 60;
  animation->frameRate = 60.0f;
  doc->animations.push_back(animation);
  auto* object = AddAnimationObject(doc.get(), animation, "L");
  auto* channel = AddFloatChannel(doc.get(), object, "alpha");
  pagx::Keyframe<float> first = {};
  first.time = 0;
  first.value = 0.0f;
  first.interpolation = pagx::KeyframeInterpolationType::Spring;
  first.spring.bounce = 0.5f;
  channel->keyframes.push_back(first);
  pagx::Keyframe<float> second = {};
  second.time = 60;
  second.value = 1.0f;
  second.interpolation = pagx::KeyframeInterpolationType::Linear;
  channel->keyframes.push_back(second);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto timeline = scene->getAnimation("a");
  ASSERT_NE(timeline, nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_NE(tgfxLayer, nullptr);
  auto evaluated = std::get<float>(channel->evaluateAt(int64_t{273000}, 60.0f));
  ASSERT_GT(evaluated, 1.0f);

  timeline->setCurrentTime(273000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 1.0f);
}
#endif

/**
 * Test case: Spring overshoot on Polystar innerRadius is clamped to non-negative at the writer.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringStateRegressionTest, SpringInnerRadiusOvershootClampsToNonNegative) {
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
  auto* object = AddAnimationObject(doc.get(), animation, "star");
  auto* channel = AddFloatChannel(doc.get(), object, "innerRadius");
  pagx::Keyframe<float> first = {};
  first.time = 0;
  first.value = 10.0f;
  first.interpolation = pagx::KeyframeInterpolationType::Spring;
  first.spring.bounce = 0.5f;
  channel->keyframes.push_back(first);
  pagx::Keyframe<float> second = {};
  second.time = 60;
  second.value = 0.0f;
  second.interpolation = pagx::KeyframeInterpolationType::Linear;
  channel->keyframes.push_back(second);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto timeline = scene->getAnimation("a");
  ASSERT_NE(timeline, nullptr);
  auto tgfxStar = scene->mutableBinding()->get<tgfx::Polystar>(star);
  ASSERT_NE(tgfxStar, nullptr);
  auto evaluated = std::get<float>(channel->evaluateAt(int64_t{273000}, 60.0f));
  ASSERT_LT(evaluated, 0.0f);

  timeline->setCurrentTime(273000);
  timeline->apply(1.0f);
  EXPECT_GE(tgfxStar->innerRadius(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxStar->innerRadius(), 0.0f);
}
#endif

/**
 * Test case: a Display P3 color with an out-of-range component converts through ToTGFX without
 * pre-clamping in source space, and a TwoWay binding does not write back when the target is
 * unchanged.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringStateRegressionTest, DisplayP3ColorSkipsPreClampInTwoWayBinding) {
  const pagx::Color p3 = {1.2f, 0.5f, 0.3f, 1.0f, pagx::ColorSpace::DisplayP3};
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* schema = doc->makeNode<pagx::ViewModel>("T");
  auto* prop = doc->makeNode<pagx::ViewModelProperty>();
  prop->name = "bg";
  prop->propertyType = pagx::ViewModelPropertyType::Color;
  prop->defaultColor = p3;
  schema->properties.push_back(prop);
  doc->viewModel = schema;

  auto* layer = doc->makeNode<pagx::Layer>("r");
  layer->width = 100;
  layer->height = 100;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100.0f, 100.0f};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>("fillColor");
  fill->color = color;
  auto* group = doc->makeNode<pagx::Group>();
  group->elements.push_back(rect);
  group->elements.push_back(fill);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);
  AddDataBind(doc.get(), "$vm.bg", "@fillColor", "color", pagx::DataBindDirection::TwoWay);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto solid = scene->mutableBinding()->get<tgfx::SolidColor>(color);
  ASSERT_NE(solid, nullptr);
  auto vmColor = scene->viewModel()->propertyColor("bg");
  ASSERT_NE(vmColor, nullptr);
  int notifications = 0;
  CountingObserver observer = {&notifications};
  auto observerHandle = vmColor->addObserver(observer);
  auto expected = pagx::ConvertColorSpace(p3, pagx::ColorSpace::SRGB);
  auto surface = pagx::PAGSurface::MakeOffscreen(100, 100);
  ASSERT_NE(surface, nullptr);

  ASSERT_TRUE(scene->draw(surface));
  EXPECT_EQ(notifications, 0);
  EXPECT_EQ(vmColor->value().colorSpace, pagx::ColorSpace::DisplayP3);
  EXPECT_FLOAT_EQ(vmColor->value().red, 1.2f);
  auto actual = solid->color();
  EXPECT_NEAR(actual.red, expected.red, 1.0e-5f);
  EXPECT_NEAR(actual.green, expected.green, 1.0e-5f);
  EXPECT_NEAR(actual.blue, expected.blue, 1.0e-5f);
  EXPECT_NEAR(actual.alpha, expected.alpha, 1.0e-5f);

  ASSERT_TRUE(scene->draw(surface));
  EXPECT_EQ(notifications, 0);
  EXPECT_EQ(vmColor->value().colorSpace, pagx::ColorSpace::DisplayP3);
  EXPECT_FLOAT_EQ(vmColor->value().red, 1.2f);
  EXPECT_NEAR(solid->color().red, expected.red, 1.0e-5f);
}
#endif

/**
 * Test case: a cached top-level animation handle re-resolves replacement animation objects after an
 * Animation structure notification clears the scene's timeline cache.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringStateRegressionTest, TopLevelAnimationHandleReResolvesAfterStructureEdit) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* firstLayer = doc->makeNode<pagx::Layer>("first");
  firstLayer->width = 50;
  firstLayer->height = 50;
  doc->layers.push_back(firstLayer);
  auto* secondLayer = doc->makeNode<pagx::Layer>("second");
  secondLayer->width = 50;
  secondLayer->height = 50;
  doc->layers.push_back(secondLayer);
  auto* animation = doc->makeNode<pagx::Animation>("anim");
  animation->duration = 60;
  animation->frameRate = 60.0f;
  doc->animations.push_back(animation);
  auto* oldObject = AddAnimationObject(doc.get(), animation, "first");
  auto* oldChannel = AddFloatChannel(doc.get(), oldObject, "alpha");
  oldChannel->keyframes.push_back({0, 0.25f, pagx::KeyframeInterpolationType::Hold, {}, {}});

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto cached = scene->getAnimation("anim");
  ASSERT_NE(cached, nullptr);
  auto firstView = scene->mutableBinding()->get<tgfx::Layer>(firstLayer);
  auto secondView = scene->mutableBinding()->get<tgfx::Layer>(secondLayer);
  ASSERT_NE(firstView, nullptr);
  ASSERT_NE(secondView, nullptr);
  cached->apply(1.0f);
  EXPECT_FLOAT_EQ(firstView->alpha(), 0.25f);
  EXPECT_FLOAT_EQ(secondView->alpha(), 1.0f);

  auto* replacementObject = AddAnimationObject(doc.get(), animation, "second");
  auto* replacementChannel = AddFloatChannel(doc.get(), replacementObject, "alpha");
  replacementChannel->keyframes.push_back(
      {0, 0.75f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  animation->objects = {replacementObject};
  doc->notifyChange({animation}, false);

  cached->apply(1.0f);
  EXPECT_FLOAT_EQ(secondView->alpha(), 0.75f);

  auto fresh = scene->getAnimation("anim");
  ASSERT_NE(fresh, nullptr);
  EXPECT_NE(fresh.get(), cached.get());
  secondView->setAlpha(0.1f);
  fresh->apply(1.0f);
  EXPECT_FLOAT_EQ(secondView->alpha(), 0.75f);
}
#endif

}  // namespace pag
