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
//  license is distributed on an "AS IS" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/svg/SVGAnimationWriter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <utility>
#include "base/utils/MathUtil.h"
#include "pagx/PAGXChannelTable.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXNodeChannel.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/ColorSource.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/runtime/MatrixDecompose.h"
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGBlendMode.h"
#include "pagx/svg/SVGCoverageLedger.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGPreparedEmitter.h"
#include "pagx/types/Color.h"
#include "pagx/utils/ColorSpaceUtils.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/ModifierResolver.h"
#include "pagx/utils/PolystarPath.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/StrokeGeometryUtils.h"
#include "pagx/xml/XMLBuilder.h"

namespace pagx {

namespace {

// A Hold segment is expressed inside a continuous `calcMode="spline"` track by repeating the value
// just before the next keyframe. The gap is a fraction of the segment so long segments keep their
// hold and short ones do not collapse; the floor keeps both keyTimes distinct after rounding.
constexpr double HoldGapRatio = 0.0001;
constexpr double HoldGapFloor = 0.00001;
constexpr double HoldGapCeiling = 0.01;

struct SmilSpline {
  double x1 = 0;
  double y1 = 0;
  double x2 = 1;
  double y2 = 1;
};

struct NumericTransformPart {
  const char* type = nullptr;
  size_t first = 0;
  size_t count = 0;
};

struct ProductFactor {
  const Channel* channel = nullptr;
  size_t component = 0;
  double staticValue = 1;
};

struct SmilGate {
  double start = 0;
  double end = 1;
  std::string startValue = {};
  std::string endValue = {};
  SVGCompiledSegmentKind kind = SVGCompiledSegmentKind::Linear;
  SmilSpline spline = {};
};

struct SmilSequence {
  std::vector<SmilGate> gates = {};
  std::string initialValue = {};
  std::string finalValue = {};
  std::string clockId = {};
  std::string targetId = {};
  std::vector<std::string> values = {};
  std::vector<double> keyTimes = {};
  std::vector<SmilSpline> splines = {};
  bool useSpline = false;
  bool discrete = false;
};

struct SmilTiming {
  double durationSeconds = 0;
  std::string begin = {};
  bool repeatIndefinite = false;
  bool mirror = false;
  bool paused = false;
  double initialFrame = 0;
  double beginSeconds = 0;
  double phase = 0;
};

bool BuildProductSequence(const std::vector<ProductFactor>& factors, double scale,
                          const SVGTrackClock& clock, SVGTrackBudget* budget,
                          SmilSequence* sequence);

bool BuildAxisSequence(const std::vector<const Channel*>& channels,
                       const std::vector<double>& staticValues, const std::vector<double>& offsets,
                       const SVGTrackClock& clock, SVGTrackBudget* budget, SmilSequence* sequence,
                       bool clampNonNegative);

bool CompileGroupTransform(XMLBuilder& out, const SVGAnimationWriter* writer,
                           const SVGGroupTransformStep* steps, size_t count,
                           const Matrix& staticTransform, SVGTrackBudget* budget);

// Timing syncbase parsers treat '-' as an offset separator, even inside an otherwise valid SVG id.
std::string ClockIdentity(const std::string& targetId, SVGTrackBudget* budget) {
  static constexpr char DIGITS[] = "0123456789abcdef";
  std::string result = "pagx_clock_";
  const auto& identity = targetId.empty() ? budget->instancePath : targetId;
  for (unsigned char value : identity) {
    result += DIGITS[value >> 4];
    result += DIGITS[value & 15];
  }
  result += "_" + std::to_string(budget->nextTrackId++);
  return result;
}

std::string FormatNumber(double value) {
  if (!std::isfinite(value)) {
    return "0";
  }
  // Compiled boundaries can carry floating residual noise (e.g. 1.1e-16 for an exact zero).
  if (std::fabs(value) < 1e-6) {
    return "0";
  }
  char buffer[32] = {};
  snprintf(buffer, sizeof(buffer), "%.17g", value);
  return buffer;
}

std::string FormatSeconds(double value) {
  return FormatNumber(value) + "s";
}

std::string FormatSpline(double value) {
  char buffer[32] = {};
  snprintf(buffer, sizeof(buffer), "%.6g", static_cast<double>(static_cast<float>(value)));
  return buffer;
}

// keyTimes ratios are authored as short decimals but binary arithmetic leaves residual noise such as
// 0.10000000000000001. Narrow to float first and only keep the short form when it stays strictly
// increasing, so adjacent boundaries never collapse into the same keyTime.
std::string FormatKeyTime(double value, double previous) {
  auto narrowed = static_cast<double>(static_cast<float>(value));
  if (std::fabs(narrowed - value) < 1e-7) {
    char buffer[32] = {};
    snprintf(buffer, sizeof(buffer), "%.6g", narrowed);
    if (std::strtod(buffer, nullptr) > previous) {
      return buffer;
    }
  }
  return FormatNumber(value);
}

bool HasBezierKeyframes(const Channel* channel) {
  if (channel == nullptr) {
    return false;
  }
  if (channel->valueType() == ChannelValueType::Float) {
    const auto* typed = static_cast<const TypedChannel<float>*>(channel);
    for (const auto& keyframe : typed->keyframes) {
      if (keyframe.interpolation == KeyframeInterpolationType::Bezier) {
        return true;
      }
    }
  }
  return false;
}

// Adds interior samples between consecutive frames so a multi-channel track can approximate
// per-channel bezier easing with linear interpolation. Hold segments evaluate to a constant, so
// extra samples inside them do not change the result.
void DensifyFrames(std::vector<double>* frames, int subSamples) {
  if (frames->size() < 2 || subSamples < 2) {
    return;
  }
  std::vector<double> dense;
  dense.reserve(frames->size() * static_cast<size_t>(subSamples));
  for (size_t i = 0; i + 1 < frames->size(); i++) {
    Frame start = (*frames)[i];
    Frame step = (*frames)[i + 1] - start;
    dense.push_back(start);
    for (int s = 1; s < subSamples; s++) {
      dense.push_back(start + step * s / subSamples);
    }
  }
  dense.push_back(frames->back());
  std::sort(dense.begin(), dense.end());
  dense.erase(std::unique(dense.begin(), dense.end()), dense.end());
  *frames = std::move(dense);
}

bool IsHold(KeyframeInterpolationType type) {
  return type == KeyframeInterpolationType::Hold || type == KeyframeInterpolationType::None;
}

SmilSpline SplineBetween(const Point& out, const Point& in) {
  SmilSpline spline = {};
  spline.x1 = static_cast<double>(out.x);
  spline.y1 = static_cast<double>(out.y);
  spline.x2 = static_cast<double>(in.x);
  spline.y2 = static_cast<double>(in.y);
  return spline;
}

// Reverses a spline so it eases the mirrored segment used by LoopMode::PingPong.
SmilSpline MirrorSpline(const SmilSpline& spline) {
  SmilSpline result = {};
  result.x1 = 1.0 - spline.x2;
  result.y1 = 1.0 - spline.y2;
  result.x2 = 1.0 - spline.x1;
  result.y2 = 1.0 - spline.y1;
  return result;
}

// A LoopMode::PingPong animation is emitted as one mirrored sequence: forward then backward, with
// each segment's easing reversed. Other loop modes just repeat the forward sequence. The caller
// doubles SmilTiming::durationSeconds exactly once per emitted element, because every track of that
// element must share one dur; doubling here would compound per track.
void ApplyPingPong(SmilSequence* sequence) {
  if (!sequence->gates.empty()) {
    auto forward = sequence->gates;
    for (auto& gate : sequence->gates) {
      gate.start *= 0.5;
      gate.end *= 0.5;
    }
    for (size_t i = forward.size(); i-- > 0;) {
      const auto& source = forward[i];
      SmilGate gate = source;
      gate.start = 1.0 - source.end * 0.5;
      gate.end = 1.0 - source.start * 0.5;
      if (gate.kind != SVGCompiledSegmentKind::Hold) {
        std::swap(gate.startValue, gate.endValue);
        gate.spline = MirrorSpline(source.spline);
      }
      sequence->gates.push_back(std::move(gate));
    }
    sequence->finalValue = forward.front().startValue;
    return;
  }
  if (sequence->values.size() < 2) {
    return;
  }
  auto forwardValues = sequence->values;
  auto forwardTimes = sequence->keyTimes;
  auto forwardSplines = sequence->splines;
  size_t count = forwardValues.size();
  for (size_t i = count - 1; i-- > 0;) {
    sequence->values.push_back(forwardValues[i]);
    sequence->keyTimes.push_back(2.0 - forwardTimes[i]);
  }
  if (sequence->useSpline && forwardSplines.size() + 1 == count) {
    for (size_t i = count - 1; i-- > 0;) {
      sequence->splines.push_back(MirrorSpline(forwardSplines[i]));
    }
  }
  for (auto& time : sequence->keyTimes) {
    time *= 0.5;
  }
}

bool ResolveTiming(const SVGTrackClock& clock, SmilTiming* timing) {
  int64_t durationUs = 0;
  int64_t offsetUs = 0;
  if (!clock.resolve(&durationUs, &offsetUs)) {
    return false;
  }
  *timing = {};
  timing->durationSeconds = static_cast<double>(durationUs) / 1000000;
  timing->repeatIndefinite = clock.loop != LoopMode::Once;
  timing->mirror = clock.loop == LoopMode::PingPong;
  timing->paused = !clock.playing;
  clock.contentFrameAtUs(0, &timing->initialFrame);
  if (!clock.playing) {
    return true;
  }
  if (timing->repeatIndefinite) {
    int64_t periodUs = timing->mirror ? durationUs * 2 : durationUs;
    int64_t offset = offsetUs % periodUs;
    int64_t phaseUs = offset > 0 ? periodUs - offset : -offset;
    double phase = timing->initialFrame / clock.endFrame();
    timing->phase = !timing->mirror ? phase : phaseUs > durationUs ? 1 - phase * 0.5 : phase * 0.5;
  } else if (offsetUs > 0) {
    timing->beginSeconds = static_cast<double>(offsetUs) / 1000000;
    timing->begin = FormatSeconds(timing->beginSeconds);
  } else if (offsetUs <= -durationUs) {
    timing->paused = true;
  } else if (offsetUs < 0) {
    timing->phase = timing->initialFrame / clock.endFrame();
    timing->durationSeconds = static_cast<double>(durationUs + offsetUs) / 1000000;
  }
  return true;
}

bool ResolveTiming(const Animation* animation, const AnimationTimeline* timeline,
                   SmilTiming* timing) {
  return ResolveTiming(SVGTrackCompiler::Clock(animation, timeline), timing);
}

bool ResolveTiming(const SVGAnimationBinding& binding, SmilTiming* timing) {
  return ResolveTiming(SVGTrackCompiler::Clock(binding), timing);
}

std::string JoinValues(const std::vector<std::string>& values, char separator) {
  std::string result;
  for (size_t i = 0; i < values.size(); ++i) {
    if (i > 0) {
      result += separator;
    }
    result += values[i];
  }
  return result;
}

void WriteGateSet(XMLBuilder& out, const char* attributeName, const std::string& value,
                  const std::string& begin, const std::string& duration, bool freeze,
                  const std::string& targetId = {}) {
  out.openElement("set");
  if (!targetId.empty()) {
    out.addAttribute("href", "#" + targetId);
  }
  out.addAttribute("attributeName", attributeName);
  out.addAttribute("to", value);
  out.addAttribute("begin", begin);
  if (!duration.empty()) {
    out.addAttribute("dur", duration);
  }
  out.addAttribute("fill", freeze ? "freeze" : "remove");
  out.closeElementSelfClosing();
}

bool ApplyClockPhase(SmilSequence* sequence, const SmilTiming& timing) {
  if (timing.phase == 0) {
    return true;
  }
  auto boundary = sequence->gates.begin();
  while (boundary != sequence->gates.end() && boundary->start != timing.phase) {
    ++boundary;
  }
  if (boundary == sequence->gates.end()) {
    return false;
  }
  if (timing.repeatIndefinite) {
    std::rotate(sequence->gates.begin(), boundary, sequence->gates.end());
    for (auto& gate : sequence->gates) {
      double offset = gate.start < timing.phase ? 1 : 0;
      gate.start = gate.start + offset - timing.phase;
      gate.end = gate.end + offset - timing.phase;
    }
  } else {
    sequence->gates.erase(sequence->gates.begin(), boundary);
    for (auto& gate : sequence->gates) {
      gate.start = (gate.start - timing.phase) / (1 - timing.phase);
      gate.end = (gate.end - timing.phase) / (1 - timing.phase);
    }
  }
  sequence->gates.front().start = 0;
  sequence->gates.back().end = 1;
  return true;
}

// Separate active intervals preserve the half-open Hold boundary without a fabricated time gap.
bool WriteGatedSequence(XMLBuilder& out, const char* attributeName, const char* transformType,
                        bool additiveReplace, SmilSequence sequence, const SmilTiming& timing,
                        const char* extraName, const char* extraValue) {
  if (sequence.gates.empty()) {
    return false;
  }
  std::string initial = sequence.initialValue;
  if (transformType != nullptr) {
    initial = std::string(transformType) + "(" + initial + ")";
  }
  if (timing.paused) {
    if (transformType == nullptr) {
      WriteGateSet(out, attributeName, initial, "0s", "", true, sequence.targetId);
    } else {
      out.openElement("animateTransform");
      if (!sequence.targetId.empty()) {
        out.addAttribute("href", "#" + sequence.targetId);
      }
      out.addAttribute("attributeName", attributeName);
      out.addAttribute("type", transformType);
      out.addAttribute("additive", additiveReplace ? "replace" : "sum");
      out.addAttribute("values", sequence.initialValue + ";" + sequence.initialValue);
      out.addAttribute("begin", "0s");
      out.addAttribute("dur", "indefinite");
      out.closeElementSelfClosing();
    }
    return !out.failed();
  }
  if (!ApplyClockPhase(&sequence, timing)) {
    return false;
  }
  if (timing.beginSeconds > 0 && transformType == nullptr) {
    WriteGateSet(out, attributeName, initial, "0s", FormatSeconds(timing.beginSeconds), false,
                 sequence.targetId);
  }
  out.openElement(transformType == nullptr ? "animate" : "animateTransform");
  if (!sequence.targetId.empty()) {
    out.addAttribute("href", "#" + sequence.targetId);
  }
  out.addAttribute("id", sequence.clockId);
  out.addAttribute("attributeName", attributeName);
  if (transformType != nullptr) {
    out.addAttribute("type", transformType);
    out.addAttribute("additive", additiveReplace ? "replace" : "sum");
  }
  std::string clockValue = sequence.gates.front().startValue;
  if (transformType != nullptr && !additiveReplace) {
    clockValue = std::string(transformType) == "scale" ? "1 1" : "0";
    if (std::string(transformType) == "translate") {
      clockValue = "0 0";
    }
  }
  out.addAttribute("values", clockValue + ";" + clockValue);
  std::string clockBegin = timing.begin.empty() ? "0s" : timing.begin;
  if (timing.repeatIndefinite) {
    clockBegin += ";" + sequence.clockId + ".end";
  }
  out.addAttribute("begin", clockBegin);
  out.addAttribute("dur", FormatSeconds(timing.durationSeconds));
  out.addAttribute("fill", "freeze");
  out.closeElementSelfClosing();
  for (const auto& gate : sequence.gates) {
    double start = gate.start * timing.durationSeconds;
    double duration = (gate.end - gate.start) * timing.durationSeconds;
    std::string begin = sequence.clockId + ".begin+" + FormatSeconds(start);
    if (gate.kind == SVGCompiledSegmentKind::Hold && transformType == nullptr) {
      WriteGateSet(out, attributeName, gate.startValue, begin, FormatSeconds(duration), false,
                   sequence.targetId);
      continue;
    }
    out.openElement(transformType == nullptr ? "animate" : "animateTransform");
    if (!sequence.targetId.empty()) {
      out.addAttribute("href", "#" + sequence.targetId);
    }
    out.addAttribute("attributeName", attributeName);
    if (transformType != nullptr) {
      out.addAttribute("type", transformType);
      out.addAttribute("additive", additiveReplace ? "replace" : "sum");
    }
    if (extraName != nullptr && extraValue != nullptr) {
      out.addAttribute(extraName, extraValue);
    }
    out.addAttribute("values", gate.startValue + ";" + gate.endValue);
    out.addAttribute("keyTimes", "0;1");
    if (gate.kind == SVGCompiledSegmentKind::Bezier) {
      out.addAttribute("calcMode", "spline");
      out.addAttribute("keySplines",
                       FormatSpline(gate.spline.x1) + " " + FormatSpline(gate.spline.y1) + " " +
                           FormatSpline(gate.spline.x2) + " " + FormatSpline(gate.spline.y2));
    } else {
      out.addAttribute("calcMode", "linear");
    }
    out.addAttribute("begin", begin);
    out.addAttribute("dur", FormatSeconds(duration));
    out.addAttribute("fill", "remove");
    out.closeElementSelfClosing();
  }
  if (timing.repeatIndefinite) {
    return !out.failed();
  }
  std::string finalValue = sequence.finalValue;
  if (transformType != nullptr) {
    finalValue = std::string(transformType) + "(" + finalValue + ")";
  }
  if (transformType == nullptr) {
    WriteGateSet(out, attributeName, finalValue, sequence.clockId + ".end", "", true,
                 sequence.targetId);
  } else {
    out.openElement("animateTransform");
    if (!sequence.targetId.empty()) {
      out.addAttribute("href", "#" + sequence.targetId);
    }
    out.addAttribute("attributeName", attributeName);
    out.addAttribute("type", transformType);
    out.addAttribute("additive", additiveReplace ? "replace" : "sum");
    out.addAttribute("values", sequence.finalValue + ";" + sequence.finalValue);
    out.addAttribute("begin", sequence.clockId + ".end");
    out.addAttribute("dur", "indefinite");
    out.closeElementSelfClosing();
  }
  return !out.failed();
}

bool WriteAnimateElement(XMLBuilder& out, SVGTrackBudget* budget, const char* attributeName,
                         const char* transformType, bool additiveReplace,
                         const SmilSequence& sequence, const SmilTiming& timing,
                         const char* extraName, const char* extraValue) {
  if (budget->failed || (budget->shared != nullptr && budget->shared->failed())) {
    return false;
  }
  // A single linear phase needs no clock host: one animate with values/keyTimes preserves the
  // same continuous interval while keeping the compact form the authored pipeline emits. Ping-pong
  // produces exactly two mirrored linear gates, which collapse to three values.
  if (!timing.paused && timing.phase == 0 && !sequence.gates.empty()) {
    bool linear = true;
    bool bezier = false;
    bool trailingHold = false;
    for (size_t i = 0; i < sequence.gates.size(); ++i) {
      const auto& gate = sequence.gates[i];
      if (gate.kind == SVGCompiledSegmentKind::Linear) {
        if (trailingHold) {
          linear = false;
          bezier = false;
          break;
        }
        continue;
      }
      if (gate.kind == SVGCompiledSegmentKind::Bezier && sequence.gates.size() == 1) {
        linear = false;
        bezier = true;
        continue;
      }
      if (gate.kind == SVGCompiledSegmentKind::Hold && i > 0) {
        // A hold tail is equivalent to repeating the last value; a hold head would suppress the
        // first source value and stays on the gated representation.
        trailingHold = true;
        continue;
      }
      linear = false;
      bezier = false;
      break;
    }
    // A trailing hold repeats the previous value across the interval; the endpoint itself is only
    // distinct when the source's last event value differs from the held value.
    bool trailingHoldLossless =
        !trailingHold || sequence.gates.back().endValue == sequence.finalValue;
    if ((linear || bezier) && trailingHoldLossless) {
      std::vector<std::string> values = {};
      std::vector<double> keyTimes = {};
      values.push_back(sequence.gates.front().startValue);
      keyTimes.push_back(0);
      for (const auto& gate : sequence.gates) {
        values.push_back(gate.endValue);
        keyTimes.push_back(gate.end);
      }
      out.openElement(transformType == nullptr ? "animate" : "animateTransform");
      if (!sequence.targetId.empty()) {
        out.addAttribute("href", "#" + sequence.targetId);
      }
      out.addAttribute("attributeName", attributeName);
      if (transformType != nullptr) {
        out.addAttribute("type", transformType);
        out.addAttribute("additive", additiveReplace ? "replace" : "sum");
      }
      if (extraName != nullptr && extraValue != nullptr) {
        out.addAttribute(extraName, extraValue);
      }
      out.addAttribute("values", JoinValues(values, ';'));
      std::vector<std::string> times = {};
      double previous = -1;
      for (auto time : keyTimes) {
        times.push_back(FormatKeyTime(time, previous));
        previous = std::strtod(times.back().c_str(), nullptr);
      }
      out.addAttribute("keyTimes", JoinValues(times, ';'));
      if (bezier && !linear) {
        const auto& spline = sequence.gates.front().spline;
        out.addAttribute("calcMode", "spline");
        out.addAttribute("keySplines", FormatSpline(spline.x1) + " " + FormatSpline(spline.y1) +
                                           " " + FormatSpline(spline.x2) + " " +
                                           FormatSpline(spline.y2));
      } else {
        out.addAttribute("calcMode", "linear");
      }
      if (!timing.begin.empty()) {
        out.addAttribute("begin", timing.begin);
      }
      out.addRequiredAttribute("dur", FormatSeconds(timing.durationSeconds).c_str());
      if (timing.repeatIndefinite) {
        out.addAttribute("repeatCount", "indefinite");
      }
      out.addAttribute("fill", "freeze");
      out.closeElementSelfClosing();
      return !out.failed();
    }
  }
  if (!sequence.gates.empty()) {
    bool result = WriteGatedSequence(out, attributeName, transformType, additiveReplace, sequence,
                                     timing, extraName, extraValue);
    if (!result && budget->strict) {
      budget->reject("SVG track emission failed or lacks its certified clock phase boundary");
    }
    return result;
  }
  if (timing.paused) {
    if (!sequence.values.empty()) {
      std::string value = sequence.values.front();
      if (transformType != nullptr) {
        value = std::string(transformType) + "(" + value + ")";
      }
      WriteGateSet(out, attributeName, value, "0s", "", true, sequence.targetId);
    }
    return !out.failed();
  }
  // A sampled list covers one full window, so its source phase is carried by starting the element
  // that far in the past. Negative begin is the SMIL way to express an already progressed clock,
  // and it keeps the list, key times and repeat behaviour untouched.
  std::string beginAttribute = timing.begin;
  if (timing.phase != 0) {
    beginAttribute = FormatSeconds(-timing.phase * timing.durationSeconds);
  }
  out.openElement(transformType == nullptr ? "animate" : "animateTransform");
  if (!sequence.targetId.empty()) {
    out.addAttribute("href", "#" + sequence.targetId);
  }
  out.addAttribute("attributeName", attributeName);
  if (transformType != nullptr) {
    out.addAttribute("type", transformType);
    out.addAttribute("additive", additiveReplace ? "replace" : "sum");
  }
  if (extraName != nullptr && extraValue != nullptr) {
    out.addAttribute(extraName, extraValue);
  }
  out.addAttribute("values", JoinValues(sequence.values, ';'));
  std::vector<std::string> times;
  times.reserve(sequence.keyTimes.size());
  for (auto time : sequence.keyTimes) {
    times.push_back(FormatNumber(time));
  }
  out.addAttribute("keyTimes", JoinValues(times, ';'));
  if (sequence.discrete) {
    out.addAttribute("calcMode", "discrete");
  } else if (sequence.useSpline && sequence.splines.size() + 1 == sequence.values.size()) {
    out.addAttribute("calcMode", "spline");
    std::vector<std::string> splines;
    splines.reserve(sequence.splines.size());
    for (const auto& spline : sequence.splines) {
      splines.push_back(FormatSpline(spline.x1) + " " + FormatSpline(spline.y1) + " " +
                        FormatSpline(spline.x2) + " " + FormatSpline(spline.y2));
    }
    out.addAttribute("keySplines", JoinValues(splines, ';'));
  }
  if (!beginAttribute.empty()) {
    out.addAttribute("begin", beginAttribute);
  }
  out.addRequiredAttribute("dur", FormatSeconds(timing.durationSeconds).c_str());
  if (timing.repeatIndefinite) {
    out.addAttribute("repeatCount", "indefinite");
  }
  out.addAttribute("fill", "freeze");
  out.closeElementSelfClosing();
  return !out.failed();
}

class TrackTolerance {
 public:
  TrackTolerance(SVGTrackBudget* budget, double tolerance)
      : budget(budget), previous(budget->tolerance) {
    budget->tolerance = std::min(previous, tolerance);
  }

  ~TrackTolerance() {
    budget->tolerance = previous;
  }

