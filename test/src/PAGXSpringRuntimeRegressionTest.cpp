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

#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "pagx/PAGAnimation.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Layer.h"
#include "pagx/runtime/EasingMath.h"
#include "pagx/runtime/KeyframeEvaluator.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "renderer/LayerBuilder.h"
#include "utils/TestUtils.h"

namespace pag {

static pagx::SpringEasing MakeRegressionPhysicalSpring(float stiffness, float damping, float mass) {
  pagx::SpringEasing spring = {};
  spring.model = pagx::SpringEasingModel::PhysicalV1;
  spring.stiffness = stiffness;
  spring.damping = damping;
  spring.mass = mass;
  return spring;
}

static pagx::Keyframe<float> MakeRegressionPhysicalKey(pagx::Frame time, float value,
                                                       const pagx::SpringEasing& spring) {
  pagx::Keyframe<float> key = {};
  key.time = time;
  key.value = value;
  key.interpolation = pagx::KeyframeInterpolationType::Spring;
  key.spring = spring;
  return key;
}

static double NormalizedRegressionProgress(float bounce, double progress) {
  pagx::SpringEasing spring = {};
  spring.bounce = bounce;
  spring.model = pagx::SpringEasingModel::NormalizedV1;
  return pagx::EvaluateKeyframeInterpolationProgress(
      pagx::KeyframeInterpolationType::Spring, pagx::Point{}, pagx::Point{}, spring, progress);
}

template <typename T>
static void ExpectDiscreteTrailingSpringReturnsLast(const T& firstValue, const T& lastValue) {
  pagx::SpringEasing spring = MakeRegressionPhysicalSpring(100.0f, 5.0f, 1.0f);
  pagx::Keyframe<T> left = {};
  left.time = 0;
  left.value = firstValue;
  left.interpolation = pagx::KeyframeInterpolationType::Spring;
  left.spring = spring;
  pagx::Keyframe<T> right = {};
  right.time = 60;
  right.value = lastValue;
  right.interpolation = pagx::KeyframeInterpolationType::Linear;
  std::vector<pagx::Keyframe<T>> keyframes = {left, right};
  EXPECT_EQ(pagx::EvaluateKeyframeSequence<T>(keyframes, 59.0, false, 60.0f), firstValue);
  EXPECT_EQ(pagx::EvaluateKeyframeSequence<T>(keyframes, 60.0, false, 60.0f), lastValue);
  EXPECT_EQ(pagx::EvaluateKeyframeSequence<T>(keyframes, 90.0, false, 60.0f), lastValue);
  EXPECT_EQ(pagx::EvaluateKeyframeSequence<T>(keyframes, 167.0, false, 60.0f), lastValue);
}

#ifdef PAG_TEST_ACCESS_PRIVATE
static float ReadLayerX(const pagx::RuntimeBinding* binding, const pagx::Layer* layer) {
  if (binding == nullptr || layer == nullptr) {
    return std::numeric_limits<float>::quiet_NaN();
  }
  pagx::KeyValue value;
  if (!binding->read(layer, "x", &value)) {
    return std::numeric_limits<float>::quiet_NaN();
  }
  const auto* x = std::get_if<float>(&value);
  return x != nullptr ? *x : std::numeric_limits<float>::quiet_NaN();
}
#endif

/**
 * Test case: discrete keyframe values switch to the last keyframe at its boundary and do not
 * evaluate a trailing physical spring tail.
 */
PAGX_TEST(PAGXSpringRuntimeRegressionTest, DiscreteTrailingSpringReturnsLastKeyframe) {
  ExpectDiscreteTrailingSpringReturnsLast(false, true);
  ExpectDiscreteTrailingSpringReturnsLast(1, 7);
  ExpectDiscreteTrailingSpringReturnsLast(std::string("a"), std::string("b"));

  pagx::SpringEasing spring = MakeRegressionPhysicalSpring(100.0f, 5.0f, 1.0f);
  pagx::Keyframe<pagx::ImageRef> imageLeft = {};
  imageLeft.time = 0;
  imageLeft.value = pagx::ImageRef{"img_a"};
  imageLeft.interpolation = pagx::KeyframeInterpolationType::Spring;
  imageLeft.spring = spring;
  pagx::Keyframe<pagx::ImageRef> imageRight = {};
  imageRight.time = 60;
  imageRight.value = pagx::ImageRef{"img_b"};
  imageRight.interpolation = pagx::KeyframeInterpolationType::Linear;
  std::vector<pagx::Keyframe<pagx::ImageRef>> imageKeys = {imageLeft, imageRight};
  EXPECT_EQ(pagx::EvaluateKeyframeSequence<pagx::ImageRef>(imageKeys, 59.0, false, 60.0f).id,
            "img_a");
  EXPECT_EQ(pagx::EvaluateKeyframeSequence<pagx::ImageRef>(imageKeys, 60.0, false, 60.0f).id,
            "img_b");
  EXPECT_EQ(pagx::EvaluateKeyframeSequence<pagx::ImageRef>(imageKeys, 90.0, false, 60.0f).id,
            "img_b");

  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* visible = doc->makeNode<pagx::TypedChannel<bool>>();
  visible->name = "visible";
  pagx::Keyframe<bool> first = {};
  first.time = 0;
  first.value = false;
  first.interpolation = pagx::KeyframeInterpolationType::Spring;
  first.spring = spring;
  pagx::Keyframe<bool> second = {};
  second.time = 60;
  second.value = true;
  second.interpolation = pagx::KeyframeInterpolationType::Linear;
  visible->keyframes.push_back(first);
  visible->keyframes.push_back(second);

  EXPECT_FALSE(std::get<bool>(visible->evaluateAt(pagx::Frame{0})));
  EXPECT_FALSE(std::get<bool>(visible->evaluateAt(pagx::Frame{30})));
  EXPECT_FALSE(std::get<bool>(visible->evaluateAt(pagx::Frame{59})));
  EXPECT_TRUE(std::get<bool>(visible->evaluateAt(pagx::Frame{60})));
  EXPECT_TRUE(std::get<bool>(visible->evaluateAt(pagx::Frame{90})));
  EXPECT_TRUE(std::get<bool>(visible->evaluateAt(pagx::Frame{167})));
  EXPECT_TRUE(std::get<bool>(visible->evaluateAt(1'000'000, 60.0f)));
  EXPECT_TRUE(std::get<bool>(visible->evaluateAt(3'000'000, 60.0f)));
}

/**
 * Test case: continuous channels keep their trailing physical spring tail by default and can
 * suppress it through the explicit microsecond evaluation overload.
 */
PAGX_TEST(PAGXSpringRuntimeRegressionTest, ChannelCanSuppressTrailingSpringTail) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = "x";
  pagx::SpringEasing spring = MakeRegressionPhysicalSpring(100.0f, 5.0f, 1.0f);
  channel->keyframes.push_back(MakeRegressionPhysicalKey(0, 50.0f, spring));
  pagx::Keyframe<float> end = {};
  end.time = 60;
  end.value = 150.0f;
  end.interpolation = pagx::KeyframeInterpolationType::Linear;
  channel->keyframes.push_back(end);

