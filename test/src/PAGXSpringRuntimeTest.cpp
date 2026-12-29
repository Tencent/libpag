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

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "PAGXSpringTestUtils.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/SpringEasingRawMetadata.h"
#include "pagx/animation/ChannelInternal.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Layer.h"
#include "pagx/runtime/BezierEasing.h"
#include "pagx/runtime/EasingMath.h"
#include "pagx/runtime/KeyframeEvaluator.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/layers/Layer.h"
#include "utils/TestUtils.h"

namespace pag {

static double SpringEasingProgress(const pagx::SpringEasing& spring, double progress) {
  return pagx::EvaluateKeyframeInterpolationProgress(
      pagx::KeyframeInterpolationType::Spring, pagx::Point{}, pagx::Point{}, spring, progress);
}

static double NormalizedSpringPeak(float bounce) {
  double result = 0.0;
  for (int i = 0; i <= 200; ++i) {
    result = std::max(result, NormalizedSpringProgress(bounce, i / 200.0));
  }
  return result;
}

static double CriticalStepResponse(double elapsedSeconds) {
  return 1.0 - std::exp(-10.0 * elapsedSeconds) * (1.0 + 10.0 * elapsedSeconds);
}

static double PhysicalSpringPeak(const pagx::SpringEasing& spring, double durationSeconds) {
  double result = 0.0;
  for (int i = 0; i <= 200; ++i) {
    result = std::max(result, PhysicalSpringValue(spring, i / 200.0, durationSeconds));
  }
  return result;
}

static pagx::TypedChannel<float>* FindChannelInAnimation(pagx::Animation* animation,
                                                         const std::string& target,
                                                         const std::string& name) {
  if (animation == nullptr) {
    return nullptr;
  }
  for (auto* object : animation->objects) {
    if (object == nullptr || object->target != target) {
      continue;
    }
    for (auto* channel : object->channels) {
      if (channel != nullptr && channel->name == name &&
          channel->valueType() == pagx::ChannelValueType::Float) {
        return static_cast<pagx::TypedChannel<float>*>(channel);
      }
    }
  }
  return nullptr;
}

static float FloatChannelValueAt(pagx::TypedChannel<float>* channel, pagx::Frame frame) {
  if (channel == nullptr) {
    return std::numeric_limits<float>::quiet_NaN();
  }
  return std::get<float>(channel->evaluateAt(frame));
}

#ifdef PAG_TEST_ACCESS_PRIVATE
static float ReadLayerChannelFloat(const pagx::RuntimeBinding* binding, const pagx::Layer* layer,
                                   const std::string& channel) {
  if (binding == nullptr || layer == nullptr) {
    return std::numeric_limits<float>::quiet_NaN();
  }
  pagx::KeyValue value = {};
  if (!binding->read(layer, channel, &value)) {
    return std::numeric_limits<float>::quiet_NaN();
  }
  const auto* result = std::get_if<float>(&value);
  return result != nullptr ? *result : std::numeric_limits<float>::quiet_NaN();
}
#endif

static void ExpectClampedLinearSpringFallback(const pagx::SpringEasing& spring, double duration) {
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, -0.5, duration), 0.0);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 0.0, duration), 0.0);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 0.1, duration), 0.1);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 0.4, duration), 0.4);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 0.999, duration), 0.999);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 1.0, duration), 1.0);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 1.5, duration), 1.0);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, std::numeric_limits<double>::quiet_NaN(), duration),
                   0.0);
}

/**
 * Test case: Bezier evaluation uses control points as authored, including x outside [0,1], and
 * preserves y overshoot.
 */
PAGX_TEST(PAGXSpringRuntimeTest, BezierEasingPreservesAuthoredControlPoints) {
  auto authored = pagx::SolveBezierEasing(1.2, 0.0, -0.2, 1.0, 0.2);
  auto clampedReference = pagx::SolveBezierEasing(1.0, 0.0, 0.0, 1.0, 0.2);
  EXPECT_TRUE(std::isfinite(authored));
  EXPECT_GT(std::fabs(authored - clampedReference), 1.0e-4);

  auto overshoot = pagx::SolveBezierEasing(0.45, 1.45, 0.8, 1.0, 0.6);
  EXPECT_GT(overshoot, 1.0);
}

/**
 * Test case: the public physical spring entry keeps the response past the keyframe interval and
 * matches the zero-velocity step response.
 */
PAGX_TEST(PAGXSpringRuntimeTest, EasingMathPhysicalSpringKeepsTail) {
  pagx::SpringParameters spring = {100.0, 5.0, 1.0};
  auto at1000 = pagx::EvaluatePhysicalSpring(spring, 1.0);
  auto at1500 = pagx::EvaluatePhysicalSpring(spring, 1.5);
  auto at1999 = pagx::EvaluatePhysicalSpring(spring, 1.999);
  ASSERT_TRUE(at1000.has_value());
  ASSERT_TRUE(at1500.has_value());
  ASSERT_TRUE(at1999.has_value());
  EXPECT_NEAR(*at1000, 1.08478, 1.0e-4);
  EXPECT_NEAR(*at1500, 1.00324, 1.0e-4);
  EXPECT_NEAR(*at1999, 0.99325, 1.0e-4);
}

/**
 * Test case: the public physical spring entry rejects parameters outside its domain.
 */
PAGX_TEST(PAGXSpringRuntimeTest, EasingMathRejectsInvalidSpringParameters) {
  EXPECT_FALSE(pagx::EvaluatePhysicalSpring({0.0, 5.0, 1.0}, 1.0).has_value());
  EXPECT_FALSE(pagx::EvaluatePhysicalSpring({100.0, -1.0, 1.0}, 1.0).has_value());
  EXPECT_FALSE(pagx::EvaluatePhysicalSpring({100.0, 5.0, 0.0}, 1.0).has_value());
  EXPECT_FALSE(
      pagx::EvaluatePhysicalSpring({100.0, 5.0, 1.0}, std::numeric_limits<double>::quiet_NaN())
          .has_value());
}

/**
 * Test case: the public Time spring entry uses the 0.1% settled response, keeps the endpoint
 * exact, and preserves overdamped parameters.
 */
PAGX_TEST(PAGXSpringRuntimeTest, EasingMathTimeSpringUsesNormalizedSettle) {
  pagx::SpringParameters spring = {100.0, 5.0, 1.0};
  auto atStart = pagx::EvaluateTimeSpring(spring, 0.0);
  auto atHalf = pagx::EvaluateTimeSpring(spring, 0.5);
  auto nearEnd = pagx::EvaluateTimeSpring(spring, 0.999);
  auto atEnd = pagx::EvaluateTimeSpring(spring, 1.0);
  ASSERT_TRUE(atStart.has_value());
  ASSERT_TRUE(atHalf.has_value());
  ASSERT_TRUE(nearEnd.has_value());
  ASSERT_TRUE(atEnd.has_value());
  EXPECT_DOUBLE_EQ(*atStart, 0.0);
  EXPECT_NEAR(*atHalf, 0.97385, 1.0e-4);
  EXPECT_NEAR(*nearEnd, 0.999895, 1.0e-4);
  EXPECT_DOUBLE_EQ(*atEnd, 1.0);

  pagx::SpringParameters slow = {80.0, 20.0, 1.0};
  auto slowHalf = pagx::EvaluateTimeSpring(slow, 0.5);
  ASSERT_TRUE(slowHalf.has_value());
  EXPECT_NEAR(*slowHalf, 0.959814, 1.0e-4);
}