 private:
  SVGTrackBudget* budget = nullptr;
  double previous = 0;
};

bool BuildIntSequence(const Node* target, const Channel* channel, const SVGTrackClock& clock,
                      SVGTrackBudget* budget, SmilSequence* sequence) {
  SVGCompiledTrack compiled = {};
  if (!SVGTrackCompiler::CompileForTarget(target, channel, clock, budget, &compiled)) {
    return false;
  }
  sequence->initialValue = std::to_string(std::get<int>(compiled.initialValue));
  sequence->finalValue = std::to_string(std::get<int>(compiled.events.back().value));
  sequence->clockId = ClockIdentity({}, budget);
  for (const auto& segment : compiled.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / clock.endFrame();
    gate.end = segment.endFrame / clock.endFrame();
    gate.startValue = std::to_string(std::get<int>(segment.startValue));
    gate.endValue = gate.startValue;
    gate.kind = SVGCompiledSegmentKind::Hold;
    sequence->gates.push_back(gate);
  }
  return true;
}

SmilSpline CompiledSpline(const SVGCompiledSegment& segment) {
  return {segment.spline[0], segment.spline[1], segment.spline[2], segment.spline[3]};
}

bool BuildFloatSequence(const Channel* channel, const SVGTrackClock& clock, float scale,
                        float minValue, float maxValue, SmilSequence* sequence,
                        SVGTrackBudget* budget, double initialFrame) {
  TrackTolerance tolerance(budget,
                           channel->name == "alpha" ? budget->alphaTolerance : budget->tolerance);
  SVGCompiledTrack compiled = {};
  if (!SVGTrackCompiler::Compile(channel, clock, budget, &compiled, scale, minValue, maxValue)) {
    return false;
  }
  auto initial = SVGTrackCompiler::Evaluate(channel, initialFrame);
  const auto* initialValue = std::get_if<float>(&initial);
  if (initialValue == nullptr) {
    return false;
  }
  sequence->initialValue = FormatNumber(std::clamp(*initialValue * scale, minValue, maxValue));
  sequence->finalValue = FormatNumber(std::get<float>(compiled.events.back().value));
  sequence->clockId = ClockIdentity({}, budget);
  for (const auto& segment : compiled.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / compiled.clock.endFrame();
    gate.end = segment.endFrame / compiled.clock.endFrame();
    gate.startValue = FormatNumber(std::get<float>(segment.startValue));
    gate.endValue = FormatNumber(std::get<float>(segment.endValue));
    gate.kind = segment.kind;
    gate.spline = CompiledSpline(segment);
    sequence->gates.push_back(gate);
    sequence->values.push_back(gate.startValue);
    sequence->keyTimes.push_back(gate.start);
  }
  sequence->values.push_back(sequence->finalValue);
  sequence->keyTimes.push_back(1);
  return true;
}

std::string FormatAnimatedColor(const Color& value) {
  auto color = ConvertColorSpace(value, ColorSpace::SRGB);
  double red = color.red * 255.0;
  double green = color.green * 255.0;
  double blue = color.blue * 255.0;
  if (red == std::round(red) && green == std::round(green) && blue == std::round(blue) &&
      red >= 0 && red <= 255 && green >= 0 && green <= 255 && blue >= 0 && blue <= 255) {
    char buffer[8] = {};
    snprintf(buffer, sizeof(buffer), "#%02X%02X%02X", static_cast<int>(red),
             static_cast<int>(green), static_cast<int>(blue));
    return buffer;
  }
  return "rgb(" + FormatNumber(color.red * 100.0) + "%," + FormatNumber(color.green * 100.0) +
         "%," + FormatNumber(color.blue * 100.0) + "%)";
}

bool BuildColorSequences(const Channel* channel, const SVGTrackClock& clock, float alphaScale,
                         SmilSequence* colorSequence, SmilSequence* alphaSequence,
                         SVGTrackBudget* budget, double initialFrame) {
  TrackTolerance tolerance(
      budget, std::min(budget->colorTolerance, std::fabs(alphaScale) > 0
                                                   ? budget->alphaTolerance / std::fabs(alphaScale)
                                                   : budget->alphaTolerance));
  SVGCompiledTrack compiled = {};
  if (!SVGTrackCompiler::Compile(channel, clock, budget, &compiled)) {
    return false;
  }
  if (!budget->reserve(compiled.segments.size() + 1, 0)) {
    return false;
  }
  auto value = SVGTrackCompiler::Evaluate(channel, initialFrame);
  const auto* initial = std::get_if<Color>(&value);
  if (initial == nullptr) {
    return false;
  }
  colorSequence->initialValue = FormatAnimatedColor(*initial);
  alphaSequence->initialValue = FormatNumber(initial->alpha * alphaScale);
  Color finalValue = std::get<Color>(compiled.events.back().value);
  colorSequence->finalValue = FormatAnimatedColor(finalValue);
  alphaSequence->finalValue = FormatNumber(finalValue.alpha * alphaScale);
  colorSequence->clockId = ClockIdentity({}, budget);
  alphaSequence->clockId = ClockIdentity({}, budget);
  for (const auto& segment : compiled.segments) {
    Color start = std::get<Color>(segment.startValue);
    Color end = std::get<Color>(segment.endValue);
    SmilGate gate = {};
    gate.start = segment.startFrame / compiled.clock.endFrame();
    gate.end = segment.endFrame / compiled.clock.endFrame();
    gate.startValue = FormatAnimatedColor(start);
    gate.endValue = FormatAnimatedColor(end);
    gate.kind = segment.kind;
    gate.spline = CompiledSpline(segment);
    colorSequence->gates.push_back(gate);
    colorSequence->values.push_back(gate.startValue);
    colorSequence->keyTimes.push_back(gate.start);
    gate.startValue = FormatNumber(start.alpha * alphaScale);
    gate.endValue = FormatNumber(end.alpha * alphaScale);
    alphaSequence->gates.push_back(gate);
    alphaSequence->values.push_back(gate.startValue);
    alphaSequence->keyTimes.push_back(gate.start);
  }
  colorSequence->values.push_back(colorSequence->finalValue);
  colorSequence->keyTimes.push_back(1);
  alphaSequence->values.push_back(alphaSequence->finalValue);
  alphaSequence->keyTimes.push_back(1);
  return true;
}

float EvaluateChannelFloat(const Channel* channel, double frame) {
  auto value = SVGTrackCompiler::Evaluate(channel, frame);
  auto* result = std::get_if<float>(&value);
  return result != nullptr ? *result : 0.0f;
}

bool EvaluateChannelBlendMode(const Channel* channel, double frame, BlendMode* mode) {
  auto value = SVGTrackCompiler::Evaluate(channel, frame);
  if (auto* result = std::get_if<int>(&value)) {
    *mode = static_cast<BlendMode>(*result);
    return true;
  }
  if (auto* result = std::get_if<std::string>(&value)) {
    *mode = BlendModeFromString(*result);
    return true;
  }
  return false;
}

Matrix EvaluateChannelMatrix(const Channel* channel, double frame) {
  auto value = SVGTrackCompiler::Evaluate(channel, frame);
  auto* result = std::get_if<Matrix>(&value);
  return result != nullptr ? *result : Matrix::Identity();
}

// Cached bindings for one Repeater copy. A copy's pose is derived from the Repeater channels, not
// from the synthetic Group that the resolver created for the static template.
struct RepeaterCopyTracks {
  const Channel* copies = nullptr;
  const Channel* offset = nullptr;
  const Channel* anchorX = nullptr;
  const Channel* anchorY = nullptr;
  const Channel* positionX = nullptr;
  const Channel* positionY = nullptr;
  const Channel* rotation = nullptr;
  const Channel* scaleX = nullptr;
  const Channel* scaleY = nullptr;
  const Channel* startAlpha = nullptr;
  const Channel* endAlpha = nullptr;
};

const Channel* FindChannelOf(const SVGAnimationWriter* writer, const Node* node, const char* name) {
  if (writer == nullptr || node == nullptr) {
    return nullptr;
  }
  auto* binding = writer->FindBinding(node, name);
  return binding == nullptr ? nullptr : binding->channel;
}

void CollectRepeaterCopyTracks(const SVGAnimationWriter* writer, const Repeater* repeater,
                               RepeaterCopyTracks* tracks) {
  *tracks = {};
  if (repeater == nullptr) {
    return;
  }
  tracks->copies = FindChannelOf(writer, repeater, "copies");
  tracks->offset = FindChannelOf(writer, repeater, "offset");
  tracks->anchorX = FindChannelOf(writer, repeater, "anchor.x");
  tracks->anchorY = FindChannelOf(writer, repeater, "anchor.y");
  tracks->positionX = FindChannelOf(writer, repeater, "position.x");
  tracks->positionY = FindChannelOf(writer, repeater, "position.y");
  tracks->rotation = FindChannelOf(writer, repeater, "rotation");
  tracks->scaleX = FindChannelOf(writer, repeater, "scale.x");
  tracks->scaleY = FindChannelOf(writer, repeater, "scale.y");
  tracks->startAlpha = FindChannelOf(writer, repeater, "startAlpha");
  tracks->endAlpha = FindChannelOf(writer, repeater, "endAlpha");
}

bool RepeaterCopyAlphaValue(const Repeater* repeater, size_t copyIndex, double copies,
                            double offset, double startAlpha, double endAlpha, double* factor) {
  if (repeater == nullptr || !std::isfinite(copies) || copies < 0 || !std::isfinite(offset) ||
      !std::isfinite(startAlpha) || !std::isfinite(endAlpha)) {
    return false;
  }
  if (static_cast<double>(copyIndex) >= copies) {
    *factor = 0;
    return true;
  }
  auto count = std::ceil(copies);
  if (count <= 0) {
    *factor = 0;
    return true;
  }
  double progress = static_cast<double>(copyIndex) + offset;
  double alpha = startAlpha + (endAlpha - startAlpha) * (progress / count);
  if (static_cast<double>(copyIndex) + 1.0 == count) {
    alpha *= copies - static_cast<double>(copyIndex);
  }
  if (!std::isfinite(alpha)) {
    return false;
  }
  *factor = alpha;
  return true;
}

bool EvaluateRepeaterCopyMatrix(const Repeater* repeater, size_t copyIndex,
                                const RepeaterCopyTracks& tracks, double frame, Matrix* matrix,
                                double* alpha = nullptr) {
  if (repeater == nullptr || matrix == nullptr) {
    return false;
  }
  double copies = tracks.copies != nullptr ? EvaluateChannelFloat(tracks.copies, frame)
                                           : static_cast<double>(repeater->copies);
  double offset = tracks.offset != nullptr ? EvaluateChannelFloat(tracks.offset, frame)
                                           : static_cast<double>(repeater->offset);
  double anchorX = tracks.anchorX != nullptr ? EvaluateChannelFloat(tracks.anchorX, frame)
                                             : static_cast<double>(repeater->anchor.x);
  double anchorY = tracks.anchorY != nullptr ? EvaluateChannelFloat(tracks.anchorY, frame)
                                             : static_cast<double>(repeater->anchor.y);
  double positionX = tracks.positionX != nullptr ? EvaluateChannelFloat(tracks.positionX, frame)
                                                 : static_cast<double>(repeater->position.x);
  double positionY = tracks.positionY != nullptr ? EvaluateChannelFloat(tracks.positionY, frame)
                                                 : static_cast<double>(repeater->position.y);
  double rotation = tracks.rotation != nullptr ? EvaluateChannelFloat(tracks.rotation, frame)
                                               : static_cast<double>(repeater->rotation);
  double scaleX = tracks.scaleX != nullptr ? EvaluateChannelFloat(tracks.scaleX, frame)
                                           : static_cast<double>(repeater->scale.x);
  double scaleY = tracks.scaleY != nullptr ? EvaluateChannelFloat(tracks.scaleY, frame)
                                           : static_cast<double>(repeater->scale.y);
  double startAlpha = tracks.startAlpha != nullptr ? EvaluateChannelFloat(tracks.startAlpha, frame)
                                                   : static_cast<double>(repeater->startAlpha);
  double endAlpha = tracks.endAlpha != nullptr ? EvaluateChannelFloat(tracks.endAlpha, frame)
                                               : static_cast<double>(repeater->endAlpha);
  double progress = static_cast<double>(copyIndex) + offset;
  double copyScaleX = std::pow(scaleX, progress);
  double copyScaleY = std::pow(scaleY, progress);
  if (!std::isfinite(copies) || !std::isfinite(progress) || !std::isfinite(copyScaleX) ||
      !std::isfinite(copyScaleY) || !std::isfinite(rotation) || !std::isfinite(positionX) ||
      !std::isfinite(positionY) || !std::isfinite(anchorX) || !std::isfinite(anchorY)) {
    return false;
  }
  auto translate = Matrix::Translate(static_cast<float>(positionX * progress + anchorX),
                                     static_cast<float>(positionY * progress + anchorY));
  auto rotate = Matrix::Rotate(static_cast<float>(rotation * progress));
  auto scale = Matrix::Scale(static_cast<float>(copyScaleX), static_cast<float>(copyScaleY));
  auto pivot = Matrix::Translate(static_cast<float>(-anchorX), static_cast<float>(-anchorY));
  *matrix = translate * rotate * scale * pivot;
  if (alpha != nullptr) {
    return RepeaterCopyAlphaValue(repeater, copyIndex, copies, offset, startAlpha, endAlpha, alpha);
  }
  return true;
}

double RepeaterCopyResidualBound(const Repeater* repeater, size_t copyIndex,
                                 const RepeaterCopyTracks& tracks, double start, double end) {
  if (repeater == nullptr) {
    return std::numeric_limits<double>::infinity();
  }
  auto residual = [&](const Channel* channel) {
    return channel == nullptr ? 0.0 : SVGTrackCompiler::LinearResidual(channel, start, end);
  };
  auto valueAt = [&](const Channel* channel, double frame, double fallback) {
    return channel == nullptr ? fallback
                              : static_cast<double>(EvaluateChannelFloat(channel, frame));
  };
  double offsetError = residual(tracks.offset);
  double offsetStart = valueAt(tracks.offset, start, repeater->offset);
  double offsetEnd = valueAt(tracks.offset, end, repeater->offset);
  double progressStart = static_cast<double>(copyIndex) + offsetStart;
  double progressEnd = static_cast<double>(copyIndex) + offsetEnd;
  double progressMagnitude = std::max(std::fabs(progressStart), std::fabs(progressEnd)) + 1.0;

  double positionXError =
      residual(tracks.positionX) * progressMagnitude +
      std::max(std::fabs(valueAt(tracks.positionX, start, repeater->position.x)),
               std::fabs(valueAt(tracks.positionX, end, repeater->position.x))) *
          offsetError;
  double positionYError =
      residual(tracks.positionY) * progressMagnitude +
      std::max(std::fabs(valueAt(tracks.positionY, start, repeater->position.y)),
               std::fabs(valueAt(tracks.positionY, end, repeater->position.y))) *
          offsetError;
  double rotationError = residual(tracks.rotation) * progressMagnitude +
                         std::max(std::fabs(valueAt(tracks.rotation, start, repeater->rotation)),
                                  std::fabs(valueAt(tracks.rotation, end, repeater->rotation))) *
                             offsetError;
  double anchorXError = residual(tracks.anchorX);
  double anchorYError = residual(tracks.anchorY);

  auto scaleErrorFor = [&](const Channel* channel, float authored) {
    if (channel == nullptr) {
      return 0.0;
    }
    double baseStart = valueAt(channel, start, authored);
    double baseEnd = valueAt(channel, end, authored);
    double baseError = residual(channel);
    double baseMin = std::max(1e-6, std::min(baseStart, baseEnd) - baseError);
    double baseMax = std::max(baseMin, std::max(baseStart, baseEnd) + baseError);
    double progressMin = std::min(progressStart, progressEnd) - offsetError;
    double progressMax = std::max(progressStart, progressEnd) + offsetError;
    double low = std::pow(baseMin, progressMin);
    double high = std::pow(baseMax, progressMax);
    double directStart = std::pow(baseStart, progressStart);
    double directEnd = std::pow(baseEnd, progressEnd);
    if (!std::isfinite(low) || !std::isfinite(high) || !std::isfinite(directStart) ||
        !std::isfinite(directEnd)) {
      return std::numeric_limits<double>::infinity();
    }
    return std::max(std::fabs(high - low), std::fabs(directEnd - directStart));
  };
  double scaleXError = scaleErrorFor(tracks.scaleX, repeater->scale.x);
  double scaleYError = scaleErrorFor(tracks.scaleY, repeater->scale.y);
  double error = std::max({positionXError, positionYError, rotationError, anchorXError,
                           anchorYError, scaleXError, scaleYError});
  if (!std::isfinite(error)) {
    return error;
  }
  return std::nextafter(error, std::numeric_limits<double>::infinity());
}

// The copy alpha ramp is startAlpha + (endAlpha - startAlpha) * (copyIndex + offset) / ceil(copies),
// with an extra (copies - copyIndex) factor on the last copy. Only ceil(copies) and the
// copyIndex >= copies test are discrete, so the continuous parts can be certified per interval.
struct CopyAlphaRange {
  double low = 0;
  double high = 0;
};

CopyAlphaRange AddRange(const CopyAlphaRange& a, const CopyAlphaRange& b) {
  return {a.low + b.low, a.high + b.high};
}

CopyAlphaRange SubtractRange(const CopyAlphaRange& a, const CopyAlphaRange& b) {
  return {a.low - b.high, a.high - b.low};
}

CopyAlphaRange MultiplyRange(const CopyAlphaRange& a, const CopyAlphaRange& b) {
  std::array<double, 4> products = {a.low * b.low, a.low * b.high, a.high * b.low, a.high * b.high};
  return {*std::min_element(products.begin(), products.end()),
          *std::max_element(products.begin(), products.end())};
}

struct CopyAlphaSources {
  const Repeater* repeater = nullptr;
  size_t copyIndex = 0;
  const Channel* copies = nullptr;
  const Channel* offset = nullptr;
  const Channel* startAlpha = nullptr;
  const Channel* endAlpha = nullptr;
};

double CopyChannelValue(const Channel* channel, double frame, double fallback) {
  return channel == nullptr ? fallback : static_cast<double>(EvaluateChannelFloat(channel, frame));
}

bool CopyChannelRange(const Channel* channel, double fallback, double start, double end,
                      CopyAlphaRange* range) {
  if (channel == nullptr) {
    *range = {fallback, fallback};
    return true;
  }
  std::vector<SVGInterval> ranges = {};
  if (!SVGTrackCompiler::Range(channel, start, end, &ranges) || ranges.empty()) {
    return false;
  }
  *range = {ranges.front().low, ranges.front().high};
  return std::isfinite(range->low) && std::isfinite(range->high) && range->low <= range->high;
}

bool CopyAlphaValue(const CopyAlphaSources& sources, double frame, double* value) {
  const auto* repeater = sources.repeater;
  auto copies = CopyChannelValue(sources.copies, frame, repeater->copies);
  auto offset = CopyChannelValue(sources.offset, frame, repeater->offset);
  auto startAlpha = CopyChannelValue(sources.startAlpha, frame, repeater->startAlpha);
  auto endAlpha = CopyChannelValue(sources.endAlpha, frame, repeater->endAlpha);
  return RepeaterCopyAlphaValue(repeater, sources.copyIndex, copies, offset, startAlpha, endAlpha,
                                value);
}

// Returns the certified residual over the open interval: the exact event frames are excluded so a
// topology change stored at a boundary value is not mistaken for an interior discontinuity.
double CopyAlphaResidualBound(const CopyAlphaSources& sources, double start, double end,
                              double startValue, double endValue) {
  constexpr auto Infinity = std::numeric_limits<double>::infinity();
  if (!(end > start)) {
    return 0;
  }
  auto openStart = std::nextafter(start, end);
  auto openEnd = std::nextafter(end, start);
  if (!(openEnd > openStart)) {
    return 0;
  }
  const auto* repeater = sources.repeater;
  CopyAlphaRange copies = {};
  CopyAlphaRange offset = {};
  CopyAlphaRange startAlpha = {};
  CopyAlphaRange endAlpha = {};
  if (!CopyChannelRange(sources.copies, repeater->copies, openStart, openEnd, &copies) ||
      !CopyChannelRange(sources.offset, repeater->offset, openStart, openEnd, &offset) ||
      !CopyChannelRange(sources.startAlpha, repeater->startAlpha, openStart, openEnd,
                        &startAlpha) ||
      !CopyChannelRange(sources.endAlpha, repeater->endAlpha, openStart, openEnd, &endAlpha)) {
    return Infinity;
  }
  // The interval hull is outward-rounded, so an exact integer keyframe value arrives as
  // 1.9999999 and would look like a topology change. Shave that rounding margin before deciding;
  // genuine crossings were already removed as explicit jump brackets.
  auto margin = 1e-6 * std::max({1.0, std::fabs(copies.low), std::fabs(copies.high)});
  auto copiesLow = copies.low + margin;
  auto copiesHigh = copies.high - margin;
  if (!(copiesHigh >= copiesLow)) {
    return 0;
  }
  if (std::floor(copiesLow) != std::floor(copiesHigh)) {
    return Infinity;
  }
  auto count = std::ceil(copiesLow);
  if (count <= 0) {
    return 0;
  }
  auto index = static_cast<double>(sources.copyIndex);
  if (index >= copiesHigh) {
    return 0;
  }
  if (index >= copiesLow) {
    return Infinity;
  }
  auto progress = AddRange(offset, {index, index});
  CopyAlphaRange ratio = {progress.low / count, progress.high / count};
  auto delta = SubtractRange(endAlpha, startAlpha);
  auto alpha = AddRange(startAlpha, MultiplyRange(delta, ratio));
  if (index + 1 == count) {
    alpha = MultiplyRange(alpha, {copiesLow - index, copiesHigh - index});
  }
  if (!std::isfinite(alpha.low) || !std::isfinite(alpha.high)) {
    return Infinity;
  }
  auto chordLow = std::min(startValue, endValue);
  auto chordHigh = std::max(startValue, endValue);
  auto bound = std::max({0.0, alpha.low - chordHigh, chordLow - alpha.high});
  auto magnitude = std::max(
      {std::fabs(chordLow), std::fabs(chordHigh), std::fabs(alpha.low), std::fabs(alpha.high)});
  bound += 8 * std::numeric_limits<float>::epsilon() * magnitude;
  return std::nextafter(bound, Infinity);
}

struct CopyAlphaSegment {
  double startFrame = 0;
  double endFrame = 0;
  double startValue = 0;
  double endValue = 0;
  bool hold = false;
};

bool CompileCopyAlphaInterval(const CopyAlphaSources& sources, double start, double end,
                              size_t depth, SVGTrackBudget* budget,
                              std::vector<CopyAlphaSegment>* segments) {
  CopyAlphaSegment segment = {};
  segment.startFrame = start;
  segment.endFrame = end;
  // Float channel values keep their last ULP across a wider span than nextafter, so the endpoint
  // probes must sit past the float-resolution edge to see the same topology as the interval hull.
  constexpr double EndpointMargin = 1e-4;
  double startProbe = start;
  double endProbe = end;
  if (end - start > EndpointMargin * 3) {
    startProbe += EndpointMargin;
    endProbe -= EndpointMargin;
  } else {
    startProbe = endProbe = start + (end - start) / 2;
  }
  if (!CopyAlphaValue(sources, startProbe, &segment.startValue) ||
      !CopyAlphaValue(sources, endProbe, &segment.endValue) || !std::isfinite(segment.startValue) ||
      !std::isfinite(segment.endValue)) {
    budget->reject("repeater copy alpha must stay finite");
    return false;
  }
  auto bound = CopyAlphaResidualBound(sources, start, end, segment.startValue, segment.endValue);
  if (bound <= budget->alphaTolerance) {
    size_t existing = segments->empty() ? 0 : segments->size() + 1;
    if (!budget->reserve(segments->empty() ? 2 : 1, existing)) {
      return false;
    }
    segments->push_back(segment);
    return true;
  }
  double middle = start + (end - start) / 2;
  if (depth >= budget->maxDepth || middle <= start || middle >= end) {
    budget->reject("repeater copy alpha certificate exceeded its subdivision budget");
    return false;
  }
  return CompileCopyAlphaInterval(sources, start, middle, depth + 1, budget, segments) &&
         CompileCopyAlphaInterval(sources, middle, end, depth + 1, budget, segments);
}

// Every integer value of copies can change ceil(copies) or the copyIndex >= copies test. Split the
// span there so each certified interval has one fixed topology; the crossing bracket itself is left
// uncertified and becomes a hold, which keeps the event timing within a microsecond.
bool CollectCopyAlphaBoundaries(const RepeaterCopyTracks& tracks, double duration,
                                std::vector<double>* boundaries) {
  boundaries->clear();
  boundaries->push_back(0);
  boundaries->push_back(duration);
  const Channel* channels[] = {tracks.copies, tracks.offset, tracks.startAlpha, tracks.endAlpha};
  for (const auto* channel : channels) {
    if (channel == nullptr) {
      continue;
    }
    std::vector<double> frames = {};
    if (SVGTrackCompiler::CollectFrames(channel, duration, &frames)) {
      boundaries->insert(boundaries->end(), frames.begin(), frames.end());
    }
  }
  std::sort(boundaries->begin(), boundaries->end());
  boundaries->erase(std::unique(boundaries->begin(), boundaries->end()), boundaries->end());
  for (auto& boundary : *boundaries) {
    boundary = std::clamp(boundary, 0.0, duration);
  }
  return true;
}

bool CollectCopyAlphaJumps(const Channel* copies, double duration,
                           std::vector<std::pair<double, double>>* jumps) {
  if (copies == nullptr) {
    return true;
  }
  std::vector<double> frames = {0, duration};
  if (!SVGTrackCompiler::CollectFrames(copies, duration, &frames)) {
    return true;
  }
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  constexpr int ScanSteps = 32;
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    auto left = frames[i];
    auto right = frames[i + 1];
    auto previousValue = static_cast<double>(EvaluateChannelFloat(copies, left));
    for (int step = 1; step <= ScanSteps; ++step) {
      auto current = left + (right - left) * step / ScanSteps;
      auto currentValue = static_cast<double>(EvaluateChannelFloat(copies, current));
      if (std::floor(previousValue) == std::floor(currentValue)) {
        previousValue = currentValue;
        continue;
      }
      auto low = left + (right - left) * (step - 1) / ScanSteps;
      auto high = current;
      auto lowValue = previousValue;
      // Channel values are floats, so the crossing cannot be isolated below float resolution.
      // A 1e-3 frame bracket (a few microseconds) is well inside the runtime's microsecond clock.
      for (int iteration = 0; iteration < 48 && high - low > 1e-3; ++iteration) {
        auto middle = low + (high - low) / 2;
        auto middleValue = static_cast<double>(EvaluateChannelFloat(copies, middle));
        if (std::floor(middleValue) == std::floor(lowValue)) {
          low = middle;
          lowValue = middleValue;
        } else {
          high = middle;
        }
      }
      low = std::max(left, low - 1e-4);
      high = std::min(right, high + 1e-4);
      jumps->push_back({low, high});
      previousValue = currentValue;
    }
  }
  std::sort(jumps->begin(), jumps->end());
  return true;
}

bool CompileCopyAlphaSegments(const CopyAlphaSources& sources, const RepeaterCopyTracks& tracks,
                              double duration, SVGTrackBudget* budget,
                              std::vector<CopyAlphaSegment>* segments) {
  std::vector<double> boundaries = {};
  if (!CollectCopyAlphaBoundaries(tracks, duration, &boundaries)) {
    return false;
  }
  std::vector<std::pair<double, double>> jumps = {};
  if (!CollectCopyAlphaJumps(tracks.copies, duration, &jumps)) {
    budget->reject("repeater copy alpha has an unisolatable copies event");
    return false;
  }
  size_t jumpIndex = 0;
  for (size_t i = 0; i + 1 < boundaries.size(); ++i) {
    auto cursor = boundaries[i];
    auto end = boundaries[i + 1];
    while (jumpIndex < jumps.size() && jumps[jumpIndex].second <= cursor) {
      ++jumpIndex;
    }
    while (jumpIndex < jumps.size() && jumps[jumpIndex].first < end) {
      auto low = std::max(cursor, jumps[jumpIndex].first);
      auto high = std::min(end, jumps[jumpIndex].second);
      if (low > cursor && !CompileCopyAlphaInterval(sources, cursor, low, 0, budget, segments)) {
        return false;
      }
      double leftValue = 0;
      double rightValue = 0;
      if (!CopyAlphaValue(sources, low, &leftValue) || !std::isfinite(leftValue) ||
          !CopyAlphaValue(sources, std::nextafter(high, end), &rightValue) ||
          !std::isfinite(rightValue)) {
        budget->reject("repeater copy alpha must stay finite");
        return false;
      }
      // An integer copies crossing only changes the value for some copies; when both sides agree,
      // the certified intervals join without an event and the compact form can carry the track.
      if (std::fabs(leftValue - rightValue) > budget->alphaTolerance) {
        CopyAlphaSegment hold = {};
        hold.startFrame = low;
        hold.endFrame = std::max(low, high);
        hold.startValue = leftValue;
        hold.endValue = leftValue;
        hold.hold = true;
        segments->push_back(hold);
      }
      cursor = std::max(cursor, high);
      ++jumpIndex;
    }
    if (end > cursor && !CompileCopyAlphaInterval(sources, cursor, end, 0, budget, segments)) {
      return false;
    }
  }
  if (segments->empty()) {
    return false;
  }
  // copies often sits on an exact integer at t=0, where the runtime still uses the left-hand
  // topology (for example the last copy's zero tail). The certified segment starts at the right
  // limit, so hold the exact start value for the first clock tick before the ramp begins.
  double initialValue = 0;
  constexpr double InitialHoldFrames = 1e-3;
  if (segments->front().startFrame == 0 && segments->front().endFrame > InitialHoldFrames * 2 &&
      CopyAlphaValue(sources, 0, &initialValue) && std::isfinite(initialValue) &&
      std::fabs(segments->front().startValue - initialValue) > budget->alphaTolerance) {
    CopyAlphaSegment hold = {};
    hold.startFrame = 0;
    hold.endFrame = InitialHoldFrames;
    hold.startValue = initialValue;
    hold.endValue = initialValue;
    hold.hold = true;
    segments->front().startFrame = InitialHoldFrames;
    segments->insert(segments->begin(), hold);
  }
  return true;
}

// Appends the animation boundaries plus every keyframe inside the span. Keyframes outside
// [0, duration] are left to Channel::evaluateAt at the boundary frames so a segment that straddles
// the start still reports its interpolated value there.
void AppendTrackFrames(const Channel* channel, Frame duration, std::vector<double>* frames) {
  if (channel == nullptr || duration <= 0) {
    return;
  }
  std::vector<double> typedFrames;
  if (SVGTrackCompiler::CollectFrames(channel, duration, &typedFrames)) {
    for (auto frame : typedFrames) {
      frames->push_back(frame);
    }
  }
}

// Copies per-segment easing from a single animated channel when that channel's keyframe times match
// the merged timeline exactly. A union of several channels cannot carry per-segment easing because
// each segment would need a different spline per channel.
bool CollectSegmentSplines(const Channel* channel, const std::vector<double>& frames,
                           std::vector<SmilSpline>* splines, bool* useSpline) {
  splines->clear();
  *useSpline = false;
  if (channel == nullptr || frames.size() < 2) {
    return false;
  }
  std::vector<double> keyTimes;
  std::vector<KeyframeInterpolationType> types;
  std::vector<Point> outs;
  std::vector<Point> ins;
  if (channel->valueType() == ChannelValueType::Matrix) {
    const auto* typed = static_cast<const TypedChannel<Matrix>*>(channel);
    for (const auto& keyframe : typed->keyframes) {
      keyTimes.push_back(keyframe.time);
      types.push_back(keyframe.interpolation);
      outs.push_back(keyframe.bezierOut);
      ins.push_back(keyframe.bezierIn);
    }
  } else {
    const auto* typed = static_cast<const TypedChannel<float>*>(channel);
    for (const auto& keyframe : typed->keyframes) {
      keyTimes.push_back(keyframe.time);
      types.push_back(keyframe.interpolation);
      outs.push_back(keyframe.bezierOut);
      ins.push_back(keyframe.bezierIn);
    }
  }
  if (keyTimes.size() != frames.size()) {
    return false;
  }
  for (size_t i = 0; i < frames.size(); ++i) {
    if (keyTimes[i] != frames[i]) {
      return false;
    }
  }
  bool anyBezier = false;
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    if (IsHold(types[i])) {
      splines->clear();
      return false;
    }
    if (types[i] == KeyframeInterpolationType::Bezier) {
      anyBezier = true;
      splines->push_back(SplineBetween(outs[i], ins[i + 1]));
    } else {
      splines->push_back(SmilSpline{});
    }
  }
  *useSpline = anyBezier;
  return anyBezier;
}