  EXPECT_NEAR(std::get<float>(channel->evaluateAt(pagx::Frame{60})), 158.4776f, 1.0e-3f);
  EXPECT_NEAR(std::get<float>(channel->evaluateAt(pagx::Frame{90})), 150.3241f, 1.0e-3f);
  EXPECT_NEAR(std::get<float>(channel->evaluateAt(pagx::Frame{167})), 150.0f, 1.0e-3f);

  EXPECT_NEAR(std::get<float>(channel->evaluateAt(1'500'000, 60.0f)), 150.3241f, 1.0e-3f);
  EXPECT_NEAR(std::get<float>(channel->evaluateAt(1'500'000, 60.0f, true)), 150.3241f, 1.0e-3f);
  EXPECT_FLOAT_EQ(std::get<float>(channel->evaluateAt(1'500'000, 60.0f, false)), 150.0f);
  EXPECT_FLOAT_EQ(std::get<float>(channel->evaluateAt(3'000'000, 60.0f, false)), 150.0f);

  auto* perspective = doc->makeNode<pagx::TypedChannel<float>>();
  perspective->name = "perspective";
  perspective->keyframes.push_back(MakeRegressionPhysicalKey(0, 100.0f, spring));
  pagx::Keyframe<float> perspectiveEnd = end;
  perspectiveEnd.value = 400.0f;
  perspective->keyframes.push_back(perspectiveEnd);
  float perspectiveWithTail = std::get<float>(perspective->evaluateAt(1'500'000, 60.0f));
  float perspectiveWithoutTail = std::get<float>(perspective->evaluateAt(1'500'000, 60.0f, false));
  EXPECT_FLOAT_EQ(perspectiveWithoutTail, 400.0f);
  EXPECT_GT(std::fabs(perspectiveWithTail - perspectiveWithoutTail), 1.0f);
}