/**
 * Test case: an undamped physical spring never settles, while the Time entry still requires
 * positive damping and the settle entry rejects invalid parameters.
 */
PAGX_TEST(PAGXSpringRuntimeTest, EasingMathSpringSettleDuration) {
  auto fast = pagx::SpringSettleDurationSeconds({100.0, 5.0, 1.0});
  auto slow = pagx::SpringSettleDurationSeconds({80.0, 20.0, 1.0});
  auto tiny = pagx::SpringSettleDurationSeconds({10000.0, 150.0, 1.0});
  ASSERT_TRUE(fast.has_value());
  ASSERT_TRUE(slow.has_value());
  ASSERT_TRUE(tiny.has_value());
  EXPECT_NEAR(*fast, 2.77601, 1.0e-4);
  EXPECT_NEAR(*slow, 1.33668, 1.0e-4);
  EXPECT_NEAR(*tiny, 0.0976146, 1.0e-6);

  auto undamped = pagx::SpringSettleDurationSeconds({100.0, 0.0, 1.0});
  ASSERT_TRUE(undamped.has_value());
  EXPECT_TRUE(std::isinf(*undamped));
  EXPECT_GT(*undamped, 0.0);
  auto undampedValue = pagx::EvaluatePhysicalSpring({100.0, 0.0, 1.0}, 1.0);
  ASSERT_TRUE(undampedValue.has_value());
  EXPECT_TRUE(std::isfinite(*undampedValue));
  EXPECT_NEAR(*undampedValue, 1.0 - std::cos(10.0), 1.0e-6);
  EXPECT_FALSE(pagx::EvaluateTimeSpring({100.0, 0.0, 1.0}, 0.5).has_value());
  EXPECT_FALSE(pagx::SpringSettleDurationSeconds({100.0, 0.0, 0.0}).has_value());
  EXPECT_FALSE(pagx::SpringSettleDurationSeconds({0.0, 5.0, 1.0}).has_value());
  EXPECT_FALSE(pagx::SpringSettleDurationSeconds({100.0, -1.0, 1.0}).has_value());
}

/**
 * Test case: Spring easing pins both endpoints for underdamped, critically damped and overdamped
 * bounces, and stays finite across the segment.
 */
PAGX_TEST(PAGXSpringRuntimeTest, SpringEasingEndpoints) {
  const float bounces[] = {-0.5f, 0.0f, 0.5f, 0.9f, 1.0f};
  for (float bounce : bounces) {
    auto spring = MakeNormalizedSpring(bounce);
    EXPECT_DOUBLE_EQ(SpringEasingProgress(spring, 0.0), 0.0);
    EXPECT_DOUBLE_EQ(SpringEasingProgress(spring, 1.0), 1.0);
    for (double t = 0.1; t < 1.0; t += 0.1) {
      EXPECT_TRUE(std::isfinite(SpringEasingProgress(spring, t)));
    }
  }
}

/**
 * Test case: positive bounce overshoots the target, while critical and overdamped bounces approach
 * it monotonically without passing it.
 */
PAGX_TEST(PAGXSpringRuntimeTest, SpringEasingDampingRegimes) {
  EXPECT_GT(NormalizedSpringPeak(0.5f), 1.02);
  EXPECT_NEAR(NormalizedSpringPeak(0.0f), 1.0, 1.0e-9);
  EXPECT_NEAR(NormalizedSpringPeak(-0.3f), 1.0, 1.0e-9);

  double previous = 0.0;
  for (int i = 0; i <= 200; ++i) {
    double value = NormalizedSpringProgress(-0.3f, i / 200.0);
    EXPECT_GE(value, previous - 1.0e-9);
    previous = value;
  }
}

/**
 * Test case: the normalized spring shape depends only on normalized segment progress, so stretching
 * the keyframe interval does not change the values sampled at the same progress.
 */
PAGX_TEST(PAGXSpringRuntimeTest, SpringEasingIntervalInvariance) {
  pagx::Keyframe<float> left{};
  left.time = 0;
  left.value = 0.0f;
  left.interpolation = pagx::KeyframeInterpolationType::Spring;
  left.spring.bounce = 0.6f;

  pagx::Keyframe<float> shortRight{};
  shortRight.time = 60;
  shortRight.value = 100.0f;
  shortRight.interpolation = pagx::KeyframeInterpolationType::Linear;

  pagx::Keyframe<float> longRight = shortRight;
  longRight.time = 600;

  const double progresses[] = {0.1, 0.25, 0.5, 0.75, 0.9};
  for (double progress : progresses) {
    auto shortValue =
        pagx::EvaluateKeyframeSequence<float>({left, shortRight}, progress * shortRight.time);
    auto longValue =
        pagx::EvaluateKeyframeSequence<float>({left, longRight}, progress * longRight.time);
    EXPECT_NEAR(shortValue, longValue, 1.0e-3);
  }
}

/**
 * Test case: bounces on both sides of zero stay continuous through the critical-damping branch.
 */
PAGX_TEST(PAGXSpringRuntimeTest, SpringEasingNearCriticalDamping) {
  const double samples[] = {0.1, 0.3, 0.5, 0.7, 0.9};
  for (double sample : samples) {
    double critical = NormalizedSpringProgress(0.0f, sample);
    EXPECT_NEAR(NormalizedSpringProgress(1.0e-5f, sample), critical, 5.0e-3);
    EXPECT_NEAR(NormalizedSpringProgress(-1.0e-5f, sample), critical, 5.0e-3);
  }
}

/**
 * Test case: damping ratios inside the near-critical band use the critical response, so float
 * inputs on either side evaluate identically instead of amplifying 1 / sqrt(1 - zeta^2).
 */
PAGX_TEST(PAGXSpringRuntimeTest, SpringEasingNearCriticalBandIsContinuous) {
  pagx::SpringEasing critical = {};
  pagx::SpringEasing belowCritical = {};
  belowCritical.bounce = 5.0e-5f;
  pagx::SpringEasing aboveCritical = {};
  aboveCritical.bounce = -5.0e-5f;
  const double samples[] = {0.1, 0.3, 0.5, 0.7, 0.9};
  for (double sample : samples) {
    auto criticalValue = SpringEasingProgress(critical, sample);
    auto belowValue = SpringEasingProgress(belowCritical, sample);
    auto aboveValue = SpringEasingProgress(aboveCritical, sample);
    EXPECT_DOUBLE_EQ(belowValue, criticalValue);
    EXPECT_DOUBLE_EQ(aboveValue, criticalValue);
  }
}

/**
 * Test case: EvaluateKeyframeSegmentWithSpring uses the same spring curve as EvaluateKeyframeSequence, and a
 * null spring parameter selects the default critically damped spring.
 */
