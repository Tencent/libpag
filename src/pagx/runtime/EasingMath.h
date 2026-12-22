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
 * Physical spring parameters. The damping ratio is c / (2 * sqrt(k * m)) and the natural frequency
 * is sqrt(k / m); no bounce conversion is applied.
 */
struct SpringParameters {
  /**
   * Spring stiffness in force units per unit displacement. Must be positive and finite.
   */
  double stiffness = 0.0;

  /**
   * Viscous damping coefficient. Must be non-negative and finite; zero yields an undamped
   * oscillation.
   */
  double damping = 0.0;

  /**
   * Mass of the oscillating body. Must be positive and finite.
   */
  double mass = 0.0;
};

/**
 * Evaluates a physical spring's unit step response at elapsedSeconds from a zero-velocity start.
 * Values beyond the keyframe interval are allowed so callers can keep the tail. Damping may be
 * zero for an undamped oscillation.
 *
 * @param spring the physical spring parameters; stiffness and mass must be positive and damping
 *        non-negative.
 * @param elapsedSeconds elapsed time since the start of the step, in seconds; non-positive values
 *        return 0.
 * @return the spring progress, or std::nullopt when the parameters or elapsedSeconds are not
 *         finite or the parameters are out of range.
 */
std::optional<double> EvaluatePhysicalSpring(const SpringParameters& spring, double elapsedSeconds);

/**
 * Evaluates a time spring over a normalized interval position in [0,1]. The curve is the physical
 * response scaled so its envelope reaches 0.1% of the step at progress 1; the normalization blends
 * smoothly through critical damping so nearby damping ratios stay continuous. The endpoint is
 * exactly 1. The shape depends on the damping ratio only, so the same parameters produce the same
 * progress for intervals of different durations. Damping must be positive: an undamped spring has
 * no envelope that converges within the interval, so no normalized frequency exists for it.
 *
 * @param spring the physical spring parameters; stiffness and mass must be positive and damping
 *        must be positive.
 * @param progress normalized interval position. Values <= 0 return 0 and values >= 1 return 1;
 *        the input must be finite.
 * @return the spring progress, or std::nullopt for invalid parameters or non-finite progress.
 */
std::optional<double> EvaluateTimeSpring(const SpringParameters& spring, double progress);

/**
 * Returns the time in seconds after which the spring response envelope reaches 0.1% of the step.
 * Uses the same tolerance and critical transition as EvaluateTimeSpring. A valid undamped spring
 * (damping == 0) never settles and returns positive infinity.
 *
 * @param spring the physical spring parameters; stiffness and mass must be positive and damping
 *        must be non-negative.
 * @return the settle time in seconds, positive infinity for an undamped spring, or std::nullopt
 *         for invalid parameters.
 */
std::optional<double> SpringSettleDurationSeconds(const SpringParameters& spring);

}  // namespace pagx