/**
 * Test case: a Once animation that reaches its duration returns the last keyframe value instead
 * of the trailing physical spring overshoot, while earlier samples keep the physical response.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringRuntimeRegressionTest, AnimationOnceEndUsesLastKeyframeValue) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);

  auto* animation = doc->makeNode<pagx::Animation>("a");
  animation->duration = 60;
  animation->frameRate = 60.0f;
  animation->loop = pagx::LoopMode::Once;
  doc->animations.push_back(animation);

  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  animation->objects.push_back(object);

  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = "x";
  pagx::SpringEasing spring = MakeRegressionPhysicalSpring(100.0f, 5.0f, 1.0f);
  channel->keyframes.push_back(MakeRegressionPhysicalKey(0, 50.0f, spring));
  pagx::Keyframe<float> end = {};
  end.time = 60;
  end.value = 150.0f;
  end.interpolation = pagx::KeyframeInterpolationType::Linear;
  channel->keyframes.push_back(end);
  object->channels.push_back(channel);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto timeline = scene->getAnimation("a");
  ASSERT_NE(timeline, nullptr);
  const pagx::RuntimeBinding* binding = scene->mutableBinding();
  ASSERT_NE(binding, nullptr);

  pagx::SpringParameters parameters = {100.0, 5.0, 1.0};
  timeline->setCurrentTime(500'000);
  timeline->apply();
  float atHalf = ReadLayerX(binding, layer);
  auto halfResponse = pagx::EvaluatePhysicalSpring(parameters, 0.5);
  ASSERT_TRUE(halfResponse.has_value());
  EXPECT_NEAR(atHalf, 50.0f + 100.0f * static_cast<float>(*halfResponse), 1.0e-3f);
  EXPECT_GT(atHalf, 150.0f);

  timeline->setCurrentTime(999'000);
  timeline->apply();
  float nearEnd = ReadLayerX(binding, layer);
  auto nearEndResponse = pagx::EvaluatePhysicalSpring(parameters, 0.999);
  ASSERT_TRUE(nearEndResponse.has_value());
  EXPECT_NEAR(nearEnd, 50.0f + 100.0f * static_cast<float>(*nearEndResponse), 1.0e-3f);
  EXPECT_GT(nearEnd, 155.0f);

  timeline->setCurrentTime(1'000'000);
  timeline->apply();
  EXPECT_FLOAT_EQ(ReadLayerX(binding, layer), 150.0f);
  EXPECT_EQ(timeline->currentTime(), 1'000'000);

  timeline->setCurrentTime(3'000'000);
  timeline->apply();
  EXPECT_FLOAT_EQ(ReadLayerX(binding, layer), 150.0f);
  EXPECT_EQ(timeline->currentTime(), 1'000'000);
}
#endif

/**
 * Test case: normalized and physical spring responses and settle durations stay continuous across
 * the near-critical band and the outer transition edges.
 */