PAGX_TEST(PAGXSpringRuntimeTest, EvaluateKeyframeSegmentSpring) {
  pagx::Keyframe<float> left{};
  left.time = 0;
  left.value = 0.0f;
  left.interpolation = pagx::KeyframeInterpolationType::Spring;
  left.spring.bounce = 0.6f;

  pagx::Keyframe<float> right{};
  right.time = 60;
  right.value = 100.0f;
  right.interpolation = pagx::KeyframeInterpolationType::Linear;

  double progress = 0.3;
  auto segment = std::get<float>(
      pagx::EvaluateKeyframeSegmentWithSpring(left.value, right.value, progress, left.interpolation,
                                              &left.bezierOut, &right.bezierIn, &left.spring));
  auto sequence = pagx::EvaluateKeyframeSequence<float>({left, right}, progress * right.time);
  EXPECT_NEAR(segment, sequence, 1.0e-4);

  auto defaultSpring = std::get<float>(pagx::EvaluateKeyframeSegmentWithSpring(
      left.value, right.value, progress, left.interpolation));
  pagx::SpringEasing critical = {};
  auto criticalSpring = std::get<float>(
      pagx::EvaluateKeyframeSegmentWithSpring(left.value, right.value, progress, left.interpolation,
                                              &left.bezierOut, &right.bezierIn, &critical));
  EXPECT_NEAR(defaultSpring, criticalSpring, 1.0e-6);
}

/**
 * Test case: a physical spring follows the analytic critically damped step response over the
 * segment's real duration.
 */
PAGX_TEST(PAGXSpringRuntimeTest, PhysicalSpringEasingMatchesStepResponse) {
  auto spring = MakePhysicalSpring(100.0f, 20.0f, 1.0f);  // zeta = 1, omega = 10 rad/s
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 0.0, 1.0), 0.0);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 1.0, 1.0), 1.0);
  const double samples[] = {0.1, 0.2, 0.5, 0.9};
  for (double sample : samples) {
    EXPECT_NEAR(PhysicalSpringValue(spring, sample, 1.0), CriticalStepResponse(sample), 1.0e-6);
  }
}

/**
 * Test case: physical springs evaluate in real seconds, so the same progress maps to different
 * response values when the segment duration changes.
 */
PAGX_TEST(PAGXSpringRuntimeTest, PhysicalSpringEasingDurationScalesResponse) {
  auto spring = MakePhysicalSpring(100.0f, 20.0f, 1.0f);
  EXPECT_NEAR(PhysicalSpringValue(spring, 0.5, 0.5), PhysicalSpringValue(spring, 0.25, 1.0),
              1.0e-9);
  EXPECT_NEAR(PhysicalSpringValue(spring, 0.5, 2.0), PhysicalSpringValue(spring, 0.25, 4.0),
              1.0e-9);
  EXPECT_GT(
      std::fabs(PhysicalSpringValue(spring, 0.5, 1.0) - PhysicalSpringValue(spring, 0.5, 0.5)),
      0.1);
}

/**
 * Test case: physical damping ratios produce underdamped overshoot, a critical monotonic
 * approach, and an overdamped monotonic approach.
 */
PAGX_TEST(PAGXSpringRuntimeTest, PhysicalSpringEasingDampingRegimes) {
  auto under = MakePhysicalSpring(100.0f, 5.0f, 1.0f);      // zeta = 0.25
  auto critical = MakePhysicalSpring(100.0f, 20.0f, 1.0f);  // zeta = 1
  auto over = MakePhysicalSpring(100.0f, 40.0f, 1.0f);      // zeta = 2
  EXPECT_GT(PhysicalSpringPeak(under, 1.0), 1.05);
  EXPECT_LE(PhysicalSpringPeak(critical, 1.0), 1.0 + 1.0e-9);
  EXPECT_LE(PhysicalSpringPeak(over, 1.0), 1.0 + 1.0e-9);

  double previous = 0.0;
  for (int i = 0; i <= 200; ++i) {
    double value = PhysicalSpringValue(over, i / 200.0, 3.0);
    EXPECT_GE(value, previous - 1.0e-9);
    previous = value;
  }
}

/**
 * Test case: a physical spring without a positive segment duration falls back to the clamped linear
 * progress instead of applying a normalized curve.
 */
PAGX_TEST(PAGXSpringRuntimeTest, PhysicalSpringZeroDurationFallsBackToClampedLinear) {
  auto physical = MakePhysicalSpring(100.0f, 10.0f, 1.0f);  // zeta = 0.5
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(physical, 0.1, 0.0), 0.1);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(physical, 0.4, 0.0), 0.4);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(physical, 1.0, 0.0), 1.0);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(physical, 1.5, 0.0), 1.0);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(physical, -0.5, 0.0), 0.0);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(physical, std::numeric_limits<double>::quiet_NaN(), 0.0),
                   0.0);
  // A normalized curve would deviate from the straight chord at the midpoint.
  EXPECT_GT(
      std::fabs(PhysicalSpringValue(physical, 0.5, 0.0) - NormalizedSpringProgress(0.5f, 0.5)),
      0.1);

  auto segment = std::get<float>(pagx::EvaluateKeyframeSegmentWithSpring(
      10.0f, 20.0f, 0.4, pagx::KeyframeInterpolationType::Spring, nullptr, nullptr, &physical));
  EXPECT_FLOAT_EQ(segment, 14.0f);
  auto clampedSegment = std::get<float>(pagx::EvaluateKeyframeSegmentWithSpring(
      10.0f, 20.0f, 1.5, pagx::KeyframeInterpolationType::Spring, nullptr, nullptr, &physical));
  EXPECT_FLOAT_EQ(clampedSegment, 20.0f);
  auto nanSegment = std::get<float>(pagx::EvaluateKeyframeSegmentWithSpring(
      10.0f, 20.0f, std::numeric_limits<double>::quiet_NaN(),
      pagx::KeyframeInterpolationType::Spring, nullptr, nullptr, &physical));
  EXPECT_FLOAT_EQ(nanSegment, 10.0f);
}

/**
 * Test case: keyframe sequences convert the segment span to seconds with the supplied frame rate
 * before evaluating a physical spring.
 */
PAGX_TEST(PAGXSpringRuntimeTest, PhysicalSpringSequenceUsesFrameRate) {
  auto spring = MakePhysicalSpring(100.0f, 20.0f, 1.0f);
  pagx::Keyframe<float> left = {};
  left.time = 0;
  left.value = 0.0f;
  left.interpolation = pagx::KeyframeInterpolationType::Spring;
  left.spring = spring;

  pagx::Keyframe<float> right = {};
  right.time = 60;
  right.value = 100.0f;

  auto at60 = pagx::EvaluateKeyframeSequence<float>({left, right}, 30.0, false, 60.0f);
  auto at120 = pagx::EvaluateKeyframeSequence<float>({left, right}, 30.0, false, 120.0f);
  EXPECT_NEAR(at60, 100.0 * PhysicalSpringValue(spring, 0.5, 1.0), 1.0e-3);
  EXPECT_NEAR(at120, 100.0 * PhysicalSpringValue(spring, 0.5, 0.5), 1.0e-3);
  EXPECT_GT(std::fabs(at60 - at120), 1.0f);

  const float invalidRates[] = {0.0f, -30.0f, std::numeric_limits<float>::quiet_NaN(),
                                std::numeric_limits<float>::infinity()};
  for (float rate : invalidRates) {
    EXPECT_NEAR(pagx::EvaluateKeyframeSequence<float>({left, right}, 30.0, false, rate), at60,
                1.0e-3);
  }
}

/**
 * Test case: a physical spring in the last segment keeps oscillating past the last keyframe and
 * snaps to the target at the settle duration.
 */