struct PathPointBinding {
  const SVGAnimationBinding* binding = nullptr;
  size_t index = 0;
  bool isX = false;
};

void CollectPathPointBindings(const SVGAnimationWriter* writer, const Node* path,
                              std::vector<PathPointBinding>* out) {
  auto* list = writer->BindingsFor(path);
  if (list == nullptr) {
    return;
  }
  for (const auto& binding : *list) {
    if (binding.channel->valueType() != ChannelValueType::Float) {
      continue;
    }
    size_t index = 0;
    bool isX = false;
    if (!ParsePathPointChannel(binding.channel->name, &index, &isX)) {
      continue;
    }
    out->push_back({&binding, index, isX});
  }
}

// Evaluates the layer transform at every keyframe time of the matrix channel, using the same
// BuildLayerMatrix path the static export uses. This exporter's transform model has no rotation /
// scale / skew / anchor components, so only the authored `matrix` can be animated.
bool SampleLayerTransform(const SVGAnimationWriter* writer, const Layer* layer,
                          std::vector<double>* frames, std::vector<Matrix>* matrices,
                          SmilTiming* timing, Frame* durationFrames,
                          std::vector<SmilSpline>* splines, bool* useSpline) {
  if (writer == nullptr || layer == nullptr) {
    return false;
  }
  auto* matrixBinding = writer->FindBinding(layer, "matrix");
  static const char* componentNames[] = {"x",      "y",      "rotation.z", "scale.x", "scale.y",
                                         "skew.x", "skew.y", "anchor.x",   "anchor.y"};
  std::vector<std::pair<std::string, const SVGAnimationBinding*>> components;
  if (matrixBinding == nullptr) {
    for (const auto* name : componentNames) {
      auto* binding = writer->FindBinding(layer, name);
      if (binding != nullptr) {
        components.emplace_back(name, binding);
      }
    }
  }
  if (matrixBinding == nullptr && components.empty()) {
    return false;
  }
  const Animation* animation =
      matrixBinding != nullptr ? matrixBinding->animation : components.front().second->animation;
  const AnimationTimeline* timeline =
      matrixBinding != nullptr ? matrixBinding->timeline : components.front().second->timeline;
  for (const auto& entry : components) {
    if (entry.second->animation != animation) {
      return false;
    }
  }
  if (!ResolveTiming(animation, timeline, timing)) {
    return false;
  }
  *durationFrames = animation->duration;

  if (matrixBinding != nullptr) {
    AppendTrackFrames(matrixBinding->channel, *durationFrames, frames);
  } else {
    for (const auto& entry : components) {
      AppendTrackFrames(entry.second->channel, *durationFrames, frames);
    }
  }
  if (frames->size() < 2) {
    return false;
  }
  std::sort(frames->begin(), frames->end());
  frames->erase(std::unique(frames->begin(), frames->end()), frames->end());
  if (frames->size() < 2) {
    return false;
  }

  splines->clear();
  *useSpline = false;
  if (matrixBinding != nullptr) {
    CollectSegmentSplines(matrixBinding->channel, *frames, splines, useSpline);
  } else if (components.size() == 1) {
    CollectSegmentSplines(components.front().second->channel, *frames, splines, useSpline);
  } else {
    for (const auto& entry : components) {
      if (HasBezierKeyframes(entry.second->channel)) {
        DensifyFrames(frames, 8);
        break;
      }
    }
  }

  matrices->clear();
  matrices->reserve(frames->size());
  if (matrixBinding != nullptr) {
    for (double frame : *frames) {
      LayerChannelOverride override = {};
      Matrix matrixValue = EvaluateChannelMatrix(matrixBinding->channel, frame);
      override.matrix = &matrixValue;
      matrices->push_back(BuildLayerMatrix(layer, &override));
    }
    return matrices->size() >= 2;
  }

  for (double frame : *frames) {
    Matrix3DComponents values = {};
    Matrix3D local = {};
    LayerTransformComponents(layer, &values, &local);
    Point anchor = layer->anchor;
    for (const auto& entry : components) {
      double value = EvaluateChannelFloat(entry.second->channel, frame);
      const auto& name = entry.first;
      if (name == "x") {
        values.translate[0] = value;
      } else if (name == "y") {
        values.translate[1] = value;
      } else if (name == "rotation.z") {
        values.rotation[2] = value;
      } else if (name == "scale.x") {
        values.scale[0] = value;
      } else if (name == "scale.y") {
        values.scale[1] = value;
      } else if (name == "skew.x") {
        values.skew[0] = value;
      } else if (name == "skew.y") {
        values.skew[1] = value;
      } else if (name == "anchor.x") {
        anchor.x = static_cast<float>(value);
      } else if (name == "anchor.y") {
        anchor.y = static_cast<float>(value);
      }
    }
    if (!ComposeMatrix3DComponents(values, &local)) {
      return false;
    }
    local = ApplyAnchorToMatrix(local, anchor, layer->anchorZ);
    Matrix matrix = {};
    matrix.a = local.values[0];
    matrix.b = local.values[1];
    matrix.c = local.values[4];
    matrix.d = local.values[5];
    matrix.tx = local.values[12];
    matrix.ty = local.values[13];
    auto layout = layer->layoutPosition();
    matrix.tx += std::isnan(layout.x) ? 0 : layout.x;
    matrix.ty += std::isnan(layout.y) ? 0 : layout.y;
    matrices->push_back(matrix);
  }
  return matrices->size() >= 2;
}

// Splits a matrix sequence into translate / rotate / skewX / scale tracks and emits them as additive
// <animateTransform> elements. DecomposeAffine's linear part is Rotation * Skew * Scale, which is
// exactly the order these four SVG transform functions compose in, so each component can animate
// independently and still reproduce the sampled pose at every keyframe.
bool WriteTransformTracks(XMLBuilder& out, SVGTrackBudget* budget,
                          const std::vector<Matrix>& matrices, const std::vector<double>& keyTimes,
                          SmilTiming timing, const std::vector<SmilSpline>& splines, bool useSpline,
                          const std::vector<float>* rotationDegrees = nullptr) {
  std::vector<DecomposedMatrix> decomposed;
  decomposed.reserve(matrices.size());
  for (const auto& matrix : matrices) {
    auto value = DecomposeAffine(matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty);
    if (!decomposed.empty()) {
      constexpr double TwoPi = 6.28318530717958647692;
      double previous = decomposed.back().rotation;
      value.rotation =
          static_cast<float>(previous + std::remainder(value.rotation - previous, TwoPi));
    }
    decomposed.push_back(value);
  }

  constexpr float PositionEpsilon = 1e-4f;
  constexpr float AngleEpsilon = 1e-5f;
  bool translateVaries = false;
  bool rotateVaries = false;
  bool skewVaries = false;
  bool scaleVaries = false;
  for (size_t i = 0; i < decomposed.size(); ++i) {
    const auto& values = decomposed[i];
    if (std::fabs(values.translateX) > PositionEpsilon ||
        std::fabs(values.translateY) > PositionEpsilon) {
      translateVaries = true;
    }
    if (rotationDegrees != nullptr && rotationDegrees->size() == decomposed.size()) {
      // A full turn decomposes back to zero, so variation must come from the continuous track.
      if (std::fabs((*rotationDegrees)[i]) > AngleEpsilon) {
        rotateVaries = true;
      }
    } else if (std::fabs(values.rotation) > AngleEpsilon) {
      rotateVaries = true;
    }
    if (std::fabs(values.skew) > AngleEpsilon) {
      skewVaries = true;
    }
    if (std::fabs(values.scaleX - 1.0f) > AngleEpsilon ||
        std::fabs(values.scaleY - 1.0f) > AngleEpsilon) {
      scaleVaries = true;
    }
  }
  if (!translateVaries && !rotateVaries && !skewVaries && !scaleVaries) {
    return false;
  }

  SmilSequence translateSequence;
  SmilSequence rotateSequence;
  SmilSequence skewSequence;
  SmilSequence scaleSequence;
  const double RadiansToDegrees = 180.0 / 3.14159265358979323846;
  for (size_t i = 0; i < decomposed.size(); ++i) {
    const auto& values = decomposed[i];
    translateSequence.values.push_back(FloatToString(values.translateX) + " " +
                                       FloatToString(values.translateY));
    translateSequence.keyTimes.push_back(keyTimes[i]);
    float rotationValue = static_cast<float>(values.rotation * RadiansToDegrees);
    if (rotationDegrees != nullptr && rotationDegrees->size() == decomposed.size()) {
      // A scalar rotation channel can wind past 180°; the decomposed angle would wrap and
      // interpolate the short way, so the caller supplies the continuous track.
      rotationValue = (*rotationDegrees)[i];
    }
    rotateSequence.values.push_back(FloatToString(rotationValue));
    rotateSequence.keyTimes.push_back(keyTimes[i]);
    skewSequence.values.push_back(
        FloatToString(static_cast<float>(values.skew * RadiansToDegrees)));
    skewSequence.keyTimes.push_back(keyTimes[i]);
    scaleSequence.values.push_back(FloatToString(values.scaleX) + " " +
                                   FloatToString(values.scaleY));
    scaleSequence.keyTimes.push_back(keyTimes[i]);
  }

  SmilSequence* tracks[4] = {&translateSequence, &rotateSequence, &skewSequence, &scaleSequence};
  bool trackVaries[4] = {translateVaries, rotateVaries, skewVaries, scaleVaries};
  const char* trackTypes[4] = {"translate", "rotate", "skewX", "scale"};
  for (int t = 0; t < 4; ++t) {
    tracks[t]->useSpline = useSpline;
    if (useSpline) {
      tracks[t]->splines = splines;
    }
  }
  if (timing.mirror) {
    for (int t = 0; t < 4; ++t) {
      ApplyPingPong(tracks[t]);
    }
    timing.durationSeconds *= 2.0;
  }

  bool wrote = false;
  bool first = true;
  for (int t = 0; t < 4; ++t) {
    if (!trackVaries[t] || tracks[t]->values.size() < 2) {
      continue;
    }
    if (!WriteAnimateElement(out, budget, "transform", trackTypes[t], first, *tracks[t], timing,
                             nullptr, nullptr)) {
      return false;
    }
    first = false;
    wrote = true;
  }
  return wrote && !budget->failed;
}

bool InvertAffine(const Matrix& matrix, Matrix* result) {
  double determinant =
      static_cast<double>(matrix.a) * matrix.d - static_cast<double>(matrix.b) * matrix.c;
  if (determinant == 0 || !std::isfinite(determinant)) {
    return false;
  }
  double inverse = 1 / determinant;
  result->a = static_cast<float>(matrix.d * inverse);
  result->b = static_cast<float>(-matrix.b * inverse);
  result->c = static_cast<float>(-matrix.c * inverse);
  result->d = static_cast<float>(matrix.a * inverse);
  result->tx = -(result->a * matrix.tx + result->c * matrix.ty);
  result->ty = -(result->b * matrix.tx + result->d * matrix.ty);
  return IsFiniteMatrix(*result);
}

constexpr int GroupTransformChannelCount = 9;

const char* const GroupTransformChannelNames[GroupTransformChannelCount] = {
    "position.x", "position.y", "anchor.x", "anchor.y", "rotation",
    "scale.x",    "scale.y",    "skew",     "skewAxis"};

constexpr int RectangleGeometryChannelCount = 5;

const char* const RectangleGeometryChannelNames[RectangleGeometryChannelCount] = {
    "position.x", "position.y", "size.width", "size.height", "roundness"};

constexpr int EllipseGeometryChannelCount = 4;

const char* const EllipseGeometryChannelNames[EllipseGeometryChannelCount] = {
    "position.x", "position.y", "size.width", "size.height"};

}  // namespace

SVGAnimationWriter::SVGAnimationWriter(const SVGAnimationPlan* plan,
                                       std::vector<std::string>* warnings,
                                       size_t maxSamplesPerTrack)
    : _plan(plan), _warnings(warnings), _maxSamplesPerTrack(maxSamplesPerTrack) {
  _budget.maxSamplesPerTrack = maxSamplesPerTrack;
  if (_plan != nullptr && _plan->rejected()) {
    _budget.reject("the animation dependency plan was rejected");
  }
}

namespace {

bool SerializeCompiledValue(const KeyValue& value, const char* attributeName, std::string* result) {
  if (const auto* number = std::get_if<float>(&value)) {
    if (!std::isfinite(*number)) {
      return false;
    }
    *result = FormatNumber(*number);
  } else if (const auto* color = std::get_if<Color>(&value)) {
    *result = FormatAnimatedColor(*color);
  } else if (const auto* number = std::get_if<int>(&value)) {
    *result = std::to_string(*number);
  } else if (const auto* boolean = std::get_if<bool>(&value)) {
    if (std::string(attributeName) == "visibility") {
      *result = *boolean ? "visible" : "hidden";
    } else if (std::string(attributeName) == "display") {
      *result = *boolean ? "inline" : "none";
    } else {
      *result = *boolean ? "true" : "false";
    }
  } else if (const auto* text = std::get_if<std::string>(&value)) {
    *result = *text;
  } else {
    return false;
  }
  return true;
}

bool SerializeNumericChecked(const std::vector<double>& values,
                             SVGAnimationWriter::NumericSerializer serialize,
                             SVGAnimationWriter::NumericParser parse, void* context,
                             std::string* result, double* error) {
  std::vector<double> reconstructed;
  if (!serialize(values, result, context) || !parse(*result, &reconstructed, context) ||
      reconstructed.size() != values.size()) {
    return false;
  }
  *error = 0;
  for (size_t i = 0; i < values.size(); ++i) {
    if (!std::isfinite(values[i]) || !std::isfinite(reconstructed[i])) {
      return false;
    }
    *error = std::max(*error, std::fabs(reconstructed[i] - values[i]));
  }
  return true;
}

template <typename Segment>
bool ValidCompiledIntervals(const std::vector<Segment>& segments,
                            const std::vector<SVGErrorCertificate>& certificates, double endFrame) {
  if (segments.empty() || certificates.size() != segments.size() || !std::isfinite(endFrame) ||
      endFrame <= 0) {
    return false;
  }
  double previous = 0;
  for (size_t i = 0; i < segments.size(); ++i) {
    const auto& segment = segments[i];
    if (!std::isfinite(segment.startFrame) || !std::isfinite(segment.endFrame) ||
        segment.startFrame != previous || segment.endFrame <= segment.startFrame ||
        segment.endFrame > endFrame || certificates[i].startFrame != segment.startFrame ||
        certificates[i].endFrame != segment.endFrame) {
      return false;
    }
    previous = segment.endFrame;
  }
  return previous == endFrame;
}

bool ValidCompiledCertificates(const std::vector<SVGErrorCertificate>& certificates,
                               size_t segments, double tolerance) {
  if (certificates.size() != segments) {
    return false;
  }
  for (const auto& certificate : certificates) {
    if (!std::isfinite(certificate.approximationError) ||
        !std::isfinite(certificate.quantizationError) || certificate.approximationError < 0 ||
        certificate.quantizationError < 0 ||
        certificate.approximationError + certificate.quantizationError > tolerance) {
      return false;
    }
  }
  return true;
}

}  // namespace

bool SVGAnimationWriter::WriteCompiledTrack(XMLBuilder& out, const SVGCompiledTrack& track,
                                            const char* attributeName, const std::string& targetId,
                                            const char* transformType, bool replace) {
  if (failed() || attributeName == nullptr || targetId.empty() || track.segments.empty() ||
      track.events.empty() ||
      !ValidCompiledIntervals(track.segments, track.certificates, track.clock.endFrame()) ||
      !ValidCompiledCertificates(track.certificates, track.segments.size(), _budget.tolerance)) {
    _budget.reject("invalid or unproved compiled SVG track");
    return false;
  }
  SmilSequence sequence = {};
  sequence.targetId = targetId;
  sequence.clockId = ClockIdentity(targetId, &_budget);
  if (!SerializeCompiledValue(track.initialValue, attributeName, &sequence.initialValue) ||
      !SerializeCompiledValue(track.events.back().value, attributeName, &sequence.finalValue)) {
    _budget.reject("compiled SVG value requires an explicit numeric representation");
    return false;
  }
  double endFrame = track.clock.endFrame();
  for (const auto& segment : track.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / endFrame;
    gate.end = segment.endFrame / endFrame;
    gate.kind = segment.kind;
    gate.spline = CompiledSpline(segment);
    if (!SerializeCompiledValue(segment.startValue, attributeName, &gate.startValue) ||
        !SerializeCompiledValue(segment.endValue, attributeName, &gate.endValue)) {
      _budget.reject("compiled SVG segment value serialization failed");
      return false;
    }
    sequence.gates.push_back(std::move(gate));
  }
  SmilTiming timing = {};
  if (!ResolveTiming(track.clock, &timing)) {
    _budget.reject("compiled SVG clock is not representable");
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2;
  }
  if (!WriteAnimateElement(out, &_budget, attributeName, transformType, replace, sequence, timing,
                           nullptr, nullptr)) {
    _budget.reject("compiled SVG phase is missing its certified boundary");
    return false;
  }
  return !out.failed();
}

bool SVGAnimationWriter::WriteCompiledNumericTrack(
    XMLBuilder& out, const SVGCompiledNumericTrack& track, const char* attributeName,
    const std::string& targetId, NumericSerializer serialize, NumericParser parse, void* context,
    const char* transformType, bool replace) {
  if (failed() || serialize == nullptr || parse == nullptr || attributeName == nullptr ||
      targetId.empty() || track.segments.empty() ||
      !ValidCompiledIntervals(track.segments, track.certificates, track.clock.endFrame()) ||
      !ValidCompiledCertificates(track.certificates, track.segments.size(), _budget.tolerance)) {
    _budget.reject("invalid or unproved compiled numeric SVG track");
    return false;
  }
  SmilSequence sequence = {};
  sequence.targetId = targetId;
  sequence.clockId = ClockIdentity(targetId, &_budget);
  double initialError = 0;
  double finalError = 0;
  if (!SerializeNumericChecked(track.initialValue, serialize, parse, context,
                               &sequence.initialValue, &initialError) ||
      !SerializeNumericChecked(track.finalValue, serialize, parse, context, &sequence.finalValue,
                               &finalError) ||
      std::max(initialError, finalError) > _budget.tolerance) {
    _budget.reject("compiled numeric SVG initial or final serialization failed");
    return false;
  }
  double endFrame = track.clock.endFrame();
  for (const auto& segment : track.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / endFrame;
    gate.end = segment.endFrame / endFrame;
    double startError = 0;
    double endError = 0;
    const auto& certificate = track.certificates[sequence.gates.size()];
    if (!SerializeNumericChecked(segment.startValue, serialize, parse, context, &gate.startValue,
                                 &startError) ||
        !SerializeNumericChecked(segment.endValue, serialize, parse, context, &gate.endValue,
                                 &endError) ||
        certificate.approximationError + certificate.quantizationError +
                std::max(startError, endError) >
            _budget.tolerance) {
      _budget.reject("compiled numeric SVG segment serialization failed");
      return false;
    }
    gate.kind = gate.startValue == gate.endValue ? SVGCompiledSegmentKind::Hold
                                                 : SVGCompiledSegmentKind::Linear;
    sequence.gates.push_back(std::move(gate));
  }
  SmilTiming timing = {};
  if (!ResolveTiming(track.clock, &timing)) {
    _budget.reject("compiled numeric SVG clock is not representable");
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2;
  }
  if (!WriteAnimateElement(out, &_budget, attributeName, transformType, replace, sequence, timing,
                           nullptr, nullptr)) {
    _budget.reject("compiled SVG phase is missing its certified boundary");
    return false;
  }
  return !out.failed();
}

void SVGAnimationWriter::ConfigureBudget(std::shared_ptr<SVGExportBudget> shared,
                                         double positionTolerance, double alphaTolerance) {
  _budget.shared = std::move(shared);
  if (_budget.shared != nullptr) {
    _budget.maxTotalSamples = _budget.shared->limits.maxTotalSamples;
    _budget.maxSamplesPerTrack = _budget.shared->limits.maxSamplesPerTrack;
    _maxSamplesPerTrack = _budget.maxSamplesPerTrack;
    _budget.maxDepth = _budget.shared->limits.maxSubdivisionDepth;
  }
  // The public contract is an upper bound. Keep the stricter scalar tolerance, because the same
  // track budget also drives non-position channels such as stroke width and roundness.
  constexpr double ScalarTolerance = 0.001;
  _budget.tolerance = std::min(ScalarTolerance, positionTolerance);
  _budget.alphaTolerance = alphaTolerance;
  _budget.colorTolerance = 1.0 / 255.0;
  if (_budget.failed && _budget.shared != nullptr) {
    _budget.shared->reject(_budget.failureReason, _budget.instancePath);
  }
}

bool SVGAnimationWriter::ResolveLeafTiming(const SVGAnimationBinding& binding,
                                           SVGLeafTiming* timing) const {
  if (timing == nullptr) {
    return false;
  }
  SmilTiming resolved = {};
  if (!ResolveTiming(binding, &resolved)) {
    return false;
  }
  timing->durationSeconds = resolved.durationSeconds;
  timing->begin = resolved.begin;
  timing->repeatIndefinite = resolved.repeatIndefinite;
  timing->mirror = resolved.mirror;
  timing->paused = resolved.paused;
  return true;
}

void SVGAnimationWriter::BeginInstance(const std::string& instancePath) {
  _instancePaths.push_back(instancePath);
  _budget.instancePath = instancePath;
}

void SVGAnimationWriter::EndInstance() {
  if (!_instancePaths.empty()) {
    _instancePaths.pop_back();
  }
  _budget.instancePath = _instancePaths.empty() ? "root" : _instancePaths.back();
}

