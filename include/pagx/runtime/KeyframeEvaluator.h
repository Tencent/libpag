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

#pragma once

#include <optional>
#include "pagx/nodes/KeyValue.h"
#include "pagx/nodes/Keyframe.h"
#include "pagx/types/Point.h"

namespace pagx {

/**
 * Evaluates the easing fraction of one keyframe segment. This is the shared easing entry used by
 * playback (EvaluateKeyframeSequence), EvaluateKeyframeSegmentWithSpring and state-machine
 * crossfades, so a curve cannot diverge between the canvas, the curve editor and exported frames.
 *
 * None and Hold return 0 before the segment end and 1 at progress >= 1. Linear returns progress
 * unchanged and may extrapolate outside [0, 1]. Bezier and Spring clamp progress to [0, 1]; their
 * result may lie outside [0, 1] to express overshoot. NaN progress returns 0 for every mode.
 * Spring falls back to the clamped linear progress when the spring is invalid, its model is
 * unknown, or a PhysicalV1 segment lacks a finite positive duration; NormalizedV1 derives its
 * damping ratio from the clamped bounce value.
 *
 * @param interpolation the interpolation mode from the segment's left keyframe.
 * @param bezierOut the outgoing bezier handle of the left keyframe.
 * @param bezierIn the incoming bezier handle of the right keyframe.
 * @param spring the spring parameters of the left keyframe.
 * @param progress the normalized position within the segment.
 * @param segmentDurationSeconds the segment length in seconds, used by physical springs. Values
 *        less than or equal to zero or non-finite make a physical spring fall back to the clamped
 *        linear progress.
 * @return the eased fraction used to interpolate the segment's values.
 */
double EvaluateKeyframeInterpolationProgress(KeyframeInterpolationType interpolation,
                                             const Point& bezierOut, const Point& bezierIn,
                                             const SpringEasing& spring, double progress,
                                             double segmentDurationSeconds = 0.0);

/**
 * Evaluates the interpolated value between two adjacent keyframes at a given point within their
 * span. The caller computes `progress = (framePosition - keyIn.time) / (keyOut.time - keyIn.time)`
 * and passes it in; this function only applies the interpolation behavior. None and Hold return
 * leftValue; Linear may extrapolate outside [0, 1]; Bezier clamps outside [0, 1] when both
 * handles are provided and falls back to Linear when either handle is null.
 *
 * Supported KeyValue types: float, bool, int, std::string, ImageRef, Color, Matrix, PAGImage,
 * Matrix3D.
 *
 * @param leftValue the value at keyIn.
 * @param rightValue the value at keyOut.
 * @param progress the normalized position within the segment.
 * @param interp the interpolation mode from keyIn.
 * @param bezierOut the outgoing bezier handle from keyIn, used when interp is Bezier; null falls
 *        back to linear interpolation for Bezier.
 * @param bezierIn the incoming bezier handle from keyOut, used when interp is Bezier; null falls
 *        back to linear interpolation for Bezier.
 * @return the interpolated KeyValue at the given position.
 */
KeyValue EvaluateKeyframeSegment(const KeyValue& leftValue, const KeyValue& rightValue,
                                 double progress, KeyframeInterpolationType interp,
                                 const Point* bezierOut = nullptr, const Point* bezierIn = nullptr);

/**
 * Evaluates the interpolated value between two adjacent keyframes with the full easing model,
 * including spring parameters and the segment duration used by physical springs. None and Hold
 * return leftValue for progress < 1 and rightValue for progress >= 1; Linear may extrapolate
 * outside [0, 1]. Bezier and Spring clamp progress to [0, 1], NaN progress maps to 0, and missing
 * Bezier handles are treated as zero handles. Spring falls back to the clamped linear progress
 * when the spring is invalid, its model is unknown, or a PhysicalV1 segment lacks a finite
 * positive duration; a null spring selects the default critically damped spring.
 *
 * @param leftValue the value at keyIn.
 * @param rightValue the value at keyOut.
 * @param progress the normalized position within the segment.
 * @param interp the interpolation mode from keyIn.
 * @param bezierOut the outgoing bezier handle from keyIn, used when interp is Bezier; null is
 *        treated as Point{}.
 * @param bezierIn the incoming bezier handle from keyOut, used when interp is Bezier; null is
 *        treated as Point{}.
 * @param spring the spring parameters from keyIn, used when interp is Spring; null selects the
 *        default critically damped spring.
 * @param segmentDurationSeconds the segment length in seconds, used by physical springs; values
 *        less than or equal to zero or non-finite make a physical spring fall back to the clamped
 *        linear progress.
 * @return the interpolated KeyValue at the given position.
 */
KeyValue EvaluateKeyframeSegmentWithSpring(const KeyValue& leftValue, const KeyValue& rightValue,
                                           double progress, KeyframeInterpolationType interp,
                                           const Point* bezierOut = nullptr,
                                           const Point* bezierIn = nullptr,
                                           const SpringEasing* spring = nullptr,
                                           double segmentDurationSeconds = 0.0);

/**
 * Returns the time in seconds after which a spring's response envelope stays within the settle
 * tolerance used by the normalized model (0.1% of the span).
 *
 * NormalizedV1 returns 0 because its duration is defined by the keyframe interval. PhysicalV1
 * returns its real-time settle duration; an undamped physical spring (damping == 0) never settles
 * and returns positive infinity. Invalid parameters, an invalid spring (spring.isValid() == false)
 * or an unknown model return std::nullopt.
 *
 * @param spring the spring parameters to measure.
 * @return the settle duration in seconds, 0 for NormalizedV1, positive infinity for an undamped
 *         PhysicalV1 spring, or std::nullopt when the spring cannot be measured.
 */
std::optional<double> EvaluateSpringSettleDurationSeconds(const SpringEasing& spring);

}  // namespace pagx