PAGX_TEST(PAGXSpringRuntimeTest, PhysicalSpringSequenceKeepsLastSegmentTail) {
  auto spring = MakePhysicalSpring(100.0f, 5.0f, 1.0f);
  pagx::Keyframe<float> left = {};
  left.time = 0;
  left.value = 50.0f;
  left.interpolation = pagx::KeyframeInterpolationType::Spring;
  left.spring = spring;

  pagx::Keyframe<float> right = {};
  right.time = 60;
  right.value = 150.0f;

  auto atLast = pagx::EvaluateKeyframeSequence<float>({left, right}, 60.0, false, 60.0f);
  auto at1500 = pagx::EvaluateKeyframeSequence<float>({left, right}, 90.0, false, 60.0f);
  auto at1999 = pagx::EvaluateKeyframeSequence<float>({left, right}, 119.94, false, 60.0f);
  auto afterSettle = pagx::EvaluateKeyframeSequence<float>({left, right}, 167.0, false, 60.0f);
  EXPECT_NEAR(atLast, 158.4776, 1.0e-3);
  EXPECT_NEAR(at1500, 150.3241, 1.0e-3);
  EXPECT_NEAR(at1999, 149.3246, 1.0e-3);
  EXPECT_NEAR(afterSettle, 150.0, 1.0e-3);

  const float invalidRates[] = {0.0f, -30.0f, std::numeric_limits<float>::quiet_NaN(),
                                std::numeric_limits<float>::infinity()};
  for (float rate : invalidRates) {
    EXPECT_NEAR(pagx::EvaluateKeyframeSequence<float>({left, right}, 90.0, false, rate), at1500,
                1.0e-3);
  }
}

/**
 * Test case: invalid physical parameters fall back to linear progress instead of producing a
 * non-finite easing value.
 */
PAGX_TEST(PAGXSpringRuntimeTest, PhysicalSpringInvalidParametersFallBackToLinear) {
  auto spring = MakePhysicalSpring(0.0f, 20.0f, 1.0f);
  EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 0.4, 1.0), 0.4);
}

/**
 * Test case: non-positive or non-finite segment durations are invalid input and fall back to the
 * clamped linear progress.
 */
PAGX_TEST(PAGXSpringRuntimeTest, PhysicalSpringInvalidDurationFallsBackToLinear) {
  auto spring = MakePhysicalSpring(100.0f, 20.0f, 1.0f);
  const double durations[] = {0.0, -0.5, -std::numeric_limits<double>::infinity(),
                              std::numeric_limits<double>::quiet_NaN(),
                              std::numeric_limits<double>::infinity()};
  for (double duration : durations) {
    EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 0.1, duration), 0.1);
    EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 0.4, duration), 0.4);
    EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 1.0, duration), 1.0);
    EXPECT_DOUBLE_EQ(PhysicalSpringValue(spring, 1.5, duration), 1.0);
    EXPECT_DOUBLE_EQ(
        PhysicalSpringValue(spring, std::numeric_limits<double>::quiet_NaN(), duration), 0.0);
  }
}

/**
 * Test case: every invalid spring declaration evaluates as clamped linear progress, while the
 * normalized-v1 model keeps its spring shape.
 */
PAGX_TEST(PAGXSpringRuntimeTest, SpringFallbackSemanticsMatchClampedLinear) {
  auto invalid = MakeNormalizedSpring(0.5f);
  invalid.bounce = std::numeric_limits<float>::quiet_NaN();
  ASSERT_FALSE(invalid.isValid());
  ExpectClampedLinearSpringFallback(invalid, 1.0);

  auto unknownModel = MakeNormalizedSpring(0.5f);
  unknownModel.model = static_cast<pagx::SpringEasingModel>(99);
  ExpectClampedLinearSpringFallback(unknownModel, 1.0);

  auto invalidPhysicalParams = MakePhysicalSpring(0.0f, 20.0f, 1.0f);
  ExpectClampedLinearSpringFallback(invalidPhysicalParams, 1.0);
  auto negativeDamping = MakePhysicalSpring(100.0f, -1.0f, 1.0f);
  ExpectClampedLinearSpringFallback(negativeDamping, 1.0);
  auto zeroMass = MakePhysicalSpring(100.0f, 20.0f, 0.0f);
  ExpectClampedLinearSpringFallback(zeroMass, 1.0);
  auto nanStiffness = MakePhysicalSpring(std::numeric_limits<float>::quiet_NaN(), 20.0f, 1.0f);
  ExpectClampedLinearSpringFallback(nanStiffness, 1.0);

  auto normalized = MakeNormalizedSpring(0.5f);
  EXPECT_DOUBLE_EQ(SpringEasingProgress(normalized, 0.0), 0.0);
  EXPECT_DOUBLE_EQ(SpringEasingProgress(normalized, 1.0), 1.0);
  EXPECT_GT(SpringEasingProgress(normalized, 0.3), 1.0);
  auto overdamped = MakeNormalizedSpring(-0.3f);
  double previous = 0.0;
  for (int i = 1; i <= 20; ++i) {
    double value = SpringEasingProgress(overdamped, i / 20.0);
    EXPECT_GE(value, previous - 1.0e-9);
    EXPECT_LE(value, 1.0 + 1.0e-9);
    previous = value;
  }
}

/**
 * Test case: EvaluateKeyframeInterpolationProgress and EvaluateKeyframeSegmentWithSpring agree on
 * None/Hold steps at progress 1, Linear extrapolation, NaN progress falling back to 0, and clamp
 * behavior for missing Bezier handles.
 */
