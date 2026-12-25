/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//  http://www.apache.org/licenses/LICENSE-2.0
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "AS IS" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/svg/SVGTrackCompiler.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <type_traits>
#include "pagx/PAGXChannelTable.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/runtime/BezierEasing.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/utils/ColorSpaceUtils.h"

namespace pagx {

namespace {

struct ParameterCurve {
  std::array<double, 4> x = {0, 1.0 / 3, 2.0 / 3, 1};
  std::array<double, 4> y = {0, 1.0 / 3, 2.0 / 3, 1};
  double rootUncertainty = 0;
  double solverPrecision = 0;
};

double Upper(double value) {
  return std::nextafter(value, std::numeric_limits<double>::infinity());
}

double Lower(double value) {
  return std::nextafter(value, -std::numeric_limits<double>::infinity());
}

void Split(const std::array<double, 4>& source, double t, std::array<double, 4>* left,
           std::array<double, 4>* right) {
  double a = source[0] + (source[1] - source[0]) * t;
  double b = source[1] + (source[2] - source[1]) * t;
  double c = source[2] + (source[3] - source[2]) * t;
  double d = a + (b - a) * t;
  double e = b + (c - b) * t;
  double f = d + (e - d) * t;
  *left = {source[0], a, d, f};
  *right = {f, e, c, source[3]};
}

double Cubic(const std::array<double, 4>& source, double t) {
  std::array<double, 4> left = {};
  std::array<double, 4> right = {};
  Split(source, t, &left, &right);
  return left[3];
}

SVGInterval CurveIntervalAt(const std::array<double, 4>& source, double t) {
  std::array<SVGInterval, 4> values = {};
  for (size_t i = 0; i < 4; ++i) {
    values[i] = {source[i], source[i]};
  }
  SVGInterval inverse = {Lower(1 - t), Upper(1 - t)};
  for (size_t count = 3; count > 0; --count) {
    for (size_t i = 0; i < count; ++i) {
      const double leftProducts[] = {inverse.low * values[i].low, inverse.low * values[i].high,
                                     inverse.high * values[i].low, inverse.high * values[i].high};
      double low = Lower(*std::min_element(std::begin(leftProducts), std::end(leftProducts)));
      double high = Upper(*std::max_element(std::begin(leftProducts), std::end(leftProducts)));
      low = Lower(low + Lower(t * values[i + 1].low));
      high = Upper(high + Upper(t * values[i + 1].high));
      values[i] = {low, high};
    }
  }
  return values[0];
}

SVGInterval ParameterRootInterval(const ParameterCurve& curve, double x) {
  if (x <= curve.x[0]) {
    return {0, 0};
  }
  if (x >= curve.x[3]) {
    return {1, 1};
  }
  double low = 0;
  double high = 1;
  for (size_t i = 0; i < 64; ++i) {
    double middle = low + (high - low) / 2;
    if (middle <= low || middle >= high) {
      break;
    }
    if (CurveIntervalAt(curve.x, middle).high < x) {
      low = middle;
    } else {
      high = middle;
    }
  }
  double lowerRoot = low;
  low = lowerRoot;
  high = 1;
  for (size_t i = 0; i < 64; ++i) {
    double middle = low + (high - low) / 2;
    if (middle <= low || middle >= high) {
      break;
    }
    if (CurveIntervalAt(curve.x, middle).low > x) {
      high = middle;
    } else {
      low = middle;
    }
  }
  return {Lower(lowerRoot), Upper(high)};
}

double ParameterAtX(const ParameterCurve& curve, double x) {
  if (x <= curve.x[0]) {
    return 0;
  }
  if (x >= curve.x[3]) {
    return 1;
  }
  double low = 0;
  double high = 1;
  for (size_t i = 0; i < 64; ++i) {
    double middle = low + (high - low) / 2;
    if (middle == low || middle == high) {
      break;
    }
    if (Cubic(curve.x, middle) < x) {
      low = middle;
    } else {
      high = middle;
    }
  }
  return low + (high - low) / 2;
}

ParameterCurve Clip(const ParameterCurve& source, double start, double end) {
  double a = ParameterAtX(source, start);
  double b = ParameterAtX(source, end);
  ParameterCurve result = source;
  auto startRoot = ParameterRootInterval(source, start);
  auto endRoot = ParameterRootInterval(source, end);
  result.rootUncertainty = b > a ? std::max({source.rootUncertainty, startRoot.high - startRoot.low,
                                             endRoot.high - endRoot.low}) /
                                       (b - a)
                                 : 0;
  std::array<double, 4> discarded = {};
  Split(source.x, b, &result.x, &discarded);
  Split(source.y, b, &result.y, &discarded);
  if (a > 0 && b > 0) {
    Split(result.x, a / b, &discarded, &result.x);
    Split(result.y, a / b, &discarded, &result.y);
  }
  return result;
}

void SplitCurve(const ParameterCurve& source, ParameterCurve* left, ParameterCurve* right) {
  Split(source.x, 0.5, &left->x, &right->x);
  Split(source.y, 0.5, &left->y, &right->y);
  left->rootUncertainty = source.rootUncertainty * 2;
  right->rootUncertainty = source.rootUncertainty * 2;
  left->solverPrecision = source.solverPrecision;
  right->solverPrecision = source.solverPrecision;
}

bool IsHold(KeyframeInterpolationType type) {
  return type == KeyframeInterpolationType::Hold || type == KeyframeInterpolationType::None;
}

template <typename T>
const Keyframe<T>* SegmentAt(const TypedChannel<T>* channel, double frame,
                             const Keyframe<T>** right) {
  const auto& keys = channel->keyframes;
  if (keys.empty() || frame < static_cast<double>(keys.front().time) ||
      frame >= static_cast<double>(keys.back().time)) {
    *right = nullptr;
    return nullptr;
  }
  auto upper = std::upper_bound(keys.begin(), keys.end(), frame, FramePositionBeforeKeyframe<T>);
  *right = &*upper;
  return &*(upper - 1);
}

bool DiagonalEasing(const Point& out, const Point& in) {
  return out.x == out.y && in.x == in.y;
}

bool ProvableEasing(const Point& out, const Point& in) {
  if (!std::isfinite(out.x) || !std::isfinite(out.y) || !std::isfinite(in.x) ||
      !std::isfinite(in.y)) {
    return false;
  }
  if (DiagonalEasing(out, in) || (out.x >= 0 && out.x <= 1 && in.x >= 0 && in.x <= 1)) {
    return true;
  }
  double a = 3 * (1 + 3 * static_cast<double>(out.x) - 3 * static_cast<double>(in.x));
  double b = 6 * (static_cast<double>(in.x) - 2 * static_cast<double>(out.x));
  double c = 3 * static_cast<double>(out.x);
  if (a <= 0) {
    return false;
  }
  double minimum = c - b * b / (4 * a);
  double roundoff = 128 * std::numeric_limits<double>::epsilon() *
                    std::max({1.0, std::fabs(c), std::fabs(b * b / (4 * a))});
  return Lower(minimum - roundoff) > 0;
}

template <typename T>
bool ValidKeys(const TypedChannel<T>* channel) {
  for (size_t i = 0; i < channel->keyframes.size(); ++i) {
    const auto& key = channel->keyframes[i];
    if constexpr (std::is_same<T, float>::value) {
      if (!std::isfinite(key.value)) {
        return false;
      }
    } else if constexpr (std::is_same<T, Color>::value) {
      if (!std::isfinite(key.value.red) || !std::isfinite(key.value.green) ||
          !std::isfinite(key.value.blue) || !std::isfinite(key.value.alpha) || key.value.red < 0 ||
          key.value.red > 1 || key.value.green < 0 || key.value.green > 1 || key.value.blue < 0 ||
          key.value.blue > 1 || key.value.alpha < 0 || key.value.alpha > 1 ||
          (key.value.colorSpace != ColorSpace::SRGB &&
           key.value.colorSpace != ColorSpace::DisplayP3)) {
        return false;
      }
    } else if constexpr (std::is_same<T, Matrix>::value) {
      if (!std::isfinite(key.value.a) || !std::isfinite(key.value.b) ||
          !std::isfinite(key.value.c) || !std::isfinite(key.value.d) ||
          !std::isfinite(key.value.tx) || !std::isfinite(key.value.ty)) {
        return false;
      }
    }
    if (i > 0 && key.time < channel->keyframes[i - 1].time) {
      return false;
    }
    if (!std::isfinite(key.bezierOut.x) || !std::isfinite(key.bezierOut.y) ||
        !std::isfinite(key.bezierIn.x) || !std::isfinite(key.bezierIn.y)) {
      return false;
    }
    if constexpr (std::is_same<T, float>::value || std::is_same<T, Color>::value ||
                  std::is_same<T, Matrix>::value || std::is_same<T, Matrix3D>::value) {
      if (i + 1 < channel->keyframes.size() &&
          key.interpolation == KeyframeInterpolationType::Bezier &&
          !ProvableEasing(key.bezierOut, channel->keyframes[i + 1].bezierIn)) {
        return false;
      }
    }
  }
  return true;
}

template <typename T>
ParameterCurve CurveBetween(const Keyframe<T>& left, const Keyframe<T>& right, double start,
                            double end) {
  ParameterCurve curve = {};
  if (left.interpolation == KeyframeInterpolationType::Bezier &&
      !DiagonalEasing(left.bezierOut, right.bezierIn)) {
    curve.x = {0, left.bezierOut.x, right.bezierIn.x, 1};
    curve.y = {0, left.bezierOut.y, right.bezierIn.y, 1};
    curve.solverPrecision = BezierValuePrecision;
  }
  double span = static_cast<double>(right.time) - static_cast<double>(left.time);
  return Clip(curve, (start - static_cast<double>(left.time)) / span,
              (end - static_cast<double>(left.time)) / span);
}

// x controls stay within [0,1] so time remains monotonic; y controls may overshoot the endpoints.
bool ValidSplineControls(const std::array<double, 4>& spline) {
  for (auto value : spline) {
    if (!std::isfinite(value)) {
      return false;
    }
  }
  return spline[0] >= 0 && spline[0] <= 1 && spline[2] >= 0 && spline[2] <= 1;
}

bool NativeSpline(const ParameterCurve& curve, std::array<double, 4>* spline) {
  double dx = curve.x[3] - curve.x[0];
  double dy = curve.y[3] - curve.y[0];
  if (dx <= 0 || dy == 0) {
    return false;
  }
  *spline = {(curve.x[1] - curve.x[0]) / dx, (curve.y[1] - curve.y[0]) / dy,
             (curve.x[2] - curve.x[0]) / dx, (curve.y[2] - curve.y[0]) / dy};
  return ValidSplineControls(*spline);
}

SVGInterval Hull(const std::array<double, 4>& values) {
  if (values[0] == 0 && values[1] == 0 && values[2] == 0 && values[3] == 0) {
    return {0, 0};
  }
  double magnitude = 1;
  for (auto value : values) {
    magnitude = std::max(magnitude, std::fabs(value));
  }
  double roundoff = magnitude * 64 * std::numeric_limits<double>::epsilon();
  return {Lower(*std::min_element(values.begin(), values.end()) - roundoff),
          Upper(*std::max_element(values.begin(), values.end()) + roundoff)};
}

std::array<double, 4> ScalarControls(const ParameterCurve& curve, double start, double end,
                                     double scale, double offset) {
  std::array<double, 4> values = {};
  for (size_t i = 0; i < 4; ++i) {
    values[i] = (start + (end - start) * curve.y[i]) * scale + offset;
  }
  return values;
}

float MapScalarValue(float value, float scale, float offset, float minValue, float maxValue) {
  return std::clamp(value * scale + offset, minValue, maxValue);
}

SVGInterval CurveHull(const ParameterCurve& curve, const std::array<double, 4>& values) {
  auto result = Hull(values);
  double derivative = 0;
  for (size_t i = 0; i < 3; ++i) {
    derivative = std::max(derivative, 3 * std::fabs(values[i + 1] - values[i]));
  }
  double error = Upper(derivative * curve.rootUncertainty);
  return {Lower(result.low - error), Upper(result.high + error)};
}

// The residual remains cubic in the Bezier parameter even when time has a stationary derivative.
double Residual(const ParameterCurve& curve, const std::array<double, 4>& values, double minValue,
                double maxValue) {
  double span = curve.x[3] - curve.x[0];
  if (span <= 0) {
    return std::numeric_limits<double>::infinity();
  }
  double slope = (values[3] - values[0]) / span;
  std::array<double, 4> residual = {};
  for (size_t i = 0; i < 4; ++i) {
    residual[i] = values[i] - values[0] - slope * (curve.x[i] - curve.x[0]);
  }
  auto hull = Hull(residual);
  double result = std::max(std::fabs(hull.low), std::fabs(hull.high));
  double a = std::clamp(values[0], minValue, maxValue);
  double b = std::clamp(values[3], minValue, maxValue);
  double delta = values[3] - values[0];
  if (delta != 0) {
    const double limits[] = {minValue, maxValue};
    for (auto limit : limits) {
      double t = (limit - values[0]) / delta;
      if (t > 0 && t < 1) {
        result += std::fabs(std::clamp(limit, minValue, maxValue) - (a + (b - a) * t));
      }
    }
  }
  return Upper(result);
}

double SolverRootUncertainty(const ParameterCurve& curve) {
  double a = 3 * (-curve.x[0] + 3 * curve.x[1] - 3 * curve.x[2] + curve.x[3]);
  double b = 6 * (curve.x[0] - 2 * curve.x[1] + curve.x[2]);
  double c = 3 * (curve.x[1] - curve.x[0]);
  if (a <= 0) {
    return 0;
  }
  double parameter = -b / (2 * a);
  double minimum = (a * parameter + b) * parameter + c;
  double pad = 128 * std::numeric_limits<double>::epsilon() *
               std::max({1.0, std::fabs(a), std::fabs(b), std::fabs(c)});
  if (parameter <= 0 || parameter >= 1 || minimum > pad) {
    return 0;
  }
  auto roots = ParameterRootInterval(curve, Cubic(curve.x, parameter));
  return roots.high - roots.low;
}

double MinimumDisplacement(const std::array<double, 4>& controls, double span) {
  double a = -controls[0] + 3 * controls[1] - 3 * controls[2] + controls[3];
  double b = 3 * (controls[0] - 2 * controls[1] + controls[2]);
  double c = 3 * (controls[1] - controls[0]);
  double q2 = 3 * a * span;
  double q1 = 3 * a * span * span + 2 * b * span;
  double q0 = (a * span + b) * span * span + c * span;
  double maximumParameter = 1 - span;
  double minimum = std::min(q0, (q2 * maximumParameter + q1) * maximumParameter + q0);
  if (q2 > 0) {
    double vertex = -q1 / (2 * q2);
    if (vertex > 0 && vertex < maximumParameter) {
      minimum = std::min(minimum, (q2 * vertex + q1) * vertex + q0);
    }
  }
  double pad = 256 * std::numeric_limits<double>::epsilon() *
               std::max({1.0, std::fabs(a), std::fabs(b), std::fabs(c)});
  return Lower(minimum - pad);
}

// Minimizing X(u+h)-X(u) in parameter space avoids dividing by a zero time derivative.
double TimeMappingError(const ParameterCurve& curve, const std::array<double, 4>& values,
                        double normalizedStep) {
  if (normalizedStep <= 0) {
    return 0;
  }
  double low = 0;
  double high = 1;
  for (size_t i = 0; i < 64; ++i) {
    double middle = low + (high - low) / 2;
    if (middle <= low || middle >= high) {
      break;
    }
    if (MinimumDisplacement(curve.x, middle) > normalizedStep) {
      high = middle;
    } else {
      low = middle;
    }
  }
  double a = 3 * (-values[0] + 3 * values[1] - 3 * values[2] + values[3]);
  double b = 6 * (values[0] - 2 * values[1] + values[2]);
  double c = 3 * (values[1] - values[0]);
  double derivative = std::max(std::fabs(c), std::fabs(a + b + c));
  if (a != 0) {
    double vertex = -b / (2 * a);
    if (vertex > 0 && vertex < 1) {
      derivative = std::max(derivative, std::fabs((a * vertex + b) * vertex + c));
    }
  }
  double pad = 128 * std::numeric_limits<double>::epsilon() *
               std::max({1.0, std::fabs(a), std::fabs(b), std::fabs(c)});
  return Upper((derivative + pad) * high);
}

double Quantization(const ParameterCurve& curve, const std::array<double, 4>& values) {
  double magnitude = 1;
  for (auto value : values) {
    magnitude = std::max(magnitude, std::fabs(value));
  }
  double valueError = 4 * std::numeric_limits<float>::epsilon() * magnitude;
  double timeError = curve.solverPrecision + 32 * std::numeric_limits<double>::epsilon();
  double span = curve.x[3] - curve.x[0];
  double slope = span > 0 ? std::fabs(values[3] - values[0]) / span : 0;
  double derivative = 0;
  for (size_t i = 0; i < 3; ++i) {
    derivative = std::max(derivative, 3 * std::fabs(values[i + 1] - values[i]));
  }
  return Upper(valueError + timeError * slope + TimeMappingError(curve, values, timeError) +
               derivative * (curve.rootUncertainty + SolverRootUncertainty(curve)));
}

bool AppendSegment(SVGCompiledSegment segment, SVGErrorCertificate certificate,
                   SVGTrackBudget* budget, SVGCompiledTrack* track) {
  if (certificate.approximationError + certificate.quantizationError > budget->tolerance) {
    budget->reject("animation quantization exceeds the continuous error tolerance");
    return false;
  }
  size_t added = track->segments.empty() ? 2 : 1;
  if (!budget->reserve(added, track->segments.empty() ? 0 : track->segments.size() + 1)) {
    return false;
  }
  track->segments.push_back(std::move(segment));
  track->certificates.push_back(certificate);
  return true;
}

bool CompileScalarCurve(const ParameterCurve& curve, double sourceStart, double sourceEnd,
                        double sourceFrame, double sourceSpan, float scale, float minValue,
                        float maxValue, float offset, bool allowNative, size_t depth,
                        SVGTrackBudget* budget, SVGCompiledTrack* track) {
  auto values = ScalarControls(curve, sourceStart, sourceEnd, scale, offset);
  auto range = Hull(values);
  if (!std::isfinite(range.low) || !std::isfinite(range.high)) {
    budget->reject("non-finite scalar animation value");
    return false;
  }
  SVGCompiledSegment segment = {};
  segment.startFrame = sourceFrame + sourceSpan * curve.x[0];
  segment.endFrame = sourceFrame + sourceSpan * curve.x[3];
  segment.startValue =
      static_cast<float>(std::clamp(values[0], double(minValue), double(maxValue)));
  segment.endValue = static_cast<float>(std::clamp(values[3], double(minValue), double(maxValue)));
  SVGErrorCertificate certificate = {};
  certificate.startFrame = segment.startFrame;
  certificate.endFrame = segment.endFrame;
  certificate.depth = depth;
  certificate.quantizationError = Quantization(curve, values);
  double controlLow = *std::min_element(values.begin(), values.end());
  double controlHigh = *std::max_element(values.begin(), values.end());
  bool native = allowNative && controlLow >= minValue && controlHigh <= maxValue &&
                NativeSpline(curve, &segment.spline);
  certificate.approximationError = native ? 0 : Residual(curve, values, minValue, maxValue);
  if (certificate.approximationError + certificate.quantizationError <= budget->tolerance) {
    segment.kind = native ? SVGCompiledSegmentKind::Bezier : SVGCompiledSegmentKind::Linear;
    return AppendSegment(segment, certificate, budget, track);
  }
  if (depth >= budget->maxDepth) {
    budget->reject("scalar animation proof depth exceeded on [" +
                   std::to_string(segment.startFrame) + "," + std::to_string(segment.endFrame) +
                   "] with residual " + std::to_string(certificate.approximationError) +
                   " and quantization " + std::to_string(certificate.quantizationError));
    return false;
  }
  ParameterCurve left = {};
  ParameterCurve right = {};
  SplitCurve(curve, &left, &right);
  if (left.x[3] <= curve.x[0] || right.x[0] >= curve.x[3]) {
    budget->reject("scalar animation time intervals are no longer representable");
    return false;
  }
  return CompileScalarCurve(left, sourceStart, sourceEnd, sourceFrame, sourceSpan, scale, minValue,
                            maxValue, offset, allowNative, depth + 1, budget, track) &&
         CompileScalarCurve(right, sourceStart, sourceEnd, sourceFrame, sourceSpan, scale, minValue,
                            maxValue, offset, allowNative, depth + 1, budget, track);
}

std::array<double, 4> ColorComponents(const Color& color) {
  return {color.red, color.green, color.blue, color.alpha};
}

std::vector<SVGInterval> ColorRange(const ParameterCurve& curve, const Color& start,
                                    const Color& end) {
  auto a = ColorComponents(start);
  auto b = ColorComponents(ConvertColorSpace(end, start.colorSpace));
  std::vector<SVGInterval> ranges;
  for (size_t i = 0; i < 4; ++i) {
    auto range = CurveHull(curve, ScalarControls(curve, a[i], b[i], 1, 0));
    ranges.push_back({std::clamp(range.low, 0.0, 1.0), std::clamp(range.high, 0.0, 1.0)});
  }
  if (start.colorSpace == ColorSpace::SRGB) {
    return ranges;
  }
  std::vector<SVGInterval> converted(4, {1, 0});
  converted[3] = ranges[3];
  for (size_t corner = 0; corner < 8; ++corner) {
    Color color = {};
    color.colorSpace = start.colorSpace;
    color.red = static_cast<float>((corner & 1) ? ranges[0].high : ranges[0].low);
    color.green = static_cast<float>((corner & 2) ? ranges[1].high : ranges[1].low);
    color.blue = static_cast<float>((corner & 4) ? ranges[2].high : ranges[2].low);
    auto values = ColorComponents(ConvertColorSpace(color, ColorSpace::SRGB));
    for (size_t i = 0; i < 3; ++i) {
      converted[i].low = std::min(converted[i].low, Lower(values[i]));
      converted[i].high = std::max(converted[i].high, Upper(values[i]));
    }
  }
  return converted;
}

bool CompileColorCurve(const ParameterCurve& curve, const Color& sourceStart,
                       const Color& sourceEnd, double sourceFrame, double sourceSpan,
                       bool allowNative, size_t depth, SVGTrackBudget* budget,
                       SVGCompiledTrack* track) {
  // Both endpoints share one authored color space (checked by CompileColor), so LerpColor stays in
  // that space and the emitted values interpolate on the same components the browser receives.
  Color start = LerpColor(sourceStart, sourceEnd, curve.y[0]);
  Color end = LerpColor(sourceStart, sourceEnd, curve.y[3]);
  SVGCompiledSegment segment = {};
  segment.startFrame = sourceFrame + sourceSpan * curve.x[0];
  segment.endFrame = sourceFrame + sourceSpan * curve.x[3];
  segment.startValue = start;
  segment.endValue = end;
  auto a = ColorComponents(sourceStart);
  auto b = ColorComponents(ConvertColorSpace(sourceEnd, sourceStart.colorSpace));
  bool native = allowNative && sourceStart.colorSpace == ColorSpace::SRGB &&
                NativeSpline(curve, &segment.spline);
  double error = 0;
  double q = 0;
  for (size_t i = 0; i < 4; ++i) {
    auto controls = ScalarControls(curve, a[i], b[i], 1, 0);
    auto range = Hull(controls);
    native = native && range.low >= -1e-12 && range.high <= 1 + 1e-12;
    q = std::max(q, Quantization(curve, controls));
    error = std::max(error, Residual(curve, controls, 0, 1));
  }
  SVGErrorCertificate certificate = {segment.startFrame, segment.endFrame,
                                     native ? 0 : Upper(error), Upper(q), depth};
  if (certificate.approximationError + certificate.quantizationError <= budget->tolerance) {
    segment.kind = native ? SVGCompiledSegmentKind::Bezier : SVGCompiledSegmentKind::Linear;
    return AppendSegment(segment, certificate, budget, track);
  }
  if (depth >= budget->maxDepth) {
    budget->reject("color animation proof depth exceeded on [" +
                   std::to_string(segment.startFrame) + "," + std::to_string(segment.endFrame) +
                   "] with residual " + std::to_string(certificate.approximationError) +
                   " and quantization " + std::to_string(certificate.quantizationError));
    return false;
  }
  ParameterCurve left = {};
  ParameterCurve right = {};
  SplitCurve(curve, &left, &right);
  if (left.x[3] <= curve.x[0] || right.x[0] >= curve.x[3]) {
    budget->reject("color animation time intervals are no longer representable");
    return false;
  }
  return CompileColorCurve(left, sourceStart, sourceEnd, sourceFrame, sourceSpan, allowNative,
                           depth + 1, budget, track) &&
         CompileColorCurve(right, sourceStart, sourceEnd, sourceFrame, sourceSpan, allowNative,
                           depth + 1, budget, track);
}

template <typename T>
bool CollectTypedFrames(const Channel* channel, double duration, std::vector<double>* frames) {
  const auto* typed = static_cast<const TypedChannel<T>*>(channel);
  if (!ValidKeys(typed)) {
    return false;
  }
  constexpr size_t MaxCollectedFrames = 1048576;
  if (frames->size() > MaxCollectedFrames - 2) {
    return false;
  }
  frames->push_back(0);
  frames->push_back(static_cast<double>(duration));
  for (const auto& key : typed->keyframes) {
    if (key.time > 0 && key.time < duration) {
      if (frames->size() >= MaxCollectedFrames) {
        return false;
      }
      frames->push_back(static_cast<double>(key.time));
    }
  }
  std::sort(frames->begin(), frames->end());
  frames->erase(std::unique(frames->begin(), frames->end()), frames->end());
  return true;
}

void AppendClockOrigin(const SVGTrackClock& clock, std::vector<double>* frames) {
  double origin = clock.contentFrame(0);
  if (!clock.playing || origin <= 0 || origin >= clock.endFrame()) {
    return;
  }
  frames->push_back(origin);
  std::sort(frames->begin(), frames->end());
  frames->erase(std::unique(frames->begin(), frames->end()), frames->end());
}

template <typename T>
KeyValue EvaluateTyped(const Channel* channel, double frame) {
  return EvaluateKeyframeSequence(static_cast<const TypedChannel<T>*>(channel)->keyframes, frame);
}

template <typename T>
bool CompileTyped(const Channel* channel, const SVGTrackClock& clock, SVGTrackBudget* budget,
                  SVGCompiledTrack* track) {
  const auto* typed = static_cast<const TypedChannel<T>*>(channel);
  std::vector<double> frames;
  if (!CollectTypedFrames<T>(channel, clock.endFrame(), &frames)) {
    budget->reject("invalid typed animation keyframe sequence");
    return false;
  }
  if constexpr (!std::is_same<T, Matrix>::value) {
    int64_t durationUs = 0;
    int64_t offsetUs = 0;
    if (!clock.resolve(&durationUs, &offsetUs)) {
      budget->reject("discrete track has an invalid source clock");
      return false;
    }
    std::vector<double> snapped = {0, clock.endFrame()};
    for (auto frame : frames) {
      int64_t tick = 0;
      if (!clock.firstUsAtFrame(frame, &tick) || tick > durationUs) {
        continue;
      }
      double position = static_cast<double>(tick) * clock.frameRate / 1000000;
      if (position == clock.endFrame() && tick < durationUs &&
          EvaluateTyped<T>(channel, position) !=
              EvaluateTyped<T>(channel, static_cast<double>(std::max<int64_t>(tick - 1, 0)) *
                                            clock.frameRate / 1000000)) {
        budget->reject("discrete boundary exceeds the content-frame time representation");
        return false;
      }
      snapped.push_back(position);
    }
    std::sort(snapped.begin(), snapped.end());
    snapped.erase(std::unique(snapped.begin(), snapped.end()), snapped.end());
    frames = std::move(snapped);
  }
  AppendClockOrigin(clock, &frames);
  track->initialValue = EvaluateTyped<T>(channel, clock.contentFrame(0));
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    const Keyframe<T>* right = nullptr;
    const auto* left = SegmentAt(typed, frames[i], &right);
    SVGCompiledSegment segment = {};
    segment.startFrame = frames[i];
    segment.endFrame = frames[i + 1];
    segment.startValue = EvaluateTyped<T>(channel, std::nextafter(frames[i], frames[i + 1]));
    segment.endValue = EvaluateTyped<T>(channel, frames[i + 1]);
    bool discrete = channel->valueType() != ChannelValueType::Matrix;
    if (left == nullptr || IsHold(left->interpolation) || discrete) {
      segment.kind = SVGCompiledSegmentKind::Hold;
      segment.endValue = segment.startValue;
    } else if (left->interpolation == KeyframeInterpolationType::Bezier) {
      auto curve = CurveBetween(*left, *right, frames[i], frames[i + 1]);
      if (!NativeSpline(curve, &segment.spline)) {
        budget->reject("matrix easing requires a certified decomposed transform compiler");
        return false;
      }
      segment.kind = SVGCompiledSegmentKind::Bezier;
    }
    SVGErrorCertificate certificate = {frames[i], frames[i + 1], 0, 0, 0};
    if (!AppendSegment(segment, certificate, budget, track)) {
      return false;
    }
    double leftFrame = std::nextafter(frames[i], -std::numeric_limits<double>::infinity());
    if constexpr (!std::is_same<T, Matrix>::value) {
      int64_t tick = 0;
      if (clock.firstUsAtFrame(frames[i], &tick)) {
        leftFrame = static_cast<double>(std::max<int64_t>(tick - 1, 0)) * clock.frameRate / 1000000;
      }
    }
    track->events.push_back(
        {frames[i], EvaluateTyped<T>(channel, frames[i]), EvaluateTyped<T>(channel, leftFrame)});
  }
  double finalLeft = std::nextafter(frames.back(), frames.front());
  if constexpr (!std::is_same<T, Matrix>::value) {
    int64_t tick = 0;
    if (clock.firstUsAtFrame(frames.back(), &tick)) {
      finalLeft = static_cast<double>(std::max<int64_t>(tick - 1, 0)) * clock.frameRate / 1000000;
    }
  }
  track->events.push_back({frames.back(), EvaluateTyped<T>(channel, frames.back()),
                           EvaluateTyped<T>(channel, finalLeft)});
  return true;
}

// Root approximation must not move an authored event or leave a gap between adjacent gates.
void KeepSourceInterval(SVGCompiledTrack* track, size_t first, double start, double end) {
  track->segments[first].startFrame = start;
  track->certificates[first].startFrame = start;
  track->segments.back().endFrame = end;
  track->certificates.back().endFrame = end;
}

bool CompileFloat(const Channel* channel, const SVGTrackClock& clock, SVGTrackBudget* budget,
                  SVGCompiledTrack* track, float scale, float minValue, float maxValue,
                  float offset) {
  const auto* typed = static_cast<const TypedChannel<float>*>(channel);
  std::vector<double> frames;
  if (!CollectTypedFrames<float>(channel, clock.endFrame(), &frames)) {
    budget->reject("invalid scalar animation keyframe sequence");
    return false;
  }
  AppendClockOrigin(clock, &frames);
  float initial = EvaluateKeyframeSequence(typed->keyframes, clock.contentFrame(0));
  track->initialValue = MapScalarValue(initial, scale, offset, minValue, maxValue);
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    const Keyframe<float>* right = nullptr;
    const auto* left = SegmentAt(typed, frames[i], &right);
    float value = MapScalarValue(
        EvaluateKeyframeSequence(typed->keyframes, std::nextafter(frames[i], frames[i + 1])), scale,
        offset, minValue, maxValue);
    track->events.push_back(
        {frames[i],
         MapScalarValue(EvaluateKeyframeSequence(typed->keyframes, frames[i]), scale, offset,
                        minValue, maxValue),
         MapScalarValue(EvaluateKeyframeSequence(
                            typed->keyframes,
                            std::nextafter(frames[i], -std::numeric_limits<double>::infinity())),
                        scale, offset, minValue, maxValue)});
    if (left == nullptr || IsHold(left->interpolation)) {
      SVGCompiledSegment segment = {
          frames[i], frames[i + 1], value, value, SVGCompiledSegmentKind::Hold, {0, 0, 1, 1}};
      SVGErrorCertificate certificate = {
          frames[i], frames[i + 1], 0, std::fabs(value) * std::numeric_limits<float>::epsilon(), 0};
      if (!AppendSegment(segment, certificate, budget, track)) {
        return false;
      }
      continue;
    }
    auto curve = CurveBetween(*left, *right, frames[i], frames[i + 1]);
    size_t first = track->segments.size();
    if (!CompileScalarCurve(curve, left->value, right->value, static_cast<double>(left->time),
                            static_cast<double>(right->time) - static_cast<double>(left->time),
                            scale, minValue, maxValue, offset,
                            left->interpolation == KeyframeInterpolationType::Bezier, 0, budget,
                            track)) {
      return false;
    }
    KeepSourceInterval(track, first, frames[i], frames[i + 1]);
  }
  track->events.push_back(
      {frames.back(),
       MapScalarValue(EvaluateKeyframeSequence(typed->keyframes, frames.back()), scale, offset,
                      minValue, maxValue),
       MapScalarValue(EvaluateKeyframeSequence(typed->keyframes,
                                               std::nextafter(frames.back(), frames.front())),
                      scale, offset, minValue, maxValue)});
  return true;
}