const SVGAnimationBinding* SVGAnimationWriter::FindBinding(const Node* node,
                                                           const char* channelName) const {
  if (node == nullptr || channelName == nullptr) {
    return nullptr;
  }
  if (_plan == nullptr) {
    return nullptr;
  }
  // The capability descriptor is the single gate: an emission point cannot bind a channel that the
  // ledger does not classify as supported, even when the plan recorded it.
  if (!IsSVGChannelSupported(node->nodeType(), channelName)) {
    return nullptr;
  }
  return _instancePaths.empty() ? _plan->Find(node, channelName)
                                : _plan->Find(_instancePaths.back(), node, channelName);
}

const std::vector<SVGAnimationBinding>* SVGAnimationWriter::BindingsFor(const Node* node) const {
  if (node == nullptr) {
    return nullptr;
  }
  if (_plan == nullptr) {
    return nullptr;
  }
  return _instancePaths.empty() ? _plan->BindingsFor(node)
                                : _plan->BindingsFor(_instancePaths.back(), node);
}

size_t SVGAnimationWriter::MaxSamplesForTrack() const {
  return _maxSamplesPerTrack;
}

bool SVGAnimationWriter::HasVisibilityAnimation(const Node* node) const {
  return _plan != nullptr && _plan->HasVisibilityAnimation(ActiveInstancePath(), node);
}

bool SVGAnimationWriter::HasTransformAnimation(const Node* node) const {
  return _plan != nullptr && node != nullptr &&
         _plan->HasTransformAnimation(ActiveInstancePath(), node);
}

bool SVGAnimationWriter::HasAlphaAnimation(const Node* node) const {
  return _plan != nullptr && _plan->HasAlphaAnimation(ActiveInstancePath(), node);
}

void SVGAnimationWriter::AddWarning(std::string message) const {
  if (_warnings != nullptr) {
    _warnings->push_back(std::move(message));
  }
}

void SVGAnimationWriter::RejectTrack(const std::string& message, const Node* source) {
  AddWarning(message);
  if (_diagnostics != nullptr) {
    SVGDiagnostic diagnostic = {};
    diagnostic.reasonCode = "animation-rejected";
    diagnostic.instancePath = _instancePaths.empty() ? "root" : _instancePaths.back();
    diagnostic.nodeId = source == nullptr ? "" : source->id;
    diagnostic.sourceLine = source == nullptr ? -1 : source->sourceLine;
    diagnostic.message = message;
    diagnostic.action = _strict ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Frozen;
    diagnostic.stateSource = "template-static";
    diagnostic.outputClass = _strict ? "none" : "native";
    if (!_strict) {
      diagnostic.consumedRangeOrFreezeTime = "template-static:t=0";
    }
    _diagnostics->push_back(std::move(diagnostic));
  }
  if (_strict) {
    _budget.reject(message);
  }
}

bool SVGAnimationWriter::HasLayerAnimates(const Layer* layer) const {
  return _plan != nullptr && BindingsFor(layer) != nullptr;
}

bool SVGAnimationWriter::HasPainterAnimates(const Fill* fill, const Stroke* stroke) const {
  if (_plan == nullptr) {
    return false;
  }
  return BindingsFor(fill) != nullptr || BindingsFor(stroke) != nullptr ||
         (fill != nullptr && FindBinding(fill->color, "color") != nullptr) ||
         (stroke != nullptr && FindBinding(stroke->color, "color") != nullptr);
}

bool SVGAnimationWriter::HasGroupAnimates(const Group* group) const {
  return _plan != nullptr && BindingsFor(group) != nullptr;
}

bool SVGAnimationWriter::HasPainterOpacityAnimates(const Fill* fill, const Stroke* stroke) const {
  if (_plan == nullptr) {
    return false;
  }
  return FindBinding(fill, "alpha") != nullptr || FindBinding(fill, "color") != nullptr ||
         FindBinding(stroke, "alpha") != nullptr || FindBinding(stroke, "color") != nullptr ||
         (fill != nullptr && FindBinding(fill->color, "color") != nullptr) ||
         (stroke != nullptr && FindBinding(stroke->color, "color") != nullptr);
}

bool SVGAnimationWriter::HasElementOpacityAnimates(const SVGGroupTransformStep* steps,
                                                   size_t count) const {
  if (_plan == nullptr || steps == nullptr) {
    return false;
  }
  for (size_t i = 0; i < count; ++i) {
    if (FindBinding(steps[i].group, "alpha") != nullptr) {
      return true;
    }
  }
  return false;
}

bool SVGAnimationWriter::WriteElementOpacityAnimates(XMLBuilder& out,
                                                     const SVGGroupTransformStep* steps,
                                                     size_t count, float nonGroupAlphaMultiplier,
                                                     const char* attributeName) {
  if (_plan == nullptr || steps == nullptr || count == 0) {
    return false;
  }
  const Animation* animation = nullptr;
  const SVGAnimationBinding* primary = nullptr;
  std::vector<const Channel*> perStep(count, nullptr);
  std::vector<double> frames;
  for (size_t i = 0; i < count; ++i) {
    auto* binding = FindBinding(steps[i].group, "alpha");
    if (binding == nullptr) {
      continue;
    }
    perStep[i] = binding->channel;
    if (animation == nullptr) {
      animation = binding->animation;
      primary = binding;
    } else if (animation != binding->animation || primary->offsetUs != binding->offsetUs ||
               primary->playing != binding->playing) {
      _budget.reject("group alpha product requires a bounded common source clock");
      return false;
    }
    AppendTrackFrames(binding->channel, binding->animation->duration, &frames);
  }
  if (animation == nullptr || frames.empty()) {
    return false;
  }
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  auto span = static_cast<double>(animation->duration);
  if (span <= 0) {
    return false;
  }
  SmilTiming timing;
  if (!ResolveTiming(*primary, &timing)) {
    _budget.reject("group alpha content clock is invalid");
    return false;
  }

  std::vector<ProductFactor> factors;
  for (size_t i = 0; i < count; ++i) {
    factors.push_back({perStep[i], 0, steps[i].group->alpha});
  }
  SmilSequence sequence;
  if (!BuildProductSequence(factors, nonGroupAlphaMultiplier, SVGTrackCompiler::Clock(*primary),
                            &_budget, &sequence)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, attributeName, nullptr, false, sequence, timing,
                             nullptr, nullptr);
}

namespace {

// Reads a scalar field from the node's static state so an axis that is not animated keeps its
// authored value in the emitted values list.
float StaticNodeFloat(const Node* node, const char* channelName) {
  KeyValue value;
  if (!GetNodeChannel(node, channelName, &value)) {
    return 0.0f;
  }
  auto* result = std::get_if<float>(&value);
  return result != nullptr ? *result : 0.0f;
}

std::string FormatNumericValue(const std::vector<double>& values) {
  std::string result;
  for (size_t i = 0; i < values.size(); ++i) {
    if (i > 0) {
      result += " ";
    }
    result += FormatNumber(values[i]);
  }
  return result;
}

bool BuildNumericSequence(const SVGNumericTrackEvaluator& evaluator,
                          const std::vector<const Channel*>& channels, const SVGTrackClock& clock,
                          SVGTrackBudget* budget, SmilSequence* sequence) {
  SVGCompiledNumericTrack compiled = {};
  if (!SVGTrackCompiler::CompileLinear(evaluator, channels, clock, budget, &compiled)) {
    return false;
  }
  sequence->initialValue = FormatNumericValue(compiled.initialValue);
  sequence->finalValue = FormatNumericValue(compiled.finalValue);
  sequence->clockId = ClockIdentity({}, budget);
  for (const auto& segment : compiled.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / clock.endFrame();
    gate.end = segment.endFrame / clock.endFrame();
    gate.startValue = FormatNumericValue(segment.startValue);
    gate.endValue = FormatNumericValue(segment.endValue);
    gate.kind = gate.startValue == gate.endValue ? SVGCompiledSegmentKind::Hold
                                                 : SVGCompiledSegmentKind::Linear;
    sequence->gates.push_back(gate);
    sequence->values.push_back(gate.startValue);
    sequence->keyTimes.push_back(gate.start);
  }
  sequence->values.push_back(sequence->finalValue);
  sequence->keyTimes.push_back(1);
  return true;
}

class ProductTrackEvaluator : public SVGNumericTrackEvaluator {
 public:
  std::vector<ProductFactor> factors = {};
  double scale = 1;

  bool evaluate(double frame, std::vector<double>* values) const override {
    double value = scale;
    for (const auto& factor : factors) {
      value *= FactorAt(factor, frame);
    }
    *values = {value};
    return std::isfinite(value);
  }

  double residualBound(double start, double end, const std::vector<double>&,
                       const std::vector<double>&) const override {
    std::vector<double> controls = {1};
    std::vector<double> magnitudes;
    std::vector<double> errors;
    for (const auto& factor : factors) {
      double a = FactorAt(factor, start);
      double b = FactorAt(factor, std::nextafter(end, start));
      double error = factor.channel == nullptr ? 0
                                               : SVGTrackCompiler::LinearResidual(
                                                     factor.channel, start, end, factor.component);
      magnitudes.push_back(std::max(std::fabs(a), std::fabs(b)) + error);
      errors.push_back(error);
      size_t degree = controls.size();
      std::vector<double> next(degree + 1, 0);
      for (size_t i = 0; i <= degree; ++i) {
        if (i < degree) {
          next[i] += controls[i] * a * static_cast<double>(degree - i) / degree;
        }
        if (i > 0) {
          next[i] += controls[i - 1] * b * static_cast<double>(i) / degree;
        }
      }
      controls = std::move(next);
    }
    double result = 0;
    for (size_t i = 0; i < controls.size(); ++i) {
      double t = controls.size() > 1 ? static_cast<double>(i) / (controls.size() - 1) : 0;
      result = std::max(result, std::fabs(controls[i] - controls.front() -
                                          (controls.back() - controls.front()) * t));
    }
    for (size_t i = 0; i < factors.size(); ++i) {
      double contribution = errors[i];
      for (size_t j = 0; j < factors.size(); ++j) {
        if (i != j) {
          contribution *= magnitudes[j];
        }
      }
      result += contribution;
    }
    return std::nextafter(std::fabs(scale) * result + 128 * std::numeric_limits<double>::epsilon(),
                          std::numeric_limits<double>::infinity());
  }

 private:
  static double FactorAt(const ProductFactor& factor, double frame) {
    if (factor.channel == nullptr) {
      return factor.staticValue;
    }
    auto value = SVGTrackCompiler::Evaluate(factor.channel, frame);
    if (const auto* number = std::get_if<float>(&value)) {
      return *number;
    }
    if (const auto* color = std::get_if<Color>(&value)) {
      const double components[] = {color->red, color->green, color->blue, color->alpha};
      return factor.component < 4 ? components[factor.component] : 0;
    }
    return 0;
  }
};

bool BuildProductSequence(const std::vector<ProductFactor>& factors, double scale,
                          const SVGTrackClock& clock, SVGTrackBudget* budget,
                          SmilSequence* sequence) {
  TrackTolerance tolerance(budget, budget->alphaTolerance);
  ProductTrackEvaluator evaluator = {};
  evaluator.factors = factors;
  evaluator.scale = scale;
  std::vector<const Channel*> channels;
  for (const auto& factor : factors) {
    channels.push_back(factor.channel);
  }
  return BuildNumericSequence(evaluator, channels, clock, budget, sequence);
}

// Emits one scalar attribute track from a channel that may be null (static value only).
bool WriteScalarTrack(XMLBuilder& out, const Channel* channel, float staticValue,
                      const SVGTrackClock& clock, SmilTiming timing, const char* attributeName,
                      SVGTrackBudget* budget) {
  if (channel == nullptr) {
    WriteGateSet(out, attributeName, FormatNumber(staticValue), "0s", "", true);
    return true;
  }
  SmilSequence sequence;
  if (!BuildFloatSequence(channel, clock, 1, std::numeric_limits<float>::lowest(),
                          std::numeric_limits<float>::max(), &sequence, budget,
                          timing.initialFrame)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, budget, attributeName, nullptr, false, sequence, timing, nullptr,
                             nullptr);
}

}  // namespace

bool SVGAnimationWriter::HasFilterAnimates(const Node* node) const {
  if (_plan == nullptr || node == nullptr) {
    return false;
  }
  return FindBinding(node, "blurX") != nullptr || FindBinding(node, "blurY") != nullptr ||
         FindBinding(node, "offsetX") != nullptr || FindBinding(node, "offsetY") != nullptr ||
         FindBinding(node, "color") != nullptr;
}

bool SVGAnimationWriter::HasFilterBlurAnimates(const Node* node) const {
  if (_plan == nullptr || node == nullptr) {
    return false;
  }
  return FindBinding(node, "blurX") != nullptr || FindBinding(node, "blurY") != nullptr;
}

bool SVGAnimationWriter::HasFilterOffsetAnimates(const Node* node) const {
  if (_plan == nullptr || node == nullptr) {
    return false;
  }
  return FindBinding(node, "offsetX") != nullptr || FindBinding(node, "offsetY") != nullptr;
}

float SVGAnimationWriter::MaxChannelValue(const Node* node, const char* channelName,
                                          float fallback) const {
  if (_plan == nullptr || node == nullptr) {
    return fallback;
  }
  auto* binding = FindBinding(node, channelName);
  if (binding == nullptr || binding->channel->valueType() != ChannelValueType::Float) {
    return fallback;
  }
  std::vector<double> frames;
  SVGTrackCompiler::CollectFrames(binding->channel, binding->animation->duration, &frames);
  double result = fallback;
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    std::vector<SVGInterval> ranges;
    if (SVGTrackCompiler::Range(binding->channel, frames[i], frames[i + 1], &ranges) &&
        !ranges.empty()) {
      result = std::max(result, ranges[0].high);
    }
  }
  result =
      std::max(result, static_cast<double>(EvaluateChannelFloat(
                           binding->channel, static_cast<double>(binding->animation->duration))));
  return static_cast<float>(result);
}

float SVGAnimationWriter::MaxChannelMagnitude(const Node* node, const char* channelName,
                                              float fallback) const {
  if (_plan == nullptr || node == nullptr) {
    return fallback;
  }
  auto* binding = FindBinding(node, channelName);
  if (binding == nullptr || binding->channel->valueType() != ChannelValueType::Float) {
    return fallback;
  }
  std::vector<double> frames;
  SVGTrackCompiler::CollectFrames(binding->channel, binding->animation->duration, &frames);
  double result = std::fabs(fallback);
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    std::vector<SVGInterval> ranges;
    if (SVGTrackCompiler::Range(binding->channel, frames[i], frames[i + 1], &ranges) &&
        !ranges.empty()) {
      result = std::max(result, std::max(std::fabs(ranges[0].low), std::fabs(ranges[0].high)));
    }
  }
  result =
      std::max(result, std::fabs(static_cast<double>(EvaluateChannelFloat(
                           binding->channel, static_cast<double>(binding->animation->duration)))));
  return static_cast<float>(result);
}

bool SVGAnimationWriter::WriteFilterBlurAnimates(XMLBuilder& out, const Node* node) {
  if (_plan == nullptr || node == nullptr) {
    return false;
  }
  auto* xBinding = FindBinding(node, "blurX");
  auto* yBinding = FindBinding(node, "blurY");
  if (xBinding == nullptr && yBinding == nullptr) {
    return false;
  }
  if (xBinding != nullptr && yBinding != nullptr && xBinding->animation != yBinding->animation) {
    return false;
  }
  const auto* primary = xBinding != nullptr ? xBinding : yBinding;
  SmilTiming timing;
  if (!ResolveTiming(*primary, &timing)) {
    return false;
  }
  std::vector<const Channel*> channels = {xBinding != nullptr ? xBinding->channel : nullptr,
                                          yBinding != nullptr ? yBinding->channel : nullptr};
  std::vector<double> staticValues = {StaticNodeFloat(node, "blurX"),
                                      StaticNodeFloat(node, "blurY")};
  SmilSequence sequence;
  if (!BuildAxisSequence(channels, staticValues, {0, 0}, SVGTrackCompiler::Clock(*primary),
                         &_budget, &sequence, true)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "stdDeviation", nullptr, false, sequence, timing,
                             nullptr, nullptr);
}

bool SVGAnimationWriter::WriteFilterOffsetAnimates(XMLBuilder& out, const Node* node) {
  if (_plan == nullptr || node == nullptr) {
    return false;
  }
  auto* xBinding = FindBinding(node, "offsetX");
  auto* yBinding = FindBinding(node, "offsetY");
  if (xBinding == nullptr && yBinding == nullptr) {
    return false;
  }
  if (xBinding != nullptr && yBinding != nullptr && xBinding->animation != yBinding->animation) {
    return false;
  }
  const auto* primary = xBinding != nullptr ? xBinding : yBinding;
  SmilTiming timing;
  if (!ResolveTiming(*primary, &timing)) {
    return false;
  }
  bool wrote = false;
  if (xBinding != nullptr) {
    wrote = WriteScalarTrack(out, xBinding->channel, StaticNodeFloat(node, "offsetX"),
                             SVGTrackCompiler::Clock(*xBinding), timing, "dx", &_budget) ||
            wrote;
  }
  if (yBinding != nullptr) {
    wrote = WriteScalarTrack(out, yBinding->channel, StaticNodeFloat(node, "offsetY"),
                             SVGTrackCompiler::Clock(*yBinding), timing, "dy", &_budget) ||
            wrote;
  }
  return wrote && !failed();
}

bool SVGAnimationWriter::HasFloodColorAnimates(const Node* node, const char* channelName) const {
  if (_plan == nullptr || node == nullptr || channelName == nullptr) {
    return false;
  }
  auto* binding = FindBinding(node, channelName);
  return binding != nullptr && binding->channel->valueType() == ChannelValueType::Color;
}

bool SVGAnimationWriter::WriteFilterColorAnimates(XMLBuilder& out, const Node* node) {
  return WriteFloodColorAnimates(out, node, "color");
}

bool SVGAnimationWriter::WriteFloodColorAnimates(XMLBuilder& out, const Node* node,
                                                 const char* channelName) {
  if (_plan == nullptr || node == nullptr || channelName == nullptr) {
    return false;
  }
  auto* binding = FindBinding(node, channelName);
  if (binding == nullptr || binding->channel->valueType() != ChannelValueType::Color) {
    return false;
  }
  SmilTiming timing;
  if (!ResolveTiming(*binding, &timing)) {
    return false;
  }
  SmilSequence colorSequence;
  SmilSequence alphaSequence;
  if (!BuildColorSequences(binding->channel, SVGTrackCompiler::Clock(*binding), 1.0f,
                           &colorSequence, &alphaSequence, &_budget, timing.initialFrame)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&colorSequence);
    ApplyPingPong(&alphaSequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "flood-color", nullptr, false, colorSequence, timing,
                             nullptr, nullptr) &&
         WriteAnimateElement(out, &_budget, "flood-opacity", nullptr, false, alphaSequence, timing,
                             nullptr, nullptr);
}

bool SVGAnimationWriter::HasShapeGeometryAnimates(const Node* element) const {
  if (_plan == nullptr || element == nullptr) {
    return false;
  }
  auto type = element->nodeType();
  if (type != NodeType::Rectangle && type != NodeType::Ellipse) {
    return false;
  }
  bool isRectangle = type == NodeType::Rectangle;
  const char* const* names =
      isRectangle ? RectangleGeometryChannelNames : EllipseGeometryChannelNames;
  int count = isRectangle ? RectangleGeometryChannelCount : EllipseGeometryChannelCount;
  for (int i = 0; i < count; ++i) {
    if (FindBinding(element, names[i]) != nullptr) {
      return true;
    }
  }
  return false;
}

bool SVGAnimationWriter::HasRepeaterCopyAnimates(const Repeater* repeater) const {
  if (_plan == nullptr || repeater == nullptr) {
    return false;
  }
  auto* list = BindingsFor(repeater);
  if (list == nullptr || list->empty()) {
    return false;
  }
  for (const auto& binding : *list) {
    if (binding.channel->valueType() != ChannelValueType::Float) {
      return false;
    }
    return true;
  }
  return false;
}

bool SVGAnimationWriter::HasRepeaterTransformAnimates(const Repeater* repeater) const {
  if (_plan == nullptr || repeater == nullptr) {
    return false;
  }
  auto* list = BindingsFor(repeater);
  if (list == nullptr) {
    return false;
  }
  for (const auto& binding : *list) {
    const auto& name = binding.channel->name;
    if (name == "offset" || name == "anchor.x" || name == "anchor.y" || name == "position.x" ||
        name == "position.y" || name == "rotation" || name == "scale.x" || name == "scale.y") {
      return true;
    }
  }
  return false;
}

bool SVGAnimationWriter::HasRepeaterCopiesAnimates(const Repeater* repeater) const {
  if (_plan == nullptr || repeater == nullptr) {
    return false;
  }
  auto* list = BindingsFor(repeater);
  if (list == nullptr || list->empty()) {
    return false;
  }
  bool hasCopies = false;
  for (const auto& binding : *list) {
    if (binding.channel->name != "copies" ||
        binding.channel->valueType() != ChannelValueType::Float) {
      return false;
    }
    hasCopies = true;
  }
  return hasCopies;
}

float SVGAnimationWriter::MaxRepeaterCopies(const Repeater* repeater) const {
  if (_plan == nullptr) {
    return repeater == nullptr ? 0.0f : repeater->copies;
  }
  const std::string& instancePath = _instancePaths.empty() ? std::string() : _instancePaths.back();
  return _plan->MaxRepeaterCopies(instancePath, repeater);
}

float SVGAnimationWriter::RepeaterCopyAlphaAtStart(const Repeater* repeater,
                                                   size_t copyIndex) const {
  if (!HasRepeaterCopyAnimates(repeater)) {
    return 1.0f;
  }
  RepeaterCopyTracks tracks = {};
  CollectRepeaterCopyTracks(this, repeater, &tracks);
  double copies = tracks.copies != nullptr ? EvaluateChannelFloat(tracks.copies, 0)
                                           : static_cast<double>(repeater->copies);
  double offset = tracks.offset != nullptr ? EvaluateChannelFloat(tracks.offset, 0)
                                           : static_cast<double>(repeater->offset);
  double startAlpha = tracks.startAlpha != nullptr ? EvaluateChannelFloat(tracks.startAlpha, 0)
                                                   : static_cast<double>(repeater->startAlpha);
  double endAlpha = tracks.endAlpha != nullptr ? EvaluateChannelFloat(tracks.endAlpha, 0)
                                               : static_cast<double>(repeater->endAlpha);
  double factor = 1.0;
  if (!RepeaterCopyAlphaValue(repeater, copyIndex, copies, offset, startAlpha, endAlpha, &factor)) {
    return 1.0f;
  }
  return static_cast<float>(factor);
}

bool SVGAnimationWriter::WriteRepeaterCopyOpacityAnimates(XMLBuilder& out, const Repeater* repeater,
                                                          size_t copyIndex, float fillBaseAlpha,
                                                          float strokeBaseAlpha, bool hasFill,
                                                          bool hasStroke) {
  if (!hasFill && !hasStroke) {
    return true;
  }
  if (!HasRepeaterCopyAnimates(repeater)) {
    return false;
  }
  RepeaterCopyTracks tracks = {};
  CollectRepeaterCopyTracks(this, repeater, &tracks);
  const Channel* channels[] = {tracks.copies, tracks.offset, tracks.startAlpha, tracks.endAlpha};
  const SVGAnimationBinding* binding = nullptr;
  for (const auto* channel : channels) {
    if (channel == nullptr) {
      continue;
    }
    auto* current = FindBinding(repeater, channel == tracks.copies       ? "copies"
                                          : channel == tracks.offset     ? "offset"
                                          : channel == tracks.startAlpha ? "startAlpha"
                                                                         : "endAlpha");
    if (current == nullptr) {
      continue;
    }
    if (binding != nullptr && binding->animation != current->animation) {
      _budget.reject("repeater copy opacity requires compatible source animation clocks");
      return false;
    }
    if (binding == nullptr) {
      binding = current;
    }
  }
  if (binding == nullptr || binding->animation->duration <= 0) {
    return false;
  }
  auto span = static_cast<double>(binding->animation->duration);
  SmilTiming timing = {};
  if (!ResolveTiming(*binding, &timing)) {
    return false;
  }
  CopyAlphaSources sources = {};
  sources.repeater = repeater;
  sources.copyIndex = copyIndex;
  sources.copies = tracks.copies;
  sources.offset = tracks.offset;
  sources.startAlpha = tracks.startAlpha;
  sources.endAlpha = tracks.endAlpha;
  std::vector<CopyAlphaSegment> segments = {};
  if (!CompileCopyAlphaSegments(sources, tracks, span, &_budget, &segments)) {
    return false;
  }
  bool hasDiscontinuity = false;
  for (size_t i = 0; i < segments.size(); i++) {
    if (segments[i].hold) {
      hasDiscontinuity = true;
      continue;
    }
    if (i > 0 && !segments[i - 1].hold &&
        std::fabs(segments[i - 1].endValue - segments[i].startValue) > _budget.alphaTolerance) {
      hasDiscontinuity = true;
    }
  }
  auto emit = [&](const char* attribute, float base) {
    if (!_budget.reserve(segments.size() + 1, 0)) {
      return false;
    }
    SmilSequence sequence = {};
    sequence.initialValue = FormatNumber(static_cast<double>(base) * segments.front().startValue);
    sequence.gates.reserve(segments.size());
    for (const auto& segment : segments) {
      SmilGate gate = {};
      gate.start = segment.startFrame / span;
      gate.end = segment.endFrame / span;
      gate.startValue = FormatNumber(static_cast<double>(base) * segment.startValue);
      gate.endValue = FormatNumber(static_cast<double>(base) * segment.endValue);
      gate.kind = segment.hold ? SVGCompiledSegmentKind::Hold : SVGCompiledSegmentKind::Linear;
      sequence.gates.push_back(std::move(gate));
    }
    SmilTiming localTiming = timing;
    if (localTiming.mirror) {
      ApplyPingPong(&sequence);
      localTiming.durationSeconds *= 2.0;
    }
    if (!hasDiscontinuity) {
      return WriteAnimateElement(out, &_budget, attribute, nullptr, false, sequence, localTiming,
                                 nullptr, nullptr);
    }
    // A value jump has no single keyTime pair, so the gated form emits one element per interval and
    // the jump lands exactly on the boundary instead of ramping across the whole segment.
    sequence.clockId = ClockIdentity({}, &_budget);
    if (!WriteGatedSequence(out, attribute, nullptr, false, sequence, localTiming, nullptr,
                            nullptr)) {
      _budget.reject("repeater copy alpha track lacks its certified clock phase boundary");
      return false;
    }
    return true;
  };
  bool wrote = false;
  if (hasFill) {
    wrote = emit("fill-opacity", fillBaseAlpha) || wrote;
  }
  if (hasStroke) {
    wrote = emit("stroke-opacity", strokeBaseAlpha) || wrote;
  }
  return wrote;
}