PAGX_TEST(PAGXSpringRuntimeTest, EvaluateKeyframeInterpolationProgressHoldNoneAndLinear) {
  const pagx::SpringEasing spring = {};
  const pagx::KeyframeInterpolationType stepTypes[] = {pagx::KeyframeInterpolationType::None,
                                                       pagx::KeyframeInterpolationType::Hold};
  for (auto type : stepTypes) {
    EXPECT_DOUBLE_EQ(pagx::EvaluateKeyframeInterpolationProgress(type, pagx::Point{}, pagx::Point{},
                                                                 spring, 0.0),
                     0.0);
    EXPECT_DOUBLE_EQ(pagx::EvaluateKeyframeInterpolationProgress(type, pagx::Point{}, pagx::Point{},
                                                                 spring, 0.4),
                     0.0);
    EXPECT_DOUBLE_EQ(pagx::EvaluateKeyframeInterpolationProgress(type, pagx::Point{}, pagx::Point{},
                                                                 spring, 0.999),
                     0.0);
    EXPECT_DOUBLE_EQ(pagx::EvaluateKeyframeInterpolationProgress(type, pagx::Point{}, pagx::Point{},
                                                                 spring, 1.0),
                     1.0);
    EXPECT_DOUBLE_EQ(pagx::EvaluateKeyframeInterpolationProgress(type, pagx::Point{}, pagx::Point{},
                                                                 spring, 1.5),
                     1.0);
    EXPECT_DOUBLE_EQ(
        pagx::EvaluateKeyframeInterpolationProgress(type, pagx::Point{}, pagx::Point{}, spring,
                                                    std::numeric_limits<double>::quiet_NaN()),
        0.0);
  }
  EXPECT_DOUBLE_EQ(
      pagx::EvaluateKeyframeInterpolationProgress(pagx::KeyframeInterpolationType::Linear,
                                                  pagx::Point{}, pagx::Point{}, spring, -0.5),
      -0.5);
  EXPECT_DOUBLE_EQ(
      pagx::EvaluateKeyframeInterpolationProgress(pagx::KeyframeInterpolationType::Linear,
                                                  pagx::Point{}, pagx::Point{}, spring, 1.5),
      1.5);
  EXPECT_DOUBLE_EQ(pagx::EvaluateKeyframeInterpolationProgress(
                       pagx::KeyframeInterpolationType::Linear, pagx::Point{}, pagx::Point{},
                       spring, std::numeric_limits<double>::quiet_NaN()),
                   0.0);
  EXPECT_DOUBLE_EQ(pagx::EvaluateKeyframeInterpolationProgress(
                       pagx::KeyframeInterpolationType::Bezier, pagx::Point{}, pagx::Point{},
                       spring, std::numeric_limits<double>::quiet_NaN()),
                   0.0);
  EXPECT_DOUBLE_EQ(pagx::EvaluateKeyframeInterpolationProgress(
                       pagx::KeyframeInterpolationType::Spring, pagx::Point{}, pagx::Point{},
                       spring, std::numeric_limits<double>::quiet_NaN()),
                   0.0);
  EXPECT_NEAR(pagx::EvaluateKeyframeInterpolationProgress(pagx::KeyframeInterpolationType::Bezier,
                                                          pagx::Point{0.4f, 0.0f},
                                                          pagx::Point{0.2f, 1.0f}, spring, 0.6),
              pagx::SolveBezierEasing(0.4, 0.0, 0.2, 1.0, 0.6), 1.0e-6);

  for (auto type : stepTypes) {
    auto belowStep = pagx::EvaluateKeyframeSegmentWithSpring(10.0f, 20.0f, 0.5, type);
    EXPECT_FLOAT_EQ(std::get<float>(belowStep), 10.0f);
    auto atStep = pagx::EvaluateKeyframeSegmentWithSpring(10.0f, 20.0f, 1.0, type);
    EXPECT_FLOAT_EQ(std::get<float>(atStep), 20.0f);
    auto pastStep = pagx::EvaluateKeyframeSegmentWithSpring(10.0f, 20.0f, 1.5, type);
    EXPECT_FLOAT_EQ(std::get<float>(pastStep), 20.0f);
  }
  auto bezierNullHandles = pagx::EvaluateKeyframeSegmentWithSpring(
      10.0f, 20.0f, 1.5, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_FLOAT_EQ(std::get<float>(bezierNullHandles), 20.0f);
  auto bezierMid = pagx::EvaluateKeyframeSegmentWithSpring(10.0f, 20.0f, 0.5,
                                                           pagx::KeyframeInterpolationType::Bezier);
  EXPECT_FLOAT_EQ(std::get<float>(bezierMid), 15.0f);
  pagx::Keyframe<float> left = {};
  left.time = 0;
  left.value = 10.0f;
  left.interpolation = pagx::KeyframeInterpolationType::Hold;
  pagx::Keyframe<float> right = {};
  right.time = 60;
  right.value = 20.0f;
  right.interpolation = pagx::KeyframeInterpolationType::Linear;
  std::vector<pagx::Keyframe<float>> keys = {left, right};
  EXPECT_FLOAT_EQ(pagx::EvaluateKeyframeSequence<float>(keys, 0.0), 10.0f);
  EXPECT_FLOAT_EQ(pagx::EvaluateKeyframeSequence<float>(keys, 30.0), 10.0f);
  EXPECT_FLOAT_EQ(pagx::EvaluateKeyframeSequence<float>(keys, 59.0), 10.0f);
  EXPECT_FLOAT_EQ(pagx::EvaluateKeyframeSequence<float>(keys, 60.0), 20.0f);
  EXPECT_FLOAT_EQ(pagx::EvaluateKeyframeSequence<float>(keys, 90.0), 20.0f);
}

/**
 * Test case: the settle duration helper reports the time at which the response envelope reaches
 * the settle tolerance, and distinguishes undamped, invalid and normalized springs.
 */
PAGX_TEST(PAGXSpringRuntimeTest, SpringSettleDuration) {
  auto critical =
      pagx::EvaluateSpringSettleDurationSeconds(MakePhysicalSpring(100.0f, 20.0f, 1.0f));
  auto under = pagx::EvaluateSpringSettleDurationSeconds(MakePhysicalSpring(100.0f, 10.0f, 1.0f));
  auto over = pagx::EvaluateSpringSettleDurationSeconds(MakePhysicalSpring(100.0f, 40.0f, 1.0f));
  ASSERT_TRUE(critical.has_value());
  ASSERT_TRUE(under.has_value());
  ASSERT_TRUE(over.has_value());
  EXPECT_NEAR(*critical, 0.9233, 1.0e-4);
  EXPECT_NEAR(*under, 1.4103, 1.0e-4);
  EXPECT_NEAR(*over, 2.6058, 1.0e-4);

  auto undamped = pagx::EvaluateSpringSettleDurationSeconds(MakePhysicalSpring(100.0f, 0.0f, 1.0f));
  ASSERT_TRUE(undamped.has_value());
  EXPECT_TRUE(std::isinf(*undamped));
  EXPECT_FALSE(
      pagx::EvaluateSpringSettleDurationSeconds(MakePhysicalSpring(0.0f, 20.0f, 1.0f)).has_value());

  auto normalized = MakeNormalizedSpring(0.5f);
  auto normalizedSettle = pagx::EvaluateSpringSettleDurationSeconds(normalized);
  ASSERT_TRUE(normalizedSettle.has_value());
  EXPECT_DOUBLE_EQ(*normalizedSettle, 0.0);

  auto invalid = MakeNormalizedSpring(0.5f);
  invalid.bounce = std::numeric_limits<float>::quiet_NaN();
  EXPECT_FALSE(invalid.isValid());
  EXPECT_FALSE(pagx::EvaluateSpringSettleDurationSeconds(invalid).has_value());
  auto unknownModel = MakePhysicalSpring(100.0f, 20.0f, 1.0f);
  unknownModel.model = static_cast<pagx::SpringEasingModel>(99);
  EXPECT_FALSE(pagx::EvaluateSpringSettleDurationSeconds(unknownModel).has_value());
}

/**
 * Test case: a PAGX document using normalized, overdamped and physical springs evaluates to the
 * expected channel values at the same frame positions an editor would sample.
 */
PAGX_TEST(PAGXSpringRuntimeTest, SpringEasingPAGXEndToEnd) {
  const std::string xml = R"PAGX(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="640" height="240">
  <Layer id="normalized" x="20" y="80">
    <Rectangle position="40,40" size="80,80"/>
    <Fill color="#4C8DFF"/>
  </Layer>
  <Layer id="normalizedOverdamped" x="220" y="80">
    <Rectangle position="40,40" size="80,80"/>
    <Fill color="#38C172"/>
  </Layer>
  <Layer id="physical" x="420" y="80">
    <Rectangle position="40,40" size="80,80"/>
    <Fill color="#F2994A"/>
  </Layer>
  <Animations>
    <Animation id="springDemo" duration="60" frameRate="60" loop="once">
      <Object target="normalized">
        <Channel name="x" type="float">
          <Key time="0" value="20" interpolation="spring"
               springBounce="0.5" springModel="normalized-v1"/>
          <Key time="60" value="180"/>
        </Channel>
        <Channel name="alpha" type="float">
          <Key time="0" value="0.3" interpolation="spring"
               springBounce="0.9" springModel="normalized-v1"/>
          <Key time="60" value="1"/>
        </Channel>
      </Object>
      <Object target="normalizedOverdamped">
        <Channel name="x" type="float">
          <Key time="0" value="20" interpolation="spring"
               springBounce="-0.3" springModel="normalized-v1"/>
          <Key time="60" value="180"/>
        </Channel>
      </Object>
      <Object target="physical">
        <Channel name="x" type="float">
          <Key time="0" value="20" interpolation="spring" springModel="physical-v1"
               springStiffness="120" springDamping="15" springMass="1"/>
          <Key time="60" value="180"/>
        </Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)PAGX";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  ASSERT_TRUE(doc->errors.empty());
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations[0]);

  auto* normalizedX = FindChannelInAnimation(animation, "normalized", "x");
  auto* normalizedAlpha = FindChannelInAnimation(animation, "normalized", "alpha");
  auto* overdampedX = FindChannelInAnimation(animation, "normalizedOverdamped", "x");
  auto* physicalX = FindChannelInAnimation(animation, "physical", "x");
  ASSERT_TRUE(normalizedX != nullptr);
  ASSERT_TRUE(normalizedAlpha != nullptr);
  ASSERT_TRUE(overdampedX != nullptr);
  ASSERT_TRUE(physicalX != nullptr);

  EXPECT_NEAR(FloatChannelValueAt(normalizedX, pagx::Frame{0}), 20.0f, 1.0e-4);
  EXPECT_NEAR(FloatChannelValueAt(normalizedX, pagx::Frame{15}), 205.946f, 0.01f);
  EXPECT_NEAR(FloatChannelValueAt(normalizedX, pagx::Frame{30}), 175.841f, 0.01f);
  EXPECT_NEAR(FloatChannelValueAt(normalizedX, pagx::Frame{45}), 180.658f, 0.01f);
  EXPECT_NEAR(FloatChannelValueAt(normalizedX, pagx::Frame{60}), 180.0f, 1.0e-4);

  EXPECT_NEAR(FloatChannelValueAt(overdampedX, pagx::Frame{15}), 145.724f, 0.01f);
  EXPECT_NEAR(FloatChannelValueAt(overdampedX, pagx::Frame{30}), 174.270f, 0.01f);
  EXPECT_NEAR(FloatChannelValueAt(overdampedX, pagx::Frame{45}), 179.043f, 0.01f);
  EXPECT_NEAR(FloatChannelValueAt(overdampedX, pagx::Frame{60}), 180.0f, 1.0e-4);

  EXPECT_NEAR(FloatChannelValueAt(physicalX, pagx::Frame{15}), 169.128f, 0.01f);
  EXPECT_NEAR(FloatChannelValueAt(physicalX, pagx::Frame{30}), 185.139f, 0.01f);
  EXPECT_NEAR(FloatChannelValueAt(physicalX, pagx::Frame{45}), 179.605f, 0.01f);
  EXPECT_NEAR(FloatChannelValueAt(physicalX, pagx::Frame{60}), 180.0f, 1.0e-4);

  EXPECT_NEAR(FloatChannelValueAt(normalizedAlpha, pagx::Frame{0}), 0.3f, 1.0e-4);
  EXPECT_GT(FloatChannelValueAt(normalizedAlpha, pagx::Frame{15}), 1.0f);
  EXPECT_NEAR(FloatChannelValueAt(normalizedAlpha, pagx::Frame{60}), 1.0f, 1.0e-4);
}