bool CompileColor(const Channel* channel, const SVGTrackClock& clock, SVGTrackBudget* budget,
                  SVGCompiledTrack* track) {
  const auto* typed = static_cast<const TypedChannel<Color>*>(channel);
  std::vector<double> frames;
  if (!CollectTypedFrames<Color>(channel, clock.endFrame(), &frames)) {
    budget->reject("invalid color animation keyframe sequence");
    return false;
  }
  if (typed->keyframes.empty()) {
    budget->reject("color animation has no source keyframes");
    return false;
  }
  const auto colorSpace = typed->keyframes.front().value.colorSpace;
  if (colorSpace != ColorSpace::SRGB && colorSpace != ColorSpace::DisplayP3) {
    budget->reject("color animation uses an unsupported color space");
    return false;
  }
  for (const auto& keyframe : typed->keyframes) {
    if (keyframe.value.colorSpace != ColorSpace::SRGB &&
        keyframe.value.colorSpace != ColorSpace::DisplayP3) {
      budget->reject("color animation uses an unsupported color space");
      return false;
    }
    if (keyframe.value.colorSpace != colorSpace) {
      // Each SMIL value carries one color space; a mixed track would need a per-segment switch.
      budget->reject("color animation mixes sRGB and Display P3 keyframes");
      return false;
    }
  }
  AppendClockOrigin(clock, &frames);
  // The compiled initial value is materialized in sRGB; P3 segments keep their authored space for
  // native color() emission.
  track->initialValue = ConvertColorSpace(
      EvaluateKeyframeSequence(typed->keyframes, clock.contentFrame(0)), ColorSpace::SRGB);
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    const Keyframe<Color>* right = nullptr;
    const auto* left = SegmentAt(typed, frames[i], &right);
    Color value =
        EvaluateKeyframeSequence(typed->keyframes, std::nextafter(frames[i], frames[i + 1]));
    track->events.push_back(
        {frames[i], EvaluateKeyframeSequence(typed->keyframes, frames[i]),
         EvaluateKeyframeSequence(
             typed->keyframes,
             std::nextafter(frames[i], -std::numeric_limits<double>::infinity()))});
    if (left == nullptr || IsHold(left->interpolation)) {
      SVGCompiledSegment segment = {
          frames[i], frames[i + 1], value, value, SVGCompiledSegmentKind::Hold, {0, 0, 1, 1}};
      if (!AppendSegment(segment, {frames[i], frames[i + 1], 0, 0, 0}, budget, track)) {
        return false;
      }
      continue;
    }
    auto curve = CurveBetween(*left, *right, frames[i], frames[i + 1]);
    size_t first = track->segments.size();
    if (!CompileColorCurve(curve, left->value, right->value, static_cast<double>(left->time),
                           static_cast<double>(right->time) - static_cast<double>(left->time),
                           left->interpolation == KeyframeInterpolationType::Bezier, 0, budget,
                           track)) {
      return false;
    }
    KeepSourceInterval(track, first, frames[i], frames[i + 1]);
  }
  track->events.push_back(
      {frames.back(), EvaluateKeyframeSequence(typed->keyframes, frames.back()),
       EvaluateKeyframeSequence(typed->keyframes, std::nextafter(frames.back(), frames.front()))});
  return true;
}