Rect SVGAnimationWriter::EllipseAnimationBounds(const Ellipse* ellipse) const {
  if (_plan == nullptr || ellipse == nullptr) {
    return {};
  }
  auto position = ellipse->renderPosition();
  auto size = ellipse->renderSize();
  float minX = position.x - size.width * 0.5f;
  float minY = position.y - size.height * 0.5f;
  float maxX = position.x + size.width * 0.5f;
  float maxY = position.y + size.height * 0.5f;
  const Channel* channels[EllipseGeometryChannelCount] = {};
  Frame duration = 0;
  for (int i = 0; i < EllipseGeometryChannelCount; ++i) {
    auto* binding = FindBinding(ellipse, EllipseGeometryChannelNames[i]);
    if (binding == nullptr) {
      continue;
    }
    channels[i] = binding->channel;
    duration = std::max(duration, binding->animation->duration);
  }
  if (duration <= 0) {
    return Rect::MakeLTRB(minX, minY, maxX, maxY);
  }
  std::vector<double> frames = {};
  for (const auto* channel : channels) {
    AppendTrackFrames(channel, duration, &frames);
  }
  for (auto frame : frames) {
    float centerX = channels[0] != nullptr ? EvaluateChannelFloat(channels[0], frame) : position.x;
    float centerY = channels[1] != nullptr ? EvaluateChannelFloat(channels[1], frame) : position.y;
    float width = channels[2] != nullptr ? EvaluateChannelFloat(channels[2], frame) : size.width;
    float height = channels[3] != nullptr ? EvaluateChannelFloat(channels[3], frame) : size.height;
    if (!std::isfinite(centerX) || !std::isfinite(centerY) || !std::isfinite(width) ||
        !std::isfinite(height)) {
      continue;
    }
    minX = std::min(minX, centerX - width * 0.5f);
    minY = std::min(minY, centerY - height * 0.5f);
    maxX = std::max(maxX, centerX + width * 0.5f);
    maxY = std::max(maxY, centerY + height * 0.5f);
  }
  return Rect::MakeLTRB(minX, minY, maxX, maxY);
}

namespace {

bool SameFloatTrack(const Channel* first, const Channel* second) {
  if (first == second) {
    return true;
  }
  if (first == nullptr || second == nullptr || first->valueType() != ChannelValueType::Float ||
      second->valueType() != ChannelValueType::Float) {
    return false;
  }
  const auto& a = static_cast<const TypedChannel<float>*>(first)->keyframes;
  const auto& b = static_cast<const TypedChannel<float>*>(second)->keyframes;
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    if (a[i].time != b[i].time || a[i].value != b[i].value ||
        a[i].interpolation != b[i].interpolation || a[i].bezierOut.x != b[i].bezierOut.x ||
        a[i].bezierOut.y != b[i].bezierOut.y || a[i].bezierIn.x != b[i].bezierIn.x ||
        a[i].bezierIn.y != b[i].bezierIn.y) {
      return false;
    }
  }
  return true;
}

class ShapeTrackEvaluator : public SVGNumericTrackEvaluator {
 public:
  std::vector<const Channel*> channels = {};
  std::vector<double> staticValues = {};
  const Stroke* stroke = nullptr;

  bool evaluate(double frame, std::vector<double>* values) const override {
    std::vector<double> inputs;
    for (size_t i = 0; i < staticValues.size(); ++i) {
      inputs.push_back(channels[i] != nullptr ? EvaluateChannelFloat(channels[i], frame)
                                              : staticValues[i]);
    }
    *values = geometry(inputs);
    return true;
  }

  double residualBound(double start, double end, const std::vector<double>& startValue,
                       const std::vector<double>& endValue) const override {
    std::vector<double> a;
    std::vector<double> b;
    std::vector<double> errors;
    for (size_t i = 0; i < staticValues.size(); ++i) {
      a.push_back(channels[i] != nullptr ? EvaluateChannelFloat(channels[i], start)
                                         : staticValues[i]);
      b.push_back(channels[i] != nullptr
                      ? EvaluateChannelFloat(channels[i], std::nextafter(end, start))
                      : staticValues[i]);
      errors.push_back(
          channels[i] != nullptr ? SVGTrackCompiler::LinearResidual(channels[i], start, end) : 0);
    }
    double insetError = std::max(errors[2], errors[3]) / 2;
    double error =
        std::max({errors[0] + errors[2] / 2 + insetError, errors[1] + errors[3] / 2 + insetError,
                  errors[2] + 2 * insetError, errors[3] + 2 * insetError, errors[4] + insetError});
    std::vector<double> candidates = {0, 1};
    double inset = StrokeAlignInset(stroke);
    AddCross(a[2] / 2, b[2] / 2, a[3] / 2, b[3] / 2, &candidates);
    AddCross(a[2] / 2, b[2] / 2, inset, inset, &candidates);
    AddCross(a[3] / 2, b[3] / 2, inset, inset, &candidates);
    AddCross(a[4], b[4], inset, inset, &candidates);
    AddCross(a[4], b[4], a[2] / 2, b[2] / 2, &candidates);
    AddCross(a[4], b[4], a[3] / 2, b[3] / 2, &candidates);
    double linearError = 0;
    for (auto candidate : candidates) {
      std::vector<double> inputs;
      for (size_t i = 0; i < a.size(); ++i) {
        inputs.push_back(a[i] + (b[i] - a[i]) * candidate);
      }
      auto values = geometry(inputs);
      for (size_t i = 0; i < values.size(); ++i) {
        linearError = std::max(linearError, std::fabs(values[i] - startValue[i] -
                                                      (endValue[i] - startValue[i]) * candidate));
      }
    }
    return std::nextafter(error + linearError, std::numeric_limits<double>::infinity());
  }

 private:
  std::vector<double> geometry(const std::vector<double>& inputs) const {
    float x = static_cast<float>(inputs[0] - inputs[2] / 2);
    float y = static_cast<float>(inputs[1] - inputs[3] / 2);
    float width = static_cast<float>(inputs[2]);
    float height = static_cast<float>(inputs[3]);
    float roundness = static_cast<float>(inputs[4]);
    ApplyStrokeBoxInset(stroke, x, y, width, height, &roundness);
    return {x,         y,         width,       height,      std::max(roundness, 0.0f),
            inputs[0], inputs[1], width / 2.0, height / 2.0};
  }

  static void AddCross(double a0, double a1, double b0, double b1,
                       std::vector<double>* candidates) {
    double delta = a1 - a0 - b1 + b0;
    if (delta != 0) {
      double value = (b0 - a0) / delta;
      if (value > 0 && value < 1) {
        candidates->push_back(value);
      }
    }
  }
};

bool EmitNumericComponent(XMLBuilder& out, const char* attributeName,
                          const SVGCompiledNumericTrack& compiled, size_t index,
                          SVGTrackBudget* budget, SmilTiming timing) {
  SmilSequence sequence;
  sequence.initialValue = FormatNumber(compiled.initialValue[index]);
  sequence.finalValue = FormatNumber(compiled.finalValue[index]);
  sequence.clockId = ClockIdentity({}, budget);
  for (const auto& segment : compiled.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / compiled.clock.endFrame();
    gate.end = segment.endFrame / compiled.clock.endFrame();
    gate.startValue = FormatNumber(segment.startValue[index]);
    gate.endValue = FormatNumber(segment.endValue[index]);
    gate.kind = gate.startValue == gate.endValue ? SVGCompiledSegmentKind::Hold
                                                 : SVGCompiledSegmentKind::Linear;
    sequence.gates.push_back(gate);
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2;
  }
  return WriteAnimateElement(out, budget, attributeName, nullptr, false, sequence, timing, nullptr,
                             nullptr);
}

}  // namespace

bool SVGAnimationWriter::WriteShapeGeometryAnimates(XMLBuilder& out, const Node* element,
                                                    const Stroke* stroke) {
  if (!HasShapeGeometryAnimates(element)) {
    return false;
  }
  bool isRectangle = element->nodeType() == NodeType::Rectangle;
  const char* const* names =
      isRectangle ? RectangleGeometryChannelNames : EllipseGeometryChannelNames;
  int count = isRectangle ? RectangleGeometryChannelCount : EllipseGeometryChannelCount;

  const Animation* animation = nullptr;
  const SVGAnimationBinding* primary = nullptr;
  ShapeTrackEvaluator evaluator = {};
  evaluator.channels.resize(5, nullptr);
  evaluator.stroke = stroke;
  for (int i = 0; i < count; ++i) {
    auto* binding = FindBinding(element, names[i]);
    if (binding == nullptr) {
      continue;
    }
    evaluator.channels[i] = binding->channel;
    if (animation != nullptr && animation != binding->animation) {
      _budget.reject("shape geometry requires compatible source animation clocks");
      return false;
    }
    animation = binding->animation;
    primary = binding;
  }
  if (animation == nullptr) {
    return false;
  }
  const auto* rectangle = isRectangle ? static_cast<const Rectangle*>(element) : nullptr;
  const auto* ellipse = isRectangle ? nullptr : static_cast<const Ellipse*>(element);
  Point position = isRectangle ? rectangle->renderPosition() : ellipse->renderPosition();
  Size size = isRectangle ? rectangle->renderSize() : ellipse->renderSize();
  evaluator.staticValues = {position.x, position.y, size.width, size.height,
                            isRectangle ? rectangle->roundness : 0};
  SVGCompiledNumericTrack compiled = {};
  if (!SVGTrackCompiler::CompileLinear(evaluator, evaluator.channels,
                                       SVGTrackCompiler::Clock(*primary), &_budget, &compiled)) {
    return false;
  }
  SmilTiming timing = {};
  if (!ResolveTiming(*primary, &timing)) {
    return false;
  }
  if (isRectangle) {
    const char* attributes[] = {"x", "y", "width", "height", "rx", "ry"};
    const size_t indexes[] = {0, 1, 2, 3, 4, 4};
    bool rounded = evaluator.channels[4] != nullptr;
    size_t attributeCount = rounded ? 6 : 4;
    for (size_t i = 0; i < attributeCount; ++i) {
      if (i > 0 && !_budget.reserve(compiled.segments.size() + 1, 0)) {
        return false;
      }
      EmitNumericComponent(out, attributes[i], compiled, indexes[i], &_budget, timing);
    }
    return true;
  }
  bool circular = size.width == size.height;
  if (circular) {
    auto* width = FindBinding(element, "size.width");
    auto* height = FindBinding(element, "size.height");
    if ((width == nullptr) != (height == nullptr) ||
        (width != nullptr && !SameFloatTrack(width->channel, height->channel))) {
      _budget.reject("animated ellipse aspect ratio requires an ellipse host");
      return false;
    }
  }
  EmitNumericComponent(out, "cx", compiled, 5, &_budget, timing);
  if (!_budget.reserve(compiled.segments.size() + 1, 0)) {
    return false;
  }
  EmitNumericComponent(out, "cy", compiled, 6, &_budget, timing);
  if (!_budget.reserve(compiled.segments.size() + 1, 0)) {
    return false;
  }
  EmitNumericComponent(out, circular ? "r" : "rx", compiled, 7, &_budget, timing);
  if (!circular) {
    if (!_budget.reserve(compiled.segments.size() + 1, 0)) {
      return false;
    }
    EmitNumericComponent(out, "ry", compiled, 8, &_budget, timing);
  }
  return true;
}

bool SVGAnimationWriter::WriteElementTransformAnimates(XMLBuilder& out,
                                                       const SVGGroupTransformStep* steps,
                                                       size_t count,
                                                       const Matrix& staticTransform) {
  if (_plan == nullptr || steps == nullptr || count == 0) {
    return false;
  }
  return CompileGroupTransform(out, this, steps, count, staticTransform, &_budget);
}

bool SVGAnimationWriter::WriteLayerOuterAnimates(XMLBuilder& out, const Layer* layer) {
  if (_plan == nullptr || layer == nullptr) {
    return false;
  }
  bool wrote = WriteChannelAnimate(out, layer, "alpha", "opacity");
  wrote = WriteVisibilityAnimate(out, layer) || wrote;
  wrote = WriteLayerBlendModeAnimates(out, layer) || wrote;
  return wrote && !failed();
}

bool SVGAnimationWriter::WriteLayerBlendModeAnimates(XMLBuilder& out, const Layer* layer) {
  auto* binding = FindBinding(layer, "blendMode");
  if (binding == nullptr) {
    return false;
  }
  auto duration = static_cast<double>(binding->animation->duration);
  if (duration <= 0) {
    _budget.reject("Layer.blendMode animation has an invalid duration");
    return false;
  }
  std::vector<double> frames = {0, duration};
  AppendTrackFrames(binding->channel, binding->animation->duration, &frames);
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  std::vector<std::string> values;
  values.reserve(frames.size());
  for (auto frame : frames) {
    BlendMode mode = BlendMode::Normal;
    if (!EvaluateChannelBlendMode(binding->channel, frame, &mode)) {
      _budget.reject("Layer.blendMode animation has an invalid typed value");
      return false;
    }
    auto* name = BlendModeToSVGString(mode);
    if (name == nullptr) {
      _budget.reject("Layer.blendMode animation has no mix-blend-mode equivalent");
      return false;
    }
    values.push_back(std::string("mix-blend-mode:") + name);
  }
  if (values.empty()) {
    return false;
  }
  SmilSequence sequence = {};
  sequence.discrete = true;
  sequence.initialValue = values.front();
  sequence.finalValue = values.back();
  sequence.clockId = ClockIdentity({}, &_budget);
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    SmilGate gate = {};
    gate.start = std::clamp(frames[i] / duration, 0.0, 1.0);
    gate.end = std::clamp(frames[i + 1] / duration, 0.0, 1.0);
    gate.startValue = values[i];
    gate.endValue = values[i];
    gate.kind = SVGCompiledSegmentKind::Hold;
    sequence.gates.push_back(gate);
  }
  if (sequence.gates.empty()) {
    return false;
  }
  SmilTiming timing = {};
  if (!ResolveTiming(*binding, &timing)) {
    _budget.reject("Layer.blendMode animation has an invalid clock");
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2;
  }
  return WriteGatedSequence(out, "style", nullptr, true, sequence, timing, nullptr, nullptr);
}

namespace {

class LayerComponentTrackEvaluator : public SVGNumericTrackEvaluator {
 public:
  const Layer* layer = nullptr;
  std::vector<const Channel*> channels = {};
  std::vector<double> staticValues = {};
  // See LayerMatrixTrackEvaluator::extent: degrees and unitless factors have to be scaled by the
  // geometry radius before they can be compared with the document-space tolerance.
  double extent = 1.0;

  bool evaluate(double frame, std::vector<double>* values) const override {
    std::vector<double> components;
    for (size_t i = 0; i < channels.size(); ++i) {
      components.push_back(channels[i] != nullptr ? EvaluateChannelFloat(channels[i], frame)
                                                  : staticValues[i]);
    }
    auto layout = layer->layoutPosition();
    double x = std::isnan(layout.x) ? 0 : layout.x;
    double y = std::isnan(layout.y) ? 0 : layout.y;
    double skewX = std::tan(components[5] * 0.017453292519943295769);
    double skewY = std::tan(components[6] * 0.017453292519943295769);
    *values = {x + components[0] + components[7],
               y + components[1] + components[8],
               components[2],
               components[5],
               1 - skewX * skewY,
               1,
               components[6],
               components[3],
               components[4],
               -components[7],
               -components[8]};
    return true;
  }

  double residualBound(double start, double end, const std::vector<double>&,
                       const std::vector<double>&) const override {
    std::vector<double> errors(channels.size(), 0);
    for (size_t i = 0; i < channels.size(); ++i) {
      if (channels[i] != nullptr) {
        errors[i] = SVGTrackCompiler::LinearResidual(channels[i], start, end);
      }
    }
    double skewError = correctionResidual(start, end, errors[5], errors[6]);
    double translationError = std::max(errors[0] + errors[7], errors[1] + errors[8]);
    constexpr double RadiansPerDegree = 0.017453292519943295769;
    double linearError =
        std::max({errors[3], errors[4], errors[6], skewError, errors[2] * RadiansPerDegree});
    return std::nextafter(std::max(translationError, linearError * extent),
                          std::numeric_limits<double>::infinity());
  }

 private:
  double correctionResidual(double start, double end, double errorX, double errorY) const {
    SVGInterval ranges[2] = {};
    double deltas[2] = {};
    constexpr double Radians = 0.017453292519943295769;
    for (size_t i = 0; i < 2; ++i) {
      const auto* channel = channels[5 + i];
      if (channel == nullptr) {
        ranges[i] = {staticValues[5 + i], staticValues[5 + i]};
      } else {
        std::vector<SVGInterval> values;
        if (!SVGTrackCompiler::Range(channel, start, end, &values) || values.empty()) {
          return std::numeric_limits<double>::infinity();
        }
        ranges[i] = values[0];
        deltas[i] = (EvaluateChannelFloat(channel, std::nextafter(end, start)) -
                     EvaluateChannelFloat(channel, start)) *
                    Radians;
      }
      if (ranges[i].low <= -90 || ranges[i].high >= 90) {
        return std::numeric_limits<double>::infinity();
      }
      ranges[i] = {std::tan(ranges[i].low * Radians), std::tan(ranges[i].high * Radians)};
    }
    const double products[] = {ranges[0].low * ranges[1].low, ranges[0].low * ranges[1].high,
                               ranges[0].high * ranges[1].low, ranges[0].high * ranges[1].high};
    if (*std::min_element(std::begin(products), std::end(products)) <= 1 &&
        *std::max_element(std::begin(products), std::end(products)) >= 1) {
      return std::numeric_limits<double>::infinity();
    }
    double x = std::max(std::fabs(ranges[0].low), std::fabs(ranges[0].high));
    double y = std::max(std::fabs(ranges[1].low), std::fabs(ranges[1].high));
    double sx = 1 + x * x;
    double sy = 1 + y * y;
    double second = 2 * sx * x * deltas[0] * deltas[0] * y +
                    2 * sx * sy * std::fabs(deltas[0] * deltas[1]) +
                    2 * x * sy * y * deltas[1] * deltas[1];
    return second / 8 + Radians * (sx * y * errorX + x * sy * errorY);
  }
};

class LayerMatrixTrackEvaluator : public SVGNumericTrackEvaluator {
 public:
  const Layer* layer = nullptr;
  const Channel* matrix = nullptr;
  const Channel* anchorX = nullptr;
  const Channel* anchorY = nullptr;
  // Radius of the affected geometry. A unitless affine error displaces a point by that radius,
  // so the certificate has to leave component space before it is compared with document pixels.
  double extent = 1.0;

  bool evaluate(double frame, std::vector<double>* values) const override {
    auto components = SVGTrackCompiler::MatrixComponents(matrix, frame);
    if (components.size() != 6) {
      return false;
    }
    double x = anchorX != nullptr ? EvaluateChannelFloat(anchorX, frame) : layer->anchor.x;
    double y = anchorY != nullptr ? EvaluateChannelFloat(anchorY, frame) : layer->anchor.y;
    auto layout = layer->layoutPosition();
    double layoutX = std::isnan(layout.x) ? 0 : layout.x;
    double layoutY = std::isnan(layout.y) ? 0 : layout.y;
    *values = {layoutX + x + components[0],
               layoutY + y + components[1],
               components[2],
               components[3],
               components[4],
               components[5],
               -x,
               -y};
    return true;
  }

  double residualBound(double start, double end, const std::vector<double>&,
                       const std::vector<double>&) const override {
    double x = anchorX != nullptr ? SVGTrackCompiler::LinearResidual(anchorX, start, end) : 0;
    double y = anchorY != nullptr ? SVGTrackCompiler::LinearResidual(anchorY, start, end) : 0;
    double translationError = std::max(SVGTrackCompiler::LinearResidual(matrix, start, end, 0) + x,
                                       SVGTrackCompiler::LinearResidual(matrix, start, end, 1) + y);
    double linearError = 0;
    for (size_t i = 2; i < 6; ++i) {
      linearError = std::max(linearError, SVGTrackCompiler::LinearResidual(matrix, start, end, i));
    }
    double error = std::max(translationError, linearError * extent);
    return std::nextafter(error, std::numeric_limits<double>::infinity());
  }
};

std::string ComponentValues(const std::vector<double>& values, size_t first, size_t count) {
  std::vector<double> component;
  for (size_t i = first; i < first + count; ++i) {
    component.push_back(values[i]);
  }
  return FormatNumericValue(component);
}

bool WriteNumericTransformParts(XMLBuilder& out, const SVGCompiledNumericTrack& compiled,
                                const std::vector<NumericTransformPart>& parts,
                                SVGTrackBudget* budget, SmilTiming timing) {
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i > 0 && !budget->reserve(compiled.segments.size() + 1, 0)) {
      return false;
    }
    SmilSequence sequence;
    sequence.initialValue = ComponentValues(compiled.initialValue, parts[i].first, parts[i].count);
    sequence.finalValue = ComponentValues(compiled.finalValue, parts[i].first, parts[i].count);
    sequence.clockId = ClockIdentity({}, budget);
    for (const auto& segment : compiled.segments) {
      SmilGate gate = {};
      gate.start = segment.startFrame / compiled.clock.endFrame();
      gate.end = segment.endFrame / compiled.clock.endFrame();
      gate.startValue = ComponentValues(segment.startValue, parts[i].first, parts[i].count);
      gate.endValue = ComponentValues(segment.endValue, parts[i].first, parts[i].count);
      gate.kind = gate.startValue == gate.endValue ? SVGCompiledSegmentKind::Hold
                                                   : SVGCompiledSegmentKind::Linear;
      sequence.gates.push_back(gate);
    }
    SmilTiming componentTiming = timing;
    if (timing.mirror) {
      ApplyPingPong(&sequence);
      componentTiming.durationSeconds *= 2;
    }
    if (!WriteAnimateElement(out, budget, "transform", parts[i].type, i == 0, sequence,
                             componentTiming, nullptr, nullptr)) {
      return false;
    }
  }
  return true;
}

class GroupTransformTrackEvaluator : public SVGNumericTrackEvaluator {
 public:
  std::vector<const Group*> groups = {};
  std::vector<const Channel*> channels = {};
  std::vector<Matrix> constants = {};
  std::vector<const Repeater*> repeaters = {};
  std::vector<size_t> copyIndices = {};
  std::vector<RepeaterCopyTracks> repeaterTracks = {};

  bool evaluate(double frame, std::vector<double>* values) const override {
    values->clear();
    AppendMatrix(constants.front(), values);
    for (size_t i = 0; i < groups.size(); ++i) {
      if (repeaters[i] != nullptr) {
        Matrix copyMatrix = {};
        double copyAlpha = 1;
        if (!EvaluateRepeaterCopyMatrix(repeaters[i], copyIndices[i], repeaterTracks[i], frame,
                                        &copyMatrix, &copyAlpha)) {
          return false;
        }
        auto decomposed = DecomposeAffine(copyMatrix.a, copyMatrix.b, copyMatrix.c, copyMatrix.d,
                                          copyMatrix.tx, copyMatrix.ty);
        const double result[] = {decomposed.translateX,
                                 decomposed.translateY,
                                 decomposed.rotation * 57.2957795130823208768,
                                 0.0,
                                 0.0,
                                 decomposed.scaleX,
                                 decomposed.scaleY,
                                 0.0,
                                 0.0};
        values->insert(values->end(), std::begin(result), std::end(result));
        AppendMatrix(constants[i + 1], values);
        continue;
      }
      const auto* group = groups[i];
      auto position = group->renderPosition();
      const double defaults[] = {position.x,      position.y,      group->anchor.x,
                                 group->anchor.y, group->rotation, group->scale.x,
                                 group->scale.y,  group->skew,     group->skewAxis};
      double components[GroupTransformChannelCount] = {};
      for (size_t j = 0; j < GroupTransformChannelCount; ++j) {
        const auto* channel = channels[i * GroupTransformChannelCount + j];
        components[j] = channel != nullptr ? EvaluateChannelFloat(channel, frame) : defaults[j];
      }
      const double result[] = {components[0],  components[1],  components[4] - components[8],
                               -components[7], components[8],  components[5],
                               components[6],  -components[2], -components[3]};
      values->insert(values->end(), std::begin(result), std::end(result));
      AppendMatrix(constants[i + 1], values);
    }
    return true;
  }

  double residualBound(double start, double end, const std::vector<double>&,
                       const std::vector<double>&) const override {
    double error = 0;
    for (size_t i = 0; i < groups.size(); ++i) {
      if (repeaters[i] != nullptr) {
        error = std::max(error, RepeaterCopyResidualBound(repeaters[i], copyIndices[i],
                                                          repeaterTracks[i], start, end));
        continue;
      }
      double errors[GroupTransformChannelCount] = {};
      for (size_t j = 0; j < GroupTransformChannelCount; ++j) {
        const auto* channel = channels[i * GroupTransformChannelCount + j];
        errors[j] = channel != nullptr ? SVGTrackCompiler::LinearResidual(channel, start, end) : 0;
        error = std::max(error, errors[j]);
      }
      error = std::max(error, errors[4] + errors[8]);
    }
    return std::nextafter(error, std::numeric_limits<double>::infinity());
  }

 private:
  static void AppendMatrix(const Matrix& matrix, std::vector<double>* values) {
    auto decomposed = DecomposeAffine(matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty);
    const double components[] = {decomposed.translateX,
                                 decomposed.translateY,
                                 decomposed.rotation * 57.2957795130823208768,
                                 decomposed.skew * 57.2957795130823208768,
                                 decomposed.scaleX,
                                 decomposed.scaleY};
    values->insert(values->end(), std::begin(components), std::end(components));
  }
};

class WrapTransformTrackEvaluator : public SVGNumericTrackEvaluator {
 public:
  const Group* group = nullptr;
  Matrix prefix = {};
  Matrix inverseStatic = {};
  std::vector<const Channel*> channels = {};

