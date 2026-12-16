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

#pragma once

#include <optional>

namespace pagx {

/**
 * Cubic-bezier easing progress with implicit endpoints (0,0) and (1,1). Control points are used as
 * authored: x values outside [0,1] are not clamped, so existing documents keep their original
 * evaluation; y values outside [0,1] express overshoot and the returned value is not clamped.
 * Input progress outside [0,1] returns the curve endpoints.
 */
double SolveCubicBezierEasing(double p1x, double p1y, double p2x, double p2y, double progress);

/**
 * Physical spring parameters. The damping ratio is c / (2 * sqrt(k * m)) and the natural frequency
 * is sqrt(k / m); no bounce conversion is applied.
 */
struct SpringParameters {
  double stiffness = 0.0;
  double damping = 0.0;
  double mass = 0.0;
};

/**
 * Physical spring progress at elapsedSeconds from a zero-velocity start. Values beyond the
 * keyframe interval are allowed so callers can keep the tail. Returns std::nullopt when the
 * parameters or time are not finite, or when stiffness/mass are not positive or damping is
 * negative.
 */
std::optional<double> EvaluatePhysicalSpring(const SpringParameters& spring, double elapsedSeconds);

/**
 * Time spring progress for a normalized interval position in [0,1]. The curve is the physical
 * response scaled so its envelope reaches 0.1% of the step at progress 1; the normalization blends
 * smoothly through critical damping so nearby damping ratios stay continuous. The endpoint is
 * exactly 1. The shape depends on the damping ratio only, so the same parameters produce the same
 * progress for intervals of different durations. Returns std::nullopt for invalid parameters;
 * stiffness and mass must be positive and damping must be positive.
 */
std::optional<double> EvaluateTimeSpring(const SpringParameters& spring, double progress);

/**
 * Time in seconds after which the spring response envelope reaches 0.1% of the step. Uses the same
 * tolerance and critical transition as EvaluateTimeSpring. Returns std::nullopt for invalid
 * parameters; stiffness and mass must be positive and damping must be positive.
 */
std::optional<double> SpringSettleDurationSeconds(const SpringParameters& spring);

}  // namespace pagx