PAGX_TEST(PAGXSpringRuntimeRegressionTest, SpringCriticalTransitionIsContinuous) {
  const double samples[] = {0.1, 0.2, 0.3, 0.5, 0.7, 0.9};
  for (double sample : samples) {
    double critical = NormalizedRegressionProgress(0.0f, sample);
    EXPECT_DOUBLE_EQ(NormalizedRegressionProgress(9.9e-5f, sample), critical);
    EXPECT_DOUBLE_EQ(NormalizedRegressionProgress(-9.9e-5f, sample), critical);
  }

  const float insideBandPairs[2][2] = {{9.9e-5f, 1.01e-4f}, {-9.9e-5f, -1.01e-4f}};
  for (const auto& pair : insideBandPairs) {
    for (double sample : samples) {
      double left = NormalizedRegressionProgress(pair[0], sample);
      double right = NormalizedRegressionProgress(pair[1], sample);
      EXPECT_LT(std::fabs(left - right), 1.0e-4);
    }
  }

  const float outerEdgePairs[2][2] = {{0.049999f, 0.050001f}, {-0.049999f, -0.050001f}};
  for (const auto& pair : outerEdgePairs) {
    for (double sample : samples) {
      double left = NormalizedRegressionProgress(pair[0], sample);
      double right = NormalizedRegressionProgress(pair[1], sample);
      EXPECT_LT(std::fabs(left - right), 1.0e-4);
    }
  }

  pagx::SpringParameters underInside = {100.0, 20.0 * (1.0 - 9.9e-5), 1.0};
  pagx::SpringParameters underOutside = {100.0, 20.0 * (1.0 - 1.01e-4), 1.0};
  pagx::SpringParameters overInside = {100.0, 20.0 * (1.0 + 9.9e-5), 1.0};
  pagx::SpringParameters overOutside = {100.0, 20.0 * (1.0 + 1.01e-4), 1.0};
  auto underInsideValue = pagx::EvaluatePhysicalSpring(underInside, 0.5);
  auto underOutsideValue = pagx::EvaluatePhysicalSpring(underOutside, 0.5);
  auto overInsideValue = pagx::EvaluatePhysicalSpring(overInside, 0.5);
  auto overOutsideValue = pagx::EvaluatePhysicalSpring(overOutside, 0.5);
  ASSERT_TRUE(underInsideValue.has_value());
  ASSERT_TRUE(underOutsideValue.has_value());
  ASSERT_TRUE(overInsideValue.has_value());
  ASSERT_TRUE(overOutsideValue.has_value());
  EXPECT_LT(std::fabs(*underInsideValue - *underOutsideValue), 1.0e-3);
  EXPECT_LT(std::fabs(*overInsideValue - *overOutsideValue), 1.0e-3);

  auto settleCritical = pagx::SpringSettleDurationSeconds({100.0, 20.0, 1.0});
  auto settleUnderInside = pagx::SpringSettleDurationSeconds(underInside);
  auto settleUnderOutside = pagx::SpringSettleDurationSeconds(underOutside);
  auto settleOverInside = pagx::SpringSettleDurationSeconds(overInside);
  auto settleOverOutside = pagx::SpringSettleDurationSeconds(overOutside);
  ASSERT_TRUE(settleCritical.has_value());
  ASSERT_TRUE(settleUnderInside.has_value());
  ASSERT_TRUE(settleUnderOutside.has_value());
  ASSERT_TRUE(settleOverInside.has_value());
  ASSERT_TRUE(settleOverOutside.has_value());
  EXPECT_NEAR(*settleUnderInside, *settleCritical, 1.0e-3);
  EXPECT_NEAR(*settleUnderOutside, *settleCritical, 1.0e-3);
  EXPECT_NEAR(*settleOverInside, *settleCritical, 1.0e-3);
  EXPECT_NEAR(*settleOverOutside, *settleCritical, 1.0e-3);

  pagx::SpringEasing criticalSpring = MakeRegressionPhysicalSpring(100.0f, 20.0f, 1.0f);
  pagx::SpringEasing underInsideSpring = MakeRegressionPhysicalSpring(100.0f, 19.99802f, 1.0f);
  pagx::SpringEasing overInsideSpring = MakeRegressionPhysicalSpring(100.0f, 20.00198f, 1.0f);
  EXPECT_NEAR(pagx::EvaluateSpringSettleDurationSeconds(underInsideSpring),
              pagx::EvaluateSpringSettleDurationSeconds(criticalSpring), 1.0e-3);
  EXPECT_NEAR(pagx::EvaluateSpringSettleDurationSeconds(overInsideSpring),
              pagx::EvaluateSpringSettleDurationSeconds(criticalSpring), 1.0e-3);
}

