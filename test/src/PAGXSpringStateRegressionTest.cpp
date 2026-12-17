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

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include "PAGXSpringTestUtils.h"
#include "base/PAGTest.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGStateMachine.h"
#include "pagx/PAGStateMachineRegion.h"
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
#include "pagx/runtime/EasingMath.h"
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
  auto evaluated = std::get<float>(channel->evaluateAtTime(int64_t{500000}, 60.0f));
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
  auto evaluated = std::get<float>(channel->evaluateAtTime(int64_t{273000}, 60.0f));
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
  auto evaluated = std::get<float>(channel->evaluateAtTime(int64_t{273000}, 60.0f));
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

#ifdef PAG_TEST_ACCESS_PRIVATE
static void AddHoldAlphaAnimation(pagx::PAGXDocument* doc, const std::string& id, float alpha) {
  auto* animation = doc->makeNode<pagx::Animation>(id);
  animation->duration = 60;
  animation->frameRate = 60.0f;
  doc->animations.push_back(animation);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  animation->objects.push_back(object);
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = "alpha";
  channel->keyframes.push_back({0, alpha, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(channel);
}

struct SpringTransitionFixture {
  std::shared_ptr<pagx::PAGXDocument> doc = nullptr;
  std::shared_ptr<pagx::PAGScene> scene = nullptr;
  std::shared_ptr<pagx::PAGStateMachine> timeline = nullptr;
  std::shared_ptr<tgfx::Layer> layerView = nullptr;
};

static SpringTransitionFixture MakeSpringTransitionFixture(float frameRate, pagx::Frame duration,
                                                           const pagx::SpringEasing& spring) {
  SpringTransitionFixture fixture = {};
  fixture.doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = fixture.doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  fixture.doc->layers.push_back(layer);
  AddHoldAlphaAnimation(fixture.doc.get(), "idleAnim", 0.0f);
  AddHoldAlphaAnimation(fixture.doc.get(), "activeAnim", 1.0f);

  auto* sm = fixture.doc->makeNode<pagx::StateMachine>("sm");
  fixture.doc->animations.push_back(sm);
  auto* input = fixture.doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Bool;
  input->defaultBool = false;
  sm->inputs.push_back(input);
  auto* region = fixture.doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto* idle = fixture.doc->makeNode<pagx::AnimationState>();
  idle->name = "idle";
  idle->animationId = "idleAnim";
  region->states.push_back(idle);
  auto* active = fixture.doc->makeNode<pagx::AnimationState>();
  active->name = "active";
  active->animationId = "activeAnim";
  region->states.push_back(active);
  auto* transition = fixture.doc->makeNode<pagx::StateTransition>();
  transition->from = "idle";
  transition->to = "active";
  transition->duration = duration;
  transition->frameRate = frameRate;
  transition->interpolation = pagx::KeyframeInterpolationType::Spring;
  transition->spring = spring;
  auto* condition = fixture.doc->makeNode<pagx::TransitionCondition>();
  condition->inputName = "go";
  condition->op = pagx::TransitionConditionOp::Equal;
  condition->valueBool = true;
  transition->conditions.push_back(condition);
  region->transitions.push_back(transition);
  sm->regions.push_back(region);

  fixture.scene = pagx::PAGScene::Make(fixture.doc);
  if (fixture.scene == nullptr) {
    return fixture;
  }
  fixture.timeline = fixture.scene->getStateMachineTimeline("sm");
  fixture.layerView = fixture.scene->mutableBinding()->get<tgfx::Layer>(layer);
  return fixture;
}
#endif

/**
 * Test case: a spring state-machine transition applies a monotonic incoming weight that saturates
 * at the curve maximum over [0, mix] instead of receding when the spring rings back.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringStateRegressionTest, SpringTransitionWeightIsMonotonicAndSaturates) {
  pagx::SpringEasing spring = {};
  spring.model = pagx::SpringEasingModel::NormalizedV1;
  spring.bounce = 0.5f;
  auto fixture = MakeSpringTransitionFixture(60.0f, 60, spring);
  ASSERT_NE(fixture.scene, nullptr);
  ASSERT_NE(fixture.timeline, nullptr);
  ASSERT_NE(fixture.layerView, nullptr);

  ASSERT_TRUE(fixture.timeline->setBool("go", true));
  fixture.timeline->advance(0);
  fixture.timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(fixture.layerView->alpha(), 0.0f);

  float previous = 0.0f;
  bool reachedTarget = false;
  for (int i = 0; i < 50; ++i) {
    fixture.timeline->advance(20'000);
    fixture.timeline->apply(1.0f);
    const float alpha = fixture.layerView->alpha();
    EXPECT_GE(alpha, previous - 1.0e-4f) << i;
    if (alpha >= 1.0f - 1.0e-4f) {
      reachedTarget = true;
    }
    if (reachedTarget) {
      EXPECT_GE(alpha, 1.0f - 1.0e-4f) << i;
    }
    previous = alpha;
  }
  EXPECT_TRUE(reachedTarget);
  EXPECT_NEAR(fixture.layerView->alpha(), 1.0f, 1.0e-4f);
}
#endif

/**
 * Test case: a non-positive transition frame rate falls back to 60 fps for both the mix mapping
 * and the physical spring time base.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringStateRegressionTest, SpringTransitionNonPositiveFrameRateUses60Fps) {
  pagx::SpringEasing spring = {};
  spring.model = pagx::SpringEasingModel::PhysicalV1;
  spring.stiffness = 100.0f;
  spring.damping = 20.0f;
  spring.mass = 1.0f;
  const float rates[] = {0.0f, -30.0f, 60.0f};
  float alphas[3] = {0.0f, 0.0f, 0.0f};
  for (size_t i = 0; i < 3; ++i) {
    auto fixture = MakeSpringTransitionFixture(rates[i], 30, spring);
    ASSERT_NE(fixture.scene, nullptr) << rates[i];
    ASSERT_NE(fixture.timeline, nullptr) << rates[i];
    ASSERT_NE(fixture.layerView, nullptr) << rates[i];
    ASSERT_TRUE(fixture.timeline->setBool("go", true));
    fixture.timeline->advance(0);
    fixture.timeline->advance(250'000);
    fixture.timeline->apply(1.0f);
    alphas[i] = fixture.layerView->alpha();
  }
  auto physical = pagx::EvaluatePhysicalSpring({100.0, 20.0, 1.0}, 0.25);
  ASSERT_TRUE(physical.has_value());
  const float expected = static_cast<float>(std::clamp(*physical, 0.0, 1.0));
  for (size_t i = 0; i < 3; ++i) {
    EXPECT_NEAR(alphas[i], expected, 1.0e-4f) << rates[i];
    EXPECT_NEAR(alphas[i], alphas[2], 1.0e-5f) << rates[i];
  }
  EXPECT_GT(alphas[0], 0.0f);
  EXPECT_LT(alphas[0], 1.0f);
}
#endif

/**
 * Test case: rewinding a crossfade mix with a negative delta recomputes the incoming weight from
 * the current mix.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringStateRegressionTest, SpringTransitionNegativeDeltaRecomputesIncomingWeight) {
  auto spring = MakePhysicalSpring(100.0f, 2.0f, 1.0f);
  auto rewindFixture = MakeSpringTransitionFixture(60.0f, 60, spring);
  ASSERT_NE(rewindFixture.scene, nullptr);
  ASSERT_NE(rewindFixture.timeline, nullptr);
  ASSERT_NE(rewindFixture.layerView, nullptr);
  ASSERT_TRUE(rewindFixture.timeline->setBool("go", true));
  rewindFixture.timeline->advance(0);
  for (int i = 0; i < 63; ++i) {
    rewindFixture.timeline->advance(10'000);
    rewindFixture.timeline->apply(1.0f);
  }
  ASSERT_NEAR(rewindFixture.layerView->alpha(), 1.0f, 1.0e-4f);
  rewindFixture.timeline->advance(-500'000);
  rewindFixture.timeline->apply(1.0f);

  auto directFixture = MakeSpringTransitionFixture(60.0f, 60, spring);
  ASSERT_NE(directFixture.scene, nullptr);
  ASSERT_NE(directFixture.timeline, nullptr);
  ASSERT_NE(directFixture.layerView, nullptr);
  ASSERT_TRUE(directFixture.timeline->setBool("go", true));
  directFixture.timeline->advance(0);
  directFixture.timeline->advance(130'000);
  directFixture.timeline->apply(1.0f);

  auto curveValue = pagx::EvaluatePhysicalSpring({100.0, 2.0, 1.0}, 0.13);
  ASSERT_TRUE(curveValue.has_value());
  const float expectedWeight = static_cast<float>(std::clamp(*curveValue, 0.0, 1.0));
  EXPECT_NEAR(rewindFixture.layerView->alpha(), directFixture.layerView->alpha(), 1.0e-4f);
  EXPECT_NEAR(directFixture.layerView->alpha(), expectedWeight, 1.0e-4f);
  EXPECT_GT(directFixture.layerView->alpha(), 0.0f);
  EXPECT_LT(directFixture.layerView->alpha(), 1.0f - 1.0e-4f);
}
#endif

/**
 * Test case: a single apply after advancing a spring crossfade across its overshoot saturates the
 * incoming weight to 1, matching frame-by-frame advance/apply.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringStateRegressionTest, SpringTransitionSingleApplySaturatesPeak) {
  auto spring = MakePhysicalSpring(100.0f, 2.0f, 1.0f);
  auto singleFixture = MakeSpringTransitionFixture(60.0f, 60, spring);
  ASSERT_NE(singleFixture.scene, nullptr);
  ASSERT_NE(singleFixture.timeline, nullptr);
  ASSERT_NE(singleFixture.layerView, nullptr);
  ASSERT_TRUE(singleFixture.timeline->setBool("go", true));
  singleFixture.timeline->advance(0);
  singleFixture.timeline->advance(630'000);
  singleFixture.timeline->apply(1.0f);

  auto stepFixture = MakeSpringTransitionFixture(60.0f, 60, spring);
  ASSERT_NE(stepFixture.scene, nullptr);
  ASSERT_NE(stepFixture.timeline, nullptr);
  ASSERT_NE(stepFixture.layerView, nullptr);
  ASSERT_TRUE(stepFixture.timeline->setBool("go", true));
  stepFixture.timeline->advance(0);
  for (int i = 0; i < 63; ++i) {
    stepFixture.timeline->advance(10'000);
    stepFixture.timeline->apply(1.0f);
  }

  EXPECT_NEAR(singleFixture.layerView->alpha(), 1.0f, 1.0e-4f);
  EXPECT_NEAR(singleFixture.layerView->alpha(), stepFixture.layerView->alpha(), 1.0e-4f);
}
#endif

/**
 * Test case: applying with a non-positive mix leaves no hidden crossfade state, so a later full
 * apply reports the same saturated weight as a single full apply.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringStateRegressionTest, SpringTransitionNonPositiveMixApplyIsStateless) {
  auto spring = MakePhysicalSpring(100.0f, 2.0f, 1.0f);
  auto skippedFixture = MakeSpringTransitionFixture(60.0f, 60, spring);
  ASSERT_NE(skippedFixture.scene, nullptr);
  ASSERT_NE(skippedFixture.timeline, nullptr);
  ASSERT_NE(skippedFixture.layerView, nullptr);
  ASSERT_TRUE(skippedFixture.timeline->setBool("go", true));
  skippedFixture.timeline->advance(0);
  skippedFixture.timeline->advance(630'000);
  skippedFixture.timeline->apply(0.0f);
  skippedFixture.timeline->apply(-0.5f);
  skippedFixture.timeline->apply(1.0f);

  auto directFixture = MakeSpringTransitionFixture(60.0f, 60, spring);
  ASSERT_NE(directFixture.scene, nullptr);
  ASSERT_NE(directFixture.timeline, nullptr);
  ASSERT_NE(directFixture.layerView, nullptr);
  ASSERT_TRUE(directFixture.timeline->setBool("go", true));
  directFixture.timeline->advance(0);
  directFixture.timeline->advance(630'000);
  directFixture.timeline->apply(1.0f);

  EXPECT_NEAR(skippedFixture.layerView->alpha(), directFixture.layerView->alpha(), 1.0e-6f);
  EXPECT_NEAR(directFixture.layerView->alpha(), 1.0f, 1.0e-4f);
}
#endif

/**
 * Test case: FramesToUs rejects non-positive or non-finite frame rates and saturates out-of-range
 * conversions instead of invoking undefined float-to-integer behavior.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringStateRegressionTest, FramesToUsSaturatesOutOfRangeConversions) {
  const float nanRate = std::numeric_limits<float>::quiet_NaN();
  const float infRate = std::numeric_limits<float>::infinity();
  const float tinyRate = std::numeric_limits<float>::denorm_min();
  const int64_t maxFrame = std::numeric_limits<int64_t>::max();
  const int64_t minFrame = std::numeric_limits<int64_t>::min();
  const int64_t maxUs = std::numeric_limits<int64_t>::max();
  const int64_t minUs = std::numeric_limits<int64_t>::min();

  EXPECT_EQ(pagx::FramesToUs(60, 60.0f), 1'000'000);
  EXPECT_EQ(pagx::FramesToUs(30, 24.0f), 1'250'000);
  EXPECT_EQ(pagx::FramesToUs(-60, 60.0f), -1'000'000);
  EXPECT_EQ(pagx::FramesToUs(60, 0.0f), 0);
  EXPECT_EQ(pagx::FramesToUs(60, -30.0f), 0);
  EXPECT_EQ(pagx::FramesToUs(60, nanRate), 0);
  EXPECT_EQ(pagx::FramesToUs(60, infRate), 0);
  EXPECT_EQ(pagx::FramesToUs(60, -infRate), 0);
  EXPECT_EQ(pagx::FramesToUs(60, tinyRate), maxUs);
  EXPECT_EQ(pagx::FramesToUs(-60, tinyRate), minUs);
  EXPECT_EQ(pagx::FramesToUs(maxFrame, 1.0e-30f), maxUs);
  EXPECT_EQ(pagx::FramesToUs(minFrame, 1.0e-30f), minUs);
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
