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
#include "pagx/runtime/EasingMath.h"

namespace pagx {

namespace {

// normalized-v1 models the segment as the step response of a second-order system whose duration
// is one normalized time unit. The natural frequency is derived from the damping ratio so that
// the response envelope reaches 0.1% of the step at the end of the segment. The public Time and
// settle entries use the same tolerance.
constexpr double SPRING_SETTLE_TOLERANCE = 1.0e-3;

// Root of (1 + tau) * e^(-tau) = SPRING_SETTLE_TOLERANCE, the settle time of a critically damped
// response in radians. Precomputed so normalization does not solve it on every call.
constexpr double CRITICAL_SETTLE_FREQUENCY = 9.233413476451585;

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

bool IsValidSpringParameters(const SpringParameters& spring) {
  return std::isfinite(spring.stiffness) && std::isfinite(spring.damping) &&
         std::isfinite(spring.mass) && spring.stiffness > 0.0 && spring.mass > 0.0 &&
         spring.damping >= 0.0;
}

// sqrt(k) * sqrt(m) and sqrt(k) / sqrt(m) avoid overflowing k * m for large proportional
// stiffness and mass.
bool ComputeSpringDampingRatio(const SpringParameters& spring, double* zeta) {
  double sqrtStiffness = std::sqrt(spring.stiffness);
  double sqrtMass = std::sqrt(spring.mass);
  *zeta = (spring.damping / 2.0) / (sqrtStiffness * sqrtMass);
  return std::isfinite(*zeta);
}

bool ComputeSpringNaturalFrequency(const SpringParameters& spring, double* omega) {
  *omega = std::sqrt(spring.stiffness) / std::sqrt(spring.mass);
  return std::isfinite(*omega) && *omega > 0.0;
}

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
    return CRITICAL_SETTLE_FREQUENCY;
  }
  double exact = ExactNormalizedSpringFrequency(zeta);
  if (weight >= 1.0) {
    return exact;
  }
  return CRITICAL_SETTLE_FREQUENCY + (exact - CRITICAL_SETTLE_FREQUENCY) * weight;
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
  if (!std::isfinite(time)) {
    // NaN has no phase and maps to 0; +inf has settled only when the envelope decays.
    return time > 0.0 && zeta > 0.0 ? 1.0 : 0.0;
  }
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

}  // namespace

std::optional<double> EvaluatePhysicalSpring(const SpringParameters& spring,
                                             double elapsedSeconds) {
  if (!IsValidSpringParameters(spring) || !std::isfinite(elapsedSeconds)) {
    return std::nullopt;
  }
  if (elapsedSeconds <= 0.0) {
    return 0.0;
  }
  double zeta = 0.0;
  double omega = 0.0;
  if (!ComputeSpringDampingRatio(spring, &zeta) ||
      !ComputeSpringNaturalFrequency(spring, &omega)) {
    return std::nullopt;
  }
  double value = SpringStepResponse(zeta, omega, elapsedSeconds);
  if (!std::isfinite(value)) {
    return std::nullopt;
  }
  return value;
}

std::optional<double> EvaluateTimeSpring(const SpringParameters& spring, double progress) {
  if (!IsValidSpringParameters(spring) || spring.damping <= 0.0 || !std::isfinite(progress)) {
    return std::nullopt;
  }
  if (progress <= 0.0) {
    return 0.0;
  }
  if (progress >= 1.0) {
    return 1.0;
  }
  double zeta = 0.0;
  if (!ComputeSpringDampingRatio(spring, &zeta) || zeta <= 0.0) {
    return std::nullopt;
  }
  double normalized = NormalizedSpringFrequency(zeta);
  if (!std::isfinite(normalized) || normalized <= 0.0) {
    return std::nullopt;
  }
  double value = SpringStepResponse(zeta, normalized, progress);
  if (!std::isfinite(value)) {
    return std::nullopt;
  }
  return value;
}

std::optional<double> SpringSettleDurationSeconds(const SpringParameters& spring) {
  if (!IsValidSpringParameters(spring)) {
    return std::nullopt;
  }
  if (spring.damping == 0.0) {
    return std::numeric_limits<double>::infinity();
  }
  double zeta = 0.0;
  double omega = 0.0;
  if (!ComputeSpringDampingRatio(spring, &zeta) || zeta <= 0.0 ||
      !ComputeSpringNaturalFrequency(spring, &omega)) {
    return std::nullopt;
  }
  double normalized = NormalizedSpringFrequency(zeta);
  if (!std::isfinite(normalized) || normalized <= 0.0) {
    return std::nullopt;
  }
  return normalized / omega;
}

}  // namespace pagx