template <typename T>
bool TypedRange(const Channel* channel, double startFrame, double endFrame,
                std::vector<SVGInterval>* ranges) {
  const auto* typed = static_cast<const TypedChannel<T>*>(channel);
  if (!ValidKeys(typed)) {
    return false;
  }
  const Keyframe<T>* right = nullptr;
  const auto* left = SegmentAt(typed, startFrame, &right);
  if (left != nullptr && endFrame > static_cast<double>(right->time)) {
    return false;
  }
  if constexpr (std::is_same<T, float>::value) {
    double value = EvaluateKeyframeSequence(typed->keyframes, startFrame);
    if (left == nullptr || IsHold(left->interpolation) || left->value == right->value) {
      ranges->push_back({value, value});
    } else {
      auto curve = CurveBetween(*left, *right, startFrame, endFrame);
      auto controls = ScalarControls(curve, left->value, right->value, 1, 0);
      auto range = CurveHull(curve, controls);
      double error = TimeMappingError(
          curve, controls, curve.solverPrecision + 256 * std::numeric_limits<double>::epsilon());
      ranges->push_back({Lower(range.low - error), Upper(range.high + error)});
    }
  } else {
    Color value = EvaluateKeyframeSequence(typed->keyframes, startFrame);
    if (left == nullptr || IsHold(left->interpolation)) {
      auto components = ColorComponents(ConvertColorSpace(value, ColorSpace::SRGB));
      for (auto component : components) {
        ranges->push_back({Lower(component), Upper(component)});
      }
    } else {
      *ranges =
          ColorRange(CurveBetween(*left, *right, startFrame, endFrame), left->value, right->value);
    }
  }
  return true;
}

bool FiniteNumericValues(const std::vector<double>& values, size_t components) {
  if (values.empty() || values.size() != components) {
    return false;
  }
  for (double value : values) {
    if (!std::isfinite(value)) {
      return false;
    }
  }
  return true;
}

bool CompileLinearInterval(const SVGNumericTrackEvaluator& evaluator, double start, double end,
                           size_t depth, SVGTrackBudget* budget, SVGCompiledNumericTrack* track) {
  SVGNumericSegment segment = {};
  segment.startFrame = start;
  segment.endFrame = end;
  if (!evaluator.evaluate(std::nextafter(start, end), &segment.startValue) ||
      !evaluator.evaluate(std::nextafter(end, start), &segment.endValue) ||
      segment.startValue.empty() || segment.startValue.size() != segment.endValue.size()) {
    budget->reject("derived animation evaluation failed");
    return false;
  }
  for (size_t i = 0; i < segment.startValue.size(); ++i) {
    double a = segment.startValue[i];
    double b = segment.endValue[i];
    if (!std::isfinite(a) || !std::isfinite(b)) {
      budget->reject("derived animation contains a non-finite value");
      return false;
    }
  }
  SVGErrorCertificate certificate = {};
  certificate.startFrame = start;
  certificate.endFrame = end;
  certificate.depth = depth;
  certificate.approximationError =
      evaluator.residualBound(start, end, segment.startValue, segment.endValue);
  certificate.quantizationError =
      evaluator.quantizationBound(start, end, segment.startValue, segment.endValue);

  if (certificate.approximationError >= 0 &&
      certificate.approximationError + certificate.quantizationError <= budget->tolerance) {
    size_t existing = track->segments.empty() ? 0 : track->segments.size() + 1;
    if (!budget->reserve(track->segments.empty() ? 2 : 1, existing)) {
      return false;
    }
    track->segments.push_back(std::move(segment));
    track->certificates.push_back(certificate);
    return true;
  }
  double middle = start + (end - start) / 2;
  if (track->clock.frameRate == 1000000) {
    middle = std::floor(middle);
  }
  if (depth >= budget->maxDepth || middle <= start || middle >= end) {
    budget->reject("derived animation proof depth exceeded on [" + std::to_string(start) + "," +
                   std::to_string(end) + "] with residual " +
                   std::to_string(certificate.approximationError) + " and quantization " +
                   std::to_string(certificate.quantizationError));
    return false;
  }
  return CompileLinearInterval(evaluator, start, middle, depth + 1, budget, track) &&
         CompileLinearInterval(evaluator, middle, end, depth + 1, budget, track);
}

}  // namespace

double SVGNumericTrackEvaluator::quantizationBound(double start, double end,
                                                   const std::vector<double>& startValue,
                                                   const std::vector<double>& endValue) const {
  if (startValue.size() != endValue.size() || end <= start) {
    return std::numeric_limits<double>::infinity();
  }
  double magnitude = 1;
  double slope = 0;
  for (size_t i = 0; i < startValue.size(); ++i) {
    magnitude = std::max({magnitude, std::fabs(startValue[i]), std::fabs(endValue[i])});
    slope = std::max(slope, std::fabs(endValue[i] - startValue[i]) / (end - start));
  }
  return Upper(1e-6 + 8 * std::numeric_limits<double>::epsilon() * magnitude +
               64 * std::numeric_limits<double>::epsilon() *
                   std::max(std::fabs(start), std::fabs(end)) * slope);
}

bool SVGTrackClock::resolve(int64_t* durationUs, int64_t* offsetUs) const {
  if (durationUs == nullptr || offsetUs == nullptr) {
    return false;
  }
  int64_t resolvedDuration = 0;
  int64_t resolvedOffset = hasResolvedOffset ? resolvedOffsetUs : 0;
  int64_t ignored = 0;
  if (!FramesToUsChecked(duration, frameRate, &resolvedDuration) || resolvedDuration <= 0 ||
      repeatStartUs < 0 || repeatStartUs >= resolvedDuration ||
      (!hasResolvedOffset && !FramesToUsChecked(evaluationOffset, frameRate, &resolvedOffset)) ||
      (repeatStartUs > 0 && (loop != LoopMode::Loop || resolvedOffset != 0)) ||
      !ResolveContentTime(0, resolvedOffset, resolvedDuration, loop, &ignored)) {
    return false;
  }
  *durationUs = resolvedDuration;
  *offsetUs = resolvedOffset;
  return true;
}

double SVGTrackClock::endFrame() const {
  int64_t durationUs = 0;
  int64_t offsetUs = 0;
  return resolve(&durationUs, &offsetUs) ? static_cast<double>(durationUs) * frameRate / 1000000
                                         : 0;
}

bool SVGTrackClock::contentFrameAtUs(int64_t elapsedUs, double* frame) const {
  int64_t durationUs = 0;
  int64_t offsetUs = 0;
  int64_t contentUs = 0;
  if (frame == nullptr || !resolve(&durationUs, &offsetUs)) {
    return false;
  }
  elapsedUs = playing ? elapsedUs : 0;
  if (repeatStartUs > 0 && elapsedUs >= repeatStartUs) {
    if (!ResolveContentTime(elapsedUs, repeatStartUs, durationUs - repeatStartUs, LoopMode::Loop,
                            &contentUs)) {
      return false;
    }
    contentUs += repeatStartUs;
  } else if (repeatStartUs > 0) {
    contentUs = std::max<int64_t>(elapsedUs, 0);
  } else if (!ResolveContentTime(elapsedUs, offsetUs, durationUs, loop, &contentUs)) {
    return false;
  }
  *frame = static_cast<double>(contentUs) * frameRate / 1000000;
  return true;
}

double SVGTrackClock::contentFrame(double elapsedFrame) const {
  double time = elapsedFrame / frameRate * 1000000;
  if (!std::isfinite(time) || time < static_cast<double>(std::numeric_limits<int64_t>::min()) ||
      time >= -static_cast<double>(std::numeric_limits<int64_t>::min())) {
    return 0;
  }
  double result = 0;
  contentFrameAtUs(static_cast<int64_t>(time), &result);
  return result;
}

void SVGTrackBudget::reject(const std::string& reason) {
  if (!failed) {
    failed = true;
    failureReason = reason;
  }
  if (shared != nullptr) {
    shared->reject(failureReason, instancePath);
  }
}

bool SVGTrackBudget::reserve(size_t count, size_t trackSamples) {
  if (failed || (shared != nullptr && shared->failed())) {
    return false;
  }
  if (count > maxSamplesPerTrack || trackSamples > maxSamplesPerTrack - count ||
      count > maxTotalSamples || totalSamples > maxTotalSamples - count) {
    reject("animation exceeded the output sample budget");
    return false;
  }
  if (shared != nullptr && !shared->consume(SVGBudgetKind::Samples, count)) {
    reject(shared->failureReason());
    return false;
  }
  totalSamples += count;
  return true;
}

SVGTrackClock SVGTrackCompiler::Clock(const Animation* animation,
                                      const AnimationTimeline* timeline) {
  SVGTrackClock clock = {};
  if (animation != nullptr) {
    clock.duration = animation->duration;
    clock.frameRate = animation->frameRate;
    clock.loop = animation->loop;
  }
  if (timeline != nullptr) {
    clock.evaluationOffset = timeline->evaluationOffset;
    clock.playing = timeline->playing;
  }
  return clock;
}

SVGTrackClock SVGTrackCompiler::Clock(const SVGAnimationBinding& binding) {
  auto clock = Clock(binding.animation, binding.timeline);
  clock.hasResolvedOffset = true;
  clock.resolvedOffsetUs = binding.offsetUs;
  clock.playing = binding.playing;
  return clock;
}

KeyValue SVGTrackCompiler::Evaluate(const Channel* channel, double frame) {
  if (channel == nullptr) {
    return 0.0f;
  }
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      return EvaluateTyped<float>(channel, frame);
    case ChannelValueType::Bool:
      return EvaluateTyped<bool>(channel, frame);
    case ChannelValueType::Int:
      return EvaluateTyped<int>(channel, frame);
    case ChannelValueType::String:
      return EvaluateTyped<std::string>(channel, frame);
    case ChannelValueType::ImageRef:
      return EvaluateTyped<ImageRef>(channel, frame);
    case ChannelValueType::Color:
      return EvaluateTyped<Color>(channel, frame);
    case ChannelValueType::Matrix:
      return EvaluateTyped<Matrix>(channel, frame);
    case ChannelValueType::Matrix3D:
      return EvaluateTyped<Matrix3D>(channel, frame);
    case ChannelValueType::PAGImage:
      return 0.0f;
  }
  return 0.0f;
}

std::vector<double> SVGTrackCompiler::MatrixComponents(const Channel* channel, double frame) {
  if (channel == nullptr || channel->valueType() != ChannelValueType::Matrix) {
    return {};
  }
  const auto* typed = static_cast<const TypedChannel<Matrix>*>(channel);
  const auto& keys = typed->keyframes;
  if (keys.empty()) {
    return {0, 0, 0, 0, 1, 1};
  }
  std::vector<DecomposedMatrix> values;
  for (const auto& key : keys) {
    const auto& matrix = key.value;
    auto value = DecomposeAffine(matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty);
    if (!values.empty()) {
      value.rotation = static_cast<float>(
          values.back().rotation +
          std::remainder(static_cast<double>(value.rotation) - values.back().rotation,
                         6.28318530717958647692));
    }
    values.push_back(value);
  }
  auto value = values.front();
  if (frame >= static_cast<double>(keys.back().time)) {
    value = values.back();
  } else if (frame > static_cast<double>(keys.front().time)) {
    const Keyframe<Matrix>* right = nullptr;
    const auto* left = SegmentAt(typed, frame, &right);
    size_t index = static_cast<size_t>(left - keys.data());
    value = values[index];
    if (!IsHold(left->interpolation)) {
      double fraction = (frame - static_cast<double>(left->time)) /
                        (static_cast<double>(right->time) - static_cast<double>(left->time));
      if (left->interpolation == KeyframeInterpolationType::Bezier) {
        fraction = SolveBezierEasing(left->bezierOut.x, left->bezierOut.y, right->bezierIn.x,
                                     right->bezierIn.y, fraction);
      }
      value = MixDecomposed(values[index], values[index + 1], static_cast<float>(fraction));
    }
  }
  constexpr double RadiansToDegrees = 57.2957795130823208768;
  return {value.translateX,
          value.translateY,
          value.rotation * RadiansToDegrees,
          value.skew * RadiansToDegrees,
          value.scaleX,
          value.scaleY};
}

namespace {

template <typename T>
bool NonlinearSourceClock(const Channel* channel) {
  const auto& keys = static_cast<const TypedChannel<T>*>(channel)->keyframes;
  for (size_t i = 0; i + 1 < keys.size(); ++i) {
    if (keys[i].interpolation == KeyframeInterpolationType::Bezier &&
        !DiagonalEasing(keys[i].bezierOut, keys[i + 1].bezierIn)) {
      return true;
    }
  }
  return false;
}

}  // namespace

bool SVGTrackCompiler::RequiresDocumentClock(const Channel* channel) {
  if (channel == nullptr) {
    return false;
  }
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      return NonlinearSourceClock<float>(channel);
    case ChannelValueType::Color:
      return NonlinearSourceClock<Color>(channel);
    case ChannelValueType::Matrix:
      return NonlinearSourceClock<Matrix>(channel);
    case ChannelValueType::Matrix3D:
      return NonlinearSourceClock<Matrix3D>(channel);
    default:
      return false;
  }
}

bool SVGTrackCompiler::CollectFrames(const Channel* channel, double duration,
                                     std::vector<double>* frames) {
  if (channel == nullptr || duration <= 0 || frames == nullptr) {
    return false;
  }
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      return CollectTypedFrames<float>(channel, duration, frames);
    case ChannelValueType::Bool:
      return CollectTypedFrames<bool>(channel, duration, frames);
    case ChannelValueType::Int:
      return CollectTypedFrames<int>(channel, duration, frames);
    case ChannelValueType::String:
      return CollectTypedFrames<std::string>(channel, duration, frames);
    case ChannelValueType::ImageRef:
      return CollectTypedFrames<ImageRef>(channel, duration, frames);
    case ChannelValueType::Color:
      return CollectTypedFrames<Color>(channel, duration, frames);
    case ChannelValueType::Matrix:
      return CollectTypedFrames<Matrix>(channel, duration, frames);
    case ChannelValueType::Matrix3D:
      return CollectTypedFrames<Matrix3D>(channel, duration, frames);
    case ChannelValueType::PAGImage:
      return false;
  }
  return false;
}