/**
 * Test case: spring overshoot is preserved for continuous values and clamped per channel for
 * colors, which cannot represent components outside [0, 1].
 */
PAGX_TEST(PAGXSpringRuntimeTest, SpringEasingColorClampsOvershoot) {
  auto spring = MakeNormalizedSpring(0.5f);
  double overshootProgress = 0.27;
  auto eased = SpringEasingProgress(spring, overshootProgress);
  ASSERT_GT(eased, 1.0);

  pagx::KeyValue left = pagx::Color{0.0f, 0.0f, 0.0f, 1.0f, pagx::ColorSpace::SRGB};
  pagx::KeyValue right = pagx::Color{1.0f, 0.0f, 0.0f, 1.0f, pagx::ColorSpace::SRGB};
  auto color = std::get<pagx::Color>(pagx::EvaluateKeyframeSegmentWithSpring(
      left, right, overshootProgress, pagx::KeyframeInterpolationType::Spring, nullptr, nullptr,
      &spring));
  EXPECT_FLOAT_EQ(color.red, 1.0f);
  EXPECT_FLOAT_EQ(color.green, 0.0f);
  EXPECT_FLOAT_EQ(color.alpha, 1.0f);
}

/**
 * Test case: Spring overshoot on an alpha channel is clamped to [0, 1] at the runtime writer.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringRuntimeTest, SpringOvershootClampsAlpha) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);

  auto* animation = doc->makeNode<pagx::Animation>("a");
  animation->duration = 60;
  animation->frameRate = 60.0f;
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  animation->objects.push_back(object);

  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = "alpha";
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
  object->channels.push_back(channel);
  doc->animations.push_back(animation);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto timeline = scene->getAnimation("a");
  ASSERT_NE(timeline, nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_NE(tgfxLayer, nullptr);

  timeline->setCurrentTime(273000);
  timeline->apply();
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 1.0f);
}
#endif

/**
 * Test case: an invalid spring declaration still builds a scene and evaluates its channel as the
 * clamped linear fallback curve instead of the default normalized spring.
 */
PAGX_TEST(PAGXSpringRuntimeTest, InvalidSpringDeclarationEvaluatesAsLinearFallback) {
  const char* declarations[] = {
      "interpolation=\"spring\" springBounce=\"1.5\"",
      "interpolation=\"spring\" springBounce=\"0.2\" springModel=\"unknown-v9\""};
  for (size_t index = 0; index < 2; ++index) {
    auto doc = MakeSpringKey(declarations[index]);
    ASSERT_NE(doc, nullptr);
    EXPECT_FALSE(doc->errors.empty());
    auto* channel = FirstFloatChannel(doc);
    ASSERT_NE(channel, nullptr);
    ASSERT_FALSE(channel->keyframes.empty());
    EXPECT_FALSE(channel->keyframes[0].spring.isValid());
    auto scene = pagx::PAGScene::Make(doc);
    ASSERT_NE(scene, nullptr);
    EXPECT_NEAR(FloatChannelValueAt(channel, pagx::Frame{15}), 0.25f, 1.0e-5f);
    EXPECT_NEAR(FloatChannelValueAt(channel, pagx::Frame{30}), 0.5f, 1.0e-5f);
    EXPECT_NEAR(FloatChannelValueAt(channel, pagx::Frame{45}), 0.75f, 1.0e-5f);
    EXPECT_NEAR(FloatChannelValueAt(channel, pagx::Frame{60}), 1.0f, 1.0e-5f);
  }
}

/**
 * Test case: invalid spring declarations survive XML import, build a scene, and drive layer
 * bindings through PAGAnimation with clamped linear values instead of a spring curve.
 */