  bool evaluate(double frame, std::vector<double>* values) const override {
    auto position = group->renderPosition();
    auto anchor = group->anchor;
    float rotation = group->rotation;
    float scaleX = group->scale.x;
    float scaleY = group->scale.y;
    float skew = group->skew;
    float skewAxis = group->skewAxis;
    if (channels[0] != nullptr) {
      position.x = EvaluateChannelFloat(channels[0], frame);
    }
    if (channels[1] != nullptr) {
      position.y = EvaluateChannelFloat(channels[1], frame);
    }
    if (channels[2] != nullptr) {
      anchor.x = EvaluateChannelFloat(channels[2], frame);
    }
    if (channels[3] != nullptr) {
      anchor.y = EvaluateChannelFloat(channels[3], frame);
    }
    if (channels[4] != nullptr) {
      rotation = EvaluateChannelFloat(channels[4], frame);
    }
    if (channels[5] != nullptr) {
      scaleX = EvaluateChannelFloat(channels[5], frame);
    }
    if (channels[6] != nullptr) {
      scaleY = EvaluateChannelFloat(channels[6], frame);
    }
    if (channels[7] != nullptr) {
      skew = EvaluateChannelFloat(channels[7], frame);
    }
    if (channels[8] != nullptr) {
      skewAxis = EvaluateChannelFloat(channels[8], frame);
    }
    GroupChannelOverride override = {};
    override.position = &position;
    override.anchor = &anchor;
    override.rotation = &rotation;
    override.scaleX = &scaleX;
    override.scaleY = &scaleY;
    override.skew = &skew;
    override.skewAxis = &skewAxis;
    auto delta = prefix * BuildGroupMatrix(group, &override) * inverseStatic;
    auto decomposed = DecomposeAffine(delta.a, delta.b, delta.c, delta.d, delta.tx, delta.ty);
    values->clear();
    values->push_back(decomposed.translateX);
    values->push_back(decomposed.translateY);
    values->push_back(decomposed.rotation * 57.2957795130823208768);
    values->push_back(decomposed.skew * 57.2957795130823208768);
    values->push_back(decomposed.scaleX);
    values->push_back(decomposed.scaleY);
    return true;
  }

  double residualBound(double start, double end, const std::vector<double>&,
                       const std::vector<double>&) const override {
    double error = 0;
    for (const auto* channel : channels) {
      if (channel != nullptr) {
        error = std::max(error, SVGTrackCompiler::LinearResidual(channel, start, end));
      }
    }
    return std::nextafter(error, std::numeric_limits<double>::infinity());
  }
};

bool ComponentsConstant(const std::vector<double>& values, size_t offset, size_t count,
                        double identity) {
  if (values.size() < offset + count) {
    return false;
  }
  for (size_t i = 0; i < count; ++i) {
    if (std::fabs(values[offset + i] - identity) > 1e-9) {
      return false;
    }
  }
  return true;
}

bool TrackPartIsConstant(const SVGCompiledNumericTrack& track, size_t offset, size_t count,
                         double identity) {
  for (const auto& segment : track.segments) {
    if (!ComponentsConstant(segment.startValue, offset, count, identity) ||
        !ComponentsConstant(segment.endValue, offset, count, identity)) {
      return false;
    }
  }
  for (const auto& event : track.events) {
    if (!ComponentsConstant(event.value, offset, count, identity) ||
        !ComponentsConstant(event.leftValue, offset, count, identity)) {
      return false;
    }
  }
  return true;
}

void AppendMatrixParts(size_t offset, std::vector<NumericTransformPart>* parts) {
  parts->push_back({"translate", offset, 2});
  parts->push_back({"rotate", offset + 2, 1});
  parts->push_back({"skewX", offset + 3, 1});
  parts->push_back({"scale", offset + 4, 2});
}

bool CompileGroupTransform(XMLBuilder& out, const SVGAnimationWriter* writer,
                           const SVGGroupTransformStep* steps, size_t count,
                           const Matrix& staticTransform, SVGTrackBudget* budget) {
  GroupTransformTrackEvaluator evaluator = {};
  evaluator.constants.push_back(steps[0].prefix);
  const SVGAnimationBinding* primary = nullptr;
  for (size_t i = 0; i < count; ++i) {
    evaluator.groups.push_back(steps[i].group);
    evaluator.repeaters.push_back(steps[i].repeater);
    evaluator.copyIndices.push_back(steps[i].copyIndex);
    RepeaterCopyTracks repeaterTracks = {};
    if (steps[i].repeater != nullptr) {
      CollectRepeaterCopyTracks(writer, steps[i].repeater, &repeaterTracks);
      const char* names[] = {"copies",     "offset",     "anchor.x", "anchor.y",
                             "position.x", "position.y", "rotation", "scale.x",
                             "scale.y",    "startAlpha", "endAlpha"};
      for (const auto* name : names) {
        auto* binding = writer->FindBinding(steps[i].repeater, name);
        evaluator.channels.push_back(binding != nullptr ? binding->channel : nullptr);
        if (binding == nullptr) {
          continue;
        }
        if (primary != nullptr && primary->animation != binding->animation) {
          budget->reject("repeater copy transform requires compatible source animation clocks");
          return false;
        }
        primary = binding;
      }
    } else {
      for (const auto* name : GroupTransformChannelNames) {
        auto* binding = writer->FindBinding(steps[i].group, name);
        evaluator.channels.push_back(binding != nullptr ? binding->channel : nullptr);
        if (binding != nullptr) {
          if (primary != nullptr && primary->animation != binding->animation) {
            budget->reject("group transform requires compatible source animation clocks");
            return false;
          }
          primary = binding;
        }
      }
    }
    evaluator.repeaterTracks.push_back(repeaterTracks);
    Matrix inverse = {};
    Matrix previous = steps[i].prefix * BuildGroupMatrix(steps[i].group);
    if (!InvertAffine(previous, &inverse)) {
      budget->reject("flattened group transform requires an invertible static prefix");
      return false;
    }
    evaluator.constants.push_back(inverse *
                                  (i + 1 < count ? steps[i + 1].prefix : staticTransform));
  }
  if (primary == nullptr) {
    return false;
  }
  SVGCompiledNumericTrack compiled = {};
  if (!SVGTrackCompiler::CompileLinear(evaluator, evaluator.channels,
                                       SVGTrackCompiler::Clock(*primary), budget, &compiled)) {
    return false;
  }
  std::vector<NumericTransformPart> parts;
  AppendMatrixParts(0, &parts);
  size_t offset = 6;
  for (size_t i = 0; i < count; ++i) {
    parts.push_back({"translate", offset, 2});
    parts.push_back({"rotate", offset + 2, 1});
    parts.push_back({"skewX", offset + 3, 1});
    parts.push_back({"rotate", offset + 4, 1});
    parts.push_back({"scale", offset + 5, 2});
    parts.push_back({"translate", offset + 7, 2});
    offset += 9;
    AppendMatrixParts(offset, &parts);
    offset += 6;
  }
  SmilTiming timing = {};
  if (!ResolveTiming(*primary, &timing)) {
    return false;
  }
  return WriteNumericTransformParts(out, compiled, parts, budget, timing);
}

}  // namespace

static bool SameSourceClock(const SVGAnimationBinding* left, const SVGAnimationBinding* right) {
  if (left == nullptr || right == nullptr || left->animation == nullptr ||
      right->animation == nullptr) {
    return false;
  }
  const auto* first = left->animation;
  const auto* second = right->animation;
  return first->duration == second->duration && first->frameRate == second->frameRate &&
         first->loop == second->loop && left->offsetUs == right->offsetUs &&
         left->playing == right->playing;
}

bool SVGAnimationWriter::WriteLayerComponentTransformAnimates(XMLBuilder& out, const Layer* layer) {
  const char* names[] = {"x",      "y",      "rotation.z", "scale.x", "scale.y",
                         "skew.x", "skew.y", "anchor.x",   "anchor.y"};
  LayerComponentTrackEvaluator evaluator = {};
  evaluator.layer = layer;
  evaluator.extent = _transformExtent;
  evaluator.staticValues = {layer->x,      layer->y,        layer->rotationZ,
                            layer->scaleX, layer->scaleY,   layer->skewX,
                            layer->skewY,  layer->anchor.x, layer->anchor.y};
  const SVGAnimationBinding* primary = nullptr;
  for (const auto* name : names) {
    auto* binding = FindBinding(layer, name);
    evaluator.channels.push_back(binding != nullptr ? binding->channel : nullptr);
    if (binding == nullptr) {
      continue;
    }
    // Two declarations may write different components of the same pose. They can share one
    // attribute chain whenever their content clocks agree; only a genuinely different clock
    // forces the rejection.
    if (primary != nullptr && !SameSourceClock(primary, binding)) {
      RejectTrack(
          "layer transform components span animations with different content clocks and cannot "
          "share one attribute chain.",
          layer);
      return false;
    }
    primary = binding;
  }
  if (primary == nullptr) {
    return false;
  }
  SVGCompiledNumericTrack compiled = {};
  if (!SVGTrackCompiler::CompileLinear(evaluator, evaluator.channels,
                                       SVGTrackCompiler::Clock(*primary), &_budget, &compiled)) {
    return false;
  }
  SmilTiming timing = {};
  if (!ResolveTiming(*primary, &timing)) {
    return false;
  }
  std::vector<NumericTransformPart> parts = {};
  if (!TrackPartIsConstant(compiled, 0, 2, 0.0) || !TrackPartIsConstant(compiled, 9, 2, 0.0)) {
    parts.push_back({"translate", 0, 2});
  }
  if (!TrackPartIsConstant(compiled, 2, 1, 0.0)) {
    parts.push_back({"rotate", 2, 1});
  }
  if (!TrackPartIsConstant(compiled, 3, 1, 0.0)) {
    parts.push_back({"skewX", 3, 1});
  }
  if (!TrackPartIsConstant(compiled, 4, 2, 1.0)) {
    parts.push_back({"scale", 4, 2});
  }
  if (!TrackPartIsConstant(compiled, 6, 1, 0.0)) {
    parts.push_back({"skewY", 6, 1});
  }
  if (!TrackPartIsConstant(compiled, 7, 2, 1.0)) {
    parts.push_back({"scale", 7, 2});
  }
  if (!TrackPartIsConstant(compiled, 9, 2, 0.0)) {
    parts.push_back({"translate", 9, 2});
  }
  return WriteNumericTransformParts(out, compiled, parts, &_budget, timing);
}

bool SVGAnimationWriter::WriteLayerMatrixTransformAnimates(XMLBuilder& out, const Layer* layer) {
  auto* binding = FindBinding(layer, "matrix");
  if (binding == nullptr) {
    return false;
  }
  auto* anchorX = FindBinding(layer, "anchor.x");
  auto* anchorY = FindBinding(layer, "anchor.y");
  if ((anchorX != nullptr && anchorX->animation != binding->animation) ||
      (anchorY != nullptr && anchorY->animation != binding->animation)) {
    RejectTrack("matrix and anchor tracks require compatible animation clocks.", layer);
    return false;
  }
  // A matrix track suppresses x/y and the other affine components inside its own animation only.
  // Components ordered from another animation would otherwise disappear without any output.
  static const char* suppressedChannels[] = {"x",       "y",      "rotation.z", "scale.x",
                                             "scale.y", "skew.x", "skew.y"};
  for (const auto* name : suppressedChannels) {
    auto* component = FindBinding(layer, name);
    if (component != nullptr && component->animation != binding->animation) {
      RejectTrack("layer component '" + std::string(name) +
                      "' belongs to another animation than its matrix track and cannot be "
                      "composed into one output chain.",
                  layer);
      return false;
    }
  }
  LayerMatrixTrackEvaluator evaluator = {};
  evaluator.layer = layer;
  evaluator.extent = _transformExtent;
  evaluator.matrix = binding->channel;
  evaluator.anchorX = anchorX != nullptr ? anchorX->channel : nullptr;
  evaluator.anchorY = anchorY != nullptr ? anchorY->channel : nullptr;
  SVGCompiledNumericTrack compiled = {};
  if (!SVGTrackCompiler::CompileLinear(evaluator,
                                       {evaluator.matrix, evaluator.anchorX, evaluator.anchorY},
                                       SVGTrackCompiler::Clock(*binding), &_budget, &compiled)) {
    return false;
  }
  SmilTiming timing = {};
  if (!ResolveTiming(*binding, &timing)) {
    return false;
  }
  std::vector<NumericTransformPart> parts = {};
  if (!TrackPartIsConstant(compiled, 0, 2, 0.0) || !TrackPartIsConstant(compiled, 6, 2, 0.0)) {
    parts.push_back({"translate", 0, 2});
  }
  if (!TrackPartIsConstant(compiled, 2, 1, 0.0)) {
    parts.push_back({"rotate", 2, 1});
  }
  if (!TrackPartIsConstant(compiled, 3, 1, 0.0)) {
    parts.push_back({"skewX", 3, 1});
  }
  if (!TrackPartIsConstant(compiled, 4, 2, 1.0)) {
    parts.push_back({"scale", 4, 2});
  }
  if (!TrackPartIsConstant(compiled, 6, 2, 0.0)) {
    parts.push_back({"translate", 6, 2});
  }
  return WriteNumericTransformParts(out, compiled, parts, &_budget, timing);
}

bool SVGAnimationWriter::WriteLayerTransformAnimates(XMLBuilder& out, const Layer* layer) {
  if (layer != nullptr && FindBinding(layer, "matrix") != nullptr) {
    // A matrix write replaces the whole pose, so a component written alongside it would be
    // silently dropped. Composing the two needs an ordered pose that this projection cannot prove
    // yet, so report it instead of emitting a pose that ignores half of the declarations.
    static const char* componentNames[] = {"x",      "y",      "rotation.z", "scale.x", "scale.y",
                                           "skew.x", "skew.y", "anchor.x",   "anchor.y"};
    for (const auto* name : componentNames) {
      if (FindBinding(layer, name) != nullptr) {
        RejectTrack("layer '" + (layer->id.empty() ? std::string("(unnamed)") : layer->id) +
                        "' animates both matrix and '" + name +
                        "'; the ordered pose cannot be proven from one attribute chain.",
                    layer);
        return false;
      }
    }
  }
  if (layer != nullptr && FindBinding(layer, "matrix") != nullptr && layer->matrix3D.isIdentity()) {
    return WriteLayerMatrixTransformAnimates(out, layer);
  }
  if (layer != nullptr && FindBinding(layer, "matrix") == nullptr && layer->matrix.isIdentity() &&
      layer->matrix3D.isIdentity() && layer->rotationX == 0 && layer->rotationY == 0 &&
      layer->perspective == 0) {
    return WriteLayerComponentTransformAnimates(out, layer);
  }
  std::vector<double> frames;
  std::vector<Matrix> matrices;
  SmilTiming timing;
  Frame durationFrames = 0;
  std::vector<SmilSpline> splines;
  bool useSpline = false;
  if (!SampleLayerTransform(this, layer, &frames, &matrices, &timing, &durationFrames, &splines,
                            &useSpline)) {
    return false;
  }
  auto span = static_cast<double>(durationFrames);
  if (span <= 0) {
    return false;
  }

  std::vector<double> keyTimes;
  keyTimes.reserve(frames.size());
  for (auto frame : frames) {
    keyTimes.push_back(std::clamp(static_cast<double>(frame) / span, 0.0, 1.0));
  }
  std::vector<float> rotationDegrees;
  auto* rotationBinding = FindBinding(layer, "rotation.z");
  bool hasRotation = rotationBinding != nullptr && FindBinding(layer, "matrix") == nullptr;
  if (hasRotation) {
    rotationDegrees.reserve(frames.size());
    for (size_t i = 0; i < frames.size(); ++i) {
      double authored = EvaluateChannelFloat(rotationBinding->channel, frames[i]);
      const auto& matrix = matrices[i];
      auto decomposed =
          DecomposeAffine(matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty);
      double recovered = decomposed.rotation * 57.2957795130823208768;
      rotationDegrees.push_back(
          static_cast<float>(recovered + 360 * std::round((authored - recovered) / 360)));
    }
  }
  return WriteTransformTracks(out, &_budget, matrices, keyTimes, timing, splines, useSpline,
                              hasRotation ? &rotationDegrees : nullptr);
}

Matrix SVGAnimationWriter::LayerTransformBaseMatrix(const Layer* layer) const {
  std::vector<double> frames;
  std::vector<Matrix> matrices;
  SmilTiming timing;
  Frame durationFrames = 0;
  std::vector<SmilSpline> splines;
  bool useSpline = false;
  if (!SampleLayerTransform(this, layer, &frames, &matrices, &timing, &durationFrames, &splines,
                            &useSpline) ||
      matrices.empty()) {
    return BuildLayerMatrix(layer);
  }
  return matrices.front();
}

bool SVGAnimationWriter::WriteVisibilityAnimate(XMLBuilder& out, const Node* target) {
  auto* binding = FindBinding(target, "visible");
  if (binding == nullptr || binding->channel->valueType() != ChannelValueType::Bool) {
    return false;
  }
  SmilTiming timing;
  if (!ResolveTiming(*binding, &timing)) {
    return false;
  }
  SVGCompiledTrack compiled = {};
  if (!SVGTrackCompiler::Compile(binding->channel, SVGTrackCompiler::Clock(*binding), &_budget,
                                 &compiled)) {
    return false;
  }
  SmilSequence sequence;
  sequence.initialValue = std::get<bool>(compiled.initialValue) ? "visible" : "hidden";
  sequence.finalValue = std::get<bool>(compiled.events.back().value) ? "visible" : "hidden";
  sequence.clockId = ClockIdentity({}, &_budget);
  // Visibility is a step function: emit one discrete values list instead of per-segment gates so
  // the final keyframe keeps its own boundary value (tgfx holds it until the clock end) and
  // ping-pong can mirror the list directly.
  sequence.values.push_back(sequence.initialValue);
  sequence.keyTimes.push_back(0);
  for (const auto& segment : compiled.segments) {
    auto value = std::get<bool>(segment.startValue) ? "visible" : "hidden";
    auto time = segment.startFrame / compiled.clock.endFrame();
    if (time > sequence.keyTimes.back() && value != sequence.values.back()) {
      sequence.values.push_back(value);
      sequence.keyTimes.push_back(time);
    }
  }
  if (sequence.keyTimes.back() < 1) {
    sequence.values.push_back(sequence.finalValue);
    sequence.keyTimes.push_back(1);
  }
  sequence.discrete = true;
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "visibility", nullptr, false, sequence, timing, nullptr,
                             nullptr);
}

bool SVGAnimationWriter::WriteChannelAnimate(XMLBuilder& out, const Node* target,
                                             const char* channelName, const char* attributeName) {
  return WriteChannelAnimateClamped(out, target, channelName, attributeName,
                                    std::numeric_limits<float>::lowest(),
                                    std::numeric_limits<float>::max());
}

bool SVGAnimationWriter::WriteChannelAnimateClamped(XMLBuilder& out, const Node* target,
                                                    const char* channelName,
                                                    const char* attributeName, float minValue,
                                                    float maxValue) {
  auto* binding = FindBinding(target, channelName);
  if (binding == nullptr) {
    return false;
  }
  auto descriptor = DescribeSVGChannel(target->nodeType(), channelName);
  if (descriptor.representation != SVGChannelRepresentation::Attribute &&
      descriptor.representation != SVGChannelRepresentation::Opacity &&
      descriptor.representation != SVGChannelRepresentation::Visibility) {
    _budget.reject("channel '" + std::string(channelName) + "' on '" + target->id +
                   "' is written through an attribute descriptor with a different representation");
    return false;
  }
  auto type = binding->channel->valueType();
  const auto* field = FindAnimationChannelDef(target->nodeType(), channelName);
  bool integer =
      type == ChannelValueType::Int ||
      (type == ChannelValueType::String && field != nullptr &&
       field->runtimeType == ChannelValueType::Int && field->convertToRuntime != nullptr);
  if (!integer && type != ChannelValueType::Float) {
    _budget.reject("scalar SVG attribute does not match the actual runtime channel type");
    return false;
  }
  SmilTiming timing;
  if (!ResolveTiming(*binding, &timing)) {
    return false;
  }
  SmilSequence sequence;
  bool built =
      integer ? BuildIntSequence(target, binding->channel, SVGTrackCompiler::Clock(*binding),
                                 &_budget, &sequence)
              : BuildFloatSequence(binding->channel, SVGTrackCompiler::Clock(*binding), 1.0f,
                                   minValue, maxValue, &sequence, &_budget, timing.initialFrame);
  if (!built) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, attributeName, nullptr, false, sequence, timing,
                             nullptr, nullptr);
}

bool SVGAnimationWriter::WritePainterAnimates(XMLBuilder& out, const Fill* fill,
                                              const Stroke* stroke, float alphaMultiplier) {
  if (_plan == nullptr) {
    return false;
  }
  bool wrote = false;
  if (fill != nullptr) {
    wrote = WritePaintAnimates(out, fill, "fill", alphaMultiplier) || wrote;
  }
  if (stroke != nullptr) {
    wrote = WritePaintAnimates(out, stroke, "stroke", alphaMultiplier) || wrote;
    wrote = WriteChannelAnimate(out, stroke, "width", "stroke-width") || wrote;
    wrote = WriteChannelAnimate(out, stroke, "dashOffset", "stroke-dashoffset") || wrote;
    wrote = WriteChannelAnimate(out, stroke, "miterLimit", "stroke-miterlimit") || wrote;
  }
  return wrote && !failed();
}

bool SVGAnimationWriter::HasStopAnimates(const ColorStop* stop) const {
  if (_plan == nullptr || stop == nullptr) {
    return false;
  }
  return FindBinding(stop, "offset") != nullptr || FindBinding(stop, "color") != nullptr;
}

bool SVGAnimationWriter::HasStopColorAnimates(const ColorStop* stop) const {
  return _plan != nullptr && stop != nullptr && FindBinding(stop, "color") != nullptr;
}

bool SVGAnimationWriter::StopColorTrackIsWideGamut(const ColorStop* stop) const {
  if (!HasStopColorAnimates(stop)) {
    return false;
  }
  auto* binding = FindBinding(stop, "color");
  if (binding->channel->valueType() != ChannelValueType::Color) {
    return false;
  }
  const auto* channel = static_cast<const TypedChannel<Color>*>(binding->channel);
  for (const auto& keyframe : channel->keyframes) {
    if (keyframe.value.colorSpace != ColorSpace::SRGB) {
      return true;
    }
  }
  return false;
}

bool SVGAnimationWriter::WriteStopAnimates(XMLBuilder& out, const ColorStop* stop) {
  if (_plan == nullptr || stop == nullptr) {
    return false;
  }
  bool wrote = WriteChannelAnimate(out, stop, "offset", "offset");
  auto* colorBinding = FindBinding(stop, "color");
  if (colorBinding == nullptr || colorBinding->channel->valueType() != ChannelValueType::Color) {
    return wrote && !failed();
  }
  SmilTiming timing;
  if (!ResolveTiming(*colorBinding, &timing)) {
    return wrote && !failed();
  }
  const auto* channel = static_cast<const TypedChannel<Color>*>(colorBinding->channel);
  SmilSequence colorSequence;
  SmilSequence alphaSequence;
  if (!BuildColorSequences(channel, SVGTrackCompiler::Clock(*colorBinding), 1.0f, &colorSequence,
                           &alphaSequence, &_budget, timing.initialFrame)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&colorSequence);
    ApplyPingPong(&alphaSequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "stop-color", nullptr, false, colorSequence, timing,
                             nullptr, nullptr) &&
         WriteAnimateElement(out, &_budget, "stop-opacity", nullptr, false, alphaSequence, timing,
                             nullptr, nullptr);
}

bool SVGAnimationWriter::HasGradientGeometryAnimates(const Node* gradient) const {
  if (_plan == nullptr || gradient == nullptr) {
    return false;
  }
  if (gradient->nodeType() == NodeType::LinearGradient) {
    static const char* names[] = {"startPoint.x", "startPoint.y", "endPoint.x", "endPoint.y"};
    for (const auto* name : names) {
      if (FindBinding(gradient, name) != nullptr) {
        return true;
      }
    }
    return false;
  }
  if (gradient->nodeType() == NodeType::RadialGradient) {
    return FindBinding(gradient, "center.x") != nullptr ||
           FindBinding(gradient, "center.y") != nullptr ||
           FindBinding(gradient, "radius") != nullptr;
  }
  return false;
}

bool SVGAnimationWriter::WriteGradientGeometryAnimates(XMLBuilder& out, const Node* gradient) {
  if (!HasGradientGeometryAnimates(gradient)) {
    return false;
  }
  if (gradient->nodeType() == NodeType::LinearGradient) {
    bool wrote = WriteChannelAnimate(out, gradient, "startPoint.x", "x1");
    wrote = WriteChannelAnimate(out, gradient, "startPoint.y", "y1") || wrote;
    wrote = WriteChannelAnimate(out, gradient, "endPoint.x", "x2") || wrote;
    wrote = WriteChannelAnimate(out, gradient, "endPoint.y", "y2") || wrote;
    return wrote && !failed();
  }
  bool wrote = WriteChannelAnimate(out, gradient, "center.x", "cx");
  wrote = WriteChannelAnimate(out, gradient, "center.y", "cy") || wrote;
  // A negative radius is invalid in SVG; the sampled keyframes are clamped so the track never
  // carries a value the browser would reject.
  return WriteChannelAnimateClamped(out, gradient, "radius", "r", 0.0f,
                                    std::numeric_limits<float>::max()) ||
         wrote;
}

bool SVGAnimationWriter::HasPathPointAnimates(const Node* path) const {
  if (_plan == nullptr || path == nullptr || path->nodeType() != NodeType::Path) {
    return false;
  }
  std::vector<PathPointBinding> bindings;
  CollectPathPointBindings(this, path, &bindings);
  return !bindings.empty();
}

namespace {

class AxisTrackEvaluator : public SVGNumericTrackEvaluator {
 public:
  std::vector<const Channel*> channels = {};
  std::vector<double> staticValues = {};
  std::vector<double> offsets = {};
  bool clampNonNegative = false;

  bool evaluate(double frame, std::vector<double>* values) const override {
    values->clear();
    for (size_t i = 0; i < channels.size(); ++i) {
      double value =
          (channels[i] != nullptr ? EvaluateChannelFloat(channels[i], frame) : staticValues[i]) +
          offsets[i];
      values->push_back(clampNonNegative ? std::max(value, 0.0) : value);
    }
    return true;
  }

