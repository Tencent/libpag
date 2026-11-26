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
#include <type_traits>
#include "pagx/PAGXChannelTable.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/utils/ColorSpaceUtils.h"

namespace pagx {

namespace {

struct ParameterCurve {
  std::array<double, 4> x = {0, 1.0 / 3, 2.0 / 3, 1};
  std::array<double, 4> y = {0, 1.0 / 3, 2.0 / 3, 1};
  double rootUncertainty = 0;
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
    if (key.interpolation == KeyframeInterpolationType::Bezier &&
        (!std::isfinite(key.bezierOut.x) || !std::isfinite(key.bezierOut.y) ||
         key.bezierOut.x < 0 || key.bezierOut.x > 1)) {
      return false;
    }
    if (i > 0 && channel->keyframes[i - 1].interpolation == KeyframeInterpolationType::Bezier &&
        (!std::isfinite(key.bezierIn.x) || !std::isfinite(key.bezierIn.y) || key.bezierIn.x < 0 ||
         key.bezierIn.x > 1)) {
      return false;
    }
  }
  return true;
}

template <typename T>
ParameterCurve CurveBetween(const Keyframe<T>& left, const Keyframe<T>& right, double start,
                            double end) {
  ParameterCurve curve = {};
  if (left.interpolation == KeyframeInterpolationType::Bezier) {
    curve.x = {0, left.bezierOut.x, right.bezierIn.x, 1};
    curve.y = {0, left.bezierOut.y, right.bezierIn.y, 1};
  }
  double span = static_cast<double>(right.time) - static_cast<double>(left.time);
  return Clip(curve, (start - static_cast<double>(left.time)) / span,
              (end - static_cast<double>(left.time)) / span);
}

bool NativeSpline(const ParameterCurve& curve, std::array<double, 4>* spline) {
  double dx = curve.x[3] - curve.x[0];
  double dy = curve.y[3] - curve.y[0];
  if (dx <= 0 || dy == 0) {
    return false;
  }
  *spline = {(curve.x[1] - curve.x[0]) / dx, (curve.y[1] - curve.y[0]) / dy,
             (curve.x[2] - curve.x[0]) / dx, (curve.y[2] - curve.y[0]) / dy};
  for (auto value : *spline) {
    if (!std::isfinite(value) || value < 0 || value > 1) {
      return false;
    }
  }
  return true;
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
                                     double scale) {
  std::array<double, 4> values = {};
  for (size_t i = 0; i < 4; ++i) {
    values[i] = (start + (end - start) * curve.y[i]) * scale;
  }
  return values;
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
  double timeError = 32 * std::numeric_limits<double>::epsilon();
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
                        float maxValue, bool allowNative, size_t depth, SVGTrackBudget* budget,
                        SVGCompiledTrack* track) {
  auto values = ScalarControls(curve, sourceStart, sourceEnd, scale);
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
  bool native = allowNative && range.low >= minValue && range.high <= maxValue &&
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
                            maxValue, allowNative, depth + 1, budget, track) &&
         CompileScalarCurve(right, sourceStart, sourceEnd, sourceFrame, sourceSpan, scale, minValue,
                            maxValue, allowNative, depth + 1, budget, track);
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
    auto range = CurveHull(curve, ScalarControls(curve, a[i], b[i], 1));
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
  Color start = ConvertColorSpace(LerpColor(sourceStart, sourceEnd, curve.y[0]), ColorSpace::SRGB);
  Color end = ConvertColorSpace(LerpColor(sourceStart, sourceEnd, curve.y[3]), ColorSpace::SRGB);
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
    auto controls = ScalarControls(curve, a[i], b[i], 1);
    auto range = Hull(controls);
    native = native && range.low >= -1e-12 && range.high <= 1 + 1e-12;
    q = std::max(q, Quantization(curve, controls));
    error = std::max(error, Residual(curve, controls, 0, 1));
  }
  if (sourceStart.colorSpace != ColorSpace::SRGB) {
    auto ranges = ColorRange(curve, sourceStart, sourceEnd);
    auto startValues = ColorComponents(start);
    auto endValues = ColorComponents(end);
    error = 0;
    for (size_t i = 0; i < 4; ++i) {
      double minimum = std::min(startValues[i], endValues[i]);
      double maximum = std::max(startValues[i], endValues[i]);
      error = std::max(error, std::max(maximum - ranges[i].low, ranges[i].high - minimum));
    }
    q += 32 * std::numeric_limits<float>::epsilon();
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
    track->events.push_back(
        {frames[i], EvaluateTyped<T>(channel, frames[i]),
         EvaluateTyped<T>(channel,
                          std::nextafter(frames[i], -std::numeric_limits<double>::infinity()))});
  }
  track->events.push_back(
      {frames.back(), EvaluateTyped<T>(channel, frames.back()),
       EvaluateTyped<T>(channel, std::nextafter(frames.back(), frames.front()))});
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
                  SVGCompiledTrack* track, float scale, float minValue, float maxValue) {
  const auto* typed = static_cast<const TypedChannel<float>*>(channel);
  std::vector<double> frames;
  if (!CollectTypedFrames<float>(channel, clock.endFrame(), &frames)) {
    budget->reject("invalid scalar animation keyframe sequence");
    return false;
  }
  AppendClockOrigin(clock, &frames);
  float initial = EvaluateKeyframeSequence(typed->keyframes, clock.contentFrame(0));
  track->initialValue = std::clamp(initial * scale, minValue, maxValue);
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    const Keyframe<float>* right = nullptr;
    const auto* left = SegmentAt(typed, frames[i], &right);
    float value = std::clamp(
        EvaluateKeyframeSequence(typed->keyframes, std::nextafter(frames[i], frames[i + 1])) *
            scale,
        minValue, maxValue);
    track->events.push_back(
        {frames[i],
         std::clamp(EvaluateKeyframeSequence(typed->keyframes, frames[i]) * scale, minValue,
                    maxValue),
         std::clamp(EvaluateKeyframeSequence(
                        typed->keyframes,
                        std::nextafter(frames[i], -std::numeric_limits<double>::infinity())) *
                        scale,
                    minValue, maxValue)});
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
    if (!CompileScalarCurve(
            curve, left->value, right->value, static_cast<double>(left->time),
            static_cast<double>(right->time) - static_cast<double>(left->time), scale, minValue,
            maxValue, left->interpolation == KeyframeInterpolationType::Bezier, 0, budget, track)) {
      return false;
    }
    KeepSourceInterval(track, first, frames[i], frames[i + 1]);
  }
  track->events.push_back(
      {frames.back(),
       std::clamp(EvaluateKeyframeSequence(typed->keyframes, frames.back()) * scale, minValue,
                  maxValue),
       std::clamp(EvaluateKeyframeSequence(typed->keyframes,
                                           std::nextafter(frames.back(), frames.front())) *
                      scale,
                  minValue, maxValue)});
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
  AppendClockOrigin(clock, &frames);
  track->initialValue = ConvertColorSpace(
      EvaluateKeyframeSequence(typed->keyframes, clock.contentFrame(0)), ColorSpace::SRGB);
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    const Keyframe<Color>* right = nullptr;
    const auto* left = SegmentAt(typed, frames[i], &right);
    Color value = ConvertColorSpace(
        EvaluateKeyframeSequence(typed->keyframes, std::nextafter(frames[i], frames[i + 1])),
        ColorSpace::SRGB);
    track->events.push_back(
        {frames[i],
         ConvertColorSpace(EvaluateKeyframeSequence(typed->keyframes, frames[i]), ColorSpace::SRGB),
         ConvertColorSpace(EvaluateKeyframeSequence(
                               typed->keyframes,
                               std::nextafter(frames[i], -std::numeric_limits<double>::infinity())),
                           ColorSpace::SRGB)});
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
      {frames.back(),
       ConvertColorSpace(EvaluateKeyframeSequence(typed->keyframes, frames.back()),
                         ColorSpace::SRGB),
       ConvertColorSpace(EvaluateKeyframeSequence(typed->keyframes,
                                                  std::nextafter(frames.back(), frames.front())),
                         ColorSpace::SRGB)});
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
    if (left == nullptr || IsHold(left->interpolation)) {
      ranges->push_back({value, value});
    } else {
      auto curve = CurveBetween(*left, *right, startFrame, endFrame);
      ranges->push_back(CurveHull(curve, ScalarControls(curve, left->value, right->value, 1)));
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
  double magnitude = 1;
  double slope = 0;
  for (size_t i = 0; i < segment.startValue.size(); ++i) {
    double a = segment.startValue[i];
    double b = segment.endValue[i];
    if (!std::isfinite(a) || !std::isfinite(b)) {
      budget->reject("derived animation contains a non-finite value");
      return false;
    }
    magnitude = std::max(magnitude, std::max(std::fabs(a), std::fabs(b)));
    slope = std::max(slope, std::fabs(b - a) / (end - start));
  }
  SVGErrorCertificate certificate = {};
  certificate.startFrame = start;
  certificate.endFrame = end;
  certificate.depth = depth;
  certificate.approximationError =
      evaluator.residualBound(start, end, segment.startValue, segment.endValue);
  // The number formatter clamps values below 1e-6 to zero, so a serialized value can differ from
  // the evaluated one by that constant; it stays in the certificate instead of being assumed away.
  constexpr double NumberFormatQuantum = 1e-6;
  certificate.quantizationError =
      Upper(NumberFormatQuantum + 8 * std::numeric_limits<float>::epsilon() * magnitude +
            64 * std::numeric_limits<double>::epsilon() *
                std::max(std::fabs(start), std::fabs(end)) * slope);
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

bool SVGTrackClock::resolve(int64_t* durationUs, int64_t* offsetUs) const {
  int64_t resolvedDuration = 0;
  int64_t resolvedOffset = hasResolvedOffset ? resolvedOffsetUs : 0;
  int64_t ignored = 0;
  if (!FramesToUsChecked(duration, frameRate, &resolvedDuration) || resolvedDuration <= 0 ||
      (!hasResolvedOffset && !FramesToUsChecked(evaluationOffset, frameRate, &resolvedOffset)) ||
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
  if (frame == nullptr || !resolve(&durationUs, &offsetUs) ||
      !ResolveContentTime(playing ? elapsedUs : 0, offsetUs, durationUs, loop, &contentUs)) {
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

bool SVGTrackCompiler::Compile(const Channel* channel, const SVGTrackClock& clock,
                               SVGTrackBudget* budget, SVGCompiledTrack* track, float scale,
                               float minValue, float maxValue) {
  if (budget == nullptr) {
    return false;
  }
  if (channel == nullptr || track == nullptr || clock.endFrame() <= 0 ||
      !std::isfinite(clock.frameRate) || clock.frameRate <= 0 || !std::isfinite(scale) ||
      !std::isfinite(minValue) || !std::isfinite(maxValue) || minValue > maxValue ||
      !std::isfinite(budget->tolerance) || budget->tolerance <= 0) {
    budget->reject("invalid typed track input or content clock");
    return false;
  }
  std::string reason;
  if (!ValidateAnimationChannel(nullptr, channel, &reason)) {
    budget->reject(reason);
    return false;
  }
  *track = {};
  track->clock = clock;
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      return CompileFloat(channel, clock, budget, track, scale, minValue, maxValue);
    case ChannelValueType::Color:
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
      ranges->push_back(CurveHull(curve, ScalarControls(curve, a[i], b[i], 1)));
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
    return Residual(curve, ScalarControls(curve, left->value, right->value, 1),
                    -std::numeric_limits<double>::infinity(),
                    std::numeric_limits<double>::infinity());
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
    return Residual(curve, ScalarControls(curve, a[component], b[component], 1), 0, 1);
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
    return Residual(curve, ScalarControls(curve, a[component], b[component], 1),
                    -std::numeric_limits<double>::infinity(),
                    std::numeric_limits<double>::infinity());
  }
  return std::numeric_limits<double>::infinity();
}

bool SVGTrackCompiler::CompileLinear(const SVGNumericTrackEvaluator& evaluator,
                                     const std::vector<const Channel*>& channels,
                                     const SVGTrackClock& clock, SVGTrackBudget* budget,
                                     SVGCompiledNumericTrack* track) {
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
  std::vector<double> frames = {0, clock.endFrame()};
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
    if (!evaluator.evaluate(frame, &event.value) ||
        !evaluator.evaluate(std::nextafter(frame, -std::numeric_limits<double>::infinity()),
                            &event.leftValue) ||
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
  return {Lower(a.low + b.low), Upper(a.high + b.high)};
}

SVGInterval Negate(SVGInterval value) {
  return {-value.high, -value.low};
}

SVGInterval Subtract(SVGInterval a, SVGInterval b) {
  return Add(a, Negate(b));
}

SVGInterval Multiply(SVGInterval a, SVGInterval b) {
  const double values[] = {a.low * b.low, a.low * b.high, a.high * b.low, a.high * b.high};
  return {Lower(*std::min_element(std::begin(values), std::end(values))),
          Upper(*std::max_element(std::begin(values), std::end(values)))};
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
  result.roundoff =
      Upper(8 * std::numeric_limits<float>::epsilon() * std::max(1.0, Magnitude(result.value)));
  if (left == nullptr || IsHold(left->interpolation)) {
    return result;
  }
  double a = 0;
  double b = 0;
  if constexpr (std::is_same<T, float>::value) {
    a = left->value;
    b = right->value;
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
  result.roundoff = Upper(result.roundoff + Quantization(curve, ScalarControls(curve, a, b, 1)));
  if constexpr (std::is_same<T, Color>::value) {
    auto raw = CurveHull(curve, ScalarControls(curve, a, b, 1));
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

ExpressionJet KeyframeJet(const SVGExpressionNode& node, double start, double end) {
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
    default: {
      ExpressionJet result = {};
      result.valid = false;
      return result;
    }
  }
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
    case SVGExpressionOperator::PositivePower:
      return JetExp(JetMultiply(JetLog(a), b));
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
      result = OperationJet(node, (*jets)[node.left], (*jets)[node.right]);
      result.roundoff = Upper(result.roundoff + 8 * std::numeric_limits<float>::epsilon() *
                                                    std::max(1.0, Magnitude(result.value)));
    }
    if (!result.valid || !std::isfinite(result.value.low) || !std::isfinite(result.value.high) ||
        !std::isfinite(result.roundoff)) {
      return false;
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
    if (roots[i] >= jets.size()) {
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

size_t SVGExpressionEvaluator::Unary(SVGExpressionOperator operation, size_t source, double minimum,
                                     double maximum) {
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
  SVGExpressionNode node = {};
  node.operation = operation;
  node.left = left;
  node.right = right;
  nodes.push_back(node);
  return nodes.size() - 1;
}

void SVGExpressionEvaluator::Outputs(const std::vector<size_t>& outputs) {
  roots = outputs;
}

std::vector<const Channel*> SVGExpressionEvaluator::channels() const {
  std::vector<const Channel*> result;
  for (const auto& node : nodes) {
    if (node.channel != nullptr &&
        std::find(result.begin(), result.end(), node.channel) == result.end()) {
      result.push_back(node.channel);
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
        return false;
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
          if (b == 0) {
            return false;
          }
          value = a / b;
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
        case SVGExpressionOperator::PositivePower:
          if (a <= 0) {
            return false;
          }
          value = std::pow(a, b);
          break;
        default:
          return false;
      }
    }
    if (!std::isfinite(value)) {
      return false;
    }
    values.push_back(value);
  }
  output->clear();
  for (auto root : roots) {
    if (root >= values.size()) {
      return false;
    }
    output->push_back(values[root]);
  }
  return !output->empty();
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
    if (roots[i] >= jets.size()) {
      return std::numeric_limits<double>::infinity();
    }
    const auto& jet = jets[roots[i]];
    smooth = smooth && jet.smooth;
    error = std::max(
        error, Upper(Magnitude(jet.second) * (end - start) * (end - start) / 8 + jet.roundoff +
                     std::max(std::fabs(a[i] - startValue[i]), std::fabs(b[i] - endValue[i]))));
  }
  if (smooth && std::isfinite(error)) {
    return error;
  }
  return ExpressionIntervalResidual(nodes, roots, start, end, start, end, startValue, endValue, 5);
}

}  // namespace pagx