#ifdef PAG_TEST_ACCESS_PRIVATE
PAGX_TEST(PAGXSpringRuntimeTest, InvalidSpringDeclarationBindingFallsBackToLinear) {
  const std::string xml = R"PAGX(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="640" height="240">
  <Layer id="outOfRangeBounce">
    <Rectangle position="40,40" size="80,80"/>
    <Fill color="#4C8DFF"/>
  </Layer>
  <Layer id="unknownModel">
    <Rectangle position="40,40" size="80,80"/>
    <Fill color="#38C172"/>
  </Layer>
  <Animations>
    <Animation id="invalidSpringBinding" duration="60" frameRate="60" loop="once">
      <Object target="outOfRangeBounce">
        <Channel name="alpha" type="float">
          <Key time="0" value="0" interpolation="spring" springBounce="1.5"/>
          <Key time="60" value="1"/>
        </Channel>
      </Object>
      <Object target="unknownModel">
        <Channel name="x" type="float">
          <Key time="0" value="0" interpolation="spring" springBounce="0.2"
               springModel="unknown-v9"/>
          <Key time="60" value="100"/>
        </Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)PAGX";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(doc->errors.empty());
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_NE(animation, nullptr);
  EXPECT_EQ(animation->loop, pagx::LoopMode::Once);

  auto* alphaLayer = doc->findNode<pagx::Layer>("outOfRangeBounce");
  auto* xLayer = doc->findNode<pagx::Layer>("unknownModel");
  ASSERT_NE(alphaLayer, nullptr);
  ASSERT_NE(xLayer, nullptr);

  auto* alphaChannel = FindChannelInAnimation(animation, "outOfRangeBounce", "alpha");
  auto* xChannel = FindChannelInAnimation(animation, "unknownModel", "x");
  ASSERT_NE(alphaChannel, nullptr);
  ASSERT_NE(xChannel, nullptr);
  ASSERT_FALSE(alphaChannel->keyframes.empty());
  ASSERT_FALSE(xChannel->keyframes.empty());
  EXPECT_FALSE(alphaChannel->keyframes[0].spring.isValid());
  EXPECT_FALSE(xChannel->keyframes[0].spring.isValid());
  ASSERT_NE(pagx::detail::SpringRawMetadataAccess::GetKeyframeRaw(
                doc.get(), alphaChannel, alphaChannel->keyframes[0].time,
                alphaChannel->keyframes[0].spring),
            nullptr);
  ASSERT_NE(pagx::detail::SpringRawMetadataAccess::GetKeyframeRaw(
                doc.get(), xChannel, xChannel->keyframes[0].time, xChannel->keyframes[0].spring),
            nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto timeline = scene->getAnimation("invalidSpringBinding");
  ASSERT_NE(timeline, nullptr);
  ASSERT_EQ(timeline->duration(), 1'000'000);
  auto* binding = scene->mutableBinding();
  ASSERT_NE(binding, nullptr);

  timeline->setCurrentTime(250'000);
  timeline->apply();
  float alphaAt15 = ReadLayerChannelFloat(binding, alphaLayer, "alpha");
  float xAt15 = ReadLayerChannelFloat(binding, xLayer, "x");
  EXPECT_NEAR(alphaAt15, 0.25f, 1.0e-5f);
  EXPECT_NEAR(xAt15, 25.0f, 1.0e-4f);
  EXPECT_NEAR(
      alphaAt15,
      pagx::EvaluateKeyframeSequence<float>(alphaChannel->keyframes, 15.0, false, 60.0f, false),
      1.0e-5f);
  EXPECT_NEAR(xAt15,
              pagx::EvaluateKeyframeSequence<float>(xChannel->keyframes, 15.0, false, 60.0f, false),
              1.0e-4f);
  EXPECT_GT(std::fabs(alphaAt15 - static_cast<float>(NormalizedSpringProgress(0.0f, 0.25))), 0.1f);
  EXPECT_GT(std::fabs(xAt15 - static_cast<float>(100.0 * NormalizedSpringProgress(0.2f, 0.25))),
            1.0f);

  timeline->setCurrentTime(500'000);
  timeline->apply();
  EXPECT_NEAR(ReadLayerChannelFloat(binding, alphaLayer, "alpha"), 0.5f, 1.0e-5f);
  EXPECT_NEAR(ReadLayerChannelFloat(binding, xLayer, "x"), 50.0f, 1.0e-4f);

  timeline->setCurrentTime(750'000);
  timeline->apply();
  EXPECT_NEAR(ReadLayerChannelFloat(binding, alphaLayer, "alpha"), 0.75f, 1.0e-5f);
  EXPECT_NEAR(ReadLayerChannelFloat(binding, xLayer, "x"), 75.0f, 1.0e-4f);

  timeline->setCurrentTime(1'000'000);
  timeline->apply();
  EXPECT_NEAR(ReadLayerChannelFloat(binding, alphaLayer, "alpha"), 1.0f, 1.0e-5f);
  EXPECT_NEAR(ReadLayerChannelFloat(binding, xLayer, "x"), 100.0f, 1.0e-4f);
  EXPECT_NEAR(
      pagx::EvaluateKeyframeSequence<float>(alphaChannel->keyframes, 60.0, false, 60.0f, false),
      1.0f, 1.0e-5f);
  EXPECT_EQ(timeline->currentTime(), 1'000'000);

  timeline->setCurrentTime(1'500'000);
  timeline->apply();
  EXPECT_NEAR(ReadLayerChannelFloat(binding, alphaLayer, "alpha"), 1.0f, 1.0e-5f);
  EXPECT_NEAR(ReadLayerChannelFloat(binding, xLayer, "x"), 100.0f, 1.0e-4f);
  EXPECT_EQ(timeline->currentTime(), 1'000'000);

  timeline->setCurrentTime(0);
  timeline->apply();
  EXPECT_TRUE(timeline->advance(250'000));
  timeline->apply();
  EXPECT_NEAR(ReadLayerChannelFloat(binding, alphaLayer, "alpha"), 0.25f, 1.0e-5f);
  EXPECT_NEAR(ReadLayerChannelFloat(binding, xLayer, "x"), 25.0f, 1.0e-4f);
  EXPECT_TRUE(timeline->advance(750'000));
  timeline->apply();
  EXPECT_NEAR(ReadLayerChannelFloat(binding, alphaLayer, "alpha"), 1.0f, 1.0e-5f);
  EXPECT_NEAR(ReadLayerChannelFloat(binding, xLayer, "x"), 100.0f, 1.0e-4f);
  EXPECT_EQ(timeline->currentTime(), 1'000'000);
  EXPECT_FALSE(timeline->advance(500'000));
  timeline->apply();
  EXPECT_NEAR(ReadLayerChannelFloat(binding, alphaLayer, "alpha"), 1.0f, 1.0e-5f);
  EXPECT_NEAR(ReadLayerChannelFloat(binding, xLayer, "x"), 100.0f, 1.0e-4f);
  EXPECT_EQ(timeline->currentTime(), 1'000'000);

  auto nanDoc = pagx::PAGXDocument::Make(100, 100);
  auto* nanLayer = nanDoc->makeNode<pagx::Layer>("nanLayer");
  nanDoc->layers.push_back(nanLayer);
  auto* nanAnimation = nanDoc->makeNode<pagx::Animation>("nanAnimation");
  nanAnimation->duration = 60;
  nanAnimation->frameRate = 60.0f;
  nanAnimation->loop = pagx::LoopMode::Once;
  nanDoc->animations.push_back(nanAnimation);
  auto* object = nanDoc->makeNode<pagx::AnimationObject>();
  object->target = "nanLayer";
  nanAnimation->objects.push_back(object);
  auto* nanChannel = nanDoc->makeNode<pagx::TypedChannel<float>>();
  nanChannel->name = "x";
  auto nanSpring = MakeNormalizedSpring(0.2f);
  nanSpring.bounce = std::numeric_limits<float>::quiet_NaN();
  EXPECT_FALSE(nanSpring.isValid());
  nanChannel->keyframes.push_back(MakeSpringFloatKey(0, 0.0f, nanSpring));
  pagx::Keyframe<float> nanEnd = {};
  nanEnd.time = 60;
  nanEnd.value = 100.0f;
  nanEnd.interpolation = pagx::KeyframeInterpolationType::Linear;
  nanChannel->keyframes.push_back(nanEnd);
  object->channels.push_back(nanChannel);

  auto nanScene = pagx::PAGScene::Make(nanDoc);
  ASSERT_NE(nanScene, nullptr);
  auto nanTimeline = nanScene->getAnimation("nanAnimation");
  ASSERT_NE(nanTimeline, nullptr);
  auto* nanBinding = nanScene->mutableBinding();
  ASSERT_NE(nanBinding, nullptr);

  nanTimeline->setCurrentTime(250'000);
  nanTimeline->apply();
  EXPECT_NEAR(ReadLayerChannelFloat(nanBinding, nanLayer, "x"), 25.0f, 1.0e-4f);
  nanTimeline->setCurrentTime(1'000'000);
  nanTimeline->apply();
  EXPECT_NEAR(ReadLayerChannelFloat(nanBinding, nanLayer, "x"), 100.0f, 1.0e-4f);
  EXPECT_EQ(nanTimeline->currentTime(), 1'000'000);
}
#endif

/**
 * Test case: the public Channel entry points keep their original frame and microsecond
 * semantics, while the internal evaluation helpers normalize a non-positive or non-finite frame
 * rate to 60 fps and honor trailing spring tail suppression.
 */
PAGX_TEST(PAGXSpringRuntimeTest, ChannelFrameRateAndTrailingTailSemantics) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = "x";
  auto spring = MakePhysicalSpring(100.0f, 5.0f, 1.0f);
  channel->keyframes.push_back(MakeSpringFloatKey(0, 50.0f, spring));
  pagx::Keyframe<float> end = {};
  end.time = 60;
  end.value = 150.0f;
  end.interpolation = pagx::KeyframeInterpolationType::Linear;
  channel->keyframes.push_back(end);

  float atDefaultRate = std::get<float>(channel->evaluateAt(pagx::Frame{30}));
  EXPECT_FLOAT_EQ(
      std::get<float>(pagx::detail::EvaluateChannelAtFrame(channel, pagx::Frame{30}, 60.0f, true)),
      atDefaultRate);
  EXPECT_FLOAT_EQ(
      std::get<float>(pagx::detail::EvaluateChannelAtFrame(channel, pagx::Frame{30}, 0.0f, true)),
      atDefaultRate);
  EXPECT_FLOAT_EQ(
      std::get<float>(pagx::detail::EvaluateChannelAtFrame(channel, pagx::Frame{30}, -30.0f, true)),
      atDefaultRate);
  EXPECT_FLOAT_EQ(std::get<float>(pagx::detail::EvaluateChannelAtFrame(
                      channel, pagx::Frame{30}, std::numeric_limits<float>::quiet_NaN(), true)),
                  atDefaultRate);

  float byTime = std::get<float>(channel->evaluateAt(int64_t{500'000}, 60.0f));
  EXPECT_FLOAT_EQ(byTime, atDefaultRate);
  EXPECT_FLOAT_EQ(
      std::get<float>(pagx::detail::EvaluateChannelAtTime(channel, int64_t{500'000}, 60.0f, true)),
      byTime);
  EXPECT_FLOAT_EQ(
      std::get<float>(pagx::detail::EvaluateChannelAtTime(channel, int64_t{500'000}, 0.0f, true)),
      byTime);
  EXPECT_FLOAT_EQ(
      std::get<float>(pagx::detail::EvaluateChannelAtTime(channel, int64_t{500'000}, -30.0f, true)),
      byTime);
  EXPECT_FLOAT_EQ(std::get<float>(pagx::detail::EvaluateChannelAtTime(
                      channel, int64_t{500'000}, std::numeric_limits<float>::quiet_NaN(), true)),
                  byTime);

  EXPECT_FLOAT_EQ(std::get<float>(channel->evaluateAt(int64_t{500'000}, 0.0f)), 50.0f);
  EXPECT_FLOAT_EQ(std::get<float>(channel->evaluateAt(int64_t{500'000}, -30.0f)), 50.0f);
  EXPECT_FLOAT_EQ(std::get<float>(channel->evaluateAt(int64_t{500'000},
                                                      std::numeric_limits<float>::quiet_NaN())),
                  50.0f);

  EXPECT_NEAR(std::get<float>(channel->evaluateAt(pagx::Frame{60})), 158.4776f, 1.0e-3f);
  EXPECT_FLOAT_EQ(
      std::get<float>(pagx::detail::EvaluateChannelAtFrame(channel, pagx::Frame{60}, 60.0f, false)),
      150.0f);
  EXPECT_FLOAT_EQ(
      std::get<float>(pagx::detail::EvaluateChannelAtFrame(channel, pagx::Frame{90}, 60.0f, false)),
      150.0f);
  EXPECT_NEAR(
      std::get<float>(pagx::detail::EvaluateChannelAtFrame(channel, pagx::Frame{90}, 60.0f, true)),
      150.3241f, 1.0e-3f);
  EXPECT_FLOAT_EQ(std::get<float>(pagx::detail::EvaluateChannelAtTime(channel, int64_t{1'000'000},
                                                                      60.0f, false)),
                  150.0f);
  EXPECT_FLOAT_EQ(std::get<float>(pagx::detail::EvaluateChannelAtTime(channel, int64_t{1'500'000},
                                                                      60.0f, false)),
                  150.0f);
  float tailByTime = std::get<float>(
      pagx::detail::EvaluateChannelAtTime(channel, int64_t{1'500'000}, 60.0f, true));
  EXPECT_NEAR(tailByTime, 150.3241f, 1.0e-3f);
  EXPECT_FLOAT_EQ(
      std::get<float>(pagx::detail::EvaluateChannelAtTime(channel, int64_t{1'500'000}, 0.0f, true)),
      tailByTime);
  EXPECT_GT(tailByTime, 150.0f);
}

/**
 * Test case: PAGAnimation duration uses the normalized frame rate so a non-positive or non-finite
 * authored frame rate falls back to 60 fps while frameRate() still reports the authored value.
 */
PAGX_TEST(PAGXSpringRuntimeTest, AnimationDurationNormalizesInvalidFrameRate) {
  const float invalidRates[] = {0.0f, -30.0f, std::numeric_limits<float>::quiet_NaN(),
                                std::numeric_limits<float>::infinity()};
  for (float rate : invalidRates) {
    auto doc = pagx::PAGXDocument::Make(100, 100);
    auto* layer = doc->makeNode<pagx::Layer>("L");
    doc->layers.push_back(layer);
    auto* animation = doc->makeNode<pagx::Animation>("a");
    animation->duration = 60;
    animation->frameRate = rate;
    doc->animations.push_back(animation);

    auto scene = pagx::PAGScene::Make(doc);
    ASSERT_NE(scene, nullptr);
    auto timeline = scene->getAnimation("a");
    ASSERT_NE(timeline, nullptr);
    EXPECT_EQ(timeline->duration(), 1'000'000);
    EXPECT_EQ(timeline->playbackPeriod(), 1'000'000);
    if (std::isnan(rate)) {
      EXPECT_TRUE(std::isnan(timeline->frameRate()));
    } else if (std::isinf(rate)) {
      EXPECT_TRUE(std::isinf(timeline->frameRate()));
    } else {
      EXPECT_FLOAT_EQ(timeline->frameRate(), rate);
    }
  }
}

}  // namespace pag