/**
 * Test case: strongly overdamped and proportionally large spring parameters evaluate without
 * overflow or slow-root cancellation.
 */
PAGX_TEST(PAGXSpringRuntimeRegressionTest, ExtremeOverdampedSpringIsStable) {
  pagx::SpringParameters strong = {std::ldexp(1.0, 30), std::ldexp(1.0, 30), std::ldexp(1.0, -30)};
  auto strongValue = pagx::EvaluatePhysicalSpring(strong, 1.0);
  ASSERT_TRUE(strongValue.has_value());
  EXPECT_NEAR(*strongValue, 0.63212056, 1.0e-6);
  EXPECT_NEAR(*strongValue, 1.0 - std::exp(-1.0), 1.0e-6);
  auto strongSettle = pagx::SpringSettleDurationSeconds(strong);
  ASSERT_TRUE(strongSettle.has_value());
  EXPECT_NEAR(*strongSettle, 6.90776, 1.0e-4);
  EXPECT_NEAR(*strongSettle, std::log(1000.0), 1.0e-5);

  pagx::SpringParameters base = {1.0, 2.0, 1.0};
  pagx::SpringParameters large = {1.0e200, 2.0e200, 1.0e200};
  auto baseValue = pagx::EvaluatePhysicalSpring(base, 1.0);
  auto largeValue = pagx::EvaluatePhysicalSpring(large, 1.0);
  ASSERT_TRUE(baseValue.has_value());
  ASSERT_TRUE(largeValue.has_value());
  EXPECT_NEAR(*largeValue, *baseValue, 1.0e-9);
  EXPECT_NEAR(*largeValue, 1.0 - 2.0 * std::exp(-1.0), 1.0e-9);
  auto baseSettle = pagx::SpringSettleDurationSeconds(base);
  auto largeSettle = pagx::SpringSettleDurationSeconds(large);
  ASSERT_TRUE(baseSettle.has_value());
  ASSERT_TRUE(largeSettle.has_value());
  EXPECT_NEAR(*largeSettle, *baseSettle, 1.0e-6);
  auto baseTime = pagx::EvaluateTimeSpring(base, 0.5);
  auto largeTime = pagx::EvaluateTimeSpring(large, 0.5);
  ASSERT_TRUE(baseTime.has_value());
  ASSERT_TRUE(largeTime.has_value());
  EXPECT_NEAR(*largeTime, *baseTime, 1.0e-9);

  pagx::SpringParameters extreme = {1.0, 4.0e200, 1.0};
  auto extremeValue = pagx::EvaluatePhysicalSpring(extreme, 1.0);
  ASSERT_TRUE(extremeValue.has_value());
  EXPECT_TRUE(std::isfinite(*extremeValue));
  auto extremeSettle = pagx::SpringSettleDurationSeconds(extreme);
  ASSERT_TRUE(extremeSettle.has_value());
  EXPECT_TRUE(std::isfinite(*extremeSettle));
  auto extremeTime = pagx::EvaluateTimeSpring(extreme, 0.5);
  ASSERT_TRUE(extremeTime.has_value());
  EXPECT_TRUE(std::isfinite(*extremeTime));
}

}  // namespace pag