  double residualBound(double start, double end, const std::vector<double>&,
                       const std::vector<double>&) const override {
    double error = 0;
    for (size_t i = 0; i < channels.size(); ++i) {
      const auto* channel = channels[i];
      if (channel == nullptr) {
        continue;
      }
      double componentError = SVGTrackCompiler::LinearResidual(channel, start, end);
      if (clampNonNegative) {
        double a = EvaluateChannelFloat(channel, start) + offsets[i];
        double b = EvaluateChannelFloat(channel, std::nextafter(end, start)) + offsets[i];
        if ((a < 0 && b > 0) || (a > 0 && b < 0)) {
          double t = -a / (b - a);
          componentError += std::max(a, 0.0) + (std::max(b, 0.0) - std::max(a, 0.0)) * t;
        }
      }
      error = std::max(error, componentError);
    }
    return std::nextafter(error, std::numeric_limits<double>::infinity());
  }
};

bool BuildAxisSequence(const std::vector<const Channel*>& channels,
                       const std::vector<double>& staticValues, const std::vector<double>& offsets,
                       const SVGTrackClock& clock, SVGTrackBudget* budget, SmilSequence* sequence,
                       bool clampNonNegative) {
  AxisTrackEvaluator evaluator = {};
  evaluator.channels = channels;
  evaluator.staticValues = staticValues;
  evaluator.offsets = offsets;
  evaluator.clampNonNegative = clampNonNegative;
  return BuildNumericSequence(evaluator, channels, clock, budget, sequence);
}

class PathPointTrackEvaluator : public SVGNumericTrackEvaluator {
 public:
  std::vector<Point> points = {};
  std::vector<PathPointBinding> bindings = {};
  Point position = {};
  double scale = 1;

  bool evaluate(double frame, std::vector<double>* values) const override {
    values->clear();
    for (const auto& point : points) {
      values->push_back(point.x * scale + position.x);
      values->push_back(point.y * scale + position.y);
    }
    for (const auto& binding : bindings) {
      size_t index = binding.index * 2 + (binding.isX ? 0 : 1);
      if (index >= values->size()) {
        return false;
      }
      (*values)[index] = EvaluateChannelFloat(binding.binding->channel, frame) * scale +
                         (binding.isX ? position.x : position.y);
    }
    return true;
  }

  double residualBound(double start, double end, const std::vector<double>&,
                       const std::vector<double>&) const override {
    double error = 0;
    for (const auto& binding : bindings) {
      error =
          std::max(error, SVGTrackCompiler::LinearResidual(binding.binding->channel, start, end));
    }
    return std::nextafter(std::fabs(scale) * error, std::numeric_limits<double>::infinity());
  }
};

std::string NumericPathData(const PathData& source, const std::vector<double>& values) {
  std::string result;
  size_t index = 0;
  for (auto verb : source.verbs()) {
    const char* command = "Z";
    size_t count = 0;
    switch (verb) {
      case PathVerb::Move:
        command = "M";
        count = 2;
        break;
      case PathVerb::Line:
        command = "L";
        count = 2;
        break;
      case PathVerb::Quad:
        command = "Q";
        count = 4;
        break;
      case PathVerb::Cubic:
        command = "C";
        count = 6;
        break;
      case PathVerb::Close:
        break;
    }
    if (count > values.size() - std::min(index, values.size())) {
      return {};
    }
    result += command;
    for (size_t i = 0; i < count; ++i) {
      if (i > 0) {
        result += " ";
      }
      result += FormatNumber(values[index++]);
    }
  }
  return result;
}

}  // namespace

bool SVGAnimationWriter::WritePathDataAnimates(XMLBuilder& out, const Node* node,
                                               const Point& renderPosition, float renderScale) {
  if (_plan == nullptr || node == nullptr || node->nodeType() != NodeType::Path) {
    return false;
  }
  const auto* path = static_cast<const Path*>(node);
  if (path->data == nullptr) {
    return false;
  }
  std::vector<PathPointBinding> bindings;
  CollectPathPointBindings(this, node, &bindings);
  if (bindings.empty()) {
    return false;
  }
  const Animation* animation = bindings.front().binding->animation;
  for (const auto& binding : bindings) {
    if (binding.binding->animation != animation) {
      RejectTrack("path point channels on <Path> '" + node->id +
                  "' span multiple animations; the d track is dropped.");
      return false;
    }
  }
  SmilTiming timing;
  if (!ResolveTiming(*bindings.front().binding, &timing)) {
    return false;
  }

  PathPointTrackEvaluator evaluator = {};
  evaluator.points = path->data->points();
  evaluator.bindings = bindings;
  evaluator.position = renderPosition;
  evaluator.scale = renderScale;
  std::vector<const Channel*> channels;
  for (const auto& binding : bindings) {
    channels.push_back(binding.binding->channel);
  }
  SVGCompiledNumericTrack compiled = {};
  if (!SVGTrackCompiler::CompileLinear(evaluator, channels,
                                       SVGTrackCompiler::Clock(*bindings.front().binding), &_budget,
                                       &compiled)) {
    return false;
  }
  SmilSequence sequence;
  sequence.initialValue = NumericPathData(*path->data, compiled.initialValue);
  sequence.finalValue = NumericPathData(*path->data, compiled.finalValue);
  sequence.clockId = ClockIdentity({}, &_budget);
  for (const auto& segment : compiled.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / compiled.clock.endFrame();
    gate.end = segment.endFrame / compiled.clock.endFrame();
    gate.startValue = NumericPathData(*path->data, segment.startValue);
    gate.endValue = NumericPathData(*path->data, segment.endValue);
    gate.kind = gate.startValue == gate.endValue ? SVGCompiledSegmentKind::Hold
                                                 : SVGCompiledSegmentKind::Linear;
    sequence.gates.push_back(gate);
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "d", nullptr, false, sequence, timing, nullptr,
                             nullptr);
}

bool SVGAnimationWriter::HasTextPositionAnimates(const Node* text) const {
  if (_plan == nullptr || text == nullptr || text->nodeType() != NodeType::Text) {
    return false;
  }
  return FindBinding(text, "x") != nullptr || FindBinding(text, "y") != nullptr;
}

bool SVGAnimationWriter::WriteTextPositionAnimates(XMLBuilder& out, const Node* node) {
  if (!HasTextPositionAnimates(node)) {
    return false;
  }
  auto* xBinding = FindBinding(node, "x");
  auto* yBinding = FindBinding(node, "y");
  if (xBinding != nullptr && yBinding != nullptr && xBinding->animation != yBinding->animation) {
    RejectTrack("channels 'x' and 'y' on <Text> '" + node->id +
                "' belong to different animations; the translate track is dropped.");
    return false;
  }
  const auto* primary = xBinding != nullptr ? xBinding : yBinding;
  SmilTiming timing;
  if (!ResolveTiming(*primary, &timing)) {
    return false;
  }
  const auto* text = static_cast<const Text*>(node);
  AxisTrackEvaluator evaluator = {};
  evaluator.channels = {xBinding != nullptr ? xBinding->channel : nullptr,
                        yBinding != nullptr ? yBinding->channel : nullptr};
  evaluator.staticValues = {text->position.x, text->position.y};
  evaluator.offsets = {-text->position.x, -text->position.y};
  SmilSequence sequence;
  if (!BuildNumericSequence(evaluator, evaluator.channels, SVGTrackCompiler::Clock(*primary),
                            &_budget, &sequence)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  // The host <g> carries no static transform, so the animation replaces an empty transform.
  return WriteAnimateElement(out, &_budget, "transform", "translate", true, sequence, timing,
                             nullptr, nullptr);
}

bool SVGAnimationWriter::HasPolystarDataAnimates(const Node* polystar) const {
  if (_plan == nullptr || polystar == nullptr || polystar->nodeType() != NodeType::Polystar) {
    return false;
  }
  auto* list = BindingsFor(polystar);
  if (list == nullptr || list->empty()) {
    return false;
  }
  for (const auto& binding : *list) {
    const auto& name = binding.channel->name;
    // pointCount changes the vertex list, so it is emitted as a dense discrete d track. The other
    // channels keep a fixed topology.
    if (name != "rotation" && name != "outerRadius" && name != "innerRadius" &&
        name != "outerRoundness" && name != "innerRoundness" && name != "position.x" &&
        name != "position.y" && name != "pointCount") {
      return false;
    }
  }
  return true;
}

namespace {

bool CheckPolystarPointBudget(const Polystar* star, SVGTrackBudget* budget, bool consume) {
  double count = star->pointCount;
  double vertices = star->type == PolystarType::Polygon ? std::floor(count) : std::ceil(count) * 2;
  if (!std::isfinite(count) || vertices > std::numeric_limits<int>::max() ||
      std::ceil(count) > std::numeric_limits<int>::max() / 2 ||
      std::max(0.0, vertices) * 3 + 1 >
          (budget->shared != nullptr ? budget->shared->limits.maxGeometryPoints : 1000000)) {
    budget->reject("polystar animation point count exceeds its geometry budget");
    return false;
  }
  if (consume && vertices > 0 && budget->shared != nullptr &&
      !budget->shared->consume(SVGBudgetKind::GeometryPoints,
                               static_cast<size_t>(vertices) * 3 + 1)) {
    budget->reject(budget->shared->failureReason());
    return false;
  }
  return true;
}

class PolystarRoundnessTrackEvaluator : public SVGNumericTrackEvaluator {
 public:
  const Polystar* star = nullptr;
  const Channel* inner = nullptr;
  const Channel* outer = nullptr;
  SVGTrackBudget* budget = nullptr;

  bool evaluate(double frame, std::vector<double>* values) const override {
    if (!CheckPolystarPointBudget(star, budget, true)) {
      return false;
    }
    Polystar snapshot = *star;
    if (inner != nullptr) {
      snapshot.innerRoundness = EvaluateChannelFloat(inner, frame);
    }
    if (outer != nullptr) {
      snapshot.outerRoundness = EvaluateChannelFloat(outer, frame);
    }
    PolystarSample sample = SamplePolystar(&snapshot);
    sample.forceCurves = true;
    PathData data = PathDataFromSVGString("");
    if (!TGFXPathToPathData(PolystarToTGFXPath(sample), &data, 200000, 0.25f)) {
      return false;
    }
    values->clear();
    for (const auto& point : data.points()) {
      values->push_back(point.x);
      values->push_back(point.y);
    }
    return true;
  }

  double residualBound(double start, double end, const std::vector<double>&,
                       const std::vector<double>&) const override {
    double innerError = inner != nullptr ? SVGTrackCompiler::LinearResidual(inner, start, end) : 0;
    double outerError = outer != nullptr ? SVGTrackCompiler::LinearResidual(outer, start, end) : 0;
    auto sample = SamplePolystar(star);
    double radius = std::max(std::fabs(sample.innerRadius), std::fabs(sample.outerRadius)) *
                    std::fabs(sample.scale);
    double count = sample.polygon ? std::floor(sample.pointCount) : sample.pointCount;
    if (count <= 0) {
      return 0;
    }
    return std::nextafter(
        radius * 3.14159265358979323846 / count * std::max(innerError, outerError),
        std::numeric_limits<double>::infinity());
  }
};

bool WritePolystarRoundnessTrack(XMLBuilder& out, const Polystar* star,
                                 const std::vector<SVGAnimationBinding>& bindings,
                                 SVGTrackBudget* budget) {
  PolystarRoundnessTrackEvaluator evaluator = {};
  evaluator.star = star;
  evaluator.budget = budget;
  if (!CheckPolystarPointBudget(star, budget, false)) {
    return false;
  }
  const SVGAnimationBinding* primary = nullptr;
  for (const auto& binding : bindings) {
    if (primary != nullptr && primary->animation != binding.animation) {
      budget->reject("polystar roundness requires compatible source clocks");
      return false;
    }
    primary = &binding;
    if (binding.channel->name == "innerRoundness") {
      evaluator.inner = binding.channel;
    } else {
      evaluator.outer = binding.channel;
    }
  }
  if (primary == nullptr) {
    return false;
  }
  SVGCompiledNumericTrack compiled = {};
  if (!SVGTrackCompiler::CompileLinear(evaluator, {evaluator.inner, evaluator.outer},
                                       SVGTrackCompiler::Clock(*primary), budget, &compiled)) {
    return false;
  }
  auto sample = SamplePolystar(star);
  sample.forceCurves = true;
  PathData data = PathDataFromSVGString("");
  if (!TGFXPathToPathData(PolystarToTGFXPath(sample), &data, 200000, 0.25f)) {
    budget->reject("polystar path conversion failed");
    return false;
  }
  SmilSequence sequence;
  sequence.initialValue = NumericPathData(data, compiled.initialValue);
  sequence.finalValue = NumericPathData(data, compiled.finalValue);
  sequence.clockId = ClockIdentity({}, budget);
  for (const auto& segment : compiled.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / compiled.clock.endFrame();
    gate.end = segment.endFrame / compiled.clock.endFrame();
    gate.startValue = NumericPathData(data, segment.startValue);
    gate.endValue = NumericPathData(data, segment.endValue);
    gate.kind = gate.startValue == gate.endValue ? SVGCompiledSegmentKind::Hold
                                                 : SVGCompiledSegmentKind::Linear;
    sequence.gates.push_back(gate);
  }
  SmilTiming timing = {};
  if (!ResolveTiming(*primary, &timing)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2;
  }
  return WriteAnimateElement(out, budget, "d", nullptr, false, sequence, timing, nullptr, nullptr);
}

}  // namespace

bool SVGAnimationWriter::WritePolystarDataAnimates(XMLBuilder& out, const Node* node) {
  if (!HasPolystarDataAnimates(node)) {
    return false;
  }
  const auto* polystar = static_cast<const Polystar*>(node);
  auto* list = BindingsFor(node);
  bool roundnessOnly = true;
  for (const auto& binding : *list) {
    roundnessOnly = roundnessOnly && (binding.channel->name == "innerRoundness" ||
                                      binding.channel->name == "outerRoundness");
  }
  if (roundnessOnly) {
    return WritePolystarRoundnessTrack(out, polystar, *list, &_budget);
  }
  const Animation* animation = list->front().animation;
  for (const auto& binding : *list) {
    if (binding.animation != animation) {
      RejectTrack("geometry channels on <Polystar> '" + node->id +
                  "' span multiple animations; the d track is dropped.");
      return false;
    }
  }
  SmilTiming timing;
  if (!ResolveTiming(list->front(), &timing)) {
    return false;
  }
  auto span = static_cast<double>(animation->duration);
  if (span <= 0) {
    return false;
  }

  std::vector<double> frames;
  bool allHold = true;
  bool hasCurve = false;
  std::vector<double> detail;
  for (const auto& binding : *list) {
    const auto* typed = static_cast<const TypedChannel<float>*>(binding.channel);
    AppendTrackFrames(binding.channel, animation->duration, &frames);
    for (size_t i = 0; i + 1 < typed->keyframes.size(); i++) {
      auto type = typed->keyframes[i].interpolation;
      if (!IsHold(type)) {
        allHold = false;
      }
      Frame start = std::max<Frame>(typed->keyframes[i].time, 0);
      Frame end = std::min<Frame>(typed->keyframes[i + 1].time, animation->duration);
      if (end <= start) {
        continue;
      }
      if (IsHold(type)) {
        double gapFrames = std::clamp(static_cast<double>(end - start) * HoldGapRatio,
                                      HoldGapFloor * span, HoldGapCeiling * span);
        auto holdTime = static_cast<Frame>(static_cast<double>(end) - gapFrames);
        if (holdTime > start) {
          detail.push_back(holdTime);
        }
      } else if (type == KeyframeInterpolationType::Bezier) {
        hasCurve = true;
        constexpr int SubSamples = 8;
        for (int s = 1; s < SubSamples; s++) {
          detail.push_back(start + static_cast<Frame>((end - start) * s / SubSamples));
        }
      }
    }
  }
  if (hasCurve) {
    RejectTrack("geometry channels on <Polystar> '" + node->id +
                "' use bezier easing; the d track is sampled linearly.");
  }
  bool topologySensitive = false;
  for (const auto& binding : *list) {
    topologySensitive = topologySensitive || binding.channel->name == "pointCount";
  }
  if (topologySensitive && !frames.empty()) {
    // pointCount changes the vertex list between frames, so sample every frame within the track
    // budget and emit discrete steps instead of one interpolated d animation.
    auto bounds = std::minmax_element(frames.begin(), frames.end());
    double first = *bounds.first;
    double last = *bounds.second;
    size_t count = static_cast<size_t>(std::max(0.0, last - first)) + 1;
    size_t cap = std::max<size_t>(2, MaxSamplesForTrack());
    if (count > cap) {
      _budget.reject("topology-sensitive d track exceeds the per-track sample budget");
      return false;
    }
    for (double frame = first; frame <= last; frame += 1.0) {
      detail.push_back(frame);
    }
    detail.push_back(last);
  }
  if (!detail.empty()) {
    frames.insert(frames.end(), detail.begin(), detail.end());
  }
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  if (frames.size() < 2) {
    return false;
  }
  const size_t maxSamples = MaxSamplesForTrack();
  if (frames.size() > maxSamples || !_budget.reserve(frames.size(), 0)) {
    _budget.reject("polystar track exceeded the output sample budget");
    return false;
  }

  SmilSequence sequence;
  for (auto frame : frames) {
    // Radii, rotation and position all move the content bounds, so the layout-resolved placement
    // is recomputed from a snapshot instead of reusing the static render scale.
    Polystar snapshotValue = *polystar;
    auto* snapshot = &snapshotValue;
    snapshot->id.clear();
    for (const auto& binding : *list) {
      auto value = binding.channel->evaluateAt(frame);
      const auto* number = std::get_if<float>(&value);
      if (number == nullptr) {
        continue;
      }
      const auto& name = binding.channel->name;
      if (name == "rotation") {
        snapshot->rotation = *number;
      } else if (name == "outerRadius") {
        snapshot->outerRadius = *number;
      } else if (name == "innerRadius") {
        snapshot->innerRadius = *number;
      } else if (name == "outerRoundness") {
        snapshot->outerRoundness = *number;
      } else if (name == "innerRoundness") {
        snapshot->innerRoundness = *number;
      } else if (name == "position.x") {
        snapshot->position.x = *number;
      } else if (name == "position.y") {
        snapshot->position.y = *number;
      } else if (name == "pointCount") {
        snapshot->pointCount = std::max(0.0f, *number);
      }
    }
    if (!CheckPolystarPointBudget(snapshot, &_budget, true)) {
      return false;
    }
    PolystarSample sample = SamplePolystar(snapshot);
    sample.forceCurves = true;
    std::string pathValue;
    if (!TGFXPathToSVGString(PolystarToTGFXPath(sample), &pathValue, 200000, 0.25f)) {
      _budget.reject("polystar animation path conversion exceeded its segment budget");
      return false;
    }
    sequence.values.push_back(std::move(pathValue));
    sequence.keyTimes.push_back(std::clamp(static_cast<double>(frame) / span, 0.0, 1.0));
  }
  if (sequence.values.size() < 2) {
    return false;
  }
  if (allHold || topologySensitive) {
    sequence.discrete = true;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "d", nullptr, false, sequence, timing, nullptr,
                             nullptr);
}

bool SVGAnimationWriter::HasNoiseSeedAnimates(const Node* noise) const {
  if (_plan == nullptr || noise == nullptr) {
    return false;
  }
  if (noise->nodeType() != NodeType::NoiseFilter && noise->nodeType() != NodeType::NoiseStyle) {
    return false;
  }
  return FindBinding(noise, "seed") != nullptr;
}

bool SVGAnimationWriter::WriteNoiseSeedAnimates(XMLBuilder& out, const Node* noise) {
  if (!HasNoiseSeedAnimates(noise)) {
    return false;
  }
  return WriteChannelAnimate(out, noise, "seed", "seed");
}

bool SVGAnimationWriter::CanBakeModifier(const Node* modifier) {
  if (modifier == nullptr) {
    return false;
  }
  return modifier->nodeType() == NodeType::TrimPath ||
         modifier->nodeType() == NodeType::RoundCorner;
}

bool SVGAnimationWriter::HasAnimatedModifierScope(const std::vector<Element*>& scope) const {
  if (_plan == nullptr) {
    return false;
  }
  for (auto* element : scope) {
    if (element == nullptr) {
      continue;
    }
    auto type = element->nodeType();
    auto* list = BindingsFor(element);
    if (list == nullptr || list->empty()) {
      continue;
    }
    bool ok = true;
    for (const auto& binding : *list) {
      const auto& name = binding.channel->name;
      if (type == NodeType::TrimPath) {
        ok = name == "start" || name == "end" || name == "offset";
      } else if (type == NodeType::RoundCorner) {
        ok = name == "radius";
      } else {
        ok = false;
      }
      if (!ok) {
        break;
      }
    }
    if (ok) {
      return true;
    }
  }
  return false;
}

bool SVGAnimationWriter::HasBakedShapeAnimates(const Node* source) const {
  if (_plan == nullptr || source == nullptr) {
    return false;
  }
  auto* list = BindingsFor(source);
  if (list == nullptr || list->empty()) {
    return false;
  }
  for (const auto& binding : *list) {
    const auto& name = binding.channel->name;
    if (source->nodeType() == NodeType::Rectangle) {
      if (name != "position.x" && name != "position.y" && name != "size.width" &&
          name != "size.height" && name != "roundness") {
        return false;
      }
    } else if (source->nodeType() == NodeType::Ellipse) {
      if (name != "position.x" && name != "position.y" && name != "size.width" &&
          name != "size.height") {
        return false;
      }
    } else if (source->nodeType() == NodeType::Path) {
      size_t index = 0;
      bool isX = false;
      if (!ParsePathPointChannel(name, &index, &isX)) {
        return false;
      }
    } else if (source->nodeType() == NodeType::Polystar) {
      if (name != "rotation" && name != "outerRadius" && name != "innerRadius" &&
          name != "outerRoundness" && name != "innerRoundness" && name != "position.x" &&
          name != "position.y" && name != "pointCount") {
        return false;
      }
    } else {
      return false;
    }
  }
  return true;
}

bool SVGAnimationWriter::WriteSampledDataAnimates(XMLBuilder& out,
                                                  const SVGSampledDataTrack& track) {
  if (_plan == nullptr || track.animation == nullptr || track.values.size() < 2 ||
      track.values.size() != track.keyTimes.size()) {
    return false;
  }
  SmilTiming timing;
  if (!ResolveTiming(track.animation, track.timeline, &timing)) {
    return false;
  }
  SmilSequence sequence;
  sequence.values = track.values;
  sequence.keyTimes = track.keyTimes;
  sequence.discrete = track.discrete;
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "d", nullptr, false, sequence, timing, nullptr,
                             nullptr);
}

static bool SameSourceSet(const std::vector<const Element*>& left,
                          const std::vector<const Element*>& right) {
  if (left.size() != right.size()) {
    return false;
  }
  for (const auto* element : left) {
    if (std::find(right.begin(), right.end(), element) == right.end()) {
      return false;
    }
  }
  return true;
}

bool SVGAnimationWriter::BakeShapeFrame(const SVGShapeBakeContext& context, double frame,
                                        SVGShapeFrame* result) {
  struct TrimSnapshot {
    TrimPath* trim = nullptr;
    float start = 0;
    float end = 1;
    float offset = 0;
  };
  struct CornerSnapshot {
    RoundCorner* corner = nullptr;
    float radius = 0;
  };
  if (context.resolver == nullptr || context.scope == nullptr || context.sources == nullptr ||
      context.sampled == nullptr || context.trims == nullptr || context.corners == nullptr ||
      result == nullptr) {
    return false;
  }
  const auto& sources = *context.sources;
  const auto& sampled = *context.sampled;
  std::vector<ShapeGeometryOverride> overrides = {};
  overrides.reserve(sources.size());
  for (const auto* source : sources) {
    ShapeGeometryOverride override = {};
    override.target = source;
    if (source->nodeType() == NodeType::Rectangle) {
      const auto* rect = static_cast<const Rectangle*>(source);
      override.position = rect->renderPosition();
      override.size = rect->renderSize();
      override.roundness = rect->roundness;
      override.hasPosition = true;
      override.hasSize = true;
      override.hasRoundness = true;
    } else if (source->nodeType() == NodeType::Ellipse) {
      const auto* ellipse = static_cast<const Ellipse*>(source);
      override.position = ellipse->renderPosition();
      override.size = ellipse->renderSize();
      override.hasPosition = true;
      override.hasSize = true;
    } else if (source->nodeType() == NodeType::Polystar) {
      const auto* star = static_cast<const Polystar*>(source);
      override.position = star->renderPosition();
      override.hasPosition = true;
      override.polystar.pointCount = star->pointCount;
      override.polystar.outerRadius = star->outerRadius;
      override.polystar.innerRadius = star->innerRadius;
      override.polystar.rotation = star->rotation;
      override.polystar.outerRoundness = star->outerRoundness;
      override.polystar.innerRoundness = star->innerRoundness;
      override.hasPolystar = true;
    }
    for (const auto& entry : sampled) {
      if (entry.target != source) {
        continue;
      }
      auto value = SVGTrackCompiler::Evaluate(entry.binding->channel, frame);
      const auto* number = std::get_if<float>(&value);
      if (number == nullptr) {
        continue;
      }
      const auto& name = entry.binding->channel->name;
      if (name == "position.x") {
        override.position.x = *number;
      } else if (name == "position.y") {
        override.position.y = *number;
      } else if (name == "size.width") {
        override.size.width = *number;
      } else if (name == "size.height") {
        override.size.height = *number;
      } else if (name == "roundness") {
        override.roundness = *number;
      } else if (name == "rotation") {
        override.polystar.rotation = *number;
      } else if (name == "outerRadius") {
        override.polystar.outerRadius = *number;
      } else if (name == "innerRadius") {
        override.polystar.innerRadius = *number;
      } else if (name == "outerRoundness") {
        override.polystar.outerRoundness = *number;
      } else if (name == "innerRoundness") {
        override.polystar.innerRoundness = *number;
      } else if (name == "pointCount") {
        override.polystar.pointCount = std::max(0.0f, *number);
      }
    }
    if (source->nodeType() == NodeType::Path) {
      const auto* path = static_cast<const Path*>(source);
      std::vector<Point> points = path->data->points();
      bool changed = false;
      for (const auto& entry : sampled) {
        if (entry.target != source) {
          continue;
        }
        auto value = SVGTrackCompiler::Evaluate(entry.binding->channel, frame);
        const auto* number = std::get_if<float>(&value);
        size_t pointIndex = 0;
        bool isX = false;
        if (number == nullptr ||
            !ParsePathPointChannel(entry.binding->channel->name, &pointIndex, &isX) ||
            pointIndex >= points.size()) {
          continue;
        }
        if (isX) {
          points[pointIndex].x = *number;
        } else {
          points[pointIndex].y = *number;
        }
        changed = true;
      }
      if (!changed) {
        continue;
      }
      override.points = std::move(points);
      override.hasPoints = true;
      overrides.push_back(std::move(override));
      continue;
    }
    if (source->nodeType() == NodeType::Rectangle || source->nodeType() == NodeType::Ellipse ||
        source->nodeType() == NodeType::Polystar) {
      overrides.push_back(std::move(override));
    }
  }
  std::vector<TrimSnapshot> savedTrims = {};
  for (auto* trim : *context.trims) {
    savedTrims.push_back({trim, trim->start, trim->end, trim->offset});
    for (const auto& entry : sampled) {
      if (entry.target != trim) {
        continue;
      }
      float number = EvaluateChannelFloat(entry.binding->channel, frame);
      const auto& name = entry.binding->channel->name;
      if (name == "start") {
        savedTrims.back().start = number;
      } else if (name == "end") {
        savedTrims.back().end = number;
      } else {
        savedTrims.back().offset = number;
      }
    }
  }
  std::vector<CornerSnapshot> savedCorners = {};
  for (auto* corner : *context.corners) {
    savedCorners.push_back({corner, corner->radius});
    for (const auto& entry : sampled) {
      if (entry.target == corner) {
        savedCorners.back().radius = EvaluateChannelFloat(entry.binding->channel, frame);
      }
    }
  }
  // The sampled values go to the resolver instead of the authored node, so one probe frame never
  // rewrites shared input and no failure path has to restore it.
  for (const auto& snapshot : savedTrims) {
    context.resolver->setTrimOverride(snapshot.trim, snapshot.start, snapshot.end, snapshot.offset);
  }
  for (const auto& snapshot : savedCorners) {
    context.resolver->setCornerRadiusOverride(snapshot.corner, snapshot.radius);
  }
  auto resolved = context.resolver->resolveWithOverrides(*context.scope, overrides);
  context.resolver->clearModifierOverrides();
  for (auto* element : resolved) {
    if (element->nodeType() != NodeType::Path) {
      continue;
    }
    if (!SameSourceSet(context.resolver->sourcesOf(element), sources)) {
      continue;
    }
    const auto* path = static_cast<const Path*>(element);
    result->d = PathDataToSVGString(*path->data);
    result->points = path->data->points();
    result->verbs = path->data->verbs();
    return !result->d.empty();
  }
  return false;
}

