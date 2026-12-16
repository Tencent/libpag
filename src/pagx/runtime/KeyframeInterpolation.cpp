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
#include <limits>
#include "pagx/runtime/BezierEasing.h"
#include "pagx/runtime/EasingMath.h"
#include "pagx/runtime/KeyframeEvaluator.h"

namespace pagx {

namespace {

// normalized-v1 models the segment as the step response of a second-order system whose duration
// is one normalized time unit. The natural frequency is derived from the damping ratio so that
// the response envelope reaches 0.1% of the step at the end of the segment. The public Time and
// settle entries use the same tolerance.
constexpr double SPRING_SETTLE_TOLERANCE = 1.0e-3;

// The underdamped and overdamped closed forms have removable singularities at zeta == 1.
// Within this band the critical response is used so float inputs close to critical cannot
// amplify the 1 / sqrt(1 - zeta^2) term.
constexpr double NEAR_CRITICAL_DAMPING_RATIO = 1.0e-4;

// Distance from critical damping over which the normalized envelope frequency and the step
// response blend to the exact regime. Smoothstep weights zero at the near-critical band edge and
// one at this outer edge keep both quantities C1 continuous across the transition.
constexpr double CRITICAL_TRANSITION_DISTANCE = 0.05;

// The overdamped response uses the cosh/sinh form below this argument and separated slow/fast
// exponential modes above it. cosh(20) and sinh(20) stay well inside the double range.
constexpr double OVERDAMPED_EXPONENTIAL_SPLIT = 20.0;

// zeta * zeta overflows for zeta above sqrt(DBL_MAX); at this scale sqrt(zeta^2 - 1) already
// rounds to zeta, so the root reuses zeta directly.
constexpr double OVERDAMPED_ROOT_IDENTITY_LIMIT = 1.0e150;

// Bounce 1 maps to a damping ratio of zero, which never settles. Keep the response finite by
// flooring the damping ratio.
constexpr double MIN_SPRING_DAMPING_RATIO = 0.05;

bool IsNearCriticalDamping(double zeta) {
  return std::fabs(zeta - 1.0) <= NEAR_CRITICAL_DAMPING_RATIO;
}

double CriticalTransitionWeight(double zeta) {
  double distance = std::fabs(zeta - 1.0);
  if (IsNearCriticalDamping(zeta)) {
    return 0.0;
  }
  if (distance >= CRITICAL_TRANSITION_DISTANCE) {
    return 1.0;
  }
  double u = (distance - NEAR_CRITICAL_DAMPING_RATIO) /
             (CRITICAL_TRANSITION_DISTANCE - NEAR_CRITICAL_DAMPING_RATIO);
  return u * u * (3.0 - 2.0 * u);
}

// sqrt(k) * sqrt(m) and sqrt(k) / sqrt(m) avoid overflowing k * m for large proportional
// stiffness and mass.
double SpringDampingRatio(double stiffness, double damping, double mass) {
  double sqrtStiffness = std::sqrt(stiffness);
  double sqrtMass = std::sqrt(mass);
  return (damping / 2.0) / (sqrtStiffness * sqrtMass);
}

double SpringNaturalFrequency(double stiffness, double mass) {
  return std::sqrt(stiffness) / std::sqrt(mass);
}

double OverdampedRoot(double zeta) {
  if (zeta >= OVERDAMPED_ROOT_IDENTITY_LIMIT) {
    return zeta;
  }
  return std::sqrt((zeta - 1.0) * (zeta + 1.0));
}

double OverdampedSlowRoot(double zeta, double overdamped) {
  double sum = zeta + overdamped;
  if (!std::isfinite(sum)) {
    return 0.5 / zeta;
  }
  return 1.0 / sum;
}

// sin(x) / x with a Taylor series near zero so the underdamped form stays finite at critical.
double Sinc(double x) {
  if (std::fabs(x) < 1.0e-4) {
    double x2 = x * x;
    return 1.0 - x2 / 6.0 + x2 * x2 / 120.0;
  }
  return std::sin(x) / x;
}

// sinh(x) / x with a Taylor series near zero so the overdamped form stays finite at critical.
double Sinhc(double x) {
  if (std::fabs(x) < 1.0e-4) {
    double x2 = x * x;
    return 1.0 + x2 / 6.0 + x2 * x2 / 120.0;
  }
  return std::sinh(x) / x;
}

double ClampBounce(float bounce) {
  if (!std::isfinite(bounce)) {
    return 0.0;
  }
  return std::clamp(static_cast<double>(bounce), static_cast<double>(MinSpringBounce),
                    static_cast<double>(MaxSpringBounce));
}

// Solves (1 + tau) * e^(-tau) = tolerance for the critical-damping settle time.
double CriticalSettleFrequency() {
  double low = 0.0;
  double high = 1.0;
  while ((1.0 + high) * std::exp(-high) > SPRING_SETTLE_TOLERANCE) {
    high *= 2.0;
  }
  for (int i = 0; i < 80; ++i) {
    double mid = (low + high) * 0.5;
    if ((1.0 + mid) * std::exp(-mid) > SPRING_SETTLE_TOLERANCE) {
      low = mid;
    } else {
      high = mid;
    }
  }
  return (low + high) * 0.5;
}

double ExactNormalizedSpringFrequency(double zeta) {
  if (zeta < 1.0) {
    double damped = std::sqrt((1.0 - zeta) * (1.0 + zeta));
    return std::log(1.0 / (SPRING_SETTLE_TOLERANCE * damped)) / zeta;
  }
  double overdamped = OverdampedRoot(zeta);
  double slow = OverdampedSlowRoot(zeta, overdamped);
  double amplitude = 0.5 * (1.0 + zeta / overdamped);
  return std::log(amplitude / SPRING_SETTLE_TOLERANCE) / slow;
}

// Returns the normalized frequency at which the response envelope reaches the settle tolerance at
// a normalized time of one. Undamped springs never settle and return positive infinity.
double NormalizedSpringFrequency(double zeta) {
  if (!(zeta > 0.0)) {
    return std::numeric_limits<double>::infinity();
  }
  double weight = CriticalTransitionWeight(zeta);
  if (weight <= 0.0) {
    return CriticalSettleFrequency();
  }
  double exact = ExactNormalizedSpringFrequency(zeta);
  if (weight >= 1.0) {
    return exact;
  }
  double critical = CriticalSettleFrequency();
  return critical + (exact - critical) * weight;
}

double CriticalResponse(double omegaTime) {
  double decay = std::exp(-omegaTime);
  return 1.0 - decay * (1.0 + omegaTime);
}

double UnderdampedResponse(double zeta, double omegaTime) {
  double damped = std::sqrt((1.0 - zeta) * (1.0 + zeta));
  double x = damped * omegaTime;
  double decay = std::exp(-zeta * omegaTime);
  return 1.0 - decay * (std::cos(x) + zeta * Sinc(x) * omegaTime);
}

double OverdampedResponse(double zeta, double omegaTime) {
  double overdamped = OverdampedRoot(zeta);
  double x = overdamped * omegaTime;
  if (x < OVERDAMPED_EXPONENTIAL_SPLIT) {
    double decay = std::exp(-zeta * omegaTime);
    return 1.0 - decay * (std::cosh(x) + zeta * Sinhc(x) * omegaTime);
  }
  double slow = OverdampedSlowRoot(zeta, overdamped);
  double fast = zeta + overdamped;
  double slowDecay = std::exp(-slow * omegaTime);
  double fastDecay = std::exp(-fast * omegaTime);
  double slowCoefficient = 0.5 * (1.0 + zeta / overdamped);
  double fastCoefficient = -0.5 * slow / overdamped;
  return 1.0 - (slowCoefficient * slowDecay + fastCoefficient * fastDecay);
}

// Unit step response. For normalized springs time is the normalized segment position in [0, 1];
// for physical springs it is elapsed seconds. The critical response is exact inside the
// near-critical band and blends smoothly to the analytic regime across the transition.
double SpringStepResponse(double zeta, double omega, double time) {
  if (time <= 0.0) {
    return 0.0;
  }
  double omegaTime = omega * time;
  if (!std::isfinite(omegaTime)) {
    return zeta > 0.0 ? 1.0 : 0.0;
  }
  double weight = CriticalTransitionWeight(zeta);
  if (weight <= 0.0) {
    return CriticalResponse(omegaTime);
  }
  double exact =
      zeta < 1.0 ? UnderdampedResponse(zeta, omegaTime) : OverdampedResponse(zeta, omegaTime);
  if (weight >= 1.0) {
    return exact;
  }
  double critical = CriticalResponse(omegaTime);
  return critical + (exact - critical) * weight;
}

double SolveNormalizedSpringEasing(double zeta, double progress) {
  if (progress <= 0.0) {
    return 0.0;
  }
  if (progress >= 1.0) {
    return 1.0;
  }
  double omega = NormalizedSpringFrequency(zeta);
  if (!std::isfinite(omega) || omega <= 0.0) {
    return progress;
  }
  double value = SpringStepResponse(zeta, omega, progress);
  return std::isfinite(value) ? value : progress;
}

// physical-v1 keeps the authored time base: progress is scaled by the segment duration in seconds,
// mass and stiffness set the natural frequency, and damping sets the damping ratio.
double SolveSpringEasing(const SpringEasing& spring, double progress,
                         double segmentDurationSeconds) {
  if (progress <= 0.0) {
    return 0.0;
  }
  if (spring.model == SpringEasingModel::PhysicalV1) {
    double stiffness = spring.stiffness;
    double damping = spring.damping;
    double mass = spring.mass;
    if (!std::isfinite(stiffness) || !std::isfinite(damping) || !std::isfinite(mass) ||
        stiffness <= 0.0 || damping < 0.0 || mass <= 0.0) {
      return progress;
    }
    double zeta = SpringDampingRatio(stiffness, damping, mass);
    if (!std::isfinite(zeta)) {
      return progress;
    }
    // Non-finite durations are invalid input, not a missing time base; keep the result finite.
    if (!std::isfinite(segmentDurationSeconds)) {
      return progress;
    }
    if (segmentDurationSeconds <= 0.0) {
      // No time base was supplied; keep the damping ratio but use the normalized time scale.
      return SolveNormalizedSpringEasing(std::max(zeta, MIN_SPRING_DAMPING_RATIO), progress);
    }
    if (progress >= 1.0) {
      return 1.0;
    }
    double omega = SpringNaturalFrequency(stiffness, mass);
    if (!std::isfinite(omega) || omega <= 0.0) {
      return progress;
    }
    double value = SpringStepResponse(zeta, omega, progress * segmentDurationSeconds);
    return std::isfinite(value) ? value : progress;
  }
  if (progress >= 1.0) {
    return 1.0;
  }
  double zeta = std::max(1.0 - ClampBounce(spring.bounce), MIN_SPRING_DAMPING_RATIO);
  return SolveNormalizedSpringEasing(zeta, progress);
}

}  // namespace

double EvaluateKeyframeInterpolationProgress(KeyframeInterpolationType interpolation,
                                             const Point& bezierOut, const Point& bezierIn,
                                             const SpringEasing& spring, double progress,
                                             double segmentDurationSeconds) {
  switch (interpolation) {
    case KeyframeInterpolationType::None:
    case KeyframeInterpolationType::Hold:
      return 0.0;
    case KeyframeInterpolationType::Linear:
      return progress;
    case KeyframeInterpolationType::Bezier:
      return SolveBezierEasing(bezierOut.x, bezierOut.y, bezierIn.x, bezierIn.y, progress);
    case KeyframeInterpolationType::Spring:
      return SolveSpringEasing(spring, progress, segmentDurationSeconds);
  }
  return progress;
}

double EvaluateSpringSettleDurationSeconds(const SpringEasing& spring) {
  if (spring.model != SpringEasingModel::PhysicalV1) {
    return 0.0;
  }
  double stiffness = spring.stiffness;
  double damping = spring.damping;
  double mass = spring.mass;
  if (!std::isfinite(stiffness) || !std::isfinite(damping) || !std::isfinite(mass) ||
      stiffness <= 0.0 || damping < 0.0 || mass <= 0.0) {
    return 0.0;
  }
  double zeta = SpringDampingRatio(stiffness, damping, mass);
  double omega = SpringNaturalFrequency(stiffness, mass);
  if (!std::isfinite(zeta) || !std::isfinite(omega) || omega <= 0.0) {
    return 0.0;
  }
  if (zeta <= 0.0) {
    return std::numeric_limits<double>::infinity();
  }
  return NormalizedSpringFrequency(zeta) / omega;
}

double SolveCubicBezierEasing(double p1x, double p1y, double p2x, double p2y, double progress) {
  return SolveBezierEasing(p1x, p1y, p2x, p2y, progress);
}

std::optional<double> EvaluatePhysicalSpring(const SpringParameters& spring,
                                             double elapsedSeconds) {
  if (!std::isfinite(spring.stiffness) || !std::isfinite(spring.damping) ||
      !std::isfinite(spring.mass) || spring.stiffness <= 0.0 || spring.mass <= 0.0 ||
      spring.damping < 0.0 || !std::isfinite(elapsedSeconds)) {
    return std::nullopt;
  }
  if (elapsedSeconds <= 0.0) {
    return 0.0;
  }
  double zeta = SpringDampingRatio(spring.stiffness, spring.damping, spring.mass);
  double omega = SpringNaturalFrequency(spring.stiffness, spring.mass);
  if (!std::isfinite(zeta) || !std::isfinite(omega) || omega <= 0.0) {
    return std::nullopt;
  }
  double value = SpringStepResponse(zeta, omega, elapsedSeconds);
  if (!std::isfinite(value)) {
    return std::nullopt;
  }
  return value;
}

std::optional<double> EvaluateTimeSpring(const SpringParameters& spring, double progress) {
  if (!std::isfinite(spring.stiffness) || !std::isfinite(spring.damping) ||
      !std::isfinite(spring.mass) || spring.stiffness <= 0.0 || spring.mass <= 0.0 ||
      spring.damping <= 0.0 || !std::isfinite(progress)) {
    return std::nullopt;
  }
  if (progress <= 0.0) {
    return 0.0;
  }
  if (progress >= 1.0) {
    return 1.0;
  }
  double zeta = SpringDampingRatio(spring.stiffness, spring.damping, spring.mass);
  if (!std::isfinite(zeta) || zeta <= 0.0) {
    return std::nullopt;
  }
  double omega = NormalizedSpringFrequency(zeta);
  if (!std::isfinite(omega) || omega <= 0.0) {
    return std::nullopt;
  }
  double value = SpringStepResponse(zeta, omega, progress);
  if (!std::isfinite(value)) {
    return std::nullopt;
  }
  return value;
}

std::optional<double> SpringSettleDurationSeconds(const SpringParameters& spring) {
  if (!std::isfinite(spring.stiffness) || !std::isfinite(spring.damping) ||
      !std::isfinite(spring.mass) || spring.stiffness <= 0.0 || spring.mass <= 0.0 ||
      spring.damping <= 0.0) {
    return std::nullopt;
  }
  double zeta = SpringDampingRatio(spring.stiffness, spring.damping, spring.mass);
  double omega = SpringNaturalFrequency(spring.stiffness, spring.mass);
  if (!std::isfinite(zeta) || !std::isfinite(omega) || zeta <= 0.0 || omega <= 0.0) {
    return std::nullopt;
  }
  double normalized = NormalizedSpringFrequency(zeta);
  if (!std::isfinite(normalized) || normalized <= 0.0) {
    return std::nullopt;
  }
  return normalized / omega;
}

}  // namespace pagx