bool SVGTrackCompiler::CollectReachableFrames(const Channel* channel, const SVGTrackClock& clock,
                                              std::vector<double>* frames) {
  if (channel == nullptr || frames == nullptr) {
    return false;
  }
  int64_t durationUs = 0;
  int64_t offsetUs = 0;
  int64_t initialUs = 0;
  double initialFrame = 0;
  if (!clock.resolve(&durationUs, &offsetUs) || !clock.contentFrameAtUs(0, &initialFrame) ||
      !ResolveContentTime(0, offsetUs, durationUs, clock.loop, &initialUs)) {
    return false;
  }
  std::vector<double> result = {initialFrame};
  int64_t firstTick = clock.loop == LoopMode::Once ? initialUs : 0;
  int64_t lastTick = durationUs;
  if (clock.loop == LoopMode::Loop) {
    --lastTick;
  } else if (clock.loop == LoopMode::Once &&
             !ResolveContentTime(INT64_MAX, offsetUs, durationUs, clock.loop, &lastTick)) {
    return false;
  }
  if (clock.playing && firstTick < lastTick) {
    std::vector<double> keys;
    double lastFrame = static_cast<double>(lastTick) * clock.frameRate / 1000000;
    if (!CollectFrames(channel, lastFrame, &keys)) {
      return false;
    }
    for (auto key : keys) {
      int64_t tick = 0;
      if (clock.firstUsAtFrame(key, &tick) && tick >= firstTick && tick <= lastTick) {
        result.push_back(static_cast<double>(tick) * clock.frameRate / 1000000);
      }
    }
  }
  std::sort(result.begin(), result.end());
  result.erase(std::unique(result.begin(), result.end()), result.end());
  *frames = std::move(result);
  return true;
}

double SVGTrackCompiler::TransformError(const std::vector<SVGCompiledTransformPart>& parts,
                                        const std::vector<SVGExpressionBounds>& bounds,
                                        const std::vector<double>& errors, double extent,
                                        const std::vector<SVGTransformConstantError>& constants) {
  if (!std::isfinite(extent) || extent <= 0 || bounds.size() != errors.size()) {
    return std::numeric_limits<double>::infinity();
  }
  double norm = 1;
  double error = 0;
  std::vector<double> prefixNorms;
  for (size_t index = 0; index < parts.size(); ++index) {
    const auto& part = parts[index];
    prefixNorms.push_back(norm + error);
    if (part.first >= bounds.size() || part.count == 0 || part.count > bounds.size() - part.first) {
      return std::numeric_limits<double>::infinity();
    }
    double localNorm = 1;
    double localError = errors[part.first];
    if (part.type == "translate" || part.type == "scale") {
      if (part.count != 2) {
        return std::numeric_limits<double>::infinity();
      }
      const auto& xRange = bounds[part.first].value;
      const auto& yRange = bounds[part.first + 1].value;
      auto x = std::max(std::fabs(xRange.low), std::fabs(xRange.high));
      auto y = std::max(std::fabs(yRange.low), std::fabs(yRange.high));
      localError = std::max(localError, errors[part.first + 1]);
      if (part.type == "translate") {
        localNorm = 1 + std::max(x, y) / extent;
        localError /= extent;
      } else {
        localNorm = std::max({1.0, x, y});
      }
    } else if (part.type == "rotate") {
      localNorm = bounds[part.first].value.low == 0 && bounds[part.first].value.high == 0
                      ? 1
                      : 1.41421356237309504880;
      localError *= 0.034906585039886591538;
    } else if (part.type == "skewX" || part.type == "skewY") {
      constexpr double Radians = 0.017453292519943295769;
      constexpr double Pi = 3.14159265358979323846;
      auto low = (bounds[part.first].value.low - errors[part.first]) * Radians;
      auto high = (bounds[part.first].value.high + errors[part.first]) * Radians;
      if (std::ceil((low - Pi / 2) / Pi) <= std::floor((high - Pi / 2) / Pi)) {
        return std::numeric_limits<double>::infinity();
      }
      auto tangent = std::max(std::fabs(std::tan(low)), std::fabs(std::tan(high)));
      localNorm = 1 + tangent;
      localError *= Radians * (1 + tangent * tangent);
    } else {
      return std::numeric_limits<double>::infinity();
    }
    if (!std::isfinite(localNorm) || !std::isfinite(localError) || localError < 0) {
      return std::numeric_limits<double>::infinity();
    }
    error = Upper(error * localNorm + (norm + error) * localError);
    norm = Upper(norm * localNorm);
    for (const auto& constant : constants) {
      if (constant.startOperation > constant.endOperation ||
          constant.endOperation >= parts.size() || !std::isfinite(constant.normalizedError) ||
          constant.normalizedError < 0) {
        return std::numeric_limits<double>::infinity();
      }
      if (constant.endOperation == index) {
        error = Upper(error + prefixNorms[constant.startOperation] * constant.normalizedError);
      }
    }
  }
  return Upper(error * extent * 1.41421356237309504880);
}

bool SVGTrackCompiler::ClipSpline(const std::array<double, 4>& source, double start,
                                  std::array<double, 4>* clipped, double* progress) {
  if (clipped == nullptr || progress == nullptr || start < 0 || start >= 1 ||
      !ValidSplineControls(source)) {
    return false;
  }
  ParameterCurve curve;
  curve.x = {0, source[0], source[2], 1};
  curve.y = {0, source[1], source[3], 1};
  auto cropped = Clip(curve, start, 1);
  *progress = cropped.y[0];
  return NativeSpline(cropped, clipped);
}

namespace {

bool CompileHeldPose(const Channel* channel, const SVGTrackClock& clock, SVGTrackBudget* budget,
                     SVGCompiledTrack* track, float scale, float minValue, float maxValue,
                     float offset) {
  auto value = SVGTrackCompiler::Evaluate(channel, clock.contentFrame(0));
  if (auto* number = std::get_if<float>(&value)) {
    if (!std::isfinite(*number)) {
      budget->reject("initial scalar pose is non-finite");
      return false;
    }
    *number = MapScalarValue(*number, scale, offset, minValue, maxValue);
    if (!std::isfinite(*number)) {
      budget->reject("initial scalar pose is non-finite");
      return false;
    }
  } else if (auto* color = std::get_if<Color>(&value)) {
    if (!std::isfinite(color->red) || !std::isfinite(color->green) || !std::isfinite(color->blue) ||
        !std::isfinite(color->alpha)) {
      budget->reject("initial color pose is non-finite");
      return false;
    }
    track->metric = SVGErrorMetric::Color;
  }
  if (!budget->reserve(2, 0)) {
    return false;
  }
  track->initialValue = value;
  track->segments.push_back(
      {0, clock.endFrame(), value, value, SVGCompiledSegmentKind::Hold, {0, 0, 1, 1}});
  track->certificates.push_back({0, clock.endFrame(), 0, 0, 0});
  track->events = {{0, value, value}, {clock.endFrame(), value, value}};
  return true;
}

}  // namespace

bool SVGTrackCompiler::Compile(const Channel* channel, const SVGTrackClock& clock,
                               SVGTrackBudget* budget, SVGCompiledTrack* track, float scale,
                               float minValue, float maxValue, float offset) {
  if (budget == nullptr) {
    return false;
  }
  if (channel == nullptr || track == nullptr || clock.endFrame() <= 0 ||
      !std::isfinite(clock.frameRate) || clock.frameRate <= 0 || !std::isfinite(scale) ||
      !std::isfinite(offset) || !std::isfinite(minValue) || !std::isfinite(maxValue) ||
      minValue > maxValue || !std::isfinite(budget->tolerance) || budget->tolerance <= 0) {
    budget->reject("invalid typed track input or content clock");
    return false;
  }
  std::string reason;
  if (!ValidateAnimationChannel(nullptr, channel, &reason)) {
    budget->reject(reason);
    return false;
  }
  if (offset != 0.0f && channel->valueType() != ChannelValueType::Float) {
    budget->reject("non-scalar channel cannot apply a scalar offset");
    return false;
  }
  *track = {};
  track->clock = clock;
  bool held =
      !clock.playing || (clock.loop == LoopMode::Once && clock.contentFrame(0) == clock.endFrame());
  if (held && channel->valueType() != ChannelValueType::Matrix3D &&
      channel->valueType() != ChannelValueType::PAGImage) {
    return CompileHeldPose(channel, clock, budget, track, scale, minValue, maxValue, offset);
  }
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      return CompileFloat(channel, clock, budget, track, scale, minValue, maxValue, offset);
    case ChannelValueType::Color:
      track->metric = SVGErrorMetric::Color;
      return CompileColor(channel, clock, budget, track);
    case ChannelValueType::Bool:
      return CompileTyped<bool>(channel, clock, budget, track);
    case ChannelValueType::Int:
      return CompileTyped<int>(channel, clock, budget, track);
    case ChannelValueType::String:
      return CompileTyped<std::string>(channel, clock, budget, track);
    case ChannelValueType::ImageRef:
      return CompileTyped<ImageRef>(channel, clock, budget, track);
    case ChannelValueType::Matrix:
      return CompileTyped<Matrix>(channel, clock, budget, track);
    case ChannelValueType::Matrix3D:
    case ChannelValueType::PAGImage:
      budget->reject("the channel value cannot be represented by an affine SVG track");
      return false;
  }
  return false;
}

namespace {

bool ConvertCompiledValue(const ChannelDef& field, KeyValue* value) {
  if (value->index() == static_cast<size_t>(field.runtimeType)) {
    return field.isRuntimeValueValid == nullptr || field.isRuntimeValueValid(*value);
  }
  KeyValue converted;
  if (field.convertToRuntime == nullptr || !field.convertToRuntime(*value, &converted)) {
    return false;
  }
  *value = std::move(converted);
  return true;
}

}  // namespace

bool SVGTrackCompiler::CompileForTarget(const Node* target, const Channel* channel,
                                        const SVGTrackClock& clock, SVGTrackBudget* budget,
                                        SVGCompiledTrack* track) {
  if (budget == nullptr) {
    return false;
  }
  std::string reason;
  if (!ValidateAnimationChannel(target, channel, &reason) ||
      !Compile(channel, clock, budget, track)) {
    if (!reason.empty()) {
      budget->reject(reason);
    }
    return false;
  }
  const auto* field =
      target != nullptr ? FindAnimationChannelDef(target->nodeType(), channel->name) : nullptr;
  if (field == nullptr || field->authorType == field->runtimeType) {
    return true;
  }
  if (field->authorType == ChannelValueType::ImageRef &&
      field->runtimeType == ChannelValueType::PAGImage) {
    return true;
  }
  if (!ConvertCompiledValue(*field, &track->initialValue)) {
    budget->reject("compiled author value cannot be materialized for its runtime target");
    return false;
  }
  for (auto& segment : track->segments) {
    if (!ConvertCompiledValue(*field, &segment.startValue) ||
        !ConvertCompiledValue(*field, &segment.endValue)) {
      budget->reject("compiled author segment cannot be materialized for its runtime target");
      return false;
    }
  }
  for (auto& event : track->events) {
    if (!ConvertCompiledValue(*field, &event.value) ||
        !ConvertCompiledValue(*field, &event.leftValue)) {
      budget->reject("compiled author event cannot be materialized for its runtime target");
      return false;
    }
  }
  return true;
}

bool SVGTrackCompiler::Range(const Channel* channel, double startFrame, double endFrame,
                             std::vector<SVGInterval>* ranges) {
  if (channel == nullptr || ranges == nullptr || endFrame < startFrame) {
    return false;
  }
  ranges->clear();
  if (channel->valueType() == ChannelValueType::Float) {
    return TypedRange<float>(channel, startFrame, endFrame, ranges);
  }
  if (channel->valueType() == ChannelValueType::Color) {
    return TypedRange<Color>(channel, startFrame, endFrame, ranges);
  }
  if (channel->valueType() == ChannelValueType::Matrix3D) {
    SVGExpressionEvaluator expression;
    std::vector<size_t> outputs;
    for (size_t i = 0; i < 16; ++i) {
      outputs.push_back(expression.Keyframe(channel, i));
    }
    expression.Outputs(outputs);
    std::vector<SVGExpressionBounds> bounds;
    if (!expression.bounds(startFrame, endFrame, &bounds)) {
      return false;
    }
    for (const auto& bound : bounds) {
      ranges->push_back(bound.value);
    }
    return true;
  }
  if (channel->valueType() == ChannelValueType::Matrix) {
    const auto* typed = static_cast<const TypedChannel<Matrix>*>(channel);
    const Keyframe<Matrix>* right = nullptr;
    const auto* left = SegmentAt(typed, startFrame, &right);
    auto values = MatrixComponents(channel, startFrame);
    if (left == nullptr || IsHold(left->interpolation)) {
      for (auto value : values) {
        ranges->push_back({value, value});
      }
      return !ranges->empty();
    }
    if (endFrame > static_cast<double>(right->time)) {
      return false;
    }
    auto a = MatrixComponents(channel, static_cast<double>(left->time));
    auto b = MatrixComponents(channel, static_cast<double>(right->time));
    auto curve = CurveBetween(*left, *right, startFrame, endFrame);
    for (size_t i = 0; i < a.size(); ++i) {
      ranges->push_back(CurveHull(curve, ScalarControls(curve, a[i], b[i], 1, 0)));
    }
    return true;
  }
  return false;
}

double SVGTrackCompiler::LinearResidual(const Channel* channel, double startFrame, double endFrame,
                                        size_t component) {
  if (channel == nullptr || endFrame <= startFrame) {
    return 0;
  }
  if (channel->valueType() == ChannelValueType::Float) {
    const auto* typed = static_cast<const TypedChannel<float>*>(channel);
    const Keyframe<float>* right = nullptr;
    const auto* left = SegmentAt(typed, startFrame, &right);
    if (left == nullptr || IsHold(left->interpolation)) {
      return 0;
    }
    if (endFrame > static_cast<double>(right->time)) {
      return std::numeric_limits<double>::infinity();
    }
    auto curve = CurveBetween(*left, *right, startFrame, endFrame);
    auto controls = ScalarControls(curve, left->value, right->value, 1, 0);
    auto error = Residual(curve, controls, -std::numeric_limits<double>::infinity(),
                          std::numeric_limits<double>::infinity());
    return curve.solverPrecision > 0 ? Upper(error + Quantization(curve, controls)) : error;
  }
  if (channel->valueType() == ChannelValueType::Color && component < 4) {
    const auto* typed = static_cast<const TypedChannel<Color>*>(channel);
    const Keyframe<Color>* right = nullptr;
    const auto* left = SegmentAt(typed, startFrame, &right);
    if (left == nullptr || IsHold(left->interpolation)) {
      return 0;
    }
    if (endFrame > static_cast<double>(right->time) ||
        (left->value.colorSpace != ColorSpace::SRGB && component != 3)) {
      return std::numeric_limits<double>::infinity();
    }
    auto a = ColorComponents(left->value);
    auto b = ColorComponents(ConvertColorSpace(right->value, left->value.colorSpace));
    auto curve = CurveBetween(*left, *right, startFrame, endFrame);
    auto controls = ScalarControls(curve, a[component], b[component], 1, 0);
    auto error = Residual(curve, controls, 0, 1);
    return curve.solverPrecision > 0 ? Upper(error + Quantization(curve, controls)) : error;
  }
  if (channel->valueType() == ChannelValueType::Matrix && component < 6) {
    const auto* typed = static_cast<const TypedChannel<Matrix>*>(channel);
    const Keyframe<Matrix>* right = nullptr;
    const auto* left = SegmentAt(typed, startFrame, &right);
    if (left == nullptr || IsHold(left->interpolation)) {
      return 0;
    }
    if (endFrame > static_cast<double>(right->time)) {
      return std::numeric_limits<double>::infinity();
    }
    auto a = MatrixComponents(channel, static_cast<double>(left->time));
    auto b = MatrixComponents(channel, static_cast<double>(right->time));
    auto curve = CurveBetween(*left, *right, startFrame, endFrame);
    auto controls = ScalarControls(curve, a[component], b[component], 1, 0);
    auto error = Residual(curve, controls, -std::numeric_limits<double>::infinity(),
                          std::numeric_limits<double>::infinity());
    return curve.solverPrecision > 0 ? Upper(error + Quantization(curve, controls)) : error;
  }
  return std::numeric_limits<double>::infinity();
}

namespace {

bool AddClockFrame(int64_t value, int64_t endUs, SVGTrackBudget* budget,
                   std::vector<double>* frames) {
  if (value < 0 || value > endUs) {
    return true;
  }
  if (frames->size() >= budget->maxSamplesPerTrack) {
    budget->reject("merged clock exceeded the mandatory event budget");
    return false;
  }
  frames->push_back(static_cast<double>(value));
  return true;
}

bool CheckedTimeAdd(int64_t a, int64_t b, int64_t* result) {
  if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b)) {
    return false;
  }
  *result = a + b;
  return true;
}

int64_t ClockModulo(int64_t value, int64_t period) {
  auto result = value % period;
  return result < 0 ? result + period : result;
}

bool ContentTick(double frame, float frameRate, int64_t* tick) {
  if (!std::isfinite(frame) || frame < 0) {
    return false;
  }
  if (frame == 0) {
    *tick = 0;
    return true;
  }
  double value = std::ceil(frame * 1000000 / frameRate);
  if (!std::isfinite(value) || value < 0 || value >= 0x1p63) {
    return false;
  }
  auto high = static_cast<int64_t>(value);
  if (static_cast<double>(high) * frameRate / 1000000 < frame) {
    high = INT64_MAX;
    if (static_cast<double>(high) * frameRate / 1000000 < frame) {
      return false;
    }
  } else if (high == 0 || static_cast<double>(high - 1) * frameRate / 1000000 < frame) {
    *tick = high;
    return true;
  }
  int64_t low = 0;
  while (high - low > 1) {
    auto middle = low + (high - low) / 2;
    if (static_cast<double>(middle) * frameRate / 1000000 >= frame) {
      high = middle;
    } else {
      low = middle;
    }
  }
  *tick = high;
  return true;
}