// A serialized `d` pair interpolates as a point-wise blend only while both frames share one command
// structure. The midpoint residual of that blend measures the actual curve error, so a segment is
// accepted only when the source geometry stays within tolerance at its midpoint.
bool SVGAnimationWriter::AppendRefinedShapeInterval(const SVGShapeBakeContext& context,
                                                    double startFrame, const SVGShapeFrame& start,
                                                    double endFrame, const SVGShapeFrame& end,
                                                    int depth, std::vector<double>* frames,
                                                    std::vector<SVGShapeFrame>* shapes) {
  if (frames == nullptr || shapes == nullptr || static_cast<size_t>(depth) > _budget.maxDepth) {
    return false;
  }
  auto midFrame = (startFrame + endFrame) * 0.5;
  SVGShapeFrame mid = {};
  if (!BakeShapeFrame(context, midFrame, &mid)) {
    return false;
  }
  bool stable = start.verbs == end.verbs && mid.verbs == start.verbs &&
                start.points.size() == end.points.size() &&
                mid.points.size() == start.points.size();
  double error = stable ? 0.0 : std::numeric_limits<double>::infinity();
  if (stable) {
    for (size_t i = 0; i < start.points.size(); i++) {
      double predictedX = (static_cast<double>(start.points[i].x) + end.points[i].x) * 0.5;
      double predictedY = (static_cast<double>(start.points[i].y) + end.points[i].y) * 0.5;
      double dx = static_cast<double>(mid.points[i].x) - predictedX;
      double dy = static_cast<double>(mid.points[i].y) - predictedY;
      error = std::max(error, std::sqrt(dx * dx + dy * dy));
    }
  }
  if (stable && error <= _budget.tolerance) {
    return true;
  }
  if (static_cast<size_t>(depth + 1) > _budget.maxDepth ||
      frames->size() + shapes->size() > _budget.maxTotalSamples || !_budget.reserve(1, 0)) {
    _budget.reject("topology-sensitive d track exceeded its certified subdivision budget");
    return false;
  }
  if (!AppendRefinedShapeInterval(context, startFrame, start, midFrame, mid, depth + 1, frames,
                                  shapes)) {
    return false;
  }
  frames->push_back(midFrame);
  shapes->push_back(mid);
  return AppendRefinedShapeInterval(context, midFrame, mid, endFrame, end, depth + 1, frames,
                                    shapes);
}

bool SVGAnimationWriter::BuildBakedShapeDataTrack(const Path* baked, ModifierResolver* resolver,
                                                  const std::vector<Element*>& scope,
                                                  SVGSampledDataTrack* track) {
  if (_plan == nullptr || baked == nullptr || resolver == nullptr || track == nullptr) {
    return false;
  }
  auto sources = resolver->sourcesOf(baked);
  // A plain authored Path reports itself as its own source; only baked geometry re-resolves into a
  // d track here.
  if (sources.empty() || (sources.size() == 1 && sources.front() == baked)) {
    return false;
  }
  for (const auto* source : sources) {
    if (source->nodeType() == NodeType::Path && static_cast<const Path*>(source)->data == nullptr) {
      return false;
    }
  }
  std::vector<SVGSampledShapeBinding> sampled;
  std::vector<TrimPath*> animatedTrims;
  std::vector<RoundCorner*> animatedCorners;
  for (const auto* source : sources) {
    if (!HasBakedShapeAnimates(source)) {
      continue;
    }
    auto* list = BindingsFor(source);
    if (list == nullptr) {
      continue;
    }
    for (const auto& binding : *list) {
      sampled.push_back({source, &binding});
    }
  }
  for (auto* element : scope) {
    if (element == nullptr) {
      continue;
    }
    auto type = element->nodeType();
    auto* list = BindingsFor(element);
    if (list == nullptr || list->empty()) {
      continue;
    }
    bool bakeable = true;
    for (const auto& binding : *list) {
      const auto& name = binding.channel->name;
      if (type == NodeType::TrimPath) {
        bakeable = name == "start" || name == "end" || name == "offset";
      } else if (type == NodeType::RoundCorner) {
        bakeable = name == "radius";
      } else {
        bakeable = false;
      }
      if (!bakeable) {
        break;
      }
    }
    if (!bakeable) {
      continue;
    }
    for (const auto& binding : *list) {
      sampled.push_back({element, &binding});
    }
    if (type == NodeType::TrimPath) {
      animatedTrims.push_back(static_cast<TrimPath*>(element));
    } else {
      animatedCorners.push_back(static_cast<RoundCorner*>(element));
    }
  }
  if (sampled.empty()) {
    return false;
  }
  const Animation* animation = sampled.front().binding->animation;
  for (const auto& entry : sampled) {
    if (entry.binding->animation != animation) {
      RejectTrack("geometry channels on <" +
                  std::string(NodeTypeName(sources.front()->nodeType())) + "> '" +
                  sources.front()->id + "' span multiple animations; the d track is dropped.");
      return false;
    }
  }
  auto span = static_cast<double>(animation->duration);
  if (span <= 0) {
    return false;
  }

  std::vector<double> frames;
  bool allHold = true;
  bool hasCurve = false;
  std::vector<double> detail;
  for (const auto& entry : sampled) {
    const auto* typed = static_cast<const TypedChannel<float>*>(entry.binding->channel);
    AppendTrackFrames(entry.binding->channel, animation->duration, &frames);
    for (size_t i = 0; i + 1 < typed->keyframes.size(); i++) {
      auto type = typed->keyframes[i].interpolation;
      if (!IsHold(type)) {
        allHold = false;
      }
      Frame start = std::max<Frame>(typed->keyframes[i].time, 0);
      Frame end = std::min<Frame>(typed->keyframes[i + 1].time, animation->duration);
      if (end <= start) {
        continue;
      }
      if (IsHold(type)) {
        double gapFrames = std::clamp(static_cast<double>(end - start) * HoldGapRatio,
                                      HoldGapFloor * span, HoldGapCeiling * span);
        auto holdTime = static_cast<Frame>(static_cast<double>(end) - gapFrames);
        if (holdTime > start) {
          detail.push_back(holdTime);
        }
      } else if (type == KeyframeInterpolationType::Bezier) {
        hasCurve = true;
        constexpr int SubSamples = 8;
        for (int s = 1; s < SubSamples; s++) {
          detail.push_back(start + static_cast<Frame>((end - start) * s / SubSamples));
        }
      }
    }
  }
  if (hasCurve) {
    RejectTrack("geometry channels on <" + std::string(NodeTypeName(sources.front()->nodeType())) +
                "> '" + sources.front()->id +
                "' use bezier easing; the d track is sampled linearly.");
  }
  bool topologySensitive = !animatedTrims.empty() || !animatedCorners.empty();
  for (const auto& entry : sampled) {
    if (entry.target != nullptr && entry.target->nodeType() == NodeType::Polystar &&
        entry.binding->channel->name == "pointCount") {
      topologySensitive = true;
      break;
    }
  }
  if (topologySensitive && !frames.empty()) {
    // TrimPath and RoundCorner change the path's verb structure as the parameter crosses corners,
    // which a single interpolated `d` animation cannot express; sample every frame (within the
    // track budget) and emit the track as discrete steps.
    auto bounds = std::minmax_element(frames.begin(), frames.end());
    double first = *bounds.first;
    double last = *bounds.second;
    size_t count = static_cast<size_t>(std::max(0.0, last - first)) + 1;
    size_t cap = std::max<size_t>(2, MaxSamplesForTrack());
    if (count > cap) {
      _budget.reject("topology-sensitive d track exceeds the per-track sample budget");
      return false;
    }
    for (double frame = first; frame <= last; frame += 1.0) {
      detail.push_back(frame);
    }
    detail.push_back(last);
  }
  if (!detail.empty()) {
    frames.insert(frames.end(), detail.begin(), detail.end());
  }
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  if (frames.size() < 2) {
    return false;
  }
  if (!_budget.reserve(frames.size(), 0)) {
    return false;
  }

  SVGShapeBakeContext context = {};
  context.resolver = resolver;
  context.scope = &scope;
  context.sources = &sources;
  context.sampled = &sampled;
  context.trims = &animatedTrims;
  context.corners = &animatedCorners;

  // TrimPath, RoundCorner and fractional Polystar pointCount change the command structure only at
  // isolated events. Detect them on the integer grid first: a track without such an event can stay
  // continuous, while an actual event forces the discrete partition its topology needs.
  bool topologyStable = true;
  if (topologySensitive) {
    std::vector<PathVerb> previous = {};
    bool havePrevious = false;
    for (double frame = frames.front(); frame <= frames.back(); frame += 1.0) {
      SVGShapeFrame bakedFrame = {};
      if (!BakeShapeFrame(context, frame, &bakedFrame)) {
        RejectTrack("geometry track on <" + std::string(NodeTypeName(sources.front()->nodeType())) +
                    "> '" + sources.front()->id + "' could not be re-baked through its modifiers.");
        return false;
      }
      if (havePrevious && bakedFrame.verbs != previous) {
        topologyStable = false;
      }
      previous = std::move(bakedFrame.verbs);
      havePrevious = true;
    }
  }

  std::vector<double> keyFrames = frames;
  std::vector<SVGShapeFrame> keyShapes = {};
  keyShapes.reserve(keyFrames.size());
  for (auto frame : keyFrames) {
    SVGShapeFrame bakedFrame = {};
    if (!BakeShapeFrame(context, frame, &bakedFrame)) {
      RejectTrack("geometry track on <" + std::string(NodeTypeName(sources.front()->nodeType())) +
                  "> '" + sources.front()->id + "' could not be re-baked through its modifiers.");
      return false;
    }
    keyShapes.push_back(std::move(bakedFrame));
  }
  // A structure-stable track keeps one continuous animation and only adds interior keys where the
  // midpoint residual proves the linear blend is off by more than the position tolerance.
  if (topologySensitive && topologyStable) {
    std::vector<double> refinedFrames = {};
    std::vector<SVGShapeFrame> refinedShapes = {};
    refinedFrames.reserve(keyFrames.size());
    refinedShapes.reserve(keyShapes.size());
    refinedFrames.push_back(keyFrames.front());
    refinedShapes.push_back(std::move(keyShapes.front()));
    for (size_t i = 0; i + 1 < keyFrames.size(); i++) {
      if (!AppendRefinedShapeInterval(context, keyFrames[i], refinedShapes.back(), keyFrames[i + 1],
                                      keyShapes[i + 1], 0, &refinedFrames, &refinedShapes)) {
        return false;
      }
      refinedFrames.push_back(keyFrames[i + 1]);
      refinedShapes.push_back(std::move(keyShapes[i + 1]));
    }
    if (!_budget.reserve(refinedFrames.size(), 0)) {
      return false;
    }
    keyFrames = std::move(refinedFrames);
    keyShapes = std::move(refinedShapes);
  }

  track->values.clear();
  track->keyTimes.clear();
  for (size_t index = 0; index < keyShapes.size(); index++) {
    track->values.push_back(std::move(keyShapes[index].d));
    track->keyTimes.push_back(std::clamp(static_cast<double>(keyFrames[index]) / span, 0.0, 1.0));
  }
  if (track->values.size() < 2) {
    return false;
  }
  track->baked = baked;
  track->source = sources.front();
  track->animation = animation;
  track->timeline = sampled.front().binding->timeline;
  track->discrete = allHold || (topologySensitive && !topologyStable);
  return true;
}

bool SVGAnimationWriter::WriteWrapTransformAnimates(XMLBuilder& out, const Node* node,
                                                    const Matrix& parent,
                                                    const Matrix& staticMatrix) {
  if (_plan == nullptr || node == nullptr) {
    return false;
  }
  const auto* group = static_cast<const Group*>(node);
  Matrix inverse = {};
  if (!InvertAffine(staticMatrix, &inverse)) {
    _budget.reject("wrapped transform requires an invertible static content matrix");
    return false;
  }
  WrapTransformTrackEvaluator evaluator = {};
  evaluator.group = group;
  evaluator.prefix = parent;
  evaluator.inverseStatic = inverse;
  const SVGAnimationBinding* primary = nullptr;
  for (const auto* name : GroupTransformChannelNames) {
    auto* binding = FindBinding(group, name);
    evaluator.channels.push_back(binding != nullptr ? binding->channel : nullptr);
    if (binding != nullptr) {
      if (primary != nullptr && primary->animation != binding->animation) {
        _budget.reject("group transform requires compatible source animation clocks");
        return false;
      }
      primary = binding;
    }
  }
  if (primary == nullptr) {
    return false;
  }
  SVGCompiledNumericTrack compiled = {};
  if (!SVGTrackCompiler::CompileLinear(evaluator, evaluator.channels,
                                       SVGTrackCompiler::Clock(*primary), &_budget, &compiled)) {
    return false;
  }
  SmilTiming timing = {};
  if (!ResolveTiming(*primary, &timing)) {
    return false;
  }
  std::vector<NumericTransformPart> parts;
  AppendMatrixParts(0, &parts);
  return WriteNumericTransformParts(out, compiled, parts, &_budget, timing);
}

namespace {

class UnaryTrackEvaluator : public SVGNumericTrackEvaluator {
 public:
  const Channel* channel = nullptr;
  bool reciprocal = false;

  bool evaluate(double frame, std::vector<double>* values) const override {
    double value = EvaluateChannelFloat(channel, frame);
    *values = {reciprocal ? (value > 0 ? 1 / value : 0.25) : std::fabs(value)};
    return true;
  }

  double residualBound(double start, double end, const std::vector<double>&,
                       const std::vector<double>&) const override {
    double a = EvaluateChannelFloat(channel, start);
    double b = EvaluateChannelFloat(channel, std::nextafter(end, start));
    double error = SVGTrackCompiler::LinearResidual(channel, start, end);
    if (!reciprocal) {
      if ((a < 0 && b > 0) || (a > 0 && b < 0)) {
        double t = -a / (b - a);
        error += std::fabs(a) + (std::fabs(b) - std::fabs(a)) * t;
      }
      return std::nextafter(error, std::numeric_limits<double>::infinity());
    }
    std::vector<SVGInterval> ranges;
    if (!SVGTrackCompiler::Range(channel, start, end, &ranges) || ranges.empty()) {
      return std::numeric_limits<double>::infinity();
    }
    if (ranges[0].high <= 0) {
      return 0;
    }
    double minimum = ranges[0].low;
    if (minimum <= 0) {
      return std::numeric_limits<double>::infinity();
    }
    double delta = b - a;
    return std::nextafter(
        error / (minimum * minimum) + delta * delta / (4 * minimum * minimum * minimum),
        std::numeric_limits<double>::infinity());
  }
};

std::string ShadowColorMatrixValue(const Color& color) {
  std::string values;
  values.reserve(80);
  values += "0 0 0 0 ";
  values += FormatNumber(color.red);
  values += " 0 0 0 0 ";
  values += FormatNumber(color.green);
  values += " 0 0 0 0 ";
  values += FormatNumber(color.blue);
  values += " 0 0 0 ";
  values += FormatNumber(color.alpha);
  values += " 0";
  return values;
}

}  // namespace

bool SVGAnimationWriter::HasShadowColorAnimates(const Node* owner) const {
  if (_plan == nullptr || owner == nullptr) {
    return false;
  }
  auto* binding = FindBinding(owner, "color");
  return binding != nullptr && binding->channel->valueType() == ChannelValueType::Color;
}

bool SVGAnimationWriter::WriteShadowColorAnimates(XMLBuilder& out, const Node* owner) {
  if (!HasShadowColorAnimates(owner)) {
    return false;
  }
  auto* binding = FindBinding(owner, "color");
  SmilTiming timing;
  if (!ResolveTiming(*binding, &timing)) {
    return false;
  }
  SVGCompiledTrack compiled = {};
  if (!SVGTrackCompiler::Compile(binding->channel, SVGTrackCompiler::Clock(*binding), &_budget,
                                 &compiled)) {
    return false;
  }
  SmilSequence sequence;
  sequence.initialValue = ShadowColorMatrixValue(std::get<Color>(compiled.initialValue));
  sequence.finalValue = ShadowColorMatrixValue(std::get<Color>(compiled.events.back().value));
  sequence.clockId = ClockIdentity({}, &_budget);
  for (const auto& segment : compiled.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / compiled.clock.endFrame();
    gate.end = segment.endFrame / compiled.clock.endFrame();
    gate.startValue = ShadowColorMatrixValue(std::get<Color>(segment.startValue));
    gate.endValue = ShadowColorMatrixValue(std::get<Color>(segment.endValue));
    gate.kind = segment.kind;
    gate.spline = CompiledSpline(segment);
    sequence.gates.push_back(gate);
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "values", nullptr, false, sequence, timing, nullptr,
                             nullptr);
}

bool SVGAnimationWriter::HasSpreadAnimates(const Node* owner) const {
  if (_plan == nullptr || owner == nullptr) {
    return false;
  }
  auto* binding = FindBinding(owner, "spread");
  return binding != nullptr && binding->channel->valueType() == ChannelValueType::Float;
}

int SVGAnimationWriter::SpreadDirection(const Node* owner) const {
  if (!HasSpreadAnimates(owner)) {
    return 0;
  }
  auto* binding = FindBinding(owner, "spread");
  const auto* typed = static_cast<const TypedChannel<float>*>(binding->channel);
  bool hasPositive = false;
  bool hasNegative = false;
  for (const auto& keyframe : typed->keyframes) {
    if (keyframe.value > 0) {
      hasPositive = true;
    } else if (keyframe.value < 0) {
      hasNegative = true;
    }
  }
  if (hasPositive && hasNegative) {
    return 0;
  }
  if (hasNegative) {
    return -1;
  }
  return 1;
}

bool SVGAnimationWriter::WriteSpreadRadiusAnimates(XMLBuilder& out, const Node* owner) {
  if (!HasSpreadAnimates(owner)) {
    return false;
  }
  auto* binding = FindBinding(owner, "spread");
  SmilTiming timing;
  if (!ResolveTiming(*binding, &timing)) {
    return false;
  }
  UnaryTrackEvaluator evaluator = {};
  evaluator.channel = binding->channel;
  SmilSequence sequence;
  if (!BuildNumericSequence(evaluator, {binding->channel}, SVGTrackCompiler::Clock(*binding),
                            &_budget, &sequence)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "radius", nullptr, false, sequence, timing, nullptr,
                             nullptr);
}

bool SVGAnimationWriter::HasNoiseSizeAnimates(const Node* noise) const {
  if (_plan == nullptr || noise == nullptr) {
    return false;
  }
  if (noise->nodeType() != NodeType::NoiseFilter && noise->nodeType() != NodeType::NoiseStyle) {
    return false;
  }
  return FindBinding(noise, "size") != nullptr;
}

bool SVGAnimationWriter::WriteNoiseSizeAnimates(XMLBuilder& out, const Node* noise) {
  if (!HasNoiseSizeAnimates(noise)) {
    return false;
  }
  auto* binding = FindBinding(noise, "size");
  SmilTiming timing;
  if (!ResolveTiming(*binding, &timing)) {
    return false;
  }
  UnaryTrackEvaluator evaluator = {};
  evaluator.channel = binding->channel;
  evaluator.reciprocal = true;
  SmilSequence sequence;
  if (!BuildNumericSequence(evaluator, {binding->channel}, SVGTrackCompiler::Clock(*binding),
                            &_budget, &sequence)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "baseFrequency", nullptr, false, sequence, timing,
                             nullptr, nullptr);
}

bool SVGAnimationWriter::WritePaintAnimates(XMLBuilder& out, const Node* painter,
                                            const char* paintAttribute, float alphaMultiplier) {
  auto* colorBinding = FindBinding(painter, "color");
  auto* alphaBinding = FindBinding(painter, "alpha");

  float painterAlpha = 1.0f;
  const ColorSource* colorSource = nullptr;
  if (painter->nodeType() == NodeType::Fill) {
    painterAlpha = static_cast<const Fill*>(painter)->alpha;
    colorSource = static_cast<const Fill*>(painter)->color;
  } else if (painter->nodeType() == NodeType::Stroke) {
    painterAlpha = static_cast<const Stroke*>(painter)->alpha;
    colorSource = static_cast<const Stroke*>(painter)->color;
  }
  if (colorBinding == nullptr && colorSource != nullptr &&
      colorSource->nodeType() == NodeType::SolidColor) {
    // A SolidColor resource may be shared by several Fill / Stroke painters. Each consumer emits
    // its own SMIL track so every painted element follows the source binding.
    colorBinding = FindBinding(colorSource, "color");
  }
  float colorAlpha = StaticColorAlpha(colorSource);

  bool wrote = false;
  if (colorBinding != nullptr && colorBinding->channel->valueType() == ChannelValueType::Color &&
      IsSolidColorPainter(painter)) {
    SmilTiming timing;
    if (ResolveTiming(*colorBinding, &timing)) {
      const auto* channel = static_cast<const TypedChannel<Color>*>(colorBinding->channel);
      SmilSequence colorSequence;
      SmilSequence alphaSequence;
      if (BuildColorSequences(channel, SVGTrackCompiler::Clock(*colorBinding),
                              painterAlpha * alphaMultiplier, &colorSequence, &alphaSequence,
                              &_budget, timing.initialFrame)) {
        if (timing.mirror) {
          ApplyPingPong(&colorSequence);
          ApplyPingPong(&alphaSequence);
          timing.durationSeconds *= 2.0;
        }
        WriteAnimateElement(out, &_budget, paintAttribute, nullptr, false, colorSequence, timing,
                            nullptr, nullptr);
        wrote = true;
        // Fill.alpha owns fill-opacity when both are animated; the color's own alpha then only
        // survives through the Fill.alpha baseline.
        if (alphaBinding == nullptr) {
          std::string opacityAttribute = std::string(paintAttribute) + "-opacity";
          WriteAnimateElement(out, &_budget, opacityAttribute.c_str(), nullptr, false,
                              alphaSequence, timing, nullptr, nullptr);
        }
      }
    }
  } else if (colorBinding != nullptr && !IsSolidColorPainter(painter)) {
    RejectTrack(std::string("channel 'color' on a gradient or pattern ") +
                (painter->nodeType() == NodeType::Fill ? "fill" : "stroke") +
                " is dropped: SMIL cannot animate a color source reference.");
  }

  if (alphaBinding != nullptr) {
    SmilTiming timing;
    if (ResolveTiming(*alphaBinding, &timing)) {
      SmilSequence sequence;
      bool built = false;
      bool colorAlphaAnimated =
          colorBinding != nullptr && colorBinding->channel->valueType() == ChannelValueType::Color;
      if (colorAlphaAnimated) {
        if (alphaBinding->animation != colorBinding->animation) {
          _budget.reject("painter opacity requires compatible source animation clocks");
          return false;
        }
        std::vector<ProductFactor> factors = {{alphaBinding->channel, 0, 1},
                                              {colorBinding->channel, 3, 1}};
        built = BuildProductSequence(factors, alphaMultiplier,
                                     SVGTrackCompiler::Clock(*alphaBinding), &_budget, &sequence);
      } else {
        const auto* channel = static_cast<const TypedChannel<float>*>(alphaBinding->channel);
        built = BuildFloatSequence(
            channel, SVGTrackCompiler::Clock(*alphaBinding), colorAlpha * alphaMultiplier,
            std::numeric_limits<float>::lowest(), std::numeric_limits<float>::max(), &sequence,
            &_budget, timing.initialFrame);
      }
      if (built) {
        if (timing.mirror) {
          ApplyPingPong(&sequence);
          timing.durationSeconds *= 2.0;
        }
        std::string opacityAttribute = std::string(paintAttribute) + "-opacity";
        WriteAnimateElement(out, &_budget, opacityAttribute.c_str(), nullptr, false, sequence,
                            timing, nullptr, nullptr);
        wrote = true;
      }
    }
  }
  return wrote && !failed();
}

float SVGAnimationWriter::StaticColorAlpha(const ColorSource* source) {
  if (source != nullptr && source->nodeType() == NodeType::SolidColor) {
    return static_cast<const SolidColor*>(source)->color.alpha;
  }
  return 1.0f;
}

bool SVGAnimationWriter::IsSolidColorPainter(const Node* painter) {
  const ColorSource* source = nullptr;
  if (painter->nodeType() == NodeType::Fill) {
    source = static_cast<const Fill*>(painter)->color;
  } else if (painter->nodeType() == NodeType::Stroke) {
    source = static_cast<const Stroke*>(painter)->color;
  }
  return source != nullptr && source->nodeType() == NodeType::SolidColor;
}

}  // namespace pagx
