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

#include <algorithm>
#include <cmath>
#include <string>
#include <type_traits>
#include <vector>
#include "pagx/nodes/Keyframe.h"
#include "pagx/runtime/EasingMath.h"
#include "pagx/runtime/KeyframeEvaluator.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/runtime/MatrixDecompose.h"
#include "pagx/runtime/MixUtils.h"
#include "pagx/types/Color.h"
#include "pagx/types/Matrix.h"
#include "pagx/utils/ColorSpaceUtils.h"
#include "pagx/utils/FrameRate.h"

namespace pagx {

// Value types that interpolate continuously between keyframes. Discrete value types keep the
// left value inside a segment and switch to the last keyframe at the end boundary without
// evaluating a trailing physical spring tail.
template <typename T>
struct IsContinuousKeyframeValue : std::false_type {};

template <>
struct IsContinuousKeyframeValue<float> : std::true_type {};

template <>
struct IsContinuousKeyframeValue<Color> : std::true_type {};

template <>
struct IsContinuousKeyframeValue<Matrix> : std::true_type {};

template <>
struct IsContinuousKeyframeValue<Matrix3D> : std::true_type {};

// Continuous lerp for value types that support smooth interpolation. Discrete types specialize
// below to ignore the eased fraction and return the start value (Hold semantics). The primary
// template is intentionally unimplemented — every supported KeyValue alternative must specialize.
template <typename T>
T LerpKeyframeValue(const T& a, const T& b, double t) = delete;

template <>
inline float LerpKeyframeValue<float>(const float& a, const float& b, double t) {
  // Subtract in double: opposite finite extremes otherwise overflow in float before the mix.
  return static_cast<float>(static_cast<double>(a) + (static_cast<double>(b) - a) * t);
}

template <>
inline Color LerpKeyframeValue<Color>(const Color& a, const Color& b, double t) {
  return LerpColor(a, b, t);
}

template <>
inline bool LerpKeyframeValue<bool>(const bool& a, const bool& /*b*/, double /*t*/) {
  return a;
}

template <>
inline int LerpKeyframeValue<int>(const int& a, const int& /*b*/, double /*t*/) {
  return a;
}

template <>
inline std::string LerpKeyframeValue<std::string>(const std::string& a, const std::string& /*b*/,
                                                  double /*t*/) {
  return a;
}

template <>
inline ImageRef LerpKeyframeValue<ImageRef>(const ImageRef& a, const ImageRef& /*b*/,
                                            double /*t*/) {
  return a;
}

// Fixed point of an affine matrix: the point p with M(p) == p. A rotation or scale authored as
// "transform about (x, y)" bakes that pivot into the translation, so interpolating the translation
// linearly drags the pivot away from its authored position mid-tween. Returns false when the linear
// part has no unique fixed point (pure translation, singular scale).
inline bool SolveMatrixFixedPoint(const Matrix& m, float* x, float* y) {
  const float ia = 1.0f - m.a;
  const float ib = -m.b;
  const float ic = -m.c;
  const float id = 1.0f - m.d;
  const float det = ia * id - ic * ib;
  if (std::abs(det) < 1e-4f) {
    return false;
  }
  *x = (id * m.tx - ic * m.ty) / det;
  *y = (ia * m.ty - ib * m.tx) / det;
  return true;
}

// True when the matrix carries neither rotation/scale nor translation.
inline bool IsIdentityTransform(const Matrix& m) {
  return std::abs(m.a - 1.0f) < 1e-5f && std::abs(m.b) < 1e-5f && std::abs(m.c) < 1e-5f &&
         std::abs(m.d - 1.0f) < 1e-5f && std::abs(m.tx) < 1e-3f && std::abs(m.ty) < 1e-3f;
}

template <>
inline Matrix LerpKeyframeValue<Matrix>(const Matrix& a, const Matrix& b, double t) {
  // See MatrixDecompose.h for the winding limitation: matrix rotation interpolation cannot recover
  // full turns, so keyframes needing precise multi-turn or +/-pi-boundary rotation should target a
  // scalar rotation channel (e.g. Group::rotation) instead of a Matrix.
  auto da = DecomposeAffine(a.a, a.b, a.c, a.d, a.tx, a.ty);
  auto db = DecomposeAffine(b.a, b.b, b.c, b.d, b.tx, b.ty);
  auto mixed = MixDecomposed(da, db, static_cast<float>(t));
  Matrix result = {};
  RecomposeAffine(mixed, &result.a, &result.b, &result.c, &result.d, &result.tx, &result.ty);
  return result;
}

// Mode-aware lerp used by the evaluator. Only Matrix reacts to `pivotInterpolation`: SVG transform
// animations rotate about a fixed point, while CSS-style transforms interpolate the decomposed
// translation linearly. Keeping the spelling opt-in avoids changing the latter.
template <typename T>
inline T LerpKeyframeValueWithMode(const T& a, const T& b, double t, bool pivotInterpolation) {
  (void)pivotInterpolation;
  return LerpKeyframeValue<T>(a, b, t);
}

template <>
inline Matrix LerpKeyframeValueWithMode<Matrix>(const Matrix& a, const Matrix& b, double t,
                                                bool pivotInterpolation) {
  Matrix result = LerpKeyframeValue<Matrix>(a, b, t);
  if (!pivotInterpolation) {
    return result;
  }
  // Spell out the translation from the shared pivot instead of lerping it, so rotation and scale
  // happen in place. Sampling interpolates between two poses only, hence a keyframe that starts at
  // the identity pose contributes the other pose's pivot.
  float pivotX = 0.0f;
  float pivotY = 0.0f;
  bool hasPivot = false;
  float ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f;
  const bool aHasPivot = SolveMatrixFixedPoint(a, &ax, &ay);
  const bool bHasPivot = SolveMatrixFixedPoint(b, &bx, &by);
  if (aHasPivot && bHasPivot && std::abs(ax - bx) < 0.5f && std::abs(ay - by) < 0.5f) {
    hasPivot = true;
    pivotX = ax;
    pivotY = ay;
  } else if (bHasPivot && IsIdentityTransform(a)) {
    hasPivot = true;
    pivotX = bx;
    pivotY = by;
  } else if (aHasPivot && IsIdentityTransform(b)) {
    hasPivot = true;
    pivotX = ax;
    pivotY = ay;
  }
  if (hasPivot) {
    result.tx = pivotX - (result.a * pivotX + result.c * pivotY);
    result.ty = pivotY - (result.b * pivotX + result.d * pivotY);
  }
  return result;
}

template <>
inline Matrix3D LerpKeyframeValue<Matrix3D>(const Matrix3D& a, const Matrix3D& b, double t) {
  return LerpMatrix3D(a, b, t);
}

// Comparator for std::upper_bound: returns true when framePosition precedes the keyframe's time.
// Defined as a named function template because the project forbids lambdas.
template <typename T>
static bool FramePositionBeforeKeyframe(double value, const Keyframe<T>& kf) {
  return value < static_cast<double>(kf.time);
}

// Locates the segment that contains framePosition and resolves the fraction to blend with, the
// segment's easing already applied. Returns false when the segment holds its left value; *left is
// still set so the caller can return it. The caller must have handled the empty sequence and the
// clamp-to-end positions, so at least two keyframes span the position.
template <typename T>
static bool ResolveKeyframeSegment(const std::vector<Keyframe<T>>& keyframes, double framePosition,
                                   float frameRate, const Keyframe<T>** left,
                                   const Keyframe<T>** right, double* fraction) {
  auto upper = std::upper_bound(keyframes.begin(), keyframes.end(), framePosition,
                                FramePositionBeforeKeyframe<T>);
  *right = &(*upper);
  *left = &(*(upper - 1));
  *fraction = 0.0;
  double leftTime = static_cast<double>((*left)->time);
  double span = static_cast<double>((*right)->time) - leftTime;
  if (span <= 0.0) {
    return false;
  }
  if ((*left)->interpolation == KeyframeInterpolationType::None ||
      (*left)->interpolation == KeyframeInterpolationType::Hold) {
    return false;
  }
  double rawT = (framePosition - leftTime) / span;
  float effectiveFrameRate = NormalizeFrameRate(frameRate);
  double spanSeconds = span / static_cast<double>(effectiveFrameRate);
  *fraction =
      EvaluateKeyframeInterpolationProgress((*left)->interpolation, (*left)->bezierOut,
                                            (*right)->bezierIn, (*left)->spring, rawT, spanSeconds);
  return true;
}

// Resolves the trailing physical spring segment at positions at or beyond the last keyframe.
// Returns false when the last segment is not a physical spring or its parameters are invalid;
// callers then keep the last keyframe value.
template <typename T>
static bool ResolveTrailingPhysicalSpring(const std::vector<Keyframe<T>>& keyframes,
                                          double framePosition, float frameRate,
                                          const Keyframe<T>** left, const Keyframe<T>** right,
                                          double* progress) {
  if (keyframes.size() < 2 || !std::isfinite(framePosition)) {
    return false;
  }
  const Keyframe<T>& last = keyframes.back();
  const Keyframe<T>& previous = keyframes[keyframes.size() - 2];
  if (previous.interpolation != KeyframeInterpolationType::Spring || !previous.spring.isValid() ||
      previous.spring.model != SpringEasingModel::PhysicalV1) {
    return false;
  }
  double span = static_cast<double>(last.time) - static_cast<double>(previous.time);
  if (!(span > 0.0)) {
    return false;
  }
  float effectiveFrameRate = NormalizeFrameRate(frameRate);
  double elapsedSeconds = (framePosition - static_cast<double>(previous.time)) /
                          static_cast<double>(effectiveFrameRate);
  if (!(elapsedSeconds > 0.0)) {
    return false;
  }
  SpringParameters parameters = {static_cast<double>(previous.spring.stiffness),
                                 static_cast<double>(previous.spring.damping),
                                 static_cast<double>(previous.spring.mass)};
  auto value = EvaluatePhysicalSpring(parameters, elapsedSeconds);
  if (!value.has_value()) {
    return false;
  }
  auto settle = SpringSettleDurationSeconds(parameters);
  *progress = settle.has_value() && elapsedSeconds >= *settle ? 1.0 : *value;
  *left = &previous;
  *right = &last;
  return true;
}

// Result of locating framePosition in a keyframe sequence. blend is false when the caller should
// return left->value directly (boundary clamp, Hold/None, or zero-span segment); otherwise
// left..right are mixed by fraction.
template <typename T>
struct ResolvedSequencePosition {
  const Keyframe<T>* left = nullptr;
  const Keyframe<T>* right = nullptr;
  double fraction = 0.0;
  bool blend = false;
};

// Shared position resolution for keyframe sequences: clamp-to-end boundaries, the trailing
// physical spring tail for continuous types, and segment easing. Callers only blend or sanitize
// the resolved values. A NaN framePosition behaves like the start clamp.
template <typename T>
ResolvedSequencePosition<T> ResolveSequencePosition(const std::vector<Keyframe<T>>& keyframes,
                                                    double framePosition, float frameRate,
                                                    bool includeTrailingSpringTail) {
  ResolvedSequencePosition<T> result = {};
  if (keyframes.empty()) {
    return result;
  }
  if (!(framePosition > static_cast<double>(keyframes.front().time))) {
    result.left = &keyframes.front();
    return result;
  }
  float effectiveFrameRate = NormalizeFrameRate(frameRate);
  if (framePosition >= static_cast<double>(keyframes.back().time)) {
    if constexpr (IsContinuousKeyframeValue<T>::value) {
      if (includeTrailingSpringTail &&
          ResolveTrailingPhysicalSpring(keyframes, framePosition, effectiveFrameRate, &result.left,
                                        &result.right, &result.fraction)) {
        result.blend = true;
        return result;
      }
    }
    result.left = &keyframes.back();
    return result;
  }
  if (!ResolveKeyframeSegment(keyframes, framePosition, effectiveFrameRate, &result.left,
                              &result.right, &result.fraction)) {
    return result;
  }
  result.blend = true;
  return result;
}

// Evaluates a Hold/None/Linear/Bezier/Spring-segmented keyframe sequence at the given continuous
// frame position. Boundary policy is clamp-to-end: positions outside [keyframes.front().time,
// keyframes.back().time] return the boundary value.
//
// `interpolation`, bezier control points and spring parameters come from `keyframes[i]` (the
// segment start) per the ownership rule: keyframes[i].interpolation describes the i -> i+1
// segment, with keyframes[i].bezierOut and keyframes[i+1].bezierIn forming the Bezier handles and
// keyframes[i].spring carrying the Spring parameters. frameRate converts the segment span to
// seconds for physical springs; non-positive or non-finite values fall back to the default 60 fps.
// includeTrailingSpringTail controls whether a physical spring in the last segment keeps
// evaluating past the last keyframe; continuous types only.
template <typename T>
T EvaluateKeyframeSequence(const std::vector<Keyframe<T>>& keyframes, double framePosition,
                           bool pivotInterpolation = false, float frameRate = 60.0f,
                           bool includeTrailingSpringTail = true) {
  if (keyframes.empty()) {
    return T{};
  }
  auto resolved =
      ResolveSequencePosition(keyframes, framePosition, frameRate, includeTrailingSpringTail);
  if (!resolved.blend) {
    return resolved.left->value;
  }
  return LerpKeyframeValueWithMode<T>(resolved.left->value, resolved.right->value,
                                      resolved.fraction, pivotInterpolation);
}

// Evaluates a perspective distance sequence. Segment selection, easing and the clamp-to-end
// boundary policy are EvaluateKeyframeSequence's; only the blend differs, because a perspective
// distance has to mix its projection coefficient to stay in step with a browser's perspective().
// Every value returned from a keyframe goes through SanitizePerspectiveDistance, so an invalid
// negative key reads as "no projection" at the endpoints and in a hold segment just as it does
// inside a blended segment. includeTrailingSpringTail has the same meaning as in
// EvaluateKeyframeSequence.
inline float EvaluatePerspectiveSequence(const std::vector<Keyframe<float>>& keyframes,
                                         double framePosition, float frameRate = 60.0f,
                                         bool includeTrailingSpringTail = true) {
  if (keyframes.empty()) {
    return 0.0f;
  }
  auto resolved =
      ResolveSequencePosition(keyframes, framePosition, frameRate, includeTrailingSpringTail);
  if (!resolved.blend) {
    return SanitizePerspectiveDistance(resolved.left->value);
  }
  return MixPerspectiveDistance(resolved.left->value, resolved.right->value,
                                static_cast<float>(resolved.fraction));
}

}  // namespace pagx
