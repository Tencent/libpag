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
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <algorithm>
#include <cmath>
#include "pagx/runtime/BezierEasing.h"
#include "pagx/runtime/EasingMath.h"
#include "pagx/runtime/KeyframeEvaluator.h"

namespace pagx {

namespace {

// Bounce 1 maps to a damping ratio of zero, whose normalized frequency never settles. Keep the
// normalized response finite by flooring the damping ratio.
constexpr double MIN_NORMALIZED_SPRING_DAMPING_RATIO = 0.05;

double ClampBounce(float bounce) {
  if (!std::isfinite(bounce)) {
    return 0.0;
  }
  return std::clamp(static_cast<double>(bounce), static_cast<double>(MinSpringBounce),
                    static_cast<double>(MaxSpringBounce));
}

// Clamps spring progress to [0, 1] and maps NaN to 0 so non-finite input never reaches the step
// response.
double ClampSpringProgress(double progress) {
  if (std::isnan(progress)) {
    return 0.0;
  }
  return std::clamp(progress, 0.0, 1.0);
}

// Evaluates a spring over clamped progress. Invalid springs, unknown models, non-positive or
// non-finite physical durations, and invalid physical parameters fall back to the clamped linear
// progress so malformed input stays finite and monotonic.
double SolveSpringEasing(const SpringEasing& spring, double progress,
                         double segmentDurationSeconds) {
  if (progress <= 0.0) {
    return 0.0;
  }
  if (!spring.isValid()) {
    return progress;
  }
  if (spring.model == SpringEasingModel::PhysicalV1) {
    if (progress >= 1.0) {
      return 1.0;
    }
    if (!std::isfinite(segmentDurationSeconds) || segmentDurationSeconds <= 0.0) {
      return progress;
    }
    SpringParameters parameters = {spring.stiffness, spring.damping, spring.mass};
    auto value = EvaluatePhysicalSpring(parameters, progress * segmentDurationSeconds);
    if (!value.has_value()) {
      return progress;
    }
    return *value;
  }
  if (spring.model != SpringEasingModel::NormalizedV1) {
    return progress;
  }
  if (progress >= 1.0) {
    return 1.0;
  }
  double zeta = std::max(1.0 - ClampBounce(spring.bounce), MIN_NORMALIZED_SPRING_DAMPING_RATIO);
  // Unit stiffness and mass with damping 2 * zeta evaluate the normalized model for this ratio.
  SpringParameters parameters = {1.0, 2.0 * zeta, 1.0};
  auto value = EvaluateTimeSpring(parameters, progress);
  if (!value.has_value()) {
    return progress;
  }
  return *value;
}

}  // namespace

double EvaluateKeyframeInterpolationProgress(KeyframeInterpolationType interpolation,
                                             const Point& bezierOut, const Point& bezierIn,
                                             const SpringEasing& spring, double progress,
                                             double segmentDurationSeconds) {
  if (std::isnan(progress)) {
    return 0.0;
  }
  switch (interpolation) {
    case KeyframeInterpolationType::None:
    case KeyframeInterpolationType::Hold:
      return progress >= 1.0 ? 1.0 : 0.0;
    case KeyframeInterpolationType::Linear:
      return progress;
    case KeyframeInterpolationType::Bezier:
      return SolveBezierEasing(bezierOut.x, bezierOut.y, bezierIn.x, bezierIn.y, progress);
    case KeyframeInterpolationType::Spring: {
      double clampedProgress = ClampSpringProgress(progress);
      return SolveSpringEasing(spring, clampedProgress, segmentDurationSeconds);
    }
  }
  return progress;
}

std::optional<double> EvaluateSpringSettleDurationSeconds(const SpringEasing& spring) {
  if (!spring.isValid()) {
    return std::nullopt;
  }
  if (spring.model == SpringEasingModel::NormalizedV1) {
    return 0.0;
  }
  if (spring.model != SpringEasingModel::PhysicalV1) {
    return std::nullopt;
  }
  SpringParameters parameters = {spring.stiffness, spring.damping, spring.mass};
  return SpringSettleDurationSeconds(parameters);
}

}  // namespace pagx