// A sliver after an event is only needed where the source value actually steps; a continuous key
// shares its value across the boundary, so splitting there would inject a spurious track edge.
bool IsDiscreteClockEvent(const Channel* channel, double frame) {
  if (channel == nullptr) {
    return false;
  }
  auto before = SVGTrackCompiler::Evaluate(
      channel, std::nextafter(frame, -std::numeric_limits<double>::infinity()));
  auto after = SVGTrackCompiler::Evaluate(channel, frame);
  return before != after;
}

bool AddPeriodicClockFrames(int64_t phase, int64_t period, int64_t endUs, SVGTrackBudget* budget,
                            std::vector<double>* frames) {
  for (int64_t time = phase; time <= endUs;) {
    if (!AddClockFrame(time, endUs, budget, frames)) {
      return false;
    }
    if (time > endUs - period) {
      break;
    }
    time += period;
  }
  return true;
}

}  // namespace

bool SVGTrackClock::firstUsAtFrame(double frame, int64_t* microseconds) const {
  return microseconds != nullptr && std::isfinite(frameRate) && frameRate > 0 &&
         ContentTick(frame, frameRate, microseconds);
}

bool SVGTrackCompiler::CollectClockFrames(const Channel* channel, const SVGTrackClock& sourceClock,
                                          int64_t endUs, SVGTrackBudget* budget,
                                          std::vector<double>* frames) {
  int64_t durationUs = 0;
  int64_t offsetUs = 0;
  if (budget == nullptr || frames == nullptr) {
    return false;
  }
  if (endUs <= 0 || !sourceClock.resolve(&durationUs, &offsetUs)) {
    budget->reject("merged animation has an invalid source clock");
    return false;
  }
  if (!sourceClock.playing) {
    return true;
  }
  std::vector<double> contentFrames = {0, sourceClock.endFrame()};
  if (channel != nullptr && !CollectFrames(channel, sourceClock.endFrame(), &contentFrames)) {
    budget->reject("merged animation has an invalid typed source");
    return false;
  }
  std::vector<int64_t> ticks;
  for (double frame : contentFrames) {
    int64_t tick = 0;
    if (!sourceClock.firstUsAtFrame(frame, &tick)) {
      budget->reject("source key time cannot be represented as an integer clock event");
      return false;
    }
    ticks.push_back(std::min(tick, durationUs));
  }
  if (sourceClock.loop == LoopMode::Once) {
    for (auto tick : ticks) {
      int64_t event = 0;
      if (CheckedTimeAdd(offsetUs, tick, &event)) {
        if (!AddClockFrame(event, endUs, budget, frames) ||
            (event < INT64_MAX && IsDiscreteClockEvent(channel, static_cast<double>(tick)) &&
             !AddClockFrame(event + 1, endUs, budget, frames))) {
          return false;
        }
      }
    }
  } else {
    int64_t period = sourceClock.loop == LoopMode::PingPong ? durationUs * 2 : durationUs;
    int64_t offset = ClockModulo(offsetUs, period);
    for (auto tick : ticks) {
      auto phase = ClockModulo(offset - ClockModulo(-tick, period), period);
      if (!AddPeriodicClockFrames(phase, period, endUs, budget, frames) ||
          !AddPeriodicClockFrames(phase == period - 1 ? 0 : phase + 1, period, endUs, budget,
                                  frames)) {
        return false;
      }
      if (sourceClock.loop == LoopMode::PingPong && tick > 0) {
        auto reverse = period - tick + 1;
        auto reversePhase = ClockModulo(offset - ClockModulo(-reverse, period), period);
        if (!AddPeriodicClockFrames(reversePhase, period, endUs, budget, frames)) {
          return false;
        }
      }
    }
  }
  std::sort(frames->begin(), frames->end());
  frames->erase(std::unique(frames->begin(), frames->end()), frames->end());
  return true;
}

bool SVGTrackCompiler::CompileExpression(const SVGExpressionEvaluator& evaluator,
                                         SVGTrackBudget* budget, SVGCompiledNumericTrack* track) {
  if (budget == nullptr) {
    return false;
  }
  for (const auto* channel : evaluator.channels()) {
    std::string reason;
    if (!ValidateAnimationChannel(nullptr, channel, &reason)) {
      budget->reject(reason);
      return false;
    }
  }
  SVGTrackClock clock = {};
  std::vector<double> boundaries;
  return evaluator.resolveClock(budget, &clock, &boundaries) &&
         CompileLinear(evaluator, {}, clock, budget, track, boundaries);
}

bool SVGTrackCompiler::CompileLinear(const SVGNumericTrackEvaluator& evaluator,
                                     const std::vector<const Channel*>& channels,
                                     const SVGTrackClock& clock, SVGTrackBudget* budget,
                                     SVGCompiledNumericTrack* track,
                                     const std::vector<double>& additionalFrames) {
  if (budget == nullptr) {
    return false;
  }
  if (track == nullptr || clock.endFrame() <= 0 || !std::isfinite(clock.frameRate) ||
      clock.frameRate <= 0 || !std::isfinite(budget->tolerance) || budget->tolerance <= 0) {
    budget->reject("invalid numeric track input or content clock");
    return false;
  }
  *track = {};
  track->clock = clock;
  track->metric = evaluator.errorMetric();
  if (additionalFrames.size() > budget->maxSamplesPerTrack) {
    budget->reject("derived animation exceeded its mandatory event budget");
    return false;
  }
  std::vector<double> frames = {0, clock.endFrame()};
  for (auto frame : additionalFrames) {
    if (!std::isfinite(frame) || frame < 0 || frame > clock.endFrame()) {
      budget->reject("derived animation has an invalid mandatory event");
      return false;
    }
    frames.push_back(frame);
  }
  for (const auto* channel : channels) {
    std::string reason;
    if (channel != nullptr && !ValidateAnimationChannel(nullptr, channel, &reason)) {
      budget->reject(reason);
      return false;
    }
    if (channel != nullptr && !CollectFrames(channel, clock.endFrame(), &frames)) {
      budget->reject("invalid source channel for derived animation");
      return false;
    }
  }
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  AppendClockOrigin(clock, &frames);
  if (!evaluator.evaluate(clock.contentFrame(0), &track->initialValue) ||
      !evaluator.evaluate(clock.endFrame(), &track->finalValue) ||
      !FiniteNumericValues(track->initialValue, track->initialValue.size()) ||
      !FiniteNumericValues(track->finalValue, track->initialValue.size())) {
    budget->reject("derived animation initial or final evaluation failed");
    return false;
  }
  for (double frame : frames) {
    SVGNumericTrackEvent event = {};
    event.frame = frame;
    // The left limit of the content origin is the origin itself; probing below frame zero would
    // leave the clock domain even though no earlier content exists.
    double leftFrame =
        frame > 0 ? std::nextafter(frame, -std::numeric_limits<double>::infinity()) : frame;
    if (!evaluator.evaluate(frame, &event.value) ||
        !evaluator.evaluate(leftFrame, &event.leftValue) ||
        !FiniteNumericValues(event.value, track->initialValue.size()) ||
        !FiniteNumericValues(event.leftValue, track->initialValue.size())) {
      budget->reject("derived animation event evaluation failed");
      return false;
    }
    track->events.push_back(std::move(event));
  }
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    if (!CompileLinearInterval(evaluator, frames[i], frames[i + 1], 0, budget, track)) {
      return false;
    }
  }
  return !track->segments.empty();
}

namespace {

struct ExpressionJet {
  SVGInterval value = {};
  SVGInterval first = {};
  SVGInterval second = {};
  double roundoff = 0;
  bool smooth = true;
  bool valid = true;
};

SVGInterval Interval(double value) {
  return {value, value};
}

double Magnitude(SVGInterval value) {
  return std::max(std::fabs(value.low), std::fabs(value.high));
}

SVGInterval Add(SVGInterval a, SVGInterval b) {
  if (a.low == 0 && a.high == 0) {
    return b;
  }
  if (b.low == 0 && b.high == 0) {
    return a;
  }
  return {Lower(a.low + b.low), Upper(a.high + b.high)};
}

SVGInterval Negate(SVGInterval value) {
  return {-value.high, -value.low};
}

SVGInterval Subtract(SVGInterval a, SVGInterval b) {
  return Add(a, Negate(b));
}

SVGInterval Multiply(SVGInterval a, SVGInterval b) {
  if ((a.low == 0 && a.high == 0) || (b.low == 0 && b.high == 0)) {
    return {};
  }
  const double values[] = {a.low * b.low, a.low * b.high, a.high * b.low, a.high * b.high};
  return {Lower(*std::min_element(std::begin(values), std::end(values))),
          Upper(*std::max_element(std::begin(values), std::end(values)))};
}

SVGInterval Square(SVGInterval value) {
  if (value.low == 0 && value.high == 0) {
    return {};
  }
  double a = value.low * value.low;
  double b = value.high * value.high;
  double low = value.low <= 0 && value.high >= 0 ? 0 : std::min(a, b);
  return {std::max(0.0, Lower(low)), Upper(std::max(a, b))};
}

SVGInterval Reciprocal(SVGInterval value) {
  if (value.low <= 0 && value.high >= 0) {
    return {-std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
  }
  return {Lower(1 / value.high), Upper(1 / value.low)};
}

SVGInterval Divide(SVGInterval a, SVGInterval b) {
  return Multiply(a, Reciprocal(b));
}

SVGInterval Trig(SVGInterval value, bool cosine) {
  constexpr double Pi = 3.14159265358979323846;
  if (!std::isfinite(value.low) || !std::isfinite(value.high) || value.high - value.low >= 2 * Pi) {
    return {-1, 1};
  }
  double a = cosine ? std::cos(value.low) : std::sin(value.low);
  double b = cosine ? std::cos(value.high) : std::sin(value.high);
  double low = std::min(a, b);
  double high = std::max(a, b);
  double shift = cosine ? 0 : Pi / 2;
  double first = std::ceil((value.low - shift) / Pi);
  double last = std::floor((value.high - shift) / Pi);
  if (first <= last) {
    double extremum = std::fmod(std::fabs(first), 2) == 0 ? 1 : -1;
    low = std::min(low, extremum);
    high = std::max(high, extremum);
    if (last > first) {
      low = -1;
      high = 1;
    }
  }
  return {std::max(-1.0, Lower(low)), std::min(1.0, Upper(high))};
}

ExpressionJet JetAdd(const ExpressionJet& a, const ExpressionJet& b, bool subtract) {
  ExpressionJet result = {};
  result.value = subtract ? Subtract(a.value, b.value) : Add(a.value, b.value);
  result.first = subtract ? Subtract(a.first, b.first) : Add(a.first, b.first);
  result.second = subtract ? Subtract(a.second, b.second) : Add(a.second, b.second);
  result.roundoff = Upper(a.roundoff + b.roundoff);
  result.smooth = a.smooth && b.smooth;
  result.valid = a.valid && b.valid;
  return result;
}

ExpressionJet JetMultiply(const ExpressionJet& a, const ExpressionJet& b) {
  ExpressionJet result = {};
  result.value = Multiply(a.value, b.value);
  result.first = Add(Multiply(a.first, b.value), Multiply(a.value, b.first));
  result.second = Add(Add(Multiply(a.second, b.value), Multiply(a.value, b.second)),
                      Multiply(Interval(2), Multiply(a.first, b.first)));
  result.roundoff = Upper(a.roundoff * Magnitude(b.value) + b.roundoff * Magnitude(a.value) +
                          a.roundoff * b.roundoff);
  result.smooth = a.smooth && b.smooth;
  result.valid = a.valid && b.valid;
  return result;
}

ExpressionJet JetReciprocal(const ExpressionJet& source) {
  ExpressionJet result = {};
  result.value = Reciprocal(source.value);
  auto square = Multiply(result.value, result.value);
  result.first = Negate(Multiply(source.first, square));
  result.second = Subtract(Multiply(Interval(2), Multiply(Multiply(source.first, source.first),
                                                          Multiply(square, result.value))),
                           Multiply(source.second, square));
  double minimum = std::min(std::fabs(source.value.low), std::fabs(source.value.high));
  result.valid = source.valid && !(source.value.low <= 0 && source.value.high >= 0);
  result.smooth = source.smooth;
  result.roundoff = result.valid && minimum > source.roundoff
                        ? Upper(source.roundoff / (minimum * (minimum - source.roundoff)))
                        : std::numeric_limits<double>::infinity();
  return result;
}

ExpressionJet JetLog(const ExpressionJet& source) {
  ExpressionJet result = {};
  result.valid = source.valid && source.value.low > 0;
  if (!result.valid) {
    return result;
  }
  result.value = {Lower(std::log(source.value.low)), Upper(std::log(source.value.high))};
  auto inverse = Reciprocal(source.value);
  result.first = Multiply(source.first, inverse);
  result.second =
      Subtract(Multiply(source.second, inverse),
               Multiply(Multiply(source.first, source.first), Multiply(inverse, inverse)));
  result.smooth = source.smooth;
  result.roundoff = source.value.low > source.roundoff
                        ? Upper(source.roundoff / (source.value.low - source.roundoff))
                        : std::numeric_limits<double>::infinity();
  return result;
}

ExpressionJet JetExp(const ExpressionJet& source) {
  ExpressionJet result = {};
  result.value = {Lower(std::exp(source.value.low)), Upper(std::exp(source.value.high))};
  result.first = Multiply(result.value, source.first);
  result.second = Multiply(result.value, Add(source.second, Multiply(source.first, source.first)));
  result.smooth = source.smooth;
  result.valid = source.valid;
  result.roundoff = Upper(std::exp(source.value.high + source.roundoff) * source.roundoff);
  return result;
}

SVGInterval FirstHull(const std::array<double, 4>& values) {
  const double derivatives[] = {3 * (values[1] - values[0]), 3 * (values[2] - values[1]),
                                3 * (values[3] - values[2])};
  double magnitude = 1;
  for (auto value : derivatives) {
    magnitude = std::max(magnitude, std::fabs(value));
  }
  double pad = 64 * std::numeric_limits<double>::epsilon() * magnitude;
  return {Lower(*std::min_element(std::begin(derivatives), std::end(derivatives)) - pad),
          Upper(*std::max_element(std::begin(derivatives), std::end(derivatives)) + pad)};
}

SVGInterval SecondHull(const std::array<double, 4>& values) {
  double a = 6 * (values[2] - 2 * values[1] + values[0]);
  double b = 6 * (values[3] - 2 * values[2] + values[1]);
  double pad =
      64 * std::numeric_limits<double>::epsilon() * std::max({1.0, std::fabs(a), std::fabs(b)});
  return {Lower(std::min(a, b) - pad), Upper(std::max(a, b) + pad)};
}

template <typename T>
ExpressionJet TypedKeyframeJet(const Channel* channel, size_t component, double start, double end) {
  ExpressionJet result = {};
  const auto* typed = static_cast<const TypedChannel<T>*>(channel);
  const Keyframe<T>* right = nullptr;
  const auto* left = SegmentAt(typed, start, &right);
  std::vector<SVGInterval> ranges;
  if (!SVGTrackCompiler::Range(channel, start, end, &ranges) || component >= ranges.size()) {
    result.valid = false;
    return result;
  }
  result.value = ranges[component];
  if (left == nullptr || IsHold(left->interpolation)) {
    return result;
  }
  result.roundoff =
      Upper(8 * std::numeric_limits<float>::epsilon() * std::max(1.0, Magnitude(result.value)));
  double a = 0;
  double b = 0;
  if constexpr (std::is_same<T, float>::value) {
    a = left->value;
    b = right->value;
    if (a == b) {
      result.value = Interval(a);
      result.roundoff = 0;
      return result;
    }
  } else if constexpr (std::is_same<T, Color>::value) {
    if (left->value.colorSpace != ColorSpace::SRGB && component != 3) {
      result.smooth = false;
      return result;
    }
    a = ColorComponents(left->value)[component];
    b = ColorComponents(ConvertColorSpace(right->value, left->value.colorSpace))[component];
  } else {
    a = SVGTrackCompiler::MatrixComponents(channel, static_cast<double>(left->time))[component];
    b = SVGTrackCompiler::MatrixComponents(channel, static_cast<double>(right->time))[component];
  }
  auto curve = CurveBetween(*left, *right, start, end);
  result.roundoff = Upper(result.roundoff + Quantization(curve, ScalarControls(curve, a, b, 1, 0)));
  if constexpr (std::is_same<T, Color>::value) {
    auto raw = CurveHull(curve, ScalarControls(curve, a, b, 1, 0));
    if (raw.high <= 0 || raw.low >= 1) {
      return result;
    }
    if (raw.low < 0 || raw.high > 1) {
      result.smooth = false;
      return result;
    }
  }
  auto x1 = FirstHull(curve.x);
  auto x2 = SecondHull(curve.x);
  auto y1 = FirstHull(curve.y);
  auto y2 = SecondHull(curve.y);
  if (x1.low <= 0) {
    result.smooth = false;
    return result;
  }
  double span = static_cast<double>(right->time) - static_cast<double>(left->time);
  result.first = Multiply(Interval((b - a) / span), Divide(y1, x1));
  result.second = Multiply(
      Interval((b - a) / (span * span)),
      Divide(Subtract(Multiply(y2, x1), Multiply(y1, x2)), Multiply(Multiply(x1, x1), x1)));
  return result;
}

ExpressionJet Matrix3DKeyframeJet(const SVGExpressionNode& node, double start, double end);

ExpressionJet ContentKeyframeJet(const SVGExpressionNode& node, double start, double end) {
  if (node.channel == nullptr) {
    ExpressionJet result = {};
    result.valid = false;
    return result;
  }
  switch (node.channel->valueType()) {
    case ChannelValueType::Float:
      return TypedKeyframeJet<float>(node.channel, node.component, start, end);
    case ChannelValueType::Color:
      return TypedKeyframeJet<Color>(node.channel, node.component, start, end);
    case ChannelValueType::Matrix:
      return TypedKeyframeJet<Matrix>(node.channel, node.component, start, end);
    case ChannelValueType::Matrix3D:
      return Matrix3DKeyframeJet(node, start, end);
    default: {
      ExpressionJet result = {};
      result.valid = false;
      return result;
    }
  }
}

bool KeyframeComponent(const SVGExpressionNode& node, double frame, double* output);

bool ContinuousClockInterval(const SVGTrackClock& clock, int64_t startUs, int64_t endUs) {
  if (!clock.playing || clock.loop == LoopMode::Once || startUs == endUs) {
    return true;
  }
  int64_t durationUs = 0;
  int64_t offsetUs = 0;
  if (!clock.resolve(&durationUs, &offsetUs)) {
    return false;
  }
  auto period = clock.loop == LoopMode::PingPong ? durationUs * 2 : durationUs;
  auto phase = ClockModulo(ClockModulo(startUs, period) - ClockModulo(offsetUs, period), period);
  auto span = endUs - startUs;
  if (span >= period - phase) {
    return false;
  }
  return clock.loop != LoopMode::PingPong || phase > durationUs || span <= durationUs - phase;
}

ExpressionJet KeyframeJet(const SVGExpressionNode& node, double start, double end) {
  if (!node.documentClock) {
    return ContentKeyframeJet(node, start, end);
  }
  ExpressionJet result = {};
  if (!std::isfinite(start) || !std::isfinite(end) || start < 0 || end >= 0x1p63) {
    result.valid = false;
    return result;
  }
  auto startUs = static_cast<int64_t>(start);
  auto endUs = static_cast<int64_t>(std::nextafter(end, start));
  double a = 0;
  double b = 0;
  if (!ContinuousClockInterval(node.sourceClock, startUs, endUs) ||
      !node.sourceClock.contentFrameAtUs(startUs, &a) ||
      !node.sourceClock.contentFrameAtUs(endUs, &b)) {
    result.valid = false;
    return result;
  }
  if (startUs == endUs || a == b) {
    double value = 0;
    if (!KeyframeComponent(node, start, &value)) {
      result.valid = false;
    } else {
      result.value = Interval(value);
    }
    return result;
  }
  result = ContentKeyframeJet(node, std::min(a, b), std::max(a, b));
  double rate = static_cast<double>(node.sourceClock.frameRate) / 1000000;
  result.first = Multiply(result.first, Interval(a < b ? rate : -rate));
  result.second = Multiply(result.second, Interval(rate * rate));
  result.roundoff = Upper(result.roundoff + Magnitude(result.first));
  return result;
}

bool ExactScalarRange(const SVGExpressionNode& node, double start, double end, SVGInterval* range) {
  if (node.channel == nullptr || node.channel->valueType() != ChannelValueType::Float) {
    return false;
  }
  if (node.documentClock) {
    if (start < 0 || end >= 0x1p63 || !std::isfinite(start) || !std::isfinite(end)) {
      return false;
    }
    auto first = static_cast<int64_t>(start);
    auto last = static_cast<int64_t>(std::nextafter(end, start));
    if (!ContinuousClockInterval(node.sourceClock, first, last)) {
      return false;
    }
    if (first == last || !node.sourceClock.playing) {
      double value = 0;
      if (!KeyframeComponent(node, start, &value)) {
        return false;
      }
      *range = {value, value};
      return true;
    }
    if (!node.sourceClock.contentFrameAtUs(first, &start) ||
        !node.sourceClock.contentFrameAtUs(last, &end)) {
      return false;
    }
    if (start > end) {
      std::swap(start, end);
    }
  }
  std::vector<SVGInterval> values;
  if (!SVGTrackCompiler::Range(node.channel, start, end, &values) || values.empty()) {
    return false;
  }
  auto low = static_cast<double>(static_cast<float>(values[0].low));
  auto high = static_cast<double>(static_cast<float>(values[0].high));
  if (!std::isfinite(low) || !std::isfinite(high)) {
    return false;
  }
  *range = {low, high};
  return true;
}

ExpressionJet OperationJet(const SVGExpressionNode& node, const ExpressionJet& a,
                           const ExpressionJet& b) {
  ExpressionJet result = {};
  switch (node.operation) {
    case SVGExpressionOperator::Add:
      return JetAdd(a, b, false);
    case SVGExpressionOperator::Subtract:
      return JetAdd(a, b, true);
    case SVGExpressionOperator::Multiply:
      return JetMultiply(a, b);
    case SVGExpressionOperator::Divide:
      return JetMultiply(a, JetReciprocal(b));
    case SVGExpressionOperator::IntegerPower: {
      if (a.value.low > 0) {
        return JetExp(JetMultiply(JetLog(a), b));
      }
      result.valid = a.valid && b.valid && b.value.low == b.value.high &&
                     std::floor(b.value.low) == b.value.low &&
                     std::fabs(b.value.low) <= 9007199254740991;
      if (!result.valid) {
        return result;
      }
      auto exponent = static_cast<int64_t>(b.value.low);
      auto count = static_cast<uint64_t>(exponent < 0 ? -exponent : exponent);
      ExpressionJet power = a;
      result.value = Interval(1);
      while (count > 0) {
        if ((count & 1) != 0) {
          result = JetMultiply(result, power);
        }
        count >>= 1;
        if (count > 0) {
          power = JetMultiply(power, power);
        }
      }
      return exponent < 0 ? JetReciprocal(result) : result;
    }
    case SVGExpressionOperator::PositivePower:
      return JetExp(JetMultiply(JetLog(a), b));
    case SVGExpressionOperator::Square:
      result = JetMultiply(a, a);
      result.value = Square(a.value);
      return result;
    case SVGExpressionOperator::Sqrt: {
      result.valid = a.valid && a.value.low >= 0;
      if (!result.valid) {
        return result;
      }
      result.value = {std::max(0.0, Lower(std::sqrt(a.value.low))), Upper(std::sqrt(a.value.high))};
      result.smooth = a.smooth && a.value.low > 0;
      if (a.value.high == 0) {
        result.smooth = true;
        result.value = {};
      } else if (result.smooth) {
        auto derivative = Divide(Interval(0.5), result.value);
        result.first = Multiply(derivative, a.first);
        result.second = Subtract(
            Multiply(derivative, a.second),
            Divide(Square(a.first), Multiply(Interval(4), Multiply(a.value, result.value))));
      }
      result.roundoff = a.value.low > a.roundoff
                            ? Upper(a.roundoff / (2 * std::sqrt(a.value.low - a.roundoff)))
                            : Upper(std::sqrt(a.roundoff));
      return result;
    }
    case SVGExpressionOperator::Asin: {
      result.valid = a.valid && a.value.low >= -1 && a.value.high <= 1;
      if (!result.valid) {
        return result;
      }
      result.value = {Lower(std::asin(a.value.low)), Upper(std::asin(a.value.high))};
      auto square = Subtract(Interval(1), Square(a.value));
      result.smooth = a.smooth && square.low > 0;
      if (result.smooth) {
        SVGInterval inverse = {Lower(1 / std::sqrt(square.high)), Upper(1 / std::sqrt(square.low))};
        result.first = Multiply(inverse, a.first);
        result.second =
            Add(Multiply(inverse, a.second),
                Multiply(a.value, Multiply(Square(a.first), Multiply(Square(inverse), inverse))));
        result.roundoff = Upper(a.roundoff * Magnitude(inverse));
      } else {
        result.roundoff = Upper(2 * std::sqrt(a.roundoff));
      }
      return result;
    }
    case SVGExpressionOperator::Atan: {
      result.value = {Lower(std::atan(a.value.low)), Upper(std::atan(a.value.high))};
      auto inverse = Reciprocal(Add(Interval(1), Square(a.value)));
      result.first = Multiply(inverse, a.first);
      result.second = Subtract(
          Multiply(inverse, a.second),
          Multiply(Interval(2), Multiply(a.value, Multiply(Square(a.first), Square(inverse)))));
      result.roundoff = a.roundoff;
      result.smooth = a.smooth;
      result.valid = a.valid;
      return result;
    }
    case SVGExpressionOperator::Atan2: {
      auto radius = Add(Square(a.value), Square(b.value));
      result.valid = a.valid && b.valid && radius.low > 0;
      if (!result.valid) {
        return result;
      }
      const double values[] = {
          std::atan2(a.value.low, b.value.low), std::atan2(a.value.low, b.value.high),
          std::atan2(a.value.high, b.value.low), std::atan2(a.value.high, b.value.high)};
      bool branch = b.value.low < 0 && a.value.low <= 0 && a.value.high >= 0;
      result.value =
          branch ? SVGInterval{-3.14159265358979323846, 3.14159265358979323846}
                 : SVGInterval{Lower(*std::min_element(std::begin(values), std::end(values))),
                               Upper(*std::max_element(std::begin(values), std::end(values)))};
      auto numerator = Subtract(Multiply(b.value, a.first), Multiply(a.value, b.first));
      result.first = Divide(numerator, radius);
      auto radiusFirst =
          Multiply(Interval(2), Add(Multiply(a.value, a.first), Multiply(b.value, b.first)));
      result.second = Divide(
          Subtract(
              Multiply(Subtract(Multiply(b.value, a.second), Multiply(a.value, b.second)), radius),
              Multiply(numerator, radiusFirst)),
          Square(radius));
      result.roundoff =
          Upper((Magnitude(b.value) * a.roundoff + Magnitude(a.value) * b.roundoff) / radius.low);
      result.smooth = a.smooth && b.smooth && !branch;
      return result;
    }
    case SVGExpressionOperator::Tan: {
      constexpr double Pi = 3.14159265358979323846;
      double low = a.value.low - a.roundoff;
      double high = a.value.high + a.roundoff;
      result.valid = a.valid && std::ceil((low - Pi / 2) / Pi) > std::floor((high - Pi / 2) / Pi);
      if (!result.valid) {
        return result;
      }
      result.value = {Lower(std::tan(a.value.low)), Upper(std::tan(a.value.high))};
      auto secant = Add(Interval(1), Square(result.value));
      result.first = Multiply(secant, a.first);
      result.second =
          Add(Multiply(secant, a.second),
              Multiply(Interval(2), Multiply(result.value, Multiply(secant, Square(a.first)))));
      result.roundoff =
          Upper((1 + std::max(std::tan(low) * std::tan(low), std::tan(high) * std::tan(high))) *
                a.roundoff);
      result.smooth = a.smooth;
      return result;
    }
    case SVGExpressionOperator::Sin:
    case SVGExpressionOperator::Cos: {
      bool cosine = node.operation == SVGExpressionOperator::Cos;
      result.value = Trig(a.value, cosine);
      auto derivative = cosine ? Negate(Trig(a.value, false)) : Trig(a.value, true);
      result.first = Multiply(derivative, a.first);
      result.second = Subtract(Multiply(derivative, a.second),
                               Multiply(result.value, Multiply(a.first, a.first)));
      result.roundoff = a.roundoff;
      result.smooth = a.smooth;
      result.valid = a.valid;
      return result;
    }
    case SVGExpressionOperator::Ceil:
    case SVGExpressionOperator::Floor: {
      bool ceil = node.operation == SVGExpressionOperator::Ceil;
      auto low = a.value.low - a.roundoff;
      auto high = a.value.high + a.roundoff;
      result.value = ceil ? SVGInterval{std::ceil(low), std::ceil(high)}
                          : SVGInterval{std::floor(low), std::floor(high)};
      result.smooth = result.value.low == result.value.high;
      result.valid = a.valid;
      result.roundoff = 0;
      return result;
    }
    case SVGExpressionOperator::Clamp: {
      result = a;
      result.valid = a.valid && node.minimum <= node.maximum;
      result.value = {std::clamp(a.value.low, node.minimum, node.maximum),
                      std::clamp(a.value.high, node.minimum, node.maximum)};
      if (a.value.high <= node.minimum || a.value.low >= node.maximum) {
        result.first = {};
        result.second = {};
      } else if (a.value.low < node.minimum || a.value.high > node.maximum) {
        result.smooth = false;
      }
      return result;
    }
    case SVGExpressionOperator::Abs: {
      result = a;
      if (a.value.high <= 0) {
        result.value = Negate(a.value);
        result.first = Negate(a.first);
        result.second = Negate(a.second);
      } else if (a.value.low < 0) {
        result.value = {0, Magnitude(a.value)};
        result.smooth = false;
      }
      return result;
    }
    case SVGExpressionOperator::Min:
    case SVGExpressionOperator::Max: {
      bool minimum = node.operation == SVGExpressionOperator::Min;
      if (a.value.high <= b.value.low) {
        return minimum ? a : b;
      }
      if (b.value.high <= a.value.low) {
        return minimum ? b : a;
      }
      // A range padded for rounding can overlap the other operand by less than its own roundoff
      // budget. The dominant operand then represents the min/max within that budget, which keeps
      // a one-sided clamp such as max(x, 0) linear instead of splitting it at an artificial kink.
      if (minimum) {
        if (a.value.low <= b.value.low && a.value.high - b.value.low <= a.roundoff) {
          return a;
        }
        if (b.value.low <= a.value.low && b.value.high - a.value.low <= b.roundoff) {
          return b;
        }
      } else {
        if (a.value.high >= b.value.high && b.value.high - a.value.low <= a.roundoff) {
          return a;
        }
        if (b.value.high >= a.value.high && a.value.high - b.value.low <= b.roundoff) {
          return b;
        }
      }
      result.value = minimum ? SVGInterval{std::min(a.value.low, b.value.low),
                                           std::min(a.value.high, b.value.high)}
                             : SVGInterval{std::max(a.value.low, b.value.low),
                                           std::max(a.value.high, b.value.high)};
      result.roundoff = std::max(a.roundoff, b.roundoff);
      result.smooth = false;
      result.valid = a.valid && b.valid;
      return result;
    }
    default:
      result.valid = false;
      return result;
  }
}

ExpressionJet ConstantJet(double value) {
  ExpressionJet result = {};
  result.value = Interval(value);
  return result;
}

ExpressionJet ScaleJet(const ExpressionJet& source, double value) {
  return JetMultiply(source, ConstantJet(value));
}

ExpressionJet MixJet(double a, double b, const ExpressionJet& progress) {
  return JetAdd(ConstantJet(a), ScaleJet(progress, b - a), false);
}

ExpressionJet UnaryJet(SVGExpressionOperator operation, const ExpressionJet& value) {
  SVGExpressionNode node = {};
  node.operation = operation;
  return OperationJet(node, value, value);
}

ExpressionJet Matrix3DProgressJet(const Keyframe<Matrix3D>& left, const Keyframe<Matrix3D>& right,
                                  double start, double end) {
  auto curve = CurveBetween(left, right, start, end);
  ExpressionJet result = {};
  result.value = CurveHull(curve, curve.y);
  double derivative = 0;
  for (size_t i = 0; i < 3; ++i) {
    derivative = std::max(derivative, 3 * std::fabs(curve.y[i + 1] - curve.y[i]));
  }
  result.roundoff =
      Upper(128 * std::numeric_limits<double>::epsilon() * std::max(1.0, Magnitude(result.value)) +
            TimeMappingError(curve, curve.y,
                             curve.solverPrecision + 64 * std::numeric_limits<double>::epsilon()) +
            derivative * (curve.rootUncertainty + SolverRootUncertainty(curve)));
  auto x1 = FirstHull(curve.x);
  auto x2 = SecondHull(curve.x);
  auto y1 = FirstHull(curve.y);
  auto y2 = SecondHull(curve.y);
  auto span = static_cast<double>(right.time) - left.time;
  result.smooth = x1.low > 0;
  if (result.smooth) {
    result.first = Multiply(Interval(1 / span), Divide(y1, x1));
    result.second =
        Multiply(Interval(1 / (span * span)),
                 Divide(Subtract(Multiply(y2, x1), Multiply(y1, x2)), Multiply(Square(x1), x1)));
  }
  SVGExpressionNode clamp = {};
  clamp.operation = SVGExpressionOperator::Clamp;
  return OperationJet(clamp, result, result);
}

void QuaternionJets(const Quaternion& first, const Quaternion& second,
                    const ExpressionJet& progress, ExpressionJet result[4]) {
  double a[] = {first.x, first.y, first.z, first.w};
  double b[] = {second.x, second.y, second.z, second.w};
  double dot = first.x * second.x + first.y * second.y + first.z * second.z + first.w * second.w;
  if (dot < 0) {
    dot = -dot;
    for (auto& value : b) {
      value = -value;
    }
  }
  dot = std::clamp(dot, -1.0, 1.0);
  if (dot > 0.9995) {
    ExpressionJet norm = {};
    for (size_t i = 0; i < 4; ++i) {
      result[i] = MixJet(a[i], b[i], progress);
      auto square = JetMultiply(result[i], result[i]);
      square.value = Square(result[i].value);
      norm = JetAdd(norm, square, false);
    }
    auto inverse = JetReciprocal(UnaryJet(SVGExpressionOperator::Sqrt, norm));
    for (size_t i = 0; i < 4; ++i) {
      result[i] = JetMultiply(result[i], inverse);
    }
    return;
  }
  auto angle = std::acos(dot);
  auto weightA = ScaleJet(
      UnaryJet(SVGExpressionOperator::Sin, ScaleJet(JetAdd(ConstantJet(1), progress, true), angle)),
      1 / std::sin(angle));
  auto weightB = ScaleJet(UnaryJet(SVGExpressionOperator::Sin, ScaleJet(progress, angle)),
                          1 / std::sin(angle));
  for (size_t i = 0; i < 4; ++i) {
    result[i] = JetAdd(ScaleJet(weightA, a[i]), ScaleJet(weightB, b[i]), false);
  }
}

void RotationJets(const ExpressionJet q[4], ExpressionJet rotation[3][3]) {
  auto xx = JetMultiply(q[0], q[0]);
  auto yy = JetMultiply(q[1], q[1]);
  auto zz = JetMultiply(q[2], q[2]);
  auto xy = JetMultiply(q[0], q[1]);
  auto xz = JetMultiply(q[0], q[2]);
  auto yz = JetMultiply(q[1], q[2]);
  auto wx = JetMultiply(q[3], q[0]);
  auto wy = JetMultiply(q[3], q[1]);
  auto wz = JetMultiply(q[3], q[2]);
  rotation[0][0] = JetAdd(ConstantJet(1), ScaleJet(JetAdd(yy, zz, false), 2), true);
  rotation[0][1] = ScaleJet(JetAdd(xy, wz, true), 2);
  rotation[0][2] = ScaleJet(JetAdd(xz, wy, false), 2);
  rotation[1][0] = ScaleJet(JetAdd(xy, wz, false), 2);
  rotation[1][1] = JetAdd(ConstantJet(1), ScaleJet(JetAdd(xx, zz, false), 2), true);
  rotation[1][2] = ScaleJet(JetAdd(yz, wx, true), 2);
  rotation[2][0] = ScaleJet(JetAdd(xz, wy, true), 2);
  rotation[2][1] = ScaleJet(JetAdd(yz, wx, false), 2);
  rotation[2][2] = JetAdd(ConstantJet(1), ScaleJet(JetAdd(xx, yy, false), 2), true);
}

ExpressionJet Matrix3DKeyframeJet(const SVGExpressionNode& node, double start, double end) {
  ExpressionJet result = {};
  if (node.component >= 16) {
    result.valid = false;
    return result;
  }
  const auto* channel = static_cast<const TypedChannel<Matrix3D>*>(node.channel);
  const Keyframe<Matrix3D>* right = nullptr;
  const auto* left = SegmentAt(channel, start, &right);
  if (left == nullptr || IsHold(left->interpolation) || left->value == right->value) {
    auto value = EvaluateKeyframeSequence(channel->keyframes, start);
    return ConstantJet(value.values[node.component]);
  }
  if (end > static_cast<double>(right->time)) {
    result.valid = false;
    return result;
  }
  auto progress = Matrix3DProgressJet(*left, *right, start, end);
  DecomposedMatrix3D a = {};
  DecomposedMatrix3D b = {};
  if (!DecomposeMatrix3D(left->value, &a) || !DecomposeMatrix3D(right->value, &b)) {
    result =
        MixJet(left->value.values[node.component], right->value.values[node.component], progress);
  } else {
    ExpressionJet q[4] = {};
    ExpressionJet rotation[3][3] = {};
    QuaternionJets(a.rotation, b.rotation, progress, q);
    RotationJets(q, rotation);
    ExpressionJet shear[3][3] = {};
    for (size_t i = 0; i < 3; ++i) {
      shear[i][i] = MixJet(a.scale[i], b.scale[i], progress);
    }
    shear[0][1] = JetMultiply(MixJet(a.skew[0], b.skew[0], progress), shear[1][1]);
    shear[0][2] = JetMultiply(MixJet(a.skew[1], b.skew[1], progress), shear[2][2]);
    shear[1][2] = JetMultiply(MixJet(a.skew[2], b.skew[2], progress), shear[2][2]);
    ExpressionJet affine[4][4] = {};
    for (size_t row = 0; row < 3; ++row) {
      affine[row][3] = MixJet(a.translate[row], b.translate[row], progress);
      for (size_t column = 0; column < 3; ++column) {
        for (size_t k = 0; k < 3; ++k) {
          affine[row][column] =
              JetAdd(affine[row][column], JetMultiply(rotation[row][k], shear[k][column]), false);
        }
      }
    }
    affine[3][3] = ConstantJet(1);
    size_t row = node.component % 4;
    size_t column = node.component / 4;
    if (row < 3) {
      result = affine[row][column];
    } else {
      for (size_t i = 0; i < 4; ++i) {
        result = JetAdd(
            result,
            JetMultiply(MixJet(a.perspective[i], b.perspective[i], progress), affine[i][column]),
            false);
      }
    }
  }
  double keyMagnitude = std::max(std::fabs(left->value.values[node.component]),
                                 std::fabs(right->value.values[node.component]));
  result.roundoff =
      Upper(result.roundoff + 16 * std::numeric_limits<float>::epsilon() * Magnitude(result.value) +
            256 * std::numeric_limits<double>::epsilon() * keyMagnitude +
            8 * std::numeric_limits<float>::denorm_min());
  return result;
}

bool EvaluateExpressionJets(const std::vector<SVGExpressionNode>& nodes, double start, double end,
                            std::vector<ExpressionJet>* jets) {
  jets->clear();
  for (size_t i = 0; i < nodes.size(); ++i) {
    const auto& node = nodes[i];
    ExpressionJet result = {};
    if (node.operation == SVGExpressionOperator::Constant) {
      result.value = Interval(node.value);
    } else if (node.operation == SVGExpressionOperator::Time) {
      result.value = {start, end};
      result.first = Interval(1);
    } else if (node.operation == SVGExpressionOperator::Keyframe) {
      result = KeyframeJet(node, start, end);
    } else {
      if (node.left >= i || node.right >= i) {
        return false;
      }
      if ((node.operation == SVGExpressionOperator::Ceil ||
           node.operation == SVGExpressionOperator::Floor) &&
          nodes[node.left].operation == SVGExpressionOperator::Keyframe &&
          nodes[node.left].channel != nullptr &&
          nodes[node.left].channel->valueType() == ChannelValueType::Float) {
        SVGInterval range;
        result.valid = ExactScalarRange(nodes[node.left], start, end, &range);
        if (result.valid) {
          result.value = node.operation == SVGExpressionOperator::Ceil
                             ? SVGInterval{std::ceil(range.low), std::ceil(range.high)}
                             : SVGInterval{std::floor(range.low), std::floor(range.high)};
          result.smooth = result.value.low == result.value.high;
        }
      } else if (node.operation == SVGExpressionOperator::Select) {
        if (node.component >= i) {
          return false;
        }
        const auto& condition = (*jets)[node.left];
        const auto& positive = (*jets)[node.right];
        const auto& negative = (*jets)[node.component];
        if (condition.value.low >= 0) {
          result = positive;
        } else if (condition.value.high < 0 ||
                   (condition.smooth && condition.value.high <= condition.roundoff)) {
          // A segment's domain excludes its boundary instants, so a smooth condition whose range
          // only reaches zero within its own roundoff budget stays on the negative branch; the
          // boundary instant itself is carried by the isolated event.
          result = negative;
        } else {
          result.value = {std::min(positive.value.low, negative.value.low),
                          std::max(positive.value.high, negative.value.high)};
          result.first = {std::min(positive.first.low, negative.first.low),
                          std::max(positive.first.high, negative.first.high)};
          result.second = {std::min(positive.second.low, negative.second.low),
                           std::max(positive.second.high, negative.second.high)};
          result.roundoff = std::max(positive.roundoff, negative.roundoff);
          result.smooth = false;
          result.valid = condition.valid && positive.valid && negative.valid;
        }
      } else {
        result = OperationJet(node, (*jets)[node.left], (*jets)[node.right]);
      }
      result.roundoff = Upper(result.roundoff +
                              8 * std::numeric_limits<float>::epsilon() * Magnitude(result.value) +
                              8 * std::numeric_limits<float>::denorm_min());
    }
    if (!std::isfinite(result.value.low) || !std::isfinite(result.value.high) ||
        !std::isfinite(result.roundoff)) {
      result.valid = false;
    }
    jets->push_back(result);
  }
  return true;
}

double ExpressionIntervalResidual(const std::vector<SVGExpressionNode>& nodes,
                                  const std::vector<size_t>& roots, double start, double end,
                                  double intervalStart, double intervalEnd,
                                  const std::vector<double>& startValues,
                                  const std::vector<double>& endValues, size_t depth) {
  std::vector<ExpressionJet> jets;
  if (!EvaluateExpressionJets(nodes, intervalStart, intervalEnd, &jets)) {
    return std::numeric_limits<double>::infinity();
  }
  double error = 0;
  for (size_t i = 0; i < roots.size(); ++i) {
    if (roots[i] >= jets.size() || !jets[roots[i]].valid) {
      return std::numeric_limits<double>::infinity();
    }
    double a = (intervalStart - start) / (end - start);
    double b = (intervalEnd - start) / (end - start);
    double x = startValues[i] + (endValues[i] - startValues[i]) * a;
    double y = startValues[i] + (endValues[i] - startValues[i]) * b;
    auto residual = Subtract(jets[roots[i]].value, {std::min(x, y), std::max(x, y)});
    error = std::max(error, Upper(Magnitude(residual) + jets[roots[i]].roundoff));
  }
  if (depth == 0) {
    return error;
  }
  double middle = intervalStart + (intervalEnd - intervalStart) / 2;
  if (middle <= intervalStart || middle >= intervalEnd) {
    return error;
  }
  double refined =
      std::max(ExpressionIntervalResidual(nodes, roots, start, end, intervalStart, middle,
                                          startValues, endValues, depth - 1),
               ExpressionIntervalResidual(nodes, roots, start, end, middle, intervalEnd,
                                          startValues, endValues, depth - 1));
  return std::min(error, refined);
}

bool KeyframeComponent(const SVGExpressionNode& node, double frame, double* output) {
  if (node.documentClock) {
    if (!std::isfinite(frame) || frame < -0x1p63 || frame >= 0x1p63 ||
        !node.sourceClock.contentFrameAtUs(static_cast<int64_t>(frame), &frame)) {
      return false;
    }
  }
  auto value = SVGTrackCompiler::Evaluate(node.channel, frame);
  if (const auto* scalar = std::get_if<float>(&value)) {
    *output = *scalar;
    return node.component == 0;
  }
  if (const auto* color = std::get_if<Color>(&value)) {
    if (node.component >= 4) {
      return false;
    }
    *output = ColorComponents(ConvertColorSpace(*color, ColorSpace::SRGB))[node.component];
    return true;
  }
  if (const auto* matrix = std::get_if<Matrix3D>(&value)) {
    if (node.component >= 16) {
      return false;
    }
    *output = matrix->values[node.component];
    return true;
  }
  if (std::holds_alternative<Matrix>(value)) {
    auto components = SVGTrackCompiler::MatrixComponents(node.channel, frame);
    if (node.component >= components.size()) {
      return false;
    }
    *output = components[node.component];
    return true;
  }
  return false;
}

}  // namespace

size_t SVGExpressionEvaluator::Constant(double value) {
  SVGExpressionNode node = {};
  node.value = value;
  nodes.push_back(node);
  return nodes.size() - 1;
}

size_t SVGExpressionEvaluator::Time() {
  SVGExpressionNode node = {};
  node.operation = SVGExpressionOperator::Time;
  nodes.push_back(node);
  return nodes.size() - 1;
}

size_t SVGExpressionEvaluator::Keyframe(const Channel* channel, size_t component) {
  SVGExpressionNode node = {};
  node.operation = SVGExpressionOperator::Keyframe;
  node.channel = channel;
  node.component = component;
  nodes.push_back(node);
  return nodes.size() - 1;
}

size_t SVGExpressionEvaluator::Keyframe(const SVGAnimationBinding& binding, size_t component) {
  SVGExpressionNode node = {};
  node.operation = SVGExpressionOperator::Keyframe;
  node.channel = binding.channel;
  node.sourceClock = SVGTrackCompiler::Clock(binding);
  node.documentClock = true;
  node.component = component;
  nodes.push_back(node);
  return nodes.size() - 1;
}

void SVGExpressionEvaluator::DependOn(const SVGAnimationBinding& binding) {
  clockDependencies.push_back(binding);
}

size_t SVGExpressionEvaluator::Unary(SVGExpressionOperator operation, size_t source, double minimum,
                                     double maximum) {
  if (source < nodes.size() && nodes[source].operation == SVGExpressionOperator::Constant) {
    double value = nodes[source].value;
    switch (operation) {
      case SVGExpressionOperator::Sin:
        return Constant(std::sin(value));
      case SVGExpressionOperator::Cos:
        return Constant(std::cos(value));
      case SVGExpressionOperator::Tan:
        return Constant(std::tan(value));
      case SVGExpressionOperator::Atan:
        return Constant(std::atan(value));
      case SVGExpressionOperator::Asin:
        if (value >= -1 && value <= 1) {
          return Constant(std::asin(value));
        }
        break;
      case SVGExpressionOperator::Square:
        return Constant(value * value);
      case SVGExpressionOperator::Sqrt:
        if (value >= 0) {
          return Constant(std::sqrt(value));
        }
        break;
      case SVGExpressionOperator::Abs:
        return Constant(std::fabs(value));
      case SVGExpressionOperator::Ceil:
        return Constant(std::ceil(value));
      case SVGExpressionOperator::Floor:
        return Constant(std::floor(value));
      case SVGExpressionOperator::Clamp:
        if (minimum <= maximum) {
          return Constant(std::clamp(value, minimum, maximum));
        }
        break;
      default:
        break;
    }
  }
  SVGExpressionNode node = {};
  node.operation = operation;
  node.left = source;
  node.right = source;
  node.minimum = minimum;
  node.maximum = maximum;
  nodes.push_back(node);
  return nodes.size() - 1;
}

size_t SVGExpressionEvaluator::Binary(SVGExpressionOperator operation, size_t left, size_t right) {
  if (operation == SVGExpressionOperator::Multiply && left == right) {
    return Unary(SVGExpressionOperator::Square, left);
  }
  if (left < nodes.size() && right < nodes.size()) {
    bool leftConstant = nodes[left].operation == SVGExpressionOperator::Constant;
    bool rightConstant = nodes[right].operation == SVGExpressionOperator::Constant;
    if ((operation == SVGExpressionOperator::PositivePower ||
         operation == SVGExpressionOperator::IntegerPower) &&
        leftConstant && nodes[left].value == 1) {
      return Constant(1);
    }
    if (operation == SVGExpressionOperator::Multiply &&
        ((leftConstant && nodes[left].value == 0) || (rightConstant && nodes[right].value == 0))) {
      return Constant(0);
    }
    if ((operation == SVGExpressionOperator::Add || operation == SVGExpressionOperator::Subtract) &&
        rightConstant && nodes[right].value == 0) {
      return left;
    }
    if (operation == SVGExpressionOperator::Add && leftConstant && nodes[left].value == 0) {
      return right;
    }
    if (operation == SVGExpressionOperator::Subtract && left == right) {
      return Constant(0);
    }
    if (operation == SVGExpressionOperator::Multiply && leftConstant && nodes[left].value == 1) {
      return right;
    }
    if ((operation == SVGExpressionOperator::Multiply ||
         operation == SVGExpressionOperator::Divide) &&
        rightConstant && nodes[right].value == 1) {
      return left;
    }
  }
  SVGExpressionNode node = {};
  node.operation = operation;
  node.left = left;
  node.right = right;
  nodes.push_back(node);
  return nodes.size() - 1;
}

size_t SVGExpressionEvaluator::Select(size_t condition, size_t nonnegative, size_t negative) {
  if (condition < nodes.size() && nodes[condition].operation == SVGExpressionOperator::Constant) {
    return nodes[condition].value >= 0 ? nonnegative : negative;
  }
  SVGExpressionNode node = {};
  node.operation = SVGExpressionOperator::Select;
  node.left = condition;
  node.right = nonnegative;
  node.component = negative;
  nodes.push_back(node);
  return nodes.size() - 1;
}

void SVGExpressionEvaluator::Outputs(const std::vector<size_t>& outputs) {
  roots = outputs;
}

bool SVGExpressionEvaluator::reachableNodes(std::vector<bool>* reachable) const {
  reachable->assign(nodes.size(), false);
  std::vector<size_t> pending = roots;
  while (!pending.empty()) {
    auto index = pending.back();
    pending.pop_back();
    if (index >= nodes.size()) {
      return false;
    }
    if ((*reachable)[index]) {
      continue;
    }
    (*reachable)[index] = true;
    const auto& node = nodes[index];
    if (node.operation != SVGExpressionOperator::Constant &&
        node.operation != SVGExpressionOperator::Time &&
        node.operation != SVGExpressionOperator::Keyframe) {
      if (node.left >= index || node.right >= index ||
          (node.operation == SVGExpressionOperator::Select && node.component >= index)) {
        return false;
      }
      pending.push_back(node.left);
      pending.push_back(node.right);
      if (node.operation == SVGExpressionOperator::Select) {
        pending.push_back(node.component);
      }
    }
  }
  return true;
}

std::vector<const Channel*> SVGExpressionEvaluator::channels() const {
  std::vector<const Channel*> result;
  std::vector<bool> reachable;
  if (!reachableNodes(&reachable)) {
    return result;
  }
  for (size_t i = 0; i < nodes.size(); ++i) {
    const auto& node = nodes[i];
    if (reachable[i] && node.channel != nullptr &&
        std::find(result.begin(), result.end(), node.channel) == result.end()) {
      result.push_back(node.channel);
    }
  }
  for (const auto& binding : clockDependencies) {
    if (binding.channel != nullptr &&
        std::find(result.begin(), result.end(), binding.channel) == result.end()) {
      result.push_back(binding.channel);
    }
  }
  return result;
}

bool SVGExpressionEvaluator::evaluate(double frame, std::vector<double>* output) const {
  std::vector<double> values;
  for (size_t i = 0; i < nodes.size(); ++i) {
    const auto& node = nodes[i];
    double value = 0;
    if (node.operation == SVGExpressionOperator::Constant) {
      value = node.value;
    } else if (node.operation == SVGExpressionOperator::Time) {
      value = frame;
    } else if (node.operation == SVGExpressionOperator::Keyframe) {
      if (!KeyframeComponent(node, frame, &value)) {
        value = std::numeric_limits<double>::quiet_NaN();
      }
    } else {
      if (node.left >= i || node.right >= i) {
        return false;
      }
      double a = values[node.left];
      double b = values[node.right];
      switch (node.operation) {
        case SVGExpressionOperator::Add:
          value = a + b;
          break;
        case SVGExpressionOperator::Subtract:
          value = a - b;
          break;
        case SVGExpressionOperator::Multiply:
          value = a * b;
          break;
        case SVGExpressionOperator::Divide:
          value = b == 0 ? std::numeric_limits<double>::quiet_NaN() : a / b;
          break;
        case SVGExpressionOperator::Ceil:
          value = std::ceil(a);
          break;
        case SVGExpressionOperator::Floor:
          value = std::floor(a);
          break;
        case SVGExpressionOperator::Clamp:
          if (node.minimum > node.maximum) {
            return false;
          }
          value = std::clamp(a, node.minimum, node.maximum);
          break;
        case SVGExpressionOperator::Abs:
          value = std::fabs(a);
          break;
        case SVGExpressionOperator::Min:
          value = std::min(a, b);
          break;
        case SVGExpressionOperator::Max:
          value = std::max(a, b);
          break;
        case SVGExpressionOperator::Sin:
          value = std::sin(a);
          break;
        case SVGExpressionOperator::Cos:
          value = std::cos(a);
          break;
        case SVGExpressionOperator::Square:
          value = a * a;
          break;
        case SVGExpressionOperator::IntegerPower:
          value = a <= 0 && std::floor(b) != b ? std::numeric_limits<double>::quiet_NaN()
                                               : std::pow(a, b);
          break;
        case SVGExpressionOperator::PositivePower:
          value = a <= 0 ? std::numeric_limits<double>::quiet_NaN() : std::pow(a, b);
          break;
        case SVGExpressionOperator::Sqrt:
          value = a < 0 ? std::numeric_limits<double>::quiet_NaN() : std::sqrt(a);
          break;
        case SVGExpressionOperator::Atan:
          value = std::atan(a);
          break;
        case SVGExpressionOperator::Atan2:
          value = a == 0 && b == 0 ? std::numeric_limits<double>::quiet_NaN() : std::atan2(a, b);
          break;
        case SVGExpressionOperator::Tan:
          value = std::tan(a);
          break;
        case SVGExpressionOperator::Asin:
          value = a < -1 || a > 1 ? std::numeric_limits<double>::quiet_NaN() : std::asin(a);
          break;
        case SVGExpressionOperator::Select:
          if (node.component >= i) {
            return false;
          }
          value = !std::isfinite(a) ? std::numeric_limits<double>::quiet_NaN()
                                    : (a >= 0 ? b : values[node.component]);
          break;
        default:
          return false;
      }
    }
    values.push_back(value);
  }
  output->clear();
  for (auto root : roots) {
    if (root >= values.size() || !std::isfinite(values[root])) {
      return false;
    }
    output->push_back(values[root]);
  }
  return !output->empty();
}

bool SVGExpressionEvaluator::bounds(double start, double end,
                                    std::vector<SVGExpressionBounds>* result) const {
  if (result == nullptr || !std::isfinite(start) || !std::isfinite(end) || end < start) {
    return false;
  }
  std::vector<ExpressionJet> jets;
  if (!EvaluateExpressionJets(nodes, start, end, &jets)) {
    return false;
  }
  result->clear();
  for (auto root : roots) {
    if (root >= jets.size() || !jets[root].valid) {
      return false;
    }
    const auto& jet = jets[root];
    result->push_back({jet.value, jet.first, jet.second, jet.roundoff, jet.smooth});
  }
  return !result->empty();
}

namespace {

bool IsolateIntegerEvents(const SVGExpressionEvaluator& counts, double start, double end,
                          size_t depth, size_t* visits, SVGTrackBudget* budget,
                          std::vector<double>* boundaries) {
  auto limitDepth = std::max<size_t>(budget->maxDepth, 1);
  if (budget->maxSamplesPerTrack > std::numeric_limits<size_t>::max() / limitDepth ||
      *visits >= budget->maxSamplesPerTrack * limitDepth) {
    budget->reject("integer-event proof exceeded its interval budget");
    return false;
  }
  ++*visits;
  std::vector<SVGExpressionBounds> bounds;
  if (!counts.bounds(start, end, &bounds)) {
    budget->reject("integer-event input lacks finite continuous bounds");
    return false;
  }
  bool stable = true;
  for (const auto& value : bounds) {
    stable = stable && value.value.low == value.value.high;
  }
  if (stable) {
    std::vector<double> right;
    if (!counts.evaluate(end, &right) || right.size() != bounds.size()) {
      budget->reject("integer-event endpoint evaluation failed");
      return false;
    }
    bool changed = false;
    for (size_t i = 0; i < bounds.size(); ++i) {
      changed = changed || right[i] != bounds[i].value.low;
    }
    if (changed && std::find(boundaries->begin(), boundaries->end(), end) == boundaries->end()) {
      if (boundaries->size() >= budget->maxSamplesPerTrack) {
        budget->reject("integer events exceeded the mandatory boundary budget");
        return false;
      }
      boundaries->push_back(end);
    }
    return true;
  }
  if (end - start <= 1) {
    std::vector<double> left;
    std::vector<double> right;
    if (!counts.evaluate(start, &left) || !counts.evaluate(end, &right)) {
      budget->reject("integer-event source evaluation failed");
      return false;
    }
    if (left != right) {
      if (boundaries->size() >= budget->maxSamplesPerTrack) {
        budget->reject("integer events exceeded the mandatory boundary budget");
        return false;
      }
      boundaries->push_back(end);
    }
    return true;
  }
  double middle = std::floor(start + (end - start) / 2);
  if (depth >= budget->maxDepth || middle <= start || middle >= end) {
    budget->reject("integer event cannot be isolated within the clock proof depth");
    return false;
  }
  return IsolateIntegerEvents(counts, start, middle, depth + 1, visits, budget, boundaries) &&
         IsolateIntegerEvents(counts, middle, end, depth + 1, visits, budget, boundaries);
}

}  // namespace

bool SVGExpressionEvaluator::collectIntegerEvents(const SVGTrackClock& clock,
                                                  SVGTrackBudget* budget,
                                                  std::vector<double>* boundaries) const {
  if (budget == nullptr || boundaries == nullptr) {
    return false;
  }
  if (clock.frameRate != 1000000 || clock.endFrame() <= 0) {
    budget->reject("integer events require a document microsecond clock");
    return false;
  }
  std::vector<bool> reachable(nodes.size(), false);
  std::vector<size_t> pending = roots;
  std::vector<size_t> integers;
  while (!pending.empty()) {
    auto index = pending.back();
    pending.pop_back();
    if (index >= nodes.size()) {
      budget->reject("integer events require valid expression dependencies");
      return false;
    }
    if (reachable[index]) {
      continue;
    }
    reachable[index] = true;
    const auto& node = nodes[index];
    if (node.operation == SVGExpressionOperator::Ceil ||
        node.operation == SVGExpressionOperator::Floor) {
      integers.push_back(index);
    }
    if (node.operation != SVGExpressionOperator::Constant &&
        node.operation != SVGExpressionOperator::Time &&
        node.operation != SVGExpressionOperator::Keyframe) {
      if (node.left >= index || node.right >= index ||
          (node.operation == SVGExpressionOperator::Select && node.component >= index)) {
        budget->reject("integer events have a cyclic or missing operand");
        return false;
      }
      pending.push_back(node.left);
      pending.push_back(node.right);
      if (node.operation == SVGExpressionOperator::Select) {
        pending.push_back(node.component);
      }
    }
  }
  if (integers.empty()) {
    return true;
  }
  SVGExpressionEvaluator counts = *this;
  counts.roots = integers;
  auto intervals = *boundaries;
  std::sort(intervals.begin(), intervals.end());
  intervals.erase(std::unique(intervals.begin(), intervals.end()), intervals.end());
  size_t visits = 0;
  for (size_t i = 0; i + 1 < intervals.size(); ++i) {
    if (!IsolateIntegerEvents(counts, intervals[i], intervals[i + 1], 0, &visits, budget,
                              boundaries)) {
      return false;
    }
  }
  std::sort(boundaries->begin(), boundaries->end());
  boundaries->erase(std::unique(boundaries->begin(), boundaries->end()), boundaries->end());
  return true;
}

bool SVGExpressionEvaluator::resolveClock(SVGTrackBudget* budget, SVGTrackClock* clock,
                                          std::vector<double>* boundaries) const {
  if (budget == nullptr || clock == nullptr || boundaries == nullptr) {
    return false;
  }
  for (const auto* channel : channels()) {
    std::string reason;
    if (!ValidateAnimationChannel(nullptr, channel, &reason)) {
      budget->reject(reason);
      return false;
    }
  }
  std::vector<bool> reachable;
  if (!reachableNodes(&reachable)) {
    budget->reject("document expression has a missing or cyclic dependency");
    return false;
  }
  std::vector<SVGExpressionNode> dependencies;
  for (size_t i = 0; i < nodes.size(); ++i) {
    if (reachable[i] && nodes[i].channel != nullptr) {
      dependencies.push_back(nodes[i]);
    }
  }
  for (const auto& binding : clockDependencies) {
    SVGExpressionNode node;
    node.channel = binding.channel;
    node.sourceClock = SVGTrackCompiler::Clock(binding);
    node.documentClock = true;
    dependencies.push_back(node);
  }
  int64_t prefix = 0;
  int64_t period = 0;
  constexpr int64_t MaxExactTime = 9007199254740991;
  for (const auto& node : dependencies) {
    if (node.channel == nullptr) {
      continue;
    }
    int64_t durationUs = 0;
    int64_t offsetUs = 0;
    if (!node.documentClock || !node.sourceClock.resolve(&durationUs, &offsetUs)) {
      budget->reject("document expression requires an actual source clock on every keyframe");
      return false;
    }
    if (!node.sourceClock.playing) {
      continue;
    }
    if (node.sourceClock.loop == LoopMode::Once) {
      int64_t end = 0;
      if (!CheckedTimeAdd(offsetUs, durationUs, &end)) {
        budget->reject("finite animation prefix exceeds the representable document clock");
        return false;
      }
      prefix = std::max(prefix, end);
    } else {
      auto next = node.sourceClock.loop == LoopMode::PingPong ? durationUs * 2 : durationUs;
      auto divisor = period == 0 ? next : std::gcd(period, next);
      auto multiple = period == 0 ? 1 : period / divisor;
      if (next > MaxExactTime / multiple) {
        budget->reject("common animation period exceeds the exact time representation budget");
        return false;
      }
      period = multiple * next;
    }
  }
  int64_t endUs = 0;
  if (!CheckedTimeAdd(prefix, period, &endUs) || endUs > MaxExactTime) {
    budget->reject("merged animation window exceeds exact integer-microsecond representation");
    return false;
  }
  endUs = std::max<int64_t>(endUs, 1);
  *clock = {};
  clock->duration = endUs;
  clock->frameRate = 1000000;
  clock->loop = period > 0 ? LoopMode::Loop : LoopMode::Once;
  clock->repeatStartUs = period > 0 ? prefix : 0;
  boundaries->clear();
  if (!AddClockFrame(0, endUs, budget, boundaries) ||
      !AddClockFrame(endUs, endUs, budget, boundaries) ||
      (prefix > 0 && !AddClockFrame(prefix, endUs, budget, boundaries))) {
    return false;
  }
  std::vector<const SVGExpressionNode*> collected;
  for (const auto& node : dependencies) {
    if (node.channel == nullptr) {
      continue;
    }
    bool duplicate = false;
    for (const auto* existing : collected) {
      duplicate = duplicate ||
                  (existing->channel == node.channel &&
                   existing->sourceClock.duration == node.sourceClock.duration &&
                   existing->sourceClock.frameRate == node.sourceClock.frameRate &&
                   existing->sourceClock.loop == node.sourceClock.loop &&
                   existing->sourceClock.resolvedOffsetUs == node.sourceClock.resolvedOffsetUs &&
                   existing->sourceClock.playing == node.sourceClock.playing);
    }
    if (!duplicate) {
      collected.push_back(&node);
      if (!SVGTrackCompiler::CollectClockFrames(node.channel, node.sourceClock, endUs, budget,
                                                boundaries)) {
        return false;
      }
    }
  }
  return collectIntegerEvents(*clock, budget, boundaries);
}

bool SVGExpressionEvaluator::residualBounds(double start, double end,
                                            const std::vector<double>& startValue,
                                            const std::vector<double>& endValue,
                                            std::vector<double>* errors) const {
  if (errors == nullptr || startValue.size() != roots.size() || endValue.size() != roots.size()) {
    return false;
  }
  errors->clear();
  SVGExpressionEvaluator component = *this;
  for (size_t i = 0; i < roots.size(); ++i) {
    component.roots = {roots[i]};
    auto error = component.residualBound(start, end, {startValue[i]}, {endValue[i]});
    if (!std::isfinite(error) || error < 0) {
      return false;
    }
    errors->push_back(error);
  }
  return true;
}

double SVGExpressionEvaluator::residualBound(double start, double end,
                                             const std::vector<double>& startValue,
                                             const std::vector<double>& endValue) const {
  if (end <= start || startValue.size() != roots.size() || endValue.size() != roots.size()) {
    return std::numeric_limits<double>::infinity();
  }
  std::vector<ExpressionJet> jets;
  if (!EvaluateExpressionJets(nodes, start, end, &jets)) {
    return std::numeric_limits<double>::infinity();
  }
  std::vector<double> a;
  std::vector<double> b;
  if (!evaluate(std::nextafter(start, end), &a) || !evaluate(std::nextafter(end, start), &b)) {
    return std::numeric_limits<double>::infinity();
  }
  double error = 0;
  bool smooth = true;
  for (size_t i = 0; i < roots.size(); ++i) {
    if (roots[i] >= jets.size() || !jets[roots[i]].valid) {
      return std::numeric_limits<double>::infinity();
    }
    const auto& jet = jets[roots[i]];
    smooth = smooth && jet.smooth;
    // Segment endpoints come from the same evaluator, so a constant evaluation bias cancels against
    // the chord; only curvature and the measured endpoint mismatch affect the emitted linear error.
    error = std::max(
        error, Upper(Magnitude(jet.second) * (end - start) * (end - start) / 8 +
                     std::max(std::fabs(a[i] - startValue[i]), std::fabs(b[i] - endValue[i]))));
  }
  if (smooth && std::isfinite(error)) {
    return error;
  }
  return ExpressionIntervalResidual(nodes, roots, start, end, start, end, startValue, endValue, 5);
}

}  // namespace pagx
