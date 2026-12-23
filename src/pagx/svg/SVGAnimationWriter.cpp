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
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string_view>
#include <utility>
#include "base/utils/MathUtil.h"
#include "geometry_evaluation/PathAlgorithms.h"
#include "geometry_evaluation/RepeaterGeometry.h"
#include "pagx/LayoutContext.h"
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
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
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
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/types/Color.h"
#include "pagx/utils/ColorSpaceUtils.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/ModifierResolver.h"
#include "pagx/utils/PolystarPath.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/StrokeGeometryUtils.h"
#include "pagx/utils/TextUtils.h"
#include "pagx/xml/XMLBuilder.h"
#include "tgfx/core/PathGeometry.h"

namespace pagx {

std::string FormatMicroseconds(int64_t microseconds) {
  bool negative = microseconds < 0;
  uint64_t magnitude = negative ? static_cast<uint64_t>(-(microseconds + 1)) + 1
                                : static_cast<uint64_t>(microseconds);
  uint64_t seconds = magnitude / 1000000;
  uint64_t fraction = magnitude % 1000000;
  std::string result = negative ? "-" : "";
  result += std::to_string(seconds);
  if (fraction != 0) {
    char digits[7] = {};
    snprintf(digits, sizeof(digits), "%06llu", static_cast<unsigned long long>(fraction));
    size_t length = 6;
    while (length > 0 && digits[length - 1] == '0') {
      --length;
    }
    result += '.';
    result.append(digits, length);
  }
  result += 's';
  return result;
}

static bool SameSourceClock(const SVGAnimationBinding* left, const SVGAnimationBinding* right);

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
  bool tickAligned = false;
};

struct SmilEvent {
  double time = 0;
  std::string value = {};
  bool isolated = false;
  bool tickAligned = false;
};

struct SmilSequence {
  std::vector<SmilGate> gates = {};
  std::vector<SmilEvent> events = {};
  std::string initialValue = {};
  std::string finalValue = {};
  std::string clockId = {};
  std::string targetId = {};
  std::vector<std::string> values = {};
  std::vector<double> keyTimes = {};
  std::vector<SmilSpline> splines = {};
  bool useSpline = false;
  bool discrete = false;
  // A pure keyed discrete track can be one calcMode="discrete" animate instead of per-value gates.
  bool compactDiscrete = false;
  // Source keys inset from the clock boundaries: the stored list maps only the authored keys.
  bool sourceKeyTrimmed = false;
  double sourceKeyStart = 0;
  double sourceKeyEnd = 1;
  std::vector<std::string> sourceKeyValues = {};
  std::vector<double> sourceKeyTimes = {};
  std::vector<SmilSpline> sourceKeySplines = {};
  bool sourceKeysUseSpline = false;
  // Keeps gated intervals explicit so holds become <set to> gates instead of compact discrete keys.
  bool preferGated = false;
};

struct SmilTiming {
  double durationSeconds = 0;
  int64_t durationUs = 0;
  std::string begin = {};
  bool repeatIndefinite = false;
  bool mirror = false;
  bool paused = false;
  double initialFrame = 0;
  int64_t beginUs = 0;
  double phase = 0;
  double repeatStartSeconds = 0;
  int64_t repeatStartUs = 0;
  bool freezeFinal = true;
};

bool ReachableContentFrame(double frame, const SVGTrackClock& clock);

void AppendSmilEvent(SmilSequence* sequence, double frame, const SVGTrackClock& clock,
                     const std::string& value);

bool BuildProductSequence(const std::vector<ProductFactor>& factors, double scale,
                          const SVGTrackClock& clock, SVGTrackBudget* budget,
                          SmilSequence* sequence, SVGClockIdPool* clockIds);

bool EmitTransformPart(XMLBuilder& out, const SVGCompiledNumericTrack& compiled,
                       const SVGCompiledTransformPart& part, bool additiveReplace,
                       SVGTrackBudget* budget, SmilTiming timing, const std::string& targetId,
                       const SVGSourceKeySpan& sourceSpan, SVGClockIdPool* clockIds);

bool EmitTransformPlanInline(XMLBuilder& out, const SVGTransformTrackPlan& plan,
                             SVGTrackBudget* budget, SVGClockIdPool* clockIds);

bool BuildGroupTransformPlan(const SVGAnimationWriter* writer, const SVGGroupTransformStep* steps,
                             size_t count, const Matrix& staticTransform, SVGTrackBudget* budget,
                             double extent, SVGTransformTrackPlan* plan);

bool ClockCandidateReserved(const std::string& candidate, const SVGClockIdPool* clockIds) {
  if (clockIds == nullptr || clockIds->reserved == nullptr) {
    return false;
  }
  return clockIds->reserved->count(candidate) != 0 ||
         clockIds->reserved->count(candidate + "_prefix") != 0 ||
         clockIds->reserved->count(candidate + "_tail") != 0;
}

// Reserved id namespaces shared with SMILAnimationParser: source-key clock hosts are
// self-targeted no-op animations, and the track and prelude roles are recovered from their ids
// instead of custom attributes.
constexpr char ClockIdPrefix[] = "pagx_clock_";
constexpr char SourceKeyClockIdPrefix[] = "pagx_key_clock_";
constexpr char SourceKeyTrackIdPrefix[] = "pagx_key_track_";
constexpr char SourceKeyPreludeIdPrefix[] = "pagx_key_prelude_";

// Timing syncbase parsers treat '-' as an offset separator, even inside an otherwise valid SVG id.
std::string ReserveGeneratedIdentity(const char* prefix, const std::string& targetId,
                                     SVGTrackBudget* budget, SVGClockIdPool* clockIds) {
  static constexpr char DIGITS[] = "0123456789abcdef";
  std::string result = prefix;
  const auto& identity = targetId.empty() ? budget->instancePath : targetId;
  for (unsigned char value : identity) {
    result += DIGITS[value >> 4];
    result += DIGITS[value & 15];
  }
  for (;;) {
    auto candidate = result + "_" + std::to_string(budget->nextTrackId++);
    if (ClockCandidateReserved(candidate, clockIds)) {
      continue;
    }
    if (clockIds != nullptr && clockIds->used != nullptr &&
        !clockIds->used->insert(candidate).second) {
      continue;
    }
    return candidate;
  }
}

std::string ClockIdentity(const std::string& targetId, SVGTrackBudget* budget,
                          SVGClockIdPool* clockIds) {
  return ReserveGeneratedIdentity(ClockIdPrefix, targetId, budget, clockIds);
}

std::string FormatNumber(double value) {
  if (!std::isfinite(value)) {
    return "0";
  }
  char buffer[32] = {};
  snprintf(buffer, sizeof(buffer), "%.17g", value);
  return buffer;
}

std::string FormatTransformMatrix(const Matrix& matrix) {
  if (matrix.isIdentity()) {
    return {};
  }
  float values[6] = {matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty};
  std::string result = "matrix(";
  for (size_t i = 0; i < 6; ++i) {
    if (i > 0) {
      result += ' ';
    }
    result += FloatToString(values[i]);
  }
  result += ')';
  return result;
}

std::string ExpandExponent(const std::string& text) {
  auto exponentPosition = text.find_first_of("eE");
  if (exponentPosition == std::string::npos) {
    return text;
  }
  std::string result;
  size_t index = 0;
  if (text[0] == '-' || text[0] == '+') {
    if (text[0] == '-') {
      result += '-';
    }
    index = 1;
  }
  std::string digits;
  int integerDigits = 0;
  bool sawDecimalPoint = false;
  for (; index < exponentPosition; ++index) {
    if (text[index] == '.') {
      sawDecimalPoint = true;
      continue;
    }
    digits += text[index];
    if (!sawDecimalPoint) {
      ++integerDigits;
    }
  }
  int exponent = std::atoi(text.c_str() + exponentPosition + 1);
  int decimalPosition = integerDigits + exponent;
  if (decimalPosition <= 0) {
    result += "0.";
    result.append(static_cast<size_t>(-decimalPosition), '0');
    result += digits;
  } else if (decimalPosition >= static_cast<int>(digits.size())) {
    result += digits;
    result.append(static_cast<size_t>(decimalPosition) - digits.size(), '0');
  } else {
    result += digits.substr(0, static_cast<size_t>(decimalPosition));
    result += '.';
    result += digits.substr(static_cast<size_t>(decimalPosition));
  }
  return result;
}

std::string FormatTimeNumber(double value) {
  if (!std::isfinite(value) || value == 0) {
    return "0";
  }
  char buffer[64] = {};
  snprintf(buffer, sizeof(buffer), "%.17g", value);
  return ExpandExponent(buffer);
}

std::string FormatSeconds(double value) {
  return FormatTimeNumber(value) + "s";
}

std::string FormatSpline(double value) {
  // SVG keySplines bound only the x control components to [0,1] so time stays monotonic; y
  // components may overshoot. Six significant digits keep the authored decimal form instead of
  // expanding the float32 noise of values such as 0.1f.
  char buffer[32] = {};
  snprintf(buffer, sizeof(buffer), "%.6g", value == 0 ? 0 : value);
  return buffer;
}

// Short decimals are allowed only when they reconstruct the exact clock ratio and keep order.
// A small ratio error can move a real microsecond event by many ticks on a long animation.
std::string FormatKeyTime(double value, double previous) {
  auto narrowed = static_cast<double>(static_cast<float>(value));
  if (std::fabs(narrowed - value) < 1e-7) {
    char buffer[32] = {};
    snprintf(buffer, sizeof(buffer), "%.6g", narrowed);
    std::string text(buffer);
    if (text.find_first_of("eE") == std::string::npos) {
      auto parsed = std::strtod(text.c_str(), nullptr);
      if (parsed == value && parsed > previous) {
        return text;
      }
    }
  }
  return FormatTimeNumber(value);
}

bool IsHold(KeyframeInterpolationType type) {
  return type == KeyframeInterpolationType::Hold || type == KeyframeInterpolationType::None;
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
void ConvertDiscreteSequence(SmilSequence* sequence) {
  if (sequence->discrete && sequence->gates.empty() &&
      sequence->values.size() == sequence->keyTimes.size()) {
    if (sequence->initialValue.empty() && !sequence->values.empty()) {
      sequence->initialValue = sequence->values.front();
    }
    if (sequence->finalValue.empty() && !sequence->values.empty()) {
      sequence->finalValue = sequence->values.back();
    }
    for (size_t i = 0; i < sequence->values.size(); ++i) {
      sequence->events.push_back({sequence->keyTimes[i], sequence->values[i]});
      if (i + 1 < sequence->values.size() && sequence->keyTimes[i] < sequence->keyTimes[i + 1]) {
        SmilGate gate = {};
        gate.start = sequence->keyTimes[i];
        gate.end = sequence->keyTimes[i + 1];
        gate.startValue = sequence->values[i];
        gate.endValue = gate.startValue;
        gate.kind = SVGCompiledSegmentKind::Hold;
        sequence->gates.push_back(std::move(gate));
      }
    }
  }
}

void ApplyPingPong(SmilSequence* sequence) {
  ConvertDiscreteSequence(sequence);
  if (!sequence->gates.empty()) {
    auto forward = sequence->gates;
    auto events = sequence->events;
    for (auto& event : sequence->events) {
      event.time *= 0.5;
    }
    for (const auto& source : events) {
      if (source.time < 1) {
        sequence->events.push_back(
            {1 - source.time * 0.5, source.value, source.isolated, source.tickAligned});
      }
    }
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
  timing->durationUs = clock.loop == LoopMode::PingPong ? durationUs * 2 : durationUs;
  timing->repeatIndefinite = clock.loop != LoopMode::Once;
  timing->mirror = clock.loop == LoopMode::PingPong;
  timing->paused = !clock.playing;
  clock.contentFrameAtUs(0, &timing->initialFrame);
  timing->repeatStartSeconds = static_cast<double>(clock.repeatStartUs) / 1000000;
  timing->repeatStartUs = clock.repeatStartUs;
  if (clock.repeatStartUs > 0) {
    return clock.loop == LoopMode::Loop && clock.playing;
  }
  if (!clock.playing) {
    return true;
  }
  if (timing->repeatIndefinite) {
    int64_t periodUs = timing->mirror ? durationUs * 2 : durationUs;
    int64_t offset = offsetUs % periodUs;
    int64_t phaseUs = offset > 0 ? periodUs - offset : -offset;
    double contentRatio = timing->initialFrame / clock.endFrame();
    timing->phase = !timing->mirror
                        ? contentRatio
                        : (phaseUs > durationUs ? 1 - contentRatio * 0.5 : contentRatio * 0.5);
  } else if (offsetUs > 0) {
    timing->beginUs = offsetUs;
    timing->begin = FormatMicroseconds(offsetUs);
  } else if (offsetUs <= -durationUs) {
    timing->paused = true;
  } else if (offsetUs < 0) {
    timing->phase = timing->initialFrame / clock.endFrame();
    timing->durationSeconds = static_cast<double>(durationUs + offsetUs) / 1000000;
    timing->durationUs = durationUs + offsetUs;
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

bool ResolveStrokeDashState(const Stroke* stroke, float width,
                            tgfx::evaluation::DashPatternResult* result,
                            tgfx::evaluation::DashPattern* pattern) {
  if (stroke == nullptr || result == nullptr || pattern == nullptr) {
    return false;
  }
  *pattern = {};
  *result = tgfx::evaluation::ResolveDashPattern(
      stroke->dashes, width, stroke->cap == LineCap::Square, stroke->dashAdaptive, pattern);
  return *result != tgfx::evaluation::DashPatternResult::Invalid;
}

bool SameStrokeDashState(tgfx::evaluation::DashPatternResult leftResult,
                         const tgfx::evaluation::DashPattern& left,
                         tgfx::evaluation::DashPatternResult rightResult,
                         const tgfx::evaluation::DashPattern& right) {
  return leftResult == rightResult && left.mode == right.mode &&
         left.intervals == right.intervals;
}

std::string StrokeDashArrayValue(tgfx::evaluation::DashPatternResult result,
                                 const tgfx::evaluation::DashPattern& pattern, bool* valid) {
  if (valid == nullptr) {
    return {};
  }
  *valid = false;
  if (result == tgfx::evaluation::DashPatternResult::NoCutout ||
      result == tgfx::evaluation::DashPatternResult::NoDash) {
    *valid = true;
    return "none";
  }
  if (result != tgfx::evaluation::DashPatternResult::Pattern ||
      pattern.mode != tgfx::evaluation::DashMode::Fixed || pattern.intervals.empty()) {
    return {};
  }
  std::string value;
  for (size_t i = 0; i < pattern.intervals.size(); ++i) {
    if (i > 0) {
      value += ',';
    }
    value += FloatToString(pattern.intervals[i]);
  }
  *valid = true;
  return value;
}

double FloatReachThreshold(float gap) {
  if (!(gap > 0.0f) || !std::isfinite(gap)) {
    return static_cast<double>(gap);
  }
  // Width evaluation rounds its double lerp to float, so the first double that rounds to gap is
  // the exact crossing input.
  float previous = std::nextafter(gap, -std::numeric_limits<float>::infinity());
  double midpoint = (static_cast<double>(previous) + static_cast<double>(gap)) * 0.5;
  if (static_cast<float>(midpoint) >= gap) {
    return midpoint;
  }
  return std::nextafter(midpoint, std::numeric_limits<double>::infinity());
}

bool EvaluateStrokeWidthAtFrame(const Channel* channel, double frame, float* width) {
  if (channel == nullptr || width == nullptr || !std::isfinite(frame)) {
    return false;
  }
  auto value = SVGTrackCompiler::Evaluate(channel, frame);
  const auto* number = std::get_if<float>(&value);
  if (number == nullptr || !std::isfinite(*number)) {
    return false;
  }
  *width = *number;
  return true;
}

bool EvaluateStrokeWidthAtTick(const Channel* channel, const SVGTrackClock& clock, int64_t tick,
                               float* width) {
  double frame = 0;
  if (!clock.contentFrameAtUs(tick, &frame)) {
    return false;
  }
  return EvaluateStrokeWidthAtFrame(channel, frame, width);
}

bool FindStrokeThresholdTick(const Channel* channel, const SVGTrackClock& clock,
                             double crossFrame, float gap, bool ascending, int64_t minTick,
                             int64_t maxTick, int64_t* resultTick) {
  if (resultTick == nullptr || minTick > maxTick) {
    return false;
  }
  double seedFrame = ascending ? crossFrame
                               : std::nextafter(crossFrame,
                                                std::numeric_limits<double>::infinity());
  // A threshold is visible at the first runtime microsecond tick whose evaluated float width
  // satisfies the crossing predicate.
  int64_t tick = 0;
  if (!clock.firstUsAtFrame(seedFrame, &tick)) {
    return false;
  }
  tick = std::max(minTick, std::min(maxTick, tick));
  for (int step = 0; step < 4 && tick > minTick; ++step) {
    float width = 0;
    if (!EvaluateStrokeWidthAtTick(channel, clock, tick - 1, &width)) {
      return false;
    }
    bool satisfied = ascending ? width >= gap : width < gap;
    if (!satisfied) {
      break;
    }
    --tick;
  }
  for (int step = 0; step < 4; ++step) {
    float width = 0;
    if (!EvaluateStrokeWidthAtTick(channel, clock, tick, &width)) {
      return false;
    }
    bool satisfied = ascending ? width >= gap : width < gap;
    if (satisfied) {
      if (tick > minTick) {
        float previousWidth = 0;
        if (!EvaluateStrokeWidthAtTick(channel, clock, tick - 1, &previousWidth)) {
          return false;
        }
        bool previousSatisfied = ascending ? previousWidth >= gap : previousWidth < gap;
        if (previousSatisfied) {
          return false;
        }
      }
      *resultTick = tick;
      return true;
    }
    if (tick >= maxTick) {
      break;
    }
    ++tick;
  }
  return false;
}

void AddStrokeDashTick(int64_t tick, int64_t durationUs, std::vector<int64_t>* ticks) {
  if (ticks == nullptr || tick < 0 || tick > durationUs) {
    return;
  }
  ticks->push_back(tick);
}

bool BuildFixedStrokeDashSequence(const SVGAnimationWriter* writer, const Stroke* stroke,
                                  const SVGAnimationBinding* binding, SmilSequence* sequence,
                                  SmilTiming* timing) {
  // Exact native dasharray keys are restricted to the proved linear/hold forward-once subset.
  if (writer == nullptr || stroke == nullptr || binding == nullptr || sequence == nullptr ||
      timing == nullptr || binding->channel == nullptr || binding->animation == nullptr ||
      stroke->dashAdaptive || stroke->cap != LineCap::Square || stroke->dashes.empty() ||
      binding->channel->valueType() != ChannelValueType::Float ||
      !std::isfinite(stroke->width) || stroke->width < 0.0f) {
    return false;
  }
  const auto* bindings = writer->BindingsFor(stroke);
  if (bindings == nullptr) {
    return false;
  }
  size_t widthBindingCount = 0;
  for (const auto& candidate : *bindings) {
    if (candidate.channel != nullptr && candidate.channel->name == "width") {
      ++widthBindingCount;
    }
  }
  if (widthBindingCount != 1) {
    return false;
  }
  const auto* channel = static_cast<const TypedChannel<float>*>(binding->channel);
  if (channel->keyframes.empty()) {
    return false;
  }
  Frame previousTime = -1;
  for (size_t i = 0; i < channel->keyframes.size(); ++i) {
    const auto& key = channel->keyframes[i];
    if (!std::isfinite(key.value) || key.value < 0.0f || key.time < 0 ||
        key.time > binding->animation->duration || (i > 0 && key.time <= previousTime)) {
      return false;
    }
    if (i + 1 < channel->keyframes.size() &&
        key.interpolation != KeyframeInterpolationType::None &&
        key.interpolation != KeyframeInterpolationType::Hold &&
        key.interpolation != KeyframeInterpolationType::Linear) {
      return false;
    }
    previousTime = key.time;
  }
  SVGTrackClock clock = SVGTrackCompiler::Clock(*binding);
  if (!clock.playing || clock.loop != LoopMode::Once || clock.repeatStartUs != 0 ||
      clock.evaluationOffset != 0 ||
      (clock.hasResolvedOffset && clock.resolvedOffsetUs != 0) ||
      !std::isfinite(clock.frameRate) || clock.frameRate <= 0 || clock.duration <= 0) {
    return false;
  }
  if (!ResolveTiming(*binding, timing) || timing->paused || timing->mirror ||
      timing->repeatIndefinite || timing->phase != 0 || timing->repeatStartSeconds != 0 ||
      timing->repeatStartUs != 0 || timing->beginUs != 0 || !timing->begin.empty() ||
      timing->durationUs <= 0) {
    return false;
  }
  SVGTrackBudget local = {};
  const auto& budget = writer->TrackBudget();
  local.maxSamplesPerTrack = budget.maxSamplesPerTrack;
  local.maxTotalSamples = budget.maxTotalSamples;
  local.maxDepth = budget.maxDepth;
  local.tolerance = budget.tolerance;
  local.strict = false;
  local.instancePath = "dash-schedule";
  SVGCompiledTrack compiled = {};
  if (!SVGTrackCompiler::CompileForTarget(stroke, binding->channel, clock, &local, &compiled) ||
      compiled.segments.empty()) {
    return false;
  }
  const double clockEndFrame = compiled.clock.endFrame();
  if (!std::isfinite(clockEndFrame) || clockEndFrame <= 0) {
    return false;
  }
  double previousEnd = 0;
  size_t movingSegments = 0;
  for (const auto& segment : compiled.segments) {
    if (!std::isfinite(segment.startFrame) || !std::isfinite(segment.endFrame) ||
        segment.startFrame != previousEnd || !(segment.endFrame > segment.startFrame) ||
        segment.endFrame > clockEndFrame || segment.kind == SVGCompiledSegmentKind::Bezier ||
        std::get_if<float>(&segment.startValue) == nullptr ||
        std::get_if<float>(&segment.endValue) == nullptr) {
      return false;
    }
    if (segment.kind != SVGCompiledSegmentKind::Hold &&
        std::get<float>(segment.startValue) != std::get<float>(segment.endValue)) {
      ++movingSegments;
    }
    previousEnd = segment.endFrame;
  }
  if (previousEnd != clockEndFrame) {
    return false;
  }
  // Negative sentinel disables square-cap merging so the shared resolver exposes every gap intact.
  tgfx::evaluation::DashPattern rawPattern = {};
  if (tgfx::evaluation::ResolveDashPattern(stroke->dashes, -1.0f, true, false, &rawPattern) !=
      tgfx::evaluation::DashPatternResult::Pattern) {
    return false;
  }
  std::vector<float> gaps;
  for (size_t i = 1; i < rawPattern.intervals.size(); i += 2) {
    if (std::isfinite(rawPattern.intervals[i]) && rawPattern.intervals[i] > 0.0f) {
      gaps.push_back(rawPattern.intervals[i]);
    }
  }
  std::sort(gaps.begin(), gaps.end());
  gaps.erase(std::unique(gaps.begin(), gaps.end()), gaps.end());
  const size_t maxSamples = writer->TrackBudget().maxSamplesPerTrack;
  const size_t maxSize = std::numeric_limits<size_t>::max();
  if (compiled.segments.size() > (maxSize - 2) / 2 ||
      (!gaps.empty() && movingSegments > maxSize / gaps.size())) {
    return false;
  }
  const size_t boundaryTicks = 2 + compiled.segments.size() * 2;
  const size_t candidateTicks = movingSegments * gaps.size();
  if (boundaryTicks > maxSamples || candidateTicks > maxSamples - boundaryTicks) {
    return false;
  }
  const int64_t durationUs = timing->durationUs;
  std::vector<int64_t> ticks;
  AddStrokeDashTick(0, durationUs, &ticks);
  AddStrokeDashTick(durationUs, durationUs, &ticks);
  for (const auto& segment : compiled.segments) {
    int64_t startTick = 0;
    int64_t endTick = 0;
    if (!clock.firstUsAtFrame(segment.startFrame, &startTick) ||
        !clock.firstUsAtFrame(segment.endFrame, &endTick)) {
      return false;
    }
    AddStrokeDashTick(startTick, durationUs, &ticks);
    AddStrokeDashTick(endTick, durationUs, &ticks);
    float startWidth = std::get<float>(segment.startValue);
    float endWidth = std::get<float>(segment.endValue);
    if (segment.kind == SVGCompiledSegmentKind::Hold || startWidth == endWidth) {
      continue;
    }
    double a = startWidth;
    double b = endWidth;
    int64_t minTick = std::max<int64_t>(startTick, 0);
    int64_t maxTick = std::min(endTick, durationUs);
    if (maxTick < minTick) {
      return false;
    }
    for (float gap : gaps) {
      double bound = FloatReachThreshold(gap);
      if (b > a) {
        if (!(bound > a && bound <= b)) {
          continue;
        }
        double fraction = (bound - a) / (b - a);
        double crossFrame = segment.startFrame + fraction * (segment.endFrame - segment.startFrame);
        int64_t tick = 0;
        if (!FindStrokeThresholdTick(binding->channel, clock, crossFrame, gap, true, minTick,
                                     maxTick, &tick)) {
          return false;
        }
        AddStrokeDashTick(tick, durationUs, &ticks);
      } else {
        if (!(bound <= a && bound > b)) {
          continue;
        }
        double fraction = (bound - a) / (b - a);
        double crossFrame = segment.startFrame + fraction * (segment.endFrame - segment.startFrame);
        int64_t tick = 0;
        if (!FindStrokeThresholdTick(binding->channel, clock, crossFrame, gap, false, minTick,
                                     maxTick, &tick)) {
          return false;
        }
        AddStrokeDashTick(tick, durationUs, &ticks);
      }
    }
  }
  std::sort(ticks.begin(), ticks.end());
  ticks.erase(std::unique(ticks.begin(), ticks.end()), ticks.end());
  std::vector<std::string> values;
  std::vector<double> keyTimes;
  for (int64_t tick : ticks) {
    float width = 0;
    if (!EvaluateStrokeWidthAtTick(binding->channel, clock, tick, &width)) {
      return false;
    }
    tgfx::evaluation::DashPatternResult result = tgfx::evaluation::DashPatternResult::Invalid;
    tgfx::evaluation::DashPattern pattern = {};
    if (!ResolveStrokeDashState(stroke, width, &result, &pattern)) {
      return false;
    }
    bool valid = false;
    std::string value = StrokeDashArrayValue(result, pattern, &valid);
    if (!valid) {
      return false;
    }
    if (values.empty()) {
      if (tick != 0) {
        return false;
      }
      values.push_back(value);
      keyTimes.push_back(0.0);
      continue;
    }
    if (value == values.back()) {
      continue;
    }
    double ratio = static_cast<double>(tick) / static_cast<double>(durationUs);
    if (!std::isfinite(ratio) || ratio <= keyTimes.back() || ratio > 1.0) {
      return false;
    }
    values.push_back(value);
    keyTimes.push_back(ratio);
  }
  if (values.empty() || values.size() > maxSamples) {
    return false;
  }
  if (values.size() == 1) {
    sequence->initialValue = values.front();
    sequence->finalValue = values.front();
    sequence->values = {values.front()};
    sequence->keyTimes = {0.0};
    return true;
  }
  sequence->initialValue = values.front();
  sequence->finalValue = values.back();
  sequence->values = std::move(values);
  sequence->keyTimes = std::move(keyTimes);
  sequence->discrete = true;
  sequence->compactDiscrete = true;
  return true;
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

std::string FormatSplineList(const std::vector<SmilSpline>& splines) {
  std::vector<std::string> values;
  values.reserve(splines.size());
  for (const auto& spline : splines) {
    values.push_back(FormatSpline(spline.x1) + " " + FormatSpline(spline.y1) + " " +
                     FormatSpline(spline.x2) + " " + FormatSpline(spline.y2));
  }
  return JoinValues(values, ';');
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
    for (auto gate = sequence->gates.begin(); gate != sequence->gates.end(); ++gate) {
      if (gate->kind == SVGCompiledSegmentKind::Hold && gate->start < timing.phase &&
          timing.phase < gate->end) {
        auto right = *gate;
        right.start = timing.phase;
        gate->end = timing.phase;
        boundary = sequence->gates.insert(gate + 1, std::move(right));
        break;
      }
    }
    if (boundary == sequence->gates.end()) {
      return false;
    }
  }
  std::vector<SmilEvent> shiftedEvents;
  for (auto event : sequence->events) {
    if (timing.repeatIndefinite) {
      if (event.time >= 1) {
        continue;
      }
      event.time -= timing.phase;
      if (event.time < 0) {
        event.time += 1;
      }
    } else {
      if (event.time < timing.phase) {
        continue;
      }
      event.time = (event.time - timing.phase) / (1 - timing.phase);
    }
    shiftedEvents.push_back(std::move(event));
  }
  sequence->events = std::move(shiftedEvents);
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

bool IsolatedEvent(const SmilSequence& sequence, const SmilEvent& event) {
  if (event.isolated) {
    return true;
  }
  for (const auto& gate : sequence.gates) {
    if (gate.start == event.time) {
      return event.value != gate.startValue;
    }
  }
  return false;
}

bool PrepareTransformEvents(SmilSequence* sequence, double durationSeconds) {
  for (auto& event : sequence->events) {
    if (event.time >= 1 || !IsolatedEvent(*sequence, event)) {
      continue;
    }
    event.isolated = true;
    for (auto& gate : sequence->gates) {
      if (gate.start != event.time) {
        continue;
      }
      double next = std::min(gate.end, gate.start + 0.000001 / durationSeconds);
      double progress = (next - gate.start) / (gate.end - gate.start);
      if (gate.kind == SVGCompiledSegmentKind::Bezier && progress < 1) {
        std::array<double, 4> clipped;
        if (!SVGTrackCompiler::ClipSpline(
                {gate.spline.x1, gate.spline.y1, gate.spline.x2, gate.spline.y2}, progress,
                &clipped, &progress)) {
          return false;
        }
        gate.spline = {clipped[0], clipped[1], clipped[2], clipped[3]};
      }
      if (gate.kind != SVGCompiledSegmentKind::Hold && next < gate.end) {
        const char* a = gate.startValue.c_str();
        const char* b = gate.endValue.c_str();
        std::string value;
        while (*a != 0 && *b != 0) {
          char* aEnd = nullptr;
          char* bEnd = nullptr;
          double first = std::strtod(a, &aEnd);
          double last = std::strtod(b, &bEnd);
          if (aEnd == a || bEnd == b || !std::isfinite(first) || !std::isfinite(last)) {
            return false;
          }
          if (!value.empty()) {
            value += " ";
          }
          value += FormatNumber(first + (last - first) * progress);
          a = aEnd;
          b = bEnd;
          while (*a == ' ') {
            ++a;
          }
          while (*b == ' ') {
            ++b;
          }
        }
        if (*a != 0 || *b != 0) {
          return false;
        }
        gate.startValue = std::move(value);
      }
      gate.start = next;
    }
  }
  std::vector<SmilGate> gates;
  for (auto& gate : sequence->gates) {
    if (gate.start < gate.end) {
      gates.push_back(std::move(gate));
    }
  }
  sequence->gates = std::move(gates);
  return !sequence->gates.empty();
}

bool HasIsolatedEvents(const SmilSequence& sequence) {
  for (const auto& event : sequence.events) {
    if (IsolatedEvent(sequence, event)) {
      return true;
    }
  }
  return false;
}

// A discontinuity on the reverse clock owns one real integer-microsecond tick, not an epsilon ramp.
void WriteClockEvent(XMLBuilder& out, const char* attributeName, const char* transformType,
                     bool additiveReplace, const std::string& targetId, const std::string& value,
                     const std::string& begin) {
  if (transformType == nullptr) {
    WriteGateSet(out, attributeName, value, begin, "0.000001s", false, targetId);
    return;
  }
  out.openElement("animateTransform");
  if (!targetId.empty()) {
    out.addAttribute("href", "#" + targetId);
  }
  out.addAttribute("attributeName", attributeName);
  out.addAttribute("type", transformType);
  out.addAttribute("additive", additiveReplace ? "replace" : "sum");
  out.addAttribute("values", value + ";" + value);
  out.addAttribute("begin", begin);
  out.addAttribute("dur", "0.000001s");
  out.addAttribute("fill", "remove");
  out.closeElementSelfClosing();
}

// The runtime samples integer microseconds before comparing content frames, so a boundary is
// first visible at ceil(boundary). Rounding the ratio back to the shared microsecond grid lands
// on that tick instead of one microsecond early from binary noise such as 0.7 - 0.4.
int64_t SequenceTimeUs(double ratio, const SmilTiming& timing) {
  if (timing.durationUs > 0) {
    return std::llround(ratio * static_cast<double>(timing.durationUs));
  }
  return std::llround(ratio * timing.durationSeconds * 1000000);
}

bool WriteGatedSequence(XMLBuilder& out, const char* attributeName, const char* transformType,
                        bool additiveReplace, SmilSequence sequence, const SmilTiming& timing,
                        const char* extraName, const char* extraValue) {
  if (sequence.gates.empty()) {
    return false;
  }
  if (timing.repeatStartSeconds > 0) {
    double boundary = timing.repeatStartSeconds / timing.durationSeconds;
    SmilSequence prefix = sequence;
    SmilSequence tail = sequence;
    prefix.gates.clear();
    prefix.events.clear();
    tail.gates.clear();
    tail.events.clear();
    prefix.clockId += "_prefix";
    tail.clockId += "_tail";
    for (auto gate : sequence.gates) {
      if (gate.end <= boundary) {
        gate.start /= boundary;
        gate.end /= boundary;
        prefix.gates.push_back(std::move(gate));
      } else if (gate.start >= boundary) {
        gate.start = (gate.start - boundary) / (1 - boundary);
        gate.end = (gate.end - boundary) / (1 - boundary);
        tail.gates.push_back(std::move(gate));
      } else {
        return false;
      }
    }
    if (prefix.gates.empty() || tail.gates.empty()) {
      return false;
    }
    prefix.finalValue = prefix.gates.back().endValue;
    tail.initialValue = tail.gates.front().startValue;
    for (auto event : sequence.events) {
      if (event.time <= boundary) {
        auto prefixEvent = event;
        prefixEvent.time /= boundary;
        prefix.events.push_back(std::move(prefixEvent));
      }
      if (event.time == boundary) {
        prefix.finalValue = event.value;
        tail.initialValue = event.value;
      }
      if (event.time >= boundary) {
        event.time = (event.time - boundary) / (1 - boundary);
        tail.events.push_back(std::move(event));
      }
    }
    SmilTiming prefixTiming = timing;
    prefixTiming.repeatStartSeconds = 0;
    prefixTiming.repeatIndefinite = false;
    prefixTiming.freezeFinal = false;
    prefixTiming.durationSeconds = timing.repeatStartSeconds;
    prefixTiming.durationUs = timing.repeatStartUs;
    SmilTiming tailTiming = timing;
    tailTiming.repeatStartSeconds = 0;
    tailTiming.repeatStartUs = 0;
    tailTiming.begin = FormatMicroseconds(timing.repeatStartUs);
    tailTiming.beginUs = 0;
    tailTiming.durationSeconds -= timing.repeatStartSeconds;
    tailTiming.durationUs -= prefixTiming.durationUs;
    return WriteGatedSequence(out, attributeName, transformType, additiveReplace, std::move(prefix),
                              prefixTiming, extraName, extraValue) &&
           WriteGatedSequence(out, attributeName, transformType, additiveReplace, std::move(tail),
                              tailTiming, extraName, extraValue);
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
  if (!ApplyClockPhase(&sequence, timing) ||
      (transformType != nullptr && !PrepareTransformEvents(&sequence, timing.durationSeconds))) {
    return false;
  }
  if (timing.beginUs > 0 && transformType == nullptr) {
    WriteGateSet(out, attributeName, initial, "0s", FormatMicroseconds(timing.beginUs), false,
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
  out.addAttribute("dur", FormatMicroseconds(timing.durationUs));
  out.addAttribute("fill", "freeze");
  out.closeElementSelfClosing();
  for (const auto& gate : sequence.gates) {
    int64_t startUs = SequenceTimeUs(gate.start, timing);
    int64_t endUs = SequenceTimeUs(gate.end, timing);
    std::string begin = sequence.clockId + ".begin+" + FormatMicroseconds(startUs);
    if (gate.kind == SVGCompiledSegmentKind::Hold && transformType == nullptr) {
      WriteGateSet(out, attributeName, gate.startValue, begin, FormatMicroseconds(endUs - startUs),
                   false, sequence.targetId);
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
    out.addAttribute("dur", FormatMicroseconds(endUs - startUs));
    out.addAttribute("fill", "remove");
    out.closeElementSelfClosing();
  }
  for (const auto& event : sequence.events) {
    if (event.time < 0 || event.time >= 1 || !IsolatedEvent(sequence, event)) {
      continue;
    }
    WriteClockEvent(
        out, attributeName, transformType, additiveReplace, sequence.targetId, event.value,
        sequence.clockId + ".begin+" + FormatMicroseconds(SequenceTimeUs(event.time, timing)));
  }
  if (timing.repeatIndefinite || !timing.freezeFinal) {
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

bool SequenceIsConstant(const SmilSequence& sequence) {
  if (sequence.initialValue.empty() || sequence.initialValue != sequence.finalValue) {
    return false;
  }
  for (const auto& gate : sequence.gates) {
    if (gate.startValue != sequence.initialValue || gate.endValue != sequence.initialValue) {
      return false;
    }
  }
  for (const auto& event : sequence.events) {
    if (event.value != sequence.initialValue) {
      return false;
    }
  }
  for (const auto& value : sequence.values) {
    if (value != sequence.initialValue) {
      return false;
    }
  }
  return !sequence.gates.empty() || !sequence.values.empty();
}

bool WriteConstantSequence(XMLBuilder& out, const char* attributeName, const char* transformType,
                           bool replace, const SmilSequence& sequence) {
  if (transformType == nullptr) {
    WriteGateSet(out, attributeName, sequence.initialValue, "0s", "", true, sequence.targetId);
  } else {
    out.openElement("animateTransform");
    if (!sequence.targetId.empty()) {
      out.addAttribute("href", "#" + sequence.targetId);
    }
    out.addAttribute("attributeName", attributeName);
    out.addAttribute("type", transformType);
    out.addAttribute("additive", replace ? "replace" : "sum");
    out.addAttribute("values", sequence.initialValue + ";" + sequence.initialValue);
    out.addAttribute("begin", "0s");
    out.addAttribute("dur", "indefinite");
    out.closeElementSelfClosing();
  }
  return !out.failed();
}

bool WriteDelayedConstantTransform(XMLBuilder& out, const char* attributeName,
                                   const char* transformType, bool additiveReplace,
                                   const std::string& value, const SmilTiming& timing,
                                   const std::string& targetId) {
  if (timing.beginUs <= 0 || timing.begin.empty()) {
    return false;
  }
  out.openElement("animateTransform");
  if (!targetId.empty()) {
    out.addAttribute("href", "#" + targetId);
  }
  out.addAttribute("attributeName", attributeName);
  out.addAttribute("type", transformType);
  out.addAttribute("additive", additiveReplace ? "replace" : "sum");
  out.addAttribute("values", value + ";" + value);
  out.addAttribute("begin", timing.begin);
  out.addAttribute("dur", FormatMicroseconds(timing.durationUs));
  out.addAttribute("fill", "freeze");
  out.closeElementSelfClosing();
  return !out.failed();
}

// Interior gate ends keep the microsecond-left sample while the next gate starts at the exact
// boundary, so a continuous track differs by a tiny epsilon instead of matching exactly. A real
// same-time jump differs by a visible margin and must stay on the gated representation.
static bool GateValuesAreContinuous(const std::string& left, const std::string& right) {
  if (left == right) {
    return true;
  }
  size_t leftIndex = 0;
  size_t rightIndex = 0;
  while (leftIndex < left.size() || rightIndex < right.size()) {
    while (leftIndex < left.size() && (left[leftIndex] == ' ' || left[leftIndex] == ',')) {
      ++leftIndex;
    }
    while (rightIndex < right.size() && (right[rightIndex] == ' ' || right[rightIndex] == ',')) {
      ++rightIndex;
    }
    if (leftIndex >= left.size() || rightIndex >= right.size()) {
      return leftIndex >= left.size() && rightIndex >= right.size();
    }
    char* leftEnd = nullptr;
    char* rightEnd = nullptr;
    double leftValue = std::strtod(left.c_str() + leftIndex, &leftEnd);
    double rightValue = std::strtod(right.c_str() + rightIndex, &rightEnd);
    if (leftEnd == left.c_str() + leftIndex || rightEnd == right.c_str() + rightIndex) {
      return false;
    }
    double scale = std::max(1.0, std::max(std::fabs(leftValue), std::fabs(rightValue)));
    if (std::fabs(leftValue - rightValue) > scale * 1e-5) {
      return false;
    }
    leftIndex = static_cast<size_t>(leftEnd - left.c_str());
    rightIndex = static_cast<size_t>(rightEnd - right.c_str());
  }
  return true;
}

constexpr double SourceKeyBoundaryTolerance = 1e-5;

bool SourceTimeClose(double left, double right) {
  return std::fabs(left - right) <= SourceKeyBoundaryTolerance;
}

template <typename T>
bool ReadSourceKeySpan(const TypedChannel<T>* channel, const SVGTrackClock& clock,
                       SVGSourceKeySpan* span) {
  if (channel == nullptr || span == nullptr) {
    return false;
  }
  if (!clock.playing || clock.loop == LoopMode::PingPong || clock.repeatStartUs != 0 ||
      clock.evaluationOffset != 0 || (clock.hasResolvedOffset && clock.resolvedOffsetUs != 0) ||
      !std::isfinite(clock.frameRate) || clock.frameRate <= 0) {
    return false;
  }
  double endFrame = clock.endFrame();
  if (!std::isfinite(endFrame) || endFrame <= 0) {
    return false;
  }
  const auto& keys = channel->keyframes;
  if (keys.size() < 2) {
    return false;
  }
  SVGSourceKeySpan result = {};
  double previous = -1;
  for (const auto& key : keys) {
    double frame = static_cast<double>(key.time);
    if (!std::isfinite(frame) || frame < 0 || frame > endFrame || frame <= previous) {
      return false;
    }
    previous = frame;
    result.times.push_back(frame / endFrame);
  }
  bool hasStartInset = result.times.front() > SourceKeyBoundaryTolerance;
  bool hasEndInset = result.times.back() < 1.0 - SourceKeyBoundaryTolerance;
  if (!hasStartInset && !hasEndInset) {
    return false;
  }
  result.valid = true;
  *span = std::move(result);
  return true;
}

bool ReadChannelSourceKeySpan(const Channel* channel, const SVGTrackClock& clock,
                              SVGSourceKeySpan* span) {
  if (channel == nullptr || span == nullptr) {
    return false;
  }
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      return ReadSourceKeySpan(static_cast<const TypedChannel<float>*>(channel), clock, span);
    case ChannelValueType::Color:
      return ReadSourceKeySpan(static_cast<const TypedChannel<Color>*>(channel), clock, span);
    case ChannelValueType::Matrix:
      return ReadSourceKeySpan(static_cast<const TypedChannel<Matrix>*>(channel), clock, span);
    default:
      return false;
  }
}

bool AdoptSourceKeySpan(const SVGSourceKeySpan& span, SmilSequence* sequence) {
  if (!span.valid || sequence == nullptr || span.times.size() < 2 || sequence->discrete) {
    return false;
  }
  bool hasPrelude = span.times.front() > SourceKeyBoundaryTolerance;
  bool hasSuffix = span.times.back() < 1.0 - SourceKeyBoundaryTolerance;
  if (!hasPrelude && !hasSuffix) {
    return false;
  }
  if (HasIsolatedEvents(*sequence)) {
    return false;
  }
  double start = hasPrelude ? span.times.front() : 0.0;
  double end = hasSuffix ? span.times.back() : 1.0;
  if (!(start >= 0 && end <= 1 && start < end)) {
    return false;
  }
  const size_t keyCount = span.times.size();
  const size_t transitionCount = keyCount - 1;
  const size_t preludeCount = hasPrelude ? 1 : 0;
  const size_t suffixCount = hasSuffix ? 1 : 0;
  const size_t totalGates = transitionCount + preludeCount + suffixCount;
  if (sequence->gates.size() != totalGates) {
    return false;
  }
  const auto& gates = sequence->gates;
  if (hasPrelude) {
    const auto& gate = gates[0];
    if (!SourceTimeClose(gate.start, 0) || !SourceTimeClose(gate.end, start) ||
        gate.kind != SVGCompiledSegmentKind::Hold || gate.startValue != gate.endValue ||
        !GateValuesAreContinuous(gate.startValue, sequence->initialValue)) {
      return false;
    }
  } else if (!SourceTimeClose(gates[0].start, 0) ||
             !GateValuesAreContinuous(gates[0].startValue, sequence->initialValue)) {
    return false;
  }
  for (size_t i = 0; i < transitionCount; ++i) {
    const auto& gate = gates[preludeCount + i];
    double expectedStart = span.times[i];
    double expectedEnd = span.times[i + 1];
    if (i == 0 && !hasPrelude) {
      expectedStart = 0.0;
    }
    if (i + 1 == transitionCount && !hasSuffix) {
      expectedEnd = 1.0;
    }
    if (!SourceTimeClose(gate.start, expectedStart) || !SourceTimeClose(gate.end, expectedEnd) ||
        !(gate.start < gate.end)) {
      return false;
    }
    if (gate.kind == SVGCompiledSegmentKind::Hold && gate.startValue != gate.endValue) {
      return false;
    }
    if (i > 0 && !GateValuesAreContinuous(gate.startValue, gates[preludeCount + i - 1].endValue)) {
      return false;
    }
    if (i == 0 && hasPrelude && !GateValuesAreContinuous(gate.startValue, gates[0].endValue)) {
      return false;
    }
  }
  const size_t suffixIndex = preludeCount + transitionCount;
  if (hasSuffix) {
    const auto& gate = gates[suffixIndex];
    if (!SourceTimeClose(gate.start, end) || !SourceTimeClose(gate.end, 1.0) ||
        gate.kind != SVGCompiledSegmentKind::Hold || gate.startValue != gate.endValue ||
        !GateValuesAreContinuous(gate.startValue, gates[suffixIndex - 1].endValue) ||
        !GateValuesAreContinuous(gate.endValue, sequence->finalValue)) {
      return false;
    }
  } else if (!GateValuesAreContinuous(gates[suffixIndex - 1].endValue, sequence->finalValue)) {
    return false;
  }
  std::vector<std::string> values;
  std::vector<double> times;
  std::vector<SmilSpline> splines;
  values.reserve(keyCount);
  times.reserve(keyCount);
  splines.reserve(transitionCount);
  bool useSpline = false;
  values.push_back(gates[preludeCount].startValue);
  for (size_t i = 0; i < transitionCount; ++i) {
    const auto& gate = gates[preludeCount + i];
    values.push_back(gate.endValue);
    SmilSpline spline = {0, 0, 1, 1};
    if (gate.kind == SVGCompiledSegmentKind::Bezier) {
      spline = gate.spline;
      useSpline = true;
    }
    splines.push_back(spline);
  }
  for (size_t i = 0; i < keyCount; ++i) {
    double time = (span.times[i] - start) / (end - start);
    if (i == 0) {
      time = 0;
    }
    if (i + 1 == keyCount) {
      time = 1;
    }
    if (i > 0 && !(time > times.back())) {
      return false;
    }
    times.push_back(time);
  }
  sequence->sourceKeyTrimmed = true;
  sequence->sourceKeyStart = start;
  sequence->sourceKeyEnd = end;
  sequence->sourceKeyValues = std::move(values);
  sequence->sourceKeyTimes = std::move(times);
  sequence->sourceKeySplines = std::move(splines);
  sequence->sourceKeysUseSpline = useSpline;
  return true;
}

void MarkSourceKeySpanFromChannel(const Channel* channel, const SVGTrackClock& clock,
                                  SmilSequence* sequence) {
  if (sequence == nullptr || sequence->sourceKeyTrimmed) {
    return;
  }
  SVGSourceKeySpan span = {};
  if (ReadChannelSourceKeySpan(channel, clock, &span)) {
    AdoptSourceKeySpan(span, sequence);
  }
}

void MarkTransformPlanSourceKeySpan(const Channel* channel, const SVGTrackClock& clock,
                                    SVGTransformTrackPlan* plan) {
  if (channel == nullptr || plan == nullptr) {
    return;
  }
  SVGSourceKeySpan span = {};
  if (ReadChannelSourceKeySpan(channel, clock, &span)) {
    plan->sourceKeySpan = std::move(span);
  }
}

std::string FormatKeyTimes(const std::vector<double>& keyTimes) {
  std::vector<std::string> times;
  times.reserve(keyTimes.size());
  double previous = -1;
  for (auto time : keyTimes) {
    times.push_back(FormatKeyTime(time, previous));
    previous = std::strtod(times.back().c_str(), nullptr);
  }
  return JoinValues(times, ';');
}

// Targets itself so the visibility animation has no rendering effect on the animated element; the
// self-referencing end event restarts the clock every full period.
bool WriteSourceKeyClockHost(XMLBuilder& out, const SmilTiming& timing,
                             const std::string& clockId) {
  out.openElement("animate");
  out.addAttribute("id", clockId);
  out.addAttribute("href", "#" + clockId);
  out.addAttribute("attributeName", "visibility");
  out.addAttribute("values", "visible;visible");
  if (timing.repeatIndefinite) {
    out.addAttribute("begin", "0s;" + clockId + ".end");
  } else {
    out.addAttribute("begin", "0s");
  }
  out.addAttribute("dur", FormatMicroseconds(timing.durationUs));
  out.addAttribute("fill", "freeze");
  out.closeElementSelfClosing();
  return !out.failed();
}

bool WriteSourceKeyPrelude(XMLBuilder& out, const char* attributeName, const char* transformType,
                           const std::string& targetId, const std::string& preludeId,
                           const std::string& initialValue, const std::string& begin,
                           int64_t durationUs) {
  out.openElement(transformType == nullptr ? "set" : "animateTransform");
  if (!targetId.empty()) {
    out.addAttribute("href", "#" + targetId);
  }
  out.addAttribute("id", preludeId);
  out.addAttribute("attributeName", attributeName);
  if (transformType == nullptr) {
    out.addAttribute("to", initialValue);
  } else {
    out.addAttribute("type", transformType);
    out.addAttribute("additive", "replace");
    out.addAttribute("from", initialValue);
    out.addAttribute("to", initialValue);
  }
  out.addAttribute("begin", begin);
  out.addAttribute("dur", FormatMicroseconds(durationUs));
  out.addAttribute("fill", "remove");
  out.closeElementSelfClosing();
  return !out.failed();
}

bool WriteSourceKeySequence(XMLBuilder& out, SVGTrackBudget* budget, const char* attributeName,
                            const char* transformType, bool additiveReplace, SmilSequence* sequence,
                            const SmilTiming& timing, const char* extraName, const char* extraValue,
                            SVGClockIdPool* clockIds) {
  if (budget == nullptr || sequence == nullptr || attributeName == nullptr ||
      sequence->sourceKeyValues.size() < 2 ||
      sequence->sourceKeyValues.size() != sequence->sourceKeyTimes.size() ||
      sequence->sourceKeySplines.size() + 1 != sequence->sourceKeyValues.size() ||
      timing.durationUs <= 0) {
    return false;
  }
  int64_t startUs = SequenceTimeUs(sequence->sourceKeyStart, timing);
  int64_t endUs = SequenceTimeUs(sequence->sourceKeyEnd, timing);
  if (startUs < 0 || endUs > timing.durationUs || endUs <= startUs) {
    return false;
  }
  int64_t spanUs = endUs - startUs;
  const std::string clockId =
      ReserveGeneratedIdentity(SourceKeyClockIdPrefix, sequence->targetId, budget, clockIds);
  const std::string trackId =
      ReserveGeneratedIdentity(SourceKeyTrackIdPrefix, sequence->targetId, budget, clockIds);
  if (!WriteSourceKeyClockHost(out, timing, clockId)) {
    return false;
  }
  const std::string& firstValue = sequence->sourceKeyValues.front();
  std::string beginAttribute = {};
  if (timing.repeatIndefinite) {
    beginAttribute =
        startUs > 0 ? clockId + ".begin+" + FormatMicroseconds(startUs) : clockId + ".begin";
  } else if (startUs > 0) {
    beginAttribute = FormatMicroseconds(startUs);
  }
  out.openElement(transformType == nullptr ? "animate" : "animateTransform");
  if (!sequence->targetId.empty()) {
    out.addAttribute("href", "#" + sequence->targetId);
  }
  out.addAttribute("id", trackId);
  out.addAttribute("attributeName", attributeName);
  if (transformType != nullptr) {
    out.addAttribute("type", transformType);
    out.addAttribute("additive", additiveReplace ? "replace" : "sum");
  }
  if (extraName != nullptr && extraValue != nullptr) {
    out.addAttribute(extraName, extraValue);
  }
  out.addAttribute("values", JoinValues(sequence->sourceKeyValues, ';'));
  out.addAttribute("keyTimes", FormatKeyTimes(sequence->sourceKeyTimes));
  if (sequence->sourceKeysUseSpline) {
    out.addAttribute("calcMode", "spline");
    std::vector<std::string> splines;
    splines.reserve(sequence->sourceKeySplines.size());
    for (const auto& spline : sequence->sourceKeySplines) {
      splines.push_back(FormatSpline(spline.x1) + " " + FormatSpline(spline.y1) + " " +
                        FormatSpline(spline.x2) + " " + FormatSpline(spline.y2));
    }
    out.addAttribute("keySplines", JoinValues(splines, ';'));
  } else {
    out.addAttribute("calcMode", "linear");
  }
  if (!beginAttribute.empty()) {
    out.addAttribute("begin", beginAttribute);
  }
  out.addRequiredAttribute("dur", FormatMicroseconds(spanUs).c_str());
  out.addAttribute("fill", "freeze");
  out.closeElementSelfClosing();
  if (out.failed()) {
    return false;
  }
  if (startUs <= 0) {
    return true;
  }
  const std::string preludeId =
      ReserveGeneratedIdentity(SourceKeyPreludeIdPrefix, sequence->targetId, budget, clockIds);
  std::string preludeBegin = timing.repeatIndefinite ? clockId + ".begin" : "0s";
  return WriteSourceKeyPrelude(out, attributeName, transformType, sequence->targetId, preludeId,
                               firstValue, preludeBegin, startUs);
}

bool WriteCompactKeyedAnimation(XMLBuilder& out, const char* attributeName,
                                const char* transformType, bool additiveReplace,
                                const SmilSequence& sequence, const SmilTiming& timing,
                                const char* extraName, const char* extraValue,
                                const std::vector<std::string>& values,
                                const std::vector<double>& keyTimes, bool discrete,
                                const std::vector<SmilSpline>* splines) {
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
  out.addAttribute("keyTimes", FormatKeyTimes(keyTimes));
  if (discrete) {
    out.addAttribute("calcMode", "discrete");
  } else if (splines != nullptr) {
    out.addAttribute("calcMode", "spline");
    out.addAttribute("keySplines", FormatSplineList(*splines));
  } else {
    out.addAttribute("calcMode", "linear");
  }
  if (!timing.begin.empty()) {
    out.addAttribute("begin", timing.begin);
  } else if (timing.repeatIndefinite && timing.phase > 0 && timing.durationSeconds > 0) {
    // A repeating track with an evaluation offset starts mid-cycle; a negative begin keeps the
    // authored phase without splitting the keyed list.
    out.addAttribute("begin", FormatSeconds(-timing.phase * timing.durationSeconds));
  }
  out.addRequiredAttribute("dur", FormatMicroseconds(timing.durationUs).c_str());
  if (timing.repeatIndefinite) {
    out.addAttribute("repeatCount", "indefinite");
  }
  out.addAttribute("fill", "freeze");
  out.closeElementSelfClosing();
  return !out.failed();
}

// A continuous all-hold phase is one discrete key list: each gate start is a step boundary and the
// source endpoint is the final key, so loops and fill="freeze" preserve the held value at time 1.
bool BuildCompactHoldKeys(const SmilSequence& sequence, std::vector<std::string>* values,
                          std::vector<double>* keyTimes) {
  if (values == nullptr || keyTimes == nullptr || sequence.gates.empty() ||
      sequence.finalValue.empty() || HasIsolatedEvents(sequence) ||
      (!sequence.initialValue.empty() &&
       sequence.initialValue != sequence.gates.front().startValue)) {
    return false;
  }
  values->clear();
  keyTimes->clear();
  double previousEnd = 0;
  for (const auto& gate : sequence.gates) {
    if (gate.kind != SVGCompiledSegmentKind::Hold || gate.start != previousEnd ||
        !(gate.start < gate.end) || gate.startValue != gate.endValue) {
      return false;
    }
    values->push_back(gate.startValue);
    keyTimes->push_back(gate.start);
    previousEnd = gate.end;
  }
  if (previousEnd != 1) {
    return false;
  }
  values->push_back(sequence.finalValue);
  keyTimes->push_back(1);
  bool hasJump = false;
  for (size_t i = 1; i < values->size(); ++i) {
    if ((*values)[i] != values->front()) {
      hasJump = true;
      break;
    }
  }
  return hasJump;
}

bool WriteAnimateElement(XMLBuilder& out, SVGTrackBudget* budget, const char* attributeName,
                         const char* transformType, bool additiveReplace,
                         const SmilSequence& sequence, const SmilTiming& timing,
                         const char* extraName, const char* extraValue, SVGClockIdPool* clockIds) {
  if (budget->failed || (budget->shared != nullptr && budget->shared->failed())) {
    return false;
  }
  if (sequence.sourceKeyTrimmed && !timing.paused && timing.phase == 0 &&
      timing.repeatStartSeconds == 0 && timing.beginUs == 0 && !timing.mirror &&
      timing.durationUs > 0) {
    SmilSequence sourceKeys = sequence;
    if (!WriteSourceKeySequence(out, budget, attributeName, transformType, additiveReplace,
                                &sourceKeys, timing, extraName, extraValue, clockIds)) {
      budget->reject("source key track lacks its authored key span");
      return false;
    }
    return !out.failed();
  }
  if (SequenceIsConstant(sequence)) {
    return WriteConstantSequence(out, attributeName, transformType, additiveReplace, sequence);
  }
  if (sequence.discrete && sequence.gates.empty()) {
    if (!sequence.preferGated && sequence.compactDiscrete && sequence.values.size() >= 2 &&
        sequence.values.size() == sequence.keyTimes.size() && !HasIsolatedEvents(sequence)) {
      return WriteCompactKeyedAnimation(out, attributeName, transformType, additiveReplace,
                                        sequence, timing, extraName, extraValue, sequence.values,
                                        sequence.keyTimes, true, nullptr);
    }
    auto gated = sequence;
    ConvertDiscreteSequence(&gated);
    gated.clockId = ClockIdentity(gated.targetId, budget, clockIds);
    if (gated.gates.empty() ||
        !WriteGatedSequence(out, attributeName, transformType, additiveReplace, std::move(gated),
                            timing, extraName, extraValue)) {
      budget->reject("discrete SVG track lacks its source clock boundaries");
      return false;
    }
    return !out.failed();
  }
  if (!sequence.preferGated && !timing.paused && timing.phase == 0 &&
      timing.repeatStartSeconds == 0) {
    std::vector<std::string> holdValues;
    std::vector<double> holdKeyTimes;
    if (BuildCompactHoldKeys(sequence, &holdValues, &holdKeyTimes)) {
      return WriteCompactKeyedAnimation(out, attributeName, transformType, additiveReplace,
                                        sequence, timing, extraName, extraValue, holdValues,
                                        holdKeyTimes, true, nullptr);
    }
  }
  // A single continuous phase needs no clock host: one animate with values/keyTimes preserves the
  // same intervals while keeping the compact form the authored pipeline emits. Per-gate splines,
  // linear intervals and mixed holds with equal endpoints map to one keySplines list.
  if (!sequence.preferGated && !timing.paused && timing.phase == 0 &&
      timing.repeatStartSeconds == 0 && !sequence.gates.empty() && !HasIsolatedEvents(sequence) &&
      sequence.gates.front().start == 0 && sequence.gates.back().end == 1) {
    bool compact = true;
    bool allLinear = true;
    for (size_t i = 0; i < sequence.gates.size(); ++i) {
      const auto& gate = sequence.gates[i];
      double previousEnd = i == 0 ? 0.0 : sequence.gates[i - 1].end;
      // The compact form keeps one value per gate end, so a gap or same-time jump would silently
      // drop or shift a real value. Those sequences stay on the gated representation.
      if (gate.start != previousEnd || !(gate.start < gate.end)) {
        compact = false;
        break;
      }
      if (i > 0 && !GateValuesAreContinuous(gate.startValue, sequence.gates[i - 1].endValue)) {
        compact = false;
        break;
      }
      if (gate.kind == SVGCompiledSegmentKind::Hold && gate.startValue != gate.endValue) {
        compact = false;
        break;
      }
      if (gate.kind == SVGCompiledSegmentKind::Bezier) {
        allLinear = false;
      }
    }
    if (compact && sequence.gates.front().kind == SVGCompiledSegmentKind::Hold &&
        !sequence.initialValue.empty() &&
        sequence.initialValue != sequence.gates.front().startValue) {
      compact = false;
    }
    // A trailing hold repeats the previous value across the interval; the endpoint itself is only
    // distinct when the source's last event value differs from the held value.
    if (compact && sequence.gates.back().kind == SVGCompiledSegmentKind::Hold &&
        sequence.gates.back().endValue != sequence.finalValue) {
      compact = false;
    }
    if (compact) {
      std::vector<std::string> values = {};
      std::vector<double> keyTimes = {};
      values.reserve(sequence.gates.size() + 1);
      keyTimes.reserve(sequence.gates.size() + 1);
      values.push_back(sequence.gates.front().startValue);
      keyTimes.push_back(0);
      for (size_t i = 0; i < sequence.gates.size(); ++i) {
        const auto& gate = sequence.gates[i];
        // A one-shot track's values list is closed at the domain end, so its final key reports the
        // source's own endpoint instead of the microsecond-left sample that interior boundaries
        // keep for the next segment.
        values.push_back(!timing.repeatIndefinite && i + 1 == sequence.gates.size()
                             ? sequence.finalValue
                             : gate.endValue);
        keyTimes.push_back(gate.end);
      }
      std::vector<SmilSpline> splines = {};
      if (!allLinear) {
        splines.reserve(sequence.gates.size());
        for (const auto& gate : sequence.gates) {
          SmilSpline spline = {0, 0, 1, 1};
          if (gate.kind == SVGCompiledSegmentKind::Bezier) {
            spline = gate.spline;
          }
          splines.push_back(spline);
        }
      }
      return WriteCompactKeyedAnimation(out, attributeName, transformType, additiveReplace,
                                        sequence, timing, extraName, extraValue, values, keyTimes,
                                        false, allLinear ? nullptr : &splines);
    }
  }
  if (!sequence.gates.empty()) {
    auto gated = sequence;
    if (gated.clockId.empty()) {
      gated.clockId = ClockIdentity(gated.targetId, budget, clockIds);
    }
    bool result = WriteGatedSequence(out, attributeName, transformType, additiveReplace,
                                     std::move(gated), timing, extraName, extraValue);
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
    times.push_back(FormatTimeNumber(time));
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
  out.addRequiredAttribute("dur", FormatMicroseconds(timing.durationUs).c_str());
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

class TrackMetricTolerance {
 public:
  TrackMetricTolerance(SVGTrackBudget* budget, double tolerance)
      : budget(budget), previous(budget->tolerance) {
    budget->tolerance = tolerance;
  }
  ~TrackMetricTolerance() {
    budget->tolerance = previous;
  }

 private:
  SVGTrackBudget* budget = nullptr;
  double previous = 0;
};

bool BuildIntSequence(const Node* target, const Channel* channel, const SVGTrackClock& clock,
                      SVGTrackBudget* budget, SmilSequence* sequence, SVGClockIdPool* clockIds) {
  SVGCompiledTrack compiled = {};
  if (!SVGTrackCompiler::CompileForTarget(target, channel, clock, budget, &compiled)) {
    return false;
  }
  sequence->initialValue = std::to_string(std::get<int>(compiled.initialValue));
  sequence->finalValue = std::to_string(std::get<int>(compiled.events.back().value));
  sequence->clockId = ClockIdentity({}, budget, clockIds);
  for (const auto& event : compiled.events) {
    AppendSmilEvent(sequence, event.frame, clock, std::to_string(std::get<int>(event.value)));
  }
  for (const auto& segment : compiled.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / clock.endFrame();
    gate.end = segment.endFrame / clock.endFrame();
    gate.startValue = std::to_string(std::get<int>(segment.startValue));
    gate.endValue = gate.startValue;
    gate.kind = SVGCompiledSegmentKind::Hold;
    gate.tickAligned = true;
    sequence->gates.push_back(gate);
  }
  return true;
}

bool ReachableContentFrame(double frame, const SVGTrackClock& clock) {
  double time = frame * 1000000 / clock.frameRate;
  if (!std::isfinite(time) || time < 0 || time >= 0x1p63) {
    return false;
  }
  auto tick = static_cast<int64_t>(std::round(time));
  return static_cast<double>(tick) * clock.frameRate / 1000000 == frame;
}

void AppendSmilEvent(SmilSequence* sequence, double frame, const SVGTrackClock& clock,
                     const std::string& value) {
  if (ReachableContentFrame(frame, clock)) {
    sequence->events.push_back({frame / clock.endFrame(), value, false, true});
  }
}

SmilSpline CompiledSpline(const SVGCompiledSegment& segment) {
  return {segment.spline[0], segment.spline[1], segment.spline[2], segment.spline[3]};
}

bool BuildFloatSequence(const Channel* channel, const SVGTrackClock& clock, float scale,
                        float minValue, float maxValue, SmilSequence* sequence,
                        SVGTrackBudget* budget, double initialFrame, SVGClockIdPool* clockIds,
                        float offset = 0.0f) {
  TrackTolerance tolerance(budget,
                           channel->name == "alpha" ? budget->alphaTolerance : budget->tolerance);
  SVGCompiledTrack compiled = {};
  if (!SVGTrackCompiler::Compile(channel, clock, budget, &compiled, scale, minValue, maxValue,
                                 offset)) {
    return false;
  }
  auto initial = SVGTrackCompiler::Evaluate(channel, initialFrame);
  const auto* initialValue = std::get_if<float>(&initial);
  if (initialValue == nullptr) {
    return false;
  }
  sequence->initialValue =
      FormatNumber(std::clamp(*initialValue * scale + offset, minValue, maxValue));
  sequence->finalValue = FormatNumber(std::get<float>(compiled.events.back().value));
  sequence->clockId = ClockIdentity({}, budget, clockIds);
  for (const auto& event : compiled.events) {
    AppendSmilEvent(sequence, event.frame, compiled.clock,
                    FormatNumber(std::get<float>(event.value)));
  }
  for (const auto& segment : compiled.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / compiled.clock.endFrame();
    gate.end = segment.endFrame / compiled.clock.endFrame();
    gate.startValue = FormatNumber(std::get<float>(segment.startValue));
    gate.endValue = FormatNumber(std::get<float>(segment.endValue));
    gate.kind = segment.kind;
    gate.spline = CompiledSpline(segment);
    gate.tickAligned = ReachableContentFrame(segment.startFrame, compiled.clock) &&
                       ReachableContentFrame(segment.endFrame, compiled.clock);
    sequence->gates.push_back(gate);
    sequence->values.push_back(gate.startValue);
    sequence->keyTimes.push_back(gate.start);
  }
  sequence->values.push_back(sequence->finalValue);
  sequence->keyTimes.push_back(1);
  MarkSourceKeySpanFromChannel(channel, compiled.clock, sequence);
  return true;
}

// A Float channel whose finite keys all agree is a constant offset instead of an animated axis.
bool TryGetConstantFloatChannelValue(const Channel* channel, double* value) {
  if (channel == nullptr || value == nullptr || channel->valueType() != ChannelValueType::Float) {
    return false;
  }
  const auto* typed = static_cast<const TypedChannel<float>*>(channel);
  if (typed->keyframes.empty()) {
    return false;
  }
  double constant = static_cast<double>(typed->keyframes.front().value);
  if (!std::isfinite(constant)) {
    return false;
  }
  for (size_t i = 0; i < typed->keyframes.size(); ++i) {
    const auto& key = typed->keyframes[i];
    double current = static_cast<double>(key.value);
    if (!std::isfinite(current) || (i > 0 && key.time < typed->keyframes[i - 1].time)) {
      return false;
    }
    double scale = std::max({1.0, std::fabs(constant), std::fabs(current)});
    if (std::fabs(current - constant) > scale * 4 * std::numeric_limits<float>::epsilon()) {
      return false;
    }
  }
  *value = constant;
  return true;
}

bool HasNativeSourceEasing(const Channel* channel) {
  if (channel == nullptr || channel->valueType() != ChannelValueType::Float) {
    return false;
  }
  const auto* typed = static_cast<const TypedChannel<float>*>(channel);
  const auto& keys = typed->keyframes;
  for (size_t i = 0; i + 1 < keys.size(); ++i) {
    const auto& key = keys[i];
    if (key.interpolation != KeyframeInterpolationType::Bezier) {
      continue;
    }
    const auto& right = keys[i + 1];
    if (key.bezierOut.x == key.bezierOut.y && right.bezierIn.x == right.bezierIn.y) {
      continue;
    }
    const Point controls[] = {key.bezierOut, right.bezierIn};
    for (const auto& control : controls) {
      if (!std::isfinite(control.x) || !std::isfinite(control.y) || control.x < 0 ||
          control.x > 1) {
        return false;
      }
    }
  }
  return true;
}

std::string FormatTranslatedValue(double channelValue, bool xAxis, double staticX, double staticY,
                                  double layoutX, double layoutY) {
  double x = staticX + layoutX;
  double y = staticY + layoutY;
  if (xAxis) {
    x = channelValue + layoutX;
  } else {
    y = channelValue + layoutY;
  }
  return FormatNumber(x) + " " + FormatNumber(y);
}

bool BuildTranslateSequence(const SVGAnimationBinding& binding, bool xAxis, double staticX,
                            double staticY, double layoutX, double layoutY, double initialFrame,
                            SmilSequence* sequence, SVGTrackBudget* budget,
                            SVGClockIdPool* clockIds) {
  if (binding.channel == nullptr || sequence == nullptr || budget == nullptr) {
    return false;
  }
  const auto* channel = binding.channel;
  SVGCompiledTrack compiled = {};
  if (!SVGTrackCompiler::Compile(channel, SVGTrackCompiler::Clock(binding), budget, &compiled)) {
    return false;
  }
  if (compiled.segments.empty() || compiled.events.empty() ||
      compiled.certificates.size() != compiled.segments.size()) {
    return false;
  }
  for (const auto& certificate : compiled.certificates) {
    if (certificate.depth != 0) {
      return false;
    }
  }
  double endFrame = compiled.clock.endFrame();
  if (!std::isfinite(endFrame) || endFrame <= 0) {
    return false;
  }
  auto initialKey = SVGTrackCompiler::Evaluate(channel, initialFrame);
  const auto* initialValue = std::get_if<float>(&initialKey);
  const auto* finalValue = std::get_if<float>(&compiled.events.back().value);
  if (initialValue == nullptr || finalValue == nullptr) {
    return false;
  }
  sequence->initialValue =
      FormatTranslatedValue(*initialValue, xAxis, staticX, staticY, layoutX, layoutY);
  sequence->finalValue =
      FormatTranslatedValue(*finalValue, xAxis, staticX, staticY, layoutX, layoutY);
  sequence->clockId = ClockIdentity({}, budget, clockIds);
  for (const auto& event : compiled.events) {
    const auto* number = std::get_if<float>(&event.value);
    if (number == nullptr) {
      return false;
    }
    AppendSmilEvent(sequence, event.frame, compiled.clock,
                    FormatTranslatedValue(*number, xAxis, staticX, staticY, layoutX, layoutY));
  }
  for (const auto& segment : compiled.segments) {
    const auto* start = std::get_if<float>(&segment.startValue);
    const auto* end = std::get_if<float>(&segment.endValue);
    if (start == nullptr || end == nullptr) {
      return false;
    }
    SmilGate gate = {};
    gate.start = segment.startFrame / endFrame;
    gate.end = segment.endFrame / endFrame;
    gate.startValue = FormatTranslatedValue(*start, xAxis, staticX, staticY, layoutX, layoutY);
    gate.endValue = FormatTranslatedValue(*end, xAxis, staticX, staticY, layoutX, layoutY);
    gate.kind = segment.kind;
    gate.spline = CompiledSpline(segment);
    gate.tickAligned = ReachableContentFrame(segment.startFrame, compiled.clock) &&
                       ReachableContentFrame(segment.endFrame, compiled.clock);
    sequence->gates.push_back(gate);
    sequence->values.push_back(gate.startValue);
    sequence->keyTimes.push_back(gate.start);
  }
  sequence->values.push_back(sequence->finalValue);
  sequence->keyTimes.push_back(1);
  MarkSourceKeySpanFromChannel(binding.channel, compiled.clock, sequence);
  return true;
}

std::string FormatAnimatedColor(const Color& value, bool percentColors = false) {
  if (value.colorSpace == ColorSpace::DisplayP3) {
    // Keep the authored P3 components: converting here would clamp out-of-gamut values before the
    // browser interpolates them, which is exactly the gamut loss the static path avoids.
    double red = std::clamp(static_cast<double>(value.red), 0.0, 1.0);
    double green = std::clamp(static_cast<double>(value.green), 0.0, 1.0);
    double blue = std::clamp(static_cast<double>(value.blue), 0.0, 1.0);
    return "color(display-p3 " + FormatNumber(red) + " " + FormatNumber(green) + " " +
           FormatNumber(blue) + ")";
  }
  auto color = ConvertColorSpace(value, ColorSpace::SRGB);
  double red = color.red * 255.0;
  double green = color.green * 255.0;
  double blue = color.blue * 255.0;
  if (!percentColors && red == std::round(red) && green == std::round(green) &&
      blue == std::round(blue) && red >= 0 && red <= 255 && green >= 0 && green <= 255 &&
      blue >= 0 && blue <= 255) {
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
                         SVGTrackBudget* budget, double initialFrame, SVGClockIdPool* clockIds,
                         bool percentColors = false) {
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
  colorSequence->initialValue = FormatAnimatedColor(*initial, percentColors);
  alphaSequence->initialValue = FormatNumber(initial->alpha * alphaScale);
  Color finalValue = std::get<Color>(compiled.events.back().value);
  colorSequence->finalValue = FormatAnimatedColor(finalValue, percentColors);
  alphaSequence->finalValue = FormatNumber(finalValue.alpha * alphaScale);
  colorSequence->clockId = ClockIdentity({}, budget, clockIds);
  alphaSequence->clockId = ClockIdentity({}, budget, clockIds);
  for (const auto& event : compiled.events) {
    auto value = std::get<Color>(event.value);
    AppendSmilEvent(colorSequence, event.frame, compiled.clock,
                    FormatAnimatedColor(value, percentColors));
    AppendSmilEvent(alphaSequence, event.frame, compiled.clock,
                    FormatNumber(value.alpha * alphaScale));
  }
  for (const auto& segment : compiled.segments) {
    Color start = std::get<Color>(segment.startValue);
    Color end = std::get<Color>(segment.endValue);
    SmilGate gate = {};
    gate.start = segment.startFrame / compiled.clock.endFrame();
    gate.end = segment.endFrame / compiled.clock.endFrame();
    gate.startValue = FormatAnimatedColor(start, percentColors);
    gate.endValue = FormatAnimatedColor(end, percentColors);
    gate.kind = segment.kind;
    gate.spline = CompiledSpline(segment);
    gate.tickAligned = ReachableContentFrame(segment.startFrame, compiled.clock) &&
                       ReachableContentFrame(segment.endFrame, compiled.clock);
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
  MarkSourceKeySpanFromChannel(channel, compiled.clock, colorSequence);
  MarkSourceKeySpanFromChannel(channel, compiled.clock, alphaSequence);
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

struct RepeaterAlphaExpressionOps {
  SVGExpressionEvaluator* expression = nullptr;

  size_t constant(double value) const {
    return expression->Constant(value);
  }

  size_t add(size_t left, size_t right) const {
    return expression->Binary(SVGExpressionOperator::Add, left, right);
  }

  size_t subtract(size_t left, size_t right) const {
    return expression->Binary(SVGExpressionOperator::Subtract, left, right);
  }

  size_t multiply(size_t left, size_t right) const {
    return expression->Binary(SVGExpressionOperator::Multiply, left, right);
  }

  size_t divide(size_t left, size_t right) const {
    return expression->Binary(SVGExpressionOperator::Divide, left, right);
  }

  size_t ceil(size_t value) const {
    return expression->Unary(SVGExpressionOperator::Ceil, value);
  }

  size_t abs(size_t value) const {
    return expression->Unary(SVGExpressionOperator::Abs, value);
  }

  size_t select(size_t condition, size_t nonnegative, size_t negative) const {
    return expression->Select(condition, nonnegative, negative);
  }
};

bool RepeaterCopyAlphaValue(const Repeater* repeater, size_t copyIndex, double copies,
                            double offset, double startAlpha, double endAlpha, double* factor) {
  if (repeater == nullptr || factor == nullptr) {
    return false;
  }
  tgfx::evaluation::RepeaterCopyAlphaValues values = {};
  values.copies = copies;
  values.offset = offset;
  values.startAlpha = startAlpha;
  values.endAlpha = endAlpha;
  const auto result = tgfx::evaluation::EvaluateRepeaterCopyAlpha(values, copyIndex);
  if (result.state != tgfx::evaluation::RepeaterCopyState::Ready &&
      result.state != tgfx::evaluation::RepeaterCopyState::Absent) {
    return false;
  }
  *factor = result.alpha;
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

struct SVGAnimationWriter::LayerTransformPlan {
  const Layer* layer = nullptr;
  bool valid = false;
  bool exactTranslate = false;
  SmilSequence exactSequence = {};
  SmilTiming exactTiming = {};
  SVGTransformTrackPlan numeric = {};
};

SVGAnimationWriter::~SVGAnimationWriter() = default;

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

double SVGAnimationWriter::ToleranceForMetric(SVGErrorMetric metric) const {
  switch (metric) {
    case SVGErrorMetric::Scalar:
      return _budget.tolerance;
    case SVGErrorMetric::Position:
      return _positionTolerance;
    case SVGErrorMetric::Alpha:
      return _budget.alphaTolerance;
    case SVGErrorMetric::Color:
      return _budget.colorTolerance;
  }
  return 0;
}

bool SVGAnimationWriter::WriteCompiledTrack(XMLBuilder& out, const SVGCompiledTrack& track,
                                            const char* attributeName, const std::string& targetId,
                                            const char* transformType, bool replace) {
  const auto tolerance = ToleranceForMetric(track.metric);
  if (failed() || !std::isfinite(tolerance) || tolerance <= 0 || attributeName == nullptr ||
      (targetId.empty() && transformType == nullptr) || track.segments.empty() ||
      track.events.empty() ||
      !ValidCompiledIntervals(track.segments, track.certificates, track.clock.endFrame()) ||
      !ValidCompiledCertificates(track.certificates, track.segments.size(), tolerance)) {
    _budget.reject("invalid or unproved compiled SVG track");
    return false;
  }
  SmilSequence sequence = {};
  sequence.targetId = targetId;
  sequence.clockId = ClockIdentity(targetId, &_budget, &_clockIdPool);
  if (!SerializeCompiledValue(track.initialValue, attributeName, &sequence.initialValue) ||
      !SerializeCompiledValue(track.events.back().value, attributeName, &sequence.finalValue)) {
    _budget.reject("compiled SVG value requires an explicit numeric representation");
    return false;
  }
  double endFrame = track.clock.endFrame();
  for (const auto& source : track.events) {
    SmilEvent event = {};
    event.time = source.frame / endFrame;
    if (!SerializeCompiledValue(source.value, attributeName, &event.value)) {
      _budget.reject("compiled SVG event value serialization failed");
      return false;
    }
    if (ReachableContentFrame(source.frame, track.clock)) {
      event.tickAligned = true;
      sequence.events.push_back(std::move(event));
    }
  }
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
    gate.tickAligned = ReachableContentFrame(segment.startFrame, track.clock) &&
                       ReachableContentFrame(segment.endFrame, track.clock);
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
  if (transformType != nullptr && !timing.paused && timing.beginUs > 0 &&
      SequenceIsConstant(sequence)) {
    if (!WriteDelayedConstantTransform(out, attributeName, transformType, replace,
                                       sequence.initialValue, timing, sequence.targetId)) {
      _budget.reject("compiled SVG phase is missing its certified boundary");
      return false;
    }
    return !out.failed();
  }
  if (!WriteAnimateElement(out, &_budget, attributeName, transformType, replace, sequence, timing,
                           nullptr, nullptr, &_clockIdPool)) {
    _budget.reject("compiled SVG phase is missing its certified boundary");
    return false;
  }
  return !out.failed();
}

bool SVGAnimationWriter::WriteCompiledNumericTrack(
    XMLBuilder& out, const SVGCompiledNumericTrack& track, const char* attributeName,
    const std::string& targetId, NumericSerializer serialize, NumericParser parse, void* context,
    const char* transformType, bool replace) {
  const auto tolerance = ToleranceForMetric(track.metric);
  if (failed() || !std::isfinite(tolerance) || tolerance <= 0 || serialize == nullptr ||
      parse == nullptr || attributeName == nullptr ||
      (targetId.empty() && transformType == nullptr) || track.segments.empty() ||
      !ValidCompiledIntervals(track.segments, track.certificates, track.clock.endFrame()) ||
      !ValidCompiledCertificates(track.certificates, track.segments.size(), tolerance)) {
    _budget.reject("invalid or unproved compiled numeric SVG track");
    return false;
  }
  SmilSequence sequence = {};
  sequence.targetId = targetId;
  sequence.clockId = ClockIdentity(targetId, &_budget, &_clockIdPool);
  double initialError = 0;
  double finalError = 0;
  if (!SerializeNumericChecked(track.initialValue, serialize, parse, context,
                               &sequence.initialValue, &initialError) ||
      !SerializeNumericChecked(track.finalValue, serialize, parse, context, &sequence.finalValue,
                               &finalError) ||
      std::max(initialError, finalError) > tolerance) {
    _budget.reject("compiled numeric SVG initial or final serialization failed");
    return false;
  }
  double endFrame = track.clock.endFrame();
  for (const auto& source : track.events) {
    SmilEvent event = {};
    event.time = source.frame / endFrame;
    double error = 0;
    if (!SerializeNumericChecked(source.value, serialize, parse, context, &event.value, &error) ||
        error > tolerance) {
      _budget.reject("compiled numeric SVG event serialization failed");
      return false;
    }
    if (ReachableContentFrame(source.frame, track.clock)) {
      event.tickAligned = true;
      sequence.events.push_back(std::move(event));
    }
  }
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
            tolerance) {
      _budget.reject("compiled numeric SVG segment serialization failed");
      return false;
    }
    gate.kind = gate.startValue == gate.endValue ? SVGCompiledSegmentKind::Hold
                                                 : SVGCompiledSegmentKind::Linear;
    gate.tickAligned = ReachableContentFrame(segment.startFrame, track.clock) &&
                       ReachableContentFrame(segment.endFrame, track.clock);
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
  if (transformType != nullptr && !timing.paused && timing.beginUs > 0 &&
      SequenceIsConstant(sequence)) {
    if (!WriteDelayedConstantTransform(out, attributeName, transformType, replace,
                                       sequence.initialValue, timing, sequence.targetId)) {
      _budget.reject("compiled numeric SVG phase is missing its certified boundary");
      return false;
    }
    return !out.failed();
  }
  if (!WriteAnimateElement(out, &_budget, attributeName, transformType, replace, sequence, timing,
                           nullptr, nullptr, &_clockIdPool)) {
    _budget.reject("compiled numeric SVG phase is missing its certified boundary");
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
  _positionTolerance = positionTolerance;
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

void SVGAnimationWriter::SetLayerContext(const SVGDocumentLayerContext* layer) {
  _activeLayerSource = layer == nullptr ? nullptr : layer->source;
  _activeLayerPath = layer == nullptr ? std::string() : layer->layerPath;
  _activeLayerInstancePath = layer == nullptr ? std::string() : layer->instancePath;
  _activeLayerIsBindingTarget = layer == nullptr || layer->isBindingTarget;
}

bool SVGAnimationWriter::OwnsLayerContext(const Node* node) const {
  return node == _activeLayerSource && _activeLayerInstancePath == ActiveInstancePath();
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
  if (_plan == nullptr || (OwnsLayerContext(node) && !_activeLayerIsBindingTarget)) {
    return nullptr;
  }
  return _instancePaths.empty() ? _plan->Find(node, channelName)
                                : _plan->Find(_instancePaths.back(), node, channelName);
}

bool SVGAnimationWriter::ValidateOutput(const Node* node, const char* channelName,
                                        SVGChannelConsumer consumer,
                                        SVGChannelRepresentation representation) {
  const auto* binding = FindBinding(node, channelName);
  if (binding == nullptr) {
    return true;
  }
  auto descriptor = DescribeSVGChannel(node->nodeType(), channelName);
  std::string reason;
  if (!ValidateAnimationChannel(node, binding->channel, &reason)) {
    _budget.reject("channel '" + std::string(channelName) + "' input: " + reason);
    return false;
  }
  if (!ValidateSVGChannelOutput(descriptor, consumer, representation, binding->channel->valueType(),
                                &reason)) {
    RejectTrack("channel '" + std::string(channelName) + "' output: " + reason, node);
    return false;
  }
  return true;
}

const std::vector<SVGAnimationBinding>* SVGAnimationWriter::BindingsFor(const Node* node) const {
  if (node == nullptr) {
    return nullptr;
  }
  if (_plan == nullptr || (OwnsLayerContext(node) && !_activeLayerIsBindingTarget)) {
    return nullptr;
  }
  return _instancePaths.empty() ? _plan->BindingsFor(node)
                                : _plan->BindingsFor(_instancePaths.back(), node);
}

size_t SVGAnimationWriter::MaxSamplesForTrack() const {
  return _maxSamplesPerTrack;
}

bool SVGAnimationWriter::HasVisibilityAnimation(const Node* node) const {
  return _plan != nullptr && (!OwnsLayerContext(node) || _activeLayerIsBindingTarget) &&
         _plan->HasVisibilityAnimation(ActiveInstancePath(), node);
}

bool SVGAnimationWriter::HasTransformAnimation(const Node* node) const {
  return _plan != nullptr && node != nullptr &&
         (!OwnsLayerContext(node) || _activeLayerIsBindingTarget) &&
         _plan->HasTransformAnimation(ActiveInstancePath(), node);
}

bool SVGAnimationWriter::HasAlphaAnimation(const Node* node) const {
  return _plan != nullptr && (!OwnsLayerContext(node) || _activeLayerIsBindingTarget) &&
         _plan->HasAlphaAnimation(ActiveInstancePath(), node);
}

void SVGAnimationWriter::AddWarning(std::string message) const {
  if (_warnings != nullptr) {
    _warnings->push_back(std::move(message));
  }
}

void SVGAnimationWriter::RejectTrack(const std::string& message, const Node* source) {
  RejectTrack(message, source, nullptr);
}

void SVGAnimationWriter::RejectTrack(const std::string& message, const Node* source,
                                     const char* channelName) {
  AddWarning(message);
  if (_diagnostics != nullptr) {
    SVGDiagnostic diagnostic = {};
    diagnostic.reasonCode = "animation-rejected";
    diagnostic.instancePath = _instancePaths.empty() ? "root" : _instancePaths.back();
    diagnostic.nodeId = source == nullptr ? "" : source->id;
    diagnostic.sourceLine = source == nullptr ? -1 : source->sourceLine;
    diagnostic.channelOrOutput = channelName == nullptr ? "" : channelName;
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

void SVGAnimationWriter::RejectFatalTrack(const std::string& message, const char* reasonCode,
                                          const Node* source) {
  AddWarning(message);
  if (_diagnostics != nullptr) {
    SVGDiagnostic diagnostic = {};
    diagnostic.reasonCode = reasonCode;
    diagnostic.instancePath = _instancePaths.empty() ? "root" : _instancePaths.back();
    diagnostic.nodeId = source == nullptr ? "" : source->id;
    diagnostic.sourceLine = source == nullptr ? -1 : source->sourceLine;
    diagnostic.message = message;
    diagnostic.action = SVGDiagnosticAction::Rejected;
    diagnostic.stateSource = "template-static";
    diagnostic.outputClass = "none";
    _diagnostics->push_back(std::move(diagnostic));
  }
  _budget.reject(message);
}

bool SVGAnimationWriter::HasLayerAnimates(const Layer* layer) const {
  return _plan != nullptr && BindingsFor(layer) != nullptr;
}

bool SVGAnimationWriter::HasPainterAnimates(const Fill* fill, const Stroke* stroke) const {
  if (_plan == nullptr) {
    return false;
  }
  if (BindingsFor(fill) != nullptr ||
      (fill != nullptr && FindBinding(fill->color, "color") != nullptr)) {
    return true;
  }
  if (stroke == nullptr) {
    return false;
  }
  bool suppressWidth = false;
  if (FindBinding(stroke, "width") != nullptr) {
    const auto widthChange = ClassifyStrokeDashWidth(stroke);
    suppressWidth = widthChange == SVGStrokeDashWidthChange::FixedUnsupported;
    if (widthChange == SVGStrokeDashWidthChange::AdaptiveConflict) {
      tgfx::evaluation::DashPatternResult templateResult =
          tgfx::evaluation::DashPatternResult::Invalid;
      tgfx::evaluation::DashPattern templatePattern = {};
      suppressWidth =
          ResolveStrokeDashState(stroke, stroke->width, &templateResult, &templatePattern) &&
          !(templateResult == tgfx::evaluation::DashPatternResult::Pattern &&
            templatePattern.mode == tgfx::evaluation::DashMode::Adaptive);
    }
  }
  const auto* bindings = BindingsFor(stroke);
  if (bindings != nullptr) {
    if (!suppressWidth) {
      return true;
    }
    for (const auto& binding : *bindings) {
      if (binding.channel != nullptr && binding.channel->name != "width") {
        return true;
      }
    }
  }
  return FindBinding(stroke->color, "color") != nullptr;
}

SVGStrokeDashWidthChange SVGAnimationWriter::ClassifyStrokeDashWidth(const Stroke* stroke) const {
  if (stroke == nullptr || _plan == nullptr || stroke->dashes.empty() ||
      stroke->cap != LineCap::Square) {
    return SVGStrokeDashWidthChange::None;
  }
  const auto* binding = FindBinding(stroke, "width");
  if (binding == nullptr || binding->channel == nullptr || binding->animation == nullptr) {
    return SVGStrokeDashWidthChange::None;
  }
  tgfx::evaluation::DashPatternResult templateResult = tgfx::evaluation::DashPatternResult::Invalid;
  tgfx::evaluation::DashPattern templatePattern = {};
  if (!ResolveStrokeDashState(stroke, stroke->width, &templateResult, &templatePattern) ||
      templateResult == tgfx::evaluation::DashPatternResult::NoDash) {
    return SVGStrokeDashWidthChange::None;
  }
  SVGInterval range = {};
  if (!ChannelValueRange(stroke, "width", &range) || !std::isfinite(range.low) ||
      !std::isfinite(range.high)) {
    return stroke->dashAdaptive ? SVGStrokeDashWidthChange::AdaptiveConflict
                                : SVGStrokeDashWidthChange::FixedUnsupported;
  }
  tgfx::evaluation::DashPatternResult lowResult = tgfx::evaluation::DashPatternResult::Invalid;
  tgfx::evaluation::DashPattern lowPattern = {};
  tgfx::evaluation::DashPatternResult highResult = tgfx::evaluation::DashPatternResult::Invalid;
  tgfx::evaluation::DashPattern highPattern = {};
  if (!ResolveStrokeDashState(stroke, static_cast<float>(range.low), &lowResult, &lowPattern) ||
      !ResolveStrokeDashState(stroke, static_cast<float>(range.high), &highResult, &highPattern)) {
    return stroke->dashAdaptive ? SVGStrokeDashWidthChange::AdaptiveConflict
                                : SVGStrokeDashWidthChange::FixedUnsupported;
  }
  if (SameStrokeDashState(templateResult, templatePattern, lowResult, lowPattern) &&
      SameStrokeDashState(templateResult, templatePattern, highResult, highPattern)) {
    return SVGStrokeDashWidthChange::None;
  }
  if (stroke->dashAdaptive) {
    return SVGStrokeDashWidthChange::AdaptiveConflict;
  }
  SmilSequence sequence = {};
  SmilTiming timing = {};
  if (!BuildFixedStrokeDashSequence(this, stroke, binding, &sequence, &timing)) {
    return SVGStrokeDashWidthChange::FixedUnsupported;
  }
  return SVGStrokeDashWidthChange::FixedNative;
}

bool SVGAnimationWriter::HasImagePatternAnimates(const Node* pattern) const {
  if (_plan == nullptr || pattern == nullptr || pattern->nodeType() != NodeType::ImagePattern) {
    return false;
  }
  auto* binding = FindBinding(pattern, "image");
  return binding != nullptr && binding->channel->valueType() == ChannelValueType::ImageRef;
}

bool SVGAnimationWriter::ResolveImageReference(
    const SVGAnimationBinding& binding, const ImageRef& reference,
    std::unordered_map<std::string, std::string>* dictionary, std::string* href) {
  if (dictionary == nullptr || href == nullptr) {
    return false;
  }
  if (reference.id.empty()) {
    RejectFatalTrack("ImageRef keyframe has an empty resource id.", "resource-failed");
    return false;
  }
  auto found = dictionary->find(reference.id);
  if (found != dictionary->end()) {
    *href = found->second;
    return true;
  }
  const Node* resource =
      binding.contextDoc == nullptr ? nullptr : binding.contextDoc->findNode(reference.id);
  if (resource == nullptr || resource->nodeType() != NodeType::Image) {
    RejectFatalTrack("ImageRef '" + reference.id + "' does not identify an Image resource.",
                     "resource-failed");
    return false;
  }
  if (_imageHrefResolver == nullptr) {
    RejectFatalTrack("ImageRef dictionary has no image resource resolver.", "resource-failed");
    return false;
  }
  std::string reason;
  std::string resolved;
  if (!_imageHrefResolver(static_cast<const Image*>(resource), &resolved, &reason,
                          _imageHrefContext) ||
      resolved.empty()) {
    RejectFatalTrack("ImageRef '" + reference.id +
                         "' cannot be encoded: " + (reason.empty() ? "no image bytes" : reason),
                     "resource-failed");
    return false;
  }
  dictionary->emplace(reference.id, resolved);
  *href = std::move(resolved);
  return true;
}

bool SVGAnimationWriter::WriteImagePatternAnimates(XMLBuilder& out, const ImagePattern* pattern) {
  if (!HasImagePatternAnimates(pattern)) {
    return false;
  }
  if (!ValidateOutput(pattern, "image", SVGChannelConsumer::ImageDictionary,
                      SVGChannelRepresentation::SampledData)) {
    return false;
  }
  auto* binding = FindBinding(pattern, "image");
  SmilTiming timing;
  if (!ResolveTiming(*binding, &timing)) {
    RejectFatalTrack("ImageRef track has an invalid content clock.", "animation-rejected", pattern);
    return false;
  }
  SVGCompiledTrack compiled = {};
  if (!SVGTrackCompiler::Compile(binding->channel, SVGTrackCompiler::Clock(*binding), &_budget,
                                 &compiled)) {
    return false;
  }
  double endFrame = compiled.clock.endFrame();
  if (compiled.segments.empty() || compiled.events.empty() || !std::isfinite(endFrame) ||
      endFrame <= 0) {
    RejectFatalTrack("ImageRef track has no finite typed event sequence.", "animation-rejected",
                     pattern);
    return false;
  }
  std::unordered_map<std::string, std::string> dictionary;
  const auto* initialReference = std::get_if<ImageRef>(&compiled.initialValue);
  std::string initialHref;
  if (initialReference == nullptr ||
      !ResolveImageReference(*binding, *initialReference, &dictionary, &initialHref)) {
    if (initialReference == nullptr) {
      RejectFatalTrack("ImageRef track has no initial image resource.", "animation-rejected",
                       pattern);
    }
    return false;
  }
  for (const auto& segment : compiled.segments) {
    if (segment.kind != SVGCompiledSegmentKind::Hold) {
      RejectFatalTrack("ImageRef track is not a discrete resource sequence.", "animation-rejected",
                       pattern);
      return false;
    }
    const auto* startReference = std::get_if<ImageRef>(&segment.startValue);
    const auto* endReference = std::get_if<ImageRef>(&segment.endValue);
    std::string ignored;
    if (startReference == nullptr || endReference == nullptr ||
        !ResolveImageReference(*binding, *startReference, &dictionary, &ignored) ||
        !ResolveImageReference(*binding, *endReference, &dictionary, &ignored)) {
      if (startReference == nullptr || endReference == nullptr) {
        RejectFatalTrack("ImageRef segment payload is not a typed image resource.",
                         "animation-rejected", pattern);
      }
      return false;
    }
  }
  SmilSequence sequence = {};
  sequence.clockId = ClockIdentity({}, &_budget, &_clockIdPool);
  for (const auto& segment : compiled.segments) {
    const auto* reference = std::get_if<ImageRef>(&segment.startValue);
    if (reference == nullptr) {
      RejectFatalTrack("ImageRef segment payload is not a typed image resource.",
                       "animation-rejected", pattern);
      return false;
    }
    std::string href;
    if (!ResolveImageReference(*binding, *reference, &dictionary, &href)) {
      return false;
    }
    SmilGate gate = {};
    gate.start = segment.startFrame / endFrame;
    gate.end = segment.endFrame / endFrame;
    gate.startValue = href;
    gate.endValue = std::move(href);
    gate.kind = SVGCompiledSegmentKind::Hold;
    gate.tickAligned = ReachableContentFrame(segment.startFrame, compiled.clock) &&
                       ReachableContentFrame(segment.endFrame, compiled.clock);
    sequence.gates.push_back(std::move(gate));
  }
  if (timing.mirror && !timing.paused) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2;
  }
  if (timing.paused) {
    WriteGateSet(out, "href", initialHref, "0s", "", true);
    return !out.failed();
  }
  if (timing.phase != 0 || timing.repeatStartSeconds > 0) {
    RejectFatalTrack("ImageRef track clock cannot preserve its discrete resource boundaries.",
                     "animation-rejected", pattern);
    return false;
  }
  // Data URIs contain semicolons, so they cannot be joined into a SMIL values list. Each distinct
  // resource is therefore applied by an explicit set at the same discrete event boundary.
  if (!timing.repeatIndefinite) {
    if (timing.beginUs > 0) {
      WriteGateSet(out, "href", initialHref, "0s", FormatMicroseconds(timing.beginUs), true);
    }
    for (const auto& gate : sequence.gates) {
      int64_t startUs = timing.beginUs + SequenceTimeUs(gate.start, timing);
      int64_t endUs = timing.beginUs + SequenceTimeUs(gate.end, timing);
      WriteGateSet(out, "href", gate.startValue, FormatMicroseconds(startUs),
                   FormatMicroseconds(endUs - startUs), true);
    }
    return !out.failed();
  }
  out.openElement("animate");
  out.addAttribute("id", sequence.clockId);
  out.addAttribute("attributeName", "opacity");
  out.addAttribute("values", "1;1");
  std::string clockBegin = timing.begin.empty() ? "0s" : timing.begin;
  clockBegin += ";" + sequence.clockId + ".end";
  out.addAttribute("begin", clockBegin);
  out.addRequiredAttribute("dur", FormatMicroseconds(timing.durationUs).c_str());
  out.addAttribute("repeatCount", "indefinite");
  out.addAttribute("fill", "freeze");
  out.closeElementSelfClosing();
  for (const auto& gate : sequence.gates) {
    int64_t startUs = SequenceTimeUs(gate.start, timing);
    int64_t endUs = SequenceTimeUs(gate.end, timing);
    WriteGateSet(out, "href", gate.startValue,
                 sequence.clockId + ".begin+" + FormatMicroseconds(startUs),
                 FormatMicroseconds(endUs - startUs), false);
  }
  return !out.failed();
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
                            &_budget, &sequence, &_clockIdPool)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, attributeName, nullptr, false, sequence, timing,
                             nullptr, nullptr, &_clockIdPool);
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

bool BuildCompiledNumericSequence(const SVGCompiledNumericTrack& compiled, SVGTrackBudget* budget,
                                  SmilSequence* sequence, SVGClockIdPool* clockIds) {
  const auto& clock = compiled.clock;
  sequence->initialValue = FormatNumericValue(compiled.initialValue);
  sequence->finalValue = FormatNumericValue(compiled.finalValue);
  sequence->clockId = ClockIdentity({}, budget, clockIds);
  for (const auto& event : compiled.events) {
    AppendSmilEvent(sequence, event.frame, clock, FormatNumericValue(event.value));
  }
  for (const auto& segment : compiled.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / clock.endFrame();
    gate.end = segment.endFrame / clock.endFrame();
    gate.startValue = FormatNumericValue(segment.startValue);
    gate.endValue = FormatNumericValue(segment.endValue);
    gate.kind = gate.startValue == gate.endValue ? SVGCompiledSegmentKind::Hold
                                                 : SVGCompiledSegmentKind::Linear;
    gate.tickAligned = ReachableContentFrame(segment.startFrame, compiled.clock) &&
                       ReachableContentFrame(segment.endFrame, compiled.clock);
    sequence->gates.push_back(gate);
    sequence->values.push_back(gate.startValue);
    sequence->keyTimes.push_back(gate.start);
  }
  sequence->values.push_back(sequence->finalValue);
  sequence->keyTimes.push_back(1);
  return true;
}

bool BuildNumericSequence(const SVGNumericTrackEvaluator& evaluator,
                          const std::vector<const Channel*>& channels, const SVGTrackClock& clock,
                          SVGTrackBudget* budget, SmilSequence* sequence,
                          SVGClockIdPool* clockIds) {
  SVGCompiledNumericTrack compiled = {};
  if (!SVGTrackCompiler::CompileLinear(evaluator, channels, clock, budget, &compiled) ||
      !BuildCompiledNumericSequence(compiled, budget, sequence, clockIds)) {
    return false;
  }
  if (channels.size() == 1) {
    MarkSourceKeySpanFromChannel(channels.front(), clock, sequence);
  }
  return true;
}

bool WriteExpressionAttribute(XMLBuilder& out, const SVGExpressionEvaluator& evaluator,
                              SVGTrackBudget* budget, const char* attributeName,
                              const char* transformType = nullptr, bool replace = false,
                              SVGClockIdPool* clockIds = nullptr, bool preferGated = false) {
  SVGCompiledNumericTrack compiled = {};
  SmilSequence sequence = {};
  SmilTiming timing = {};
  if (!SVGTrackCompiler::CompileExpression(evaluator, budget, &compiled) ||
      !BuildCompiledNumericSequence(compiled, budget, &sequence, clockIds) ||
      !ResolveTiming(compiled.clock, &timing)) {
    budget->reject("derived attribute could not resolve its complete source clocks");
    return false;
  }
  sequence.preferGated = preferGated;
  return WriteAnimateElement(out, budget, attributeName, transformType, replace, sequence, timing,
                             nullptr, nullptr, clockIds);
}

struct ContinuousRepeaterCopyAlpha {
  const TypedChannel<float>* channel = nullptr;
  SmilTiming timing = {};
  double endFrame = 0;
  double offset = 0;
  double alpha = 1;
};

enum class ContinuousTrackResult { Ready, Unsupported, Failed };

// A static equal alpha ramp cancels the ceil count denominator, so each copy's opacity is
// alpha * clamp(copies - copyIndex, 0, 1), which is continuous for non-negative linear copies.
bool ResolveContinuousRepeaterCopyAlpha(const SVGAnimationWriter& writer, const Repeater* repeater,
                                        ContinuousRepeaterCopyAlpha* result) {
  if (result == nullptr || repeater == nullptr || !writer.HasRepeaterCopiesAnimates(repeater)) {
    return false;
  }
  if (!std::isfinite(repeater->startAlpha) || !std::isfinite(repeater->endAlpha) ||
      repeater->startAlpha != repeater->endAlpha || repeater->startAlpha < 0 ||
      repeater->startAlpha > 1 || !std::isfinite(repeater->copies) ||
      !std::isfinite(repeater->offset)) {
    return false;
  }
  if (writer.FindBinding(repeater, "offset") != nullptr ||
      writer.FindBinding(repeater, "startAlpha") != nullptr ||
      writer.FindBinding(repeater, "endAlpha") != nullptr) {
    return false;
  }
  auto* bindings = writer.BindingsFor(repeater);
  if (bindings == nullptr || bindings->size() != 1) {
    return false;
  }
  const auto& binding = bindings->front();
  if (binding.channel == nullptr || binding.channel->name != "copies" ||
      binding.channel->valueType() != ChannelValueType::Float || binding.animation == nullptr) {
    return false;
  }
  const auto* channel = static_cast<const TypedChannel<float>*>(binding.channel);
  const auto& keys = channel->keyframes;
  if (keys.size() < 2) {
    return false;
  }
  for (size_t i = 0; i < keys.size(); ++i) {
    double time = static_cast<double>(keys[i].time);
    if (!std::isfinite(time) || (i > 0 && keys[i].time <= keys[i - 1].time) ||
        !std::isfinite(keys[i].value) || keys[i].value < 0 ||
        static_cast<double>(keys[i].value) > static_cast<double>(INT32_MAX) ||
        (i + 1 < keys.size() && keys[i].interpolation != KeyframeInterpolationType::Linear)) {
      return false;
    }
  }
  SVGTrackClock clock = SVGTrackCompiler::Clock(binding);
  SmilTiming timing = {};
  if (!ResolveTiming(clock, &timing) || timing.paused || timing.mirror || timing.repeatIndefinite ||
      timing.phase != 0 || timing.repeatStartSeconds != 0 || timing.repeatStartUs != 0 ||
      timing.beginUs != 0 || !timing.begin.empty() || timing.durationUs <= 0 ||
      !std::isfinite(timing.durationSeconds) || timing.durationSeconds <= 0 ||
      !std::isfinite(clock.frameRate) || clock.frameRate <= 0) {
    return false;
  }
  double endFrame = clock.endFrame();
  if (!std::isfinite(endFrame) || endFrame <= 0) {
    return false;
  }
  result->channel = channel;
  result->timing = timing;
  result->endFrame = endFrame;
  result->offset = static_cast<double>(repeater->offset);
  result->alpha = static_cast<double>(repeater->startAlpha);
  return true;
}

bool ReadContinuousCopies(const Channel* channel, double frame, double* value) {
  auto evaluated = SVGTrackCompiler::Evaluate(channel, frame);
  const auto* number = std::get_if<float>(&evaluated);
  if (number == nullptr || !std::isfinite(*number) || *number < 0) {
    return false;
  }
  *value = *number;
  return true;
}

ContinuousTrackResult BuildContinuousRepeaterCopyAlphaTrack(
    const ContinuousRepeaterCopyAlpha& source, size_t copyIndex, SVGTrackBudget* budget,
    std::vector<double>* keyTimes, std::vector<double>* factors) {
  if (source.channel == nullptr || budget == nullptr || keyTimes == nullptr || factors == nullptr ||
      !std::isfinite(source.endFrame) || source.endFrame <= 0 ||
      copyIndex > static_cast<size_t>(INT32_MAX)) {
    return ContinuousTrackResult::Unsupported;
  }
  const auto& keys = source.channel->keyframes;
  std::vector<double> domainFrames = {0};
  for (const auto& key : keys) {
    double frame = static_cast<double>(key.time);
    if (!std::isfinite(frame)) {
      return ContinuousTrackResult::Unsupported;
    }
    if (frame <= 0 || frame >= source.endFrame) {
      continue;
    }
    if (frame <= domainFrames.back() || domainFrames.size() >= budget->maxSamplesPerTrack) {
      if (frame <= domainFrames.back()) {
        return ContinuousTrackResult::Unsupported;
      }
      budget->reject("repeater copy alpha track exceeded the output sample budget");
      return ContinuousTrackResult::Failed;
    }
    domainFrames.push_back(frame);
  }
  if (source.endFrame <= domainFrames.back() || domainFrames.size() >= budget->maxSamplesPerTrack) {
    budget->reject("repeater copy alpha track exceeded the output sample budget");
    return ContinuousTrackResult::Failed;
  }
  domainFrames.push_back(source.endFrame);
  double indexValue = static_cast<double>(copyIndex);
  std::vector<double> frames = {0};
  for (size_t segment = 0; segment + 1 < domainFrames.size(); ++segment) {
    double start = domainFrames[segment];
    double end = domainFrames[segment + 1];
    double startCopies = 0;
    double endCopies = 0;
    if (!ReadContinuousCopies(source.channel, start, &startCopies) ||
        !ReadContinuousCopies(source.channel, end, &endCopies)) {
      return ContinuousTrackResult::Unsupported;
    }
    const double targets[2] = {indexValue, indexValue + 1.0};
    double crossings[2] = {};
    size_t crossingCount = 0;
    for (double target : targets) {
      if (!((startCopies < target && target < endCopies) ||
            (endCopies < target && target < startCopies))) {
        continue;
      }
      double crossing = start + (end - start) * (target - startCopies) / (endCopies - startCopies);
      if (!std::isfinite(crossing) || !(crossing > start && crossing < end)) {
        return ContinuousTrackResult::Unsupported;
      }
      crossings[crossingCount++] = crossing;
    }
    if (crossingCount == 2 && crossings[1] < crossings[0]) {
      std::swap(crossings[0], crossings[1]);
    }
    for (size_t i = 0; i < crossingCount; ++i) {
      double crossing = crossings[i];
      if (crossing <= frames.back()) {
        return ContinuousTrackResult::Unsupported;
      }
      if (frames.size() >= budget->maxSamplesPerTrack) {
        budget->reject("repeater copy alpha track exceeded the output sample budget");
        return ContinuousTrackResult::Failed;
      }
      frames.push_back(crossing);
    }
    if (end <= frames.back()) {
      return ContinuousTrackResult::Unsupported;
    }
    if (frames.size() >= budget->maxSamplesPerTrack) {
      budget->reject("repeater copy alpha track exceeded the output sample budget");
      return ContinuousTrackResult::Failed;
    }
    frames.push_back(end);
  }
  keyTimes->clear();
  factors->clear();
  keyTimes->reserve(frames.size());
  factors->reserve(frames.size());
  for (double frame : frames) {
    double copies = 0;
    if (!ReadContinuousCopies(source.channel, frame, &copies)) {
      return ContinuousTrackResult::Unsupported;
    }
    tgfx::evaluation::RepeaterCopyAlphaValues alphaValues = {};
    alphaValues.copies = copies;
    alphaValues.offset = source.offset;
    alphaValues.startAlpha = source.alpha;
    alphaValues.endAlpha = source.alpha;
    const auto alpha = tgfx::evaluation::EvaluateRepeaterCopyAlpha(alphaValues, copyIndex);
    if (alpha.state != tgfx::evaluation::RepeaterCopyState::Ready &&
        alpha.state != tgfx::evaluation::RepeaterCopyState::Absent) {
      return ContinuousTrackResult::Unsupported;
    }
    double factor = alpha.alpha;
    double keyTime = frame / source.endFrame;
    if (!std::isfinite(factor) || factor < 0 || factor > 1 || !std::isfinite(keyTime) ||
        keyTime < 0 || keyTime > 1 || (!keyTimes->empty() && !(keyTime > keyTimes->back()))) {
      return ContinuousTrackResult::Unsupported;
    }
    keyTimes->push_back(keyTime);
    factors->push_back(factor);
  }
  if (keyTimes->empty() || keyTimes->front() != 0 || keyTimes->back() != 1) {
    return ContinuousTrackResult::Unsupported;
  }
  return ContinuousTrackResult::Ready;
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
                          SmilSequence* sequence, SVGClockIdPool* clockIds) {
  TrackTolerance tolerance(budget, budget->alphaTolerance);
  ProductTrackEvaluator evaluator = {};
  evaluator.factors = factors;
  evaluator.scale = scale;
  std::vector<const Channel*> channels;
  for (const auto& factor : factors) {
    channels.push_back(factor.channel);
  }
  return BuildNumericSequence(evaluator, channels, clock, budget, sequence, clockIds);
}

// Emits one scalar attribute track from a channel that may be null (static value only).
bool WriteScalarTrack(XMLBuilder& out, const Channel* channel, float staticValue,
                      const SVGTrackClock& clock, SmilTiming timing, const char* attributeName,
                      SVGTrackBudget* budget, SVGClockIdPool* clockIds) {
  if (channel == nullptr) {
    WriteGateSet(out, attributeName, FormatNumber(staticValue), "0s", "", true);
    return true;
  }
  SmilSequence sequence;
  if (!BuildFloatSequence(channel, clock, 1, std::numeric_limits<float>::lowest(),
                          std::numeric_limits<float>::max(), &sequence, budget, timing.initialFrame,
                          clockIds)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, budget, attributeName, nullptr, false, sequence, timing, nullptr,
                             nullptr, clockIds);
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

bool SVGAnimationWriter::ChannelValueRange(const Channel* channel, double duration,
                                           SVGInterval* range) {
  if (channel == nullptr || range == nullptr || channel->valueType() != ChannelValueType::Float ||
      !std::isfinite(duration) || duration < 0) {
    return false;
  }
  if (duration == 0) {
    auto value = SVGTrackCompiler::Evaluate(channel, 0.0);
    const auto* number = std::get_if<float>(&value);
    if (number == nullptr || !std::isfinite(*number)) {
      return false;
    }
    *range = {*number, *number};
    return true;
  }
  std::vector<double> frames = {};
  if (!SVGTrackCompiler::CollectFrames(channel, duration, &frames) || frames.empty()) {
    return false;
  }
  if (frames.size() == 1) {
    auto value = SVGTrackCompiler::Evaluate(channel, frames.front());
    const auto* number = std::get_if<float>(&value);
    if (number == nullptr || !std::isfinite(*number)) {
      return false;
    }
    *range = {*number, *number};
    return true;
  }
  double low = std::numeric_limits<double>::infinity();
  double high = -std::numeric_limits<double>::infinity();
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    std::vector<SVGInterval> intervals = {};
    if (!SVGTrackCompiler::Range(channel, frames[i], frames[i + 1], &intervals) ||
        intervals.empty()) {
      return false;
    }
    for (const auto& interval : intervals) {
      if (!std::isfinite(interval.low) || !std::isfinite(interval.high) ||
          interval.high < interval.low) {
        return false;
      }
      low = std::min(low, interval.low);
      high = std::max(high, interval.high);
    }
  }
  if (!std::isfinite(low) || !std::isfinite(high)) {
    return false;
  }
  *range = {low, high};
  return true;
}

bool SVGAnimationWriter::ChannelValueRange(const Node* node, const char* channelName,
                                           SVGInterval* range) const {
  if (_plan == nullptr || node == nullptr || channelName == nullptr || range == nullptr) {
    return false;
  }
  auto* binding = FindBinding(node, channelName);
  if (binding == nullptr || binding->channel == nullptr || binding->animation == nullptr) {
    return false;
  }
  return SVGAnimationWriter::ChannelValueRange(
      binding->channel, static_cast<double>(binding->animation->duration), range);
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
  if (!ValidateOutput(node, "blurX", SVGChannelConsumer::Filter,
                      SVGChannelRepresentation::Attribute) ||
      !ValidateOutput(node, "blurY", SVGChannelConsumer::Filter,
                      SVGChannelRepresentation::Attribute)) {
    return false;
  }
  SVGExpressionEvaluator expression;
  size_t x = xBinding != nullptr ? expression.Keyframe(*xBinding)
                                 : expression.Constant(StaticNodeFloat(node, "blurX"));
  size_t y = yBinding != nullptr ? expression.Keyframe(*yBinding)
                                 : expression.Constant(StaticNodeFloat(node, "blurY"));
  x = expression.Binary(SVGExpressionOperator::Max, x, expression.Constant(0));
  y = expression.Binary(SVGExpressionOperator::Max, y, expression.Constant(0));
  expression.Outputs({x, y});
  return WriteExpressionAttribute(out, expression, &_budget, "stdDeviation", nullptr, false,
                                  &_clockIdPool);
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
  bool wrote = false;
  const SVGAnimationBinding* bindings[] = {xBinding, yBinding};
  const char* names[] = {"offsetX", "offsetY"};
  const char* attributes[] = {"dx", "dy"};
  if (!ValidateOutput(node, "offsetX", SVGChannelConsumer::Filter,
                      SVGChannelRepresentation::Attribute) ||
      !ValidateOutput(node, "offsetY", SVGChannelConsumer::Filter,
                      SVGChannelRepresentation::Attribute)) {
    return false;
  }
  for (size_t i = 0; i < 2; ++i) {
    const auto* binding = bindings[i];
    if (binding == nullptr) {
      continue;
    }
    SmilTiming timing;
    if (!ResolveTiming(*binding, &timing)) {
      RejectTrack("filter offset animation has an invalid source clock.", node);
      return false;
    }
    if (!WriteScalarTrack(out, binding->channel, StaticNodeFloat(node, names[i]),
                          SVGTrackCompiler::Clock(*binding), timing, attributes[i], &_budget,
                          &_clockIdPool)) {
      RejectTrack("filter offset track emission failed.", node);
      return false;
    }
    wrote = true;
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
  if (binding == nullptr) {
    return false;
  }
  if (!ValidateOutput(node, channelName, SVGChannelConsumer::Filter,
                      SVGChannelRepresentation::Attribute)) {
    return false;
  }
  SmilTiming timing;
  if (!ResolveTiming(*binding, &timing)) {
    return false;
  }
  SmilSequence colorSequence;
  SmilSequence alphaSequence;
  if (!BuildColorSequences(binding->channel, SVGTrackCompiler::Clock(*binding), 1.0f,
                           &colorSequence, &alphaSequence, &_budget, timing.initialFrame,
                           &_clockIdPool)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&colorSequence);
    ApplyPingPong(&alphaSequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "flood-color", nullptr, false, colorSequence, timing,
                             nullptr, nullptr, &_clockIdPool) &&
         WriteAnimateElement(out, &_budget, "flood-opacity", nullptr, false, alphaSequence, timing,
                             nullptr, nullptr, &_clockIdPool);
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
  const char* names[] = {"copies", "offset", "startAlpha", "endAlpha"};
  double values[] = {repeater->copies, repeater->offset, repeater->startAlpha, repeater->endAlpha};
  for (size_t i = 0; i < 4; ++i) {
    const auto* binding = FindBinding(repeater, names[i]);
    if (binding != nullptr) {
      values[i] =
          EvaluateChannelFloat(binding->channel, SVGTrackCompiler::Clock(*binding).contentFrame(0));
    }
  }
  double factor = 1.0;
  if (!RepeaterCopyAlphaValue(repeater, copyIndex, values[0], values[1], values[2], values[3],
                              &factor)) {
    return 1.0f;
  }
  return static_cast<float>(factor);
}

bool SVGAnimationWriter::BuildRepeaterAlphaExpression(const Repeater* repeater, size_t copyIndex,
                                                      SVGExpressionEvaluator* expression,
                                                      size_t* value) {
  if (repeater == nullptr || expression == nullptr || value == nullptr || copyIndex > INT32_MAX) {
    _budget.reject("copy alpha requires a finite source copy and output expression");
    return false;
  }
  auto& model = *expression;
  const char* names[] = {"copies", "offset", "startAlpha", "endAlpha"};
  const double defaults[] = {repeater->copies, repeater->offset, repeater->startAlpha,
                             repeater->endAlpha};
  size_t values[4] = {};
  for (size_t i = 0; i < 4; ++i) {
    if (!ValidateOutput(repeater, names[i], SVGChannelConsumer::Geometry,
                        SVGChannelRepresentation::SampledData)) {
      return false;
    }
    const auto* binding = FindBinding(repeater, names[i]);
    values[i] = binding == nullptr ? model.Constant(defaults[i]) : model.Keyframe(*binding);
  }
  RepeaterAlphaExpressionOps ops = {&model};
  *value = tgfx::evaluation::BuildRepeaterCopyAlphaFormula(&ops, values[0], values[1], values[2],
                                                           values[3], copyIndex);
  return true;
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
  const bool enabled[] = {hasFill, hasStroke};
  const double bases[] = {fillBaseAlpha, strokeBaseAlpha};
  const char* attributes[] = {"fill-opacity", "stroke-opacity"};
  ContinuousRepeaterCopyAlpha continuous = {};
  bool useContinuous = ResolveContinuousRepeaterCopyAlpha(*this, repeater, &continuous);
  if (useContinuous) {
    for (size_t i = 0; i < 2; ++i) {
      if (enabled[i] && (!std::isfinite(bases[i]) || bases[i] < 0 || bases[i] > 1)) {
        useContinuous = false;
      }
    }
  }
  std::vector<double> continuousKeyTimes = {};
  std::vector<double> continuousFactors = {};
  if (useContinuous && !ValidateOutput(repeater, "copies", SVGChannelConsumer::Geometry,
                                       SVGChannelRepresentation::SampledData)) {
    return false;
  }
  if (useContinuous) {
    auto built = BuildContinuousRepeaterCopyAlphaTrack(continuous, copyIndex, &_budget,
                                                       &continuousKeyTimes, &continuousFactors);
    if (built == ContinuousTrackResult::Failed) {
      return false;
    }
    useContinuous = built == ContinuousTrackResult::Ready;
  }
  if (useContinuous) {
    bool wrote = false;
    for (size_t i = 0; i < 2; ++i) {
      if (!enabled[i]) {
        continue;
      }
      std::vector<std::string> values = {};
      values.reserve(continuousFactors.size());
      for (double factor : continuousFactors) {
        double value = factor * bases[i];
        if (!std::isfinite(value) || value < 0 || value > 1) {
          _budget.reject("continuous repeater copy opacity exceeded the normalized alpha range");
          return false;
        }
        values.push_back(FormatNumber(value));
      }
      if (!_budget.reserve(values.size(), 0)) {
        return false;
      }
      SmilSequence sequence = {};
      if (!WriteCompactKeyedAnimation(out, attributes[i], nullptr, false, sequence,
                                      continuous.timing, nullptr, nullptr, values,
                                      continuousKeyTimes, false, nullptr)) {
        return false;
      }
      wrote = true;
    }
    return wrote && !failed();
  }
  SVGExpressionEvaluator expression;
  size_t alpha = 0;
  if (!BuildRepeaterAlphaExpression(repeater, copyIndex, &expression, &alpha)) {
    return false;
  }
  expression.setErrorMetric(SVGErrorMetric::Alpha);
  TrackTolerance tolerance(&_budget, _budget.alphaTolerance);
  bool wrote = false;
  for (size_t i = 0; i < 2; ++i) {
    if (!enabled[i]) {
      continue;
    }
    expression.Outputs(
        {expression.Binary(SVGExpressionOperator::Multiply, alpha, expression.Constant(bases[i]))});
    if (!WriteExpressionAttribute(out, expression, &_budget, attributes[i], nullptr, false,
                                  &_clockIdPool, true)) {
      return false;
    }
    wrote = true;
  }
  return wrote && !failed();
}

bool SVGAnimationWriter::ShapeAnimationBounds(const Node* shape, Rect* bounds) const {
  if (_plan == nullptr || shape == nullptr || bounds == nullptr) {
    return false;
  }
  const bool isRectangle = shape->nodeType() == NodeType::Rectangle;
  if (!isRectangle && shape->nodeType() != NodeType::Ellipse) {
    return false;
  }
  Point position = {};
  Size size = {};
  if (isRectangle) {
    const auto* rectangle = static_cast<const Rectangle*>(shape);
    position = rectangle->renderPosition();
    size = rectangle->renderSize();
  } else {
    const auto* ellipse = static_cast<const Ellipse*>(shape);
    position = ellipse->renderPosition();
    size = ellipse->renderSize();
  }
  if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(size.width) ||
      !std::isfinite(size.height)) {
    return false;
  }
  const char* const* names =
      isRectangle ? RectangleGeometryChannelNames : EllipseGeometryChannelNames;
  const double staticValues[4] = {static_cast<double>(position.x), static_cast<double>(position.y),
                                  static_cast<double>(size.width),
                                  static_cast<double>(size.height)};
  double lows[4] = {};
  double highs[4] = {};
  for (size_t i = 0; i < 4; ++i) {
    lows[i] = staticValues[i];
    highs[i] = staticValues[i];
    if (FindBinding(shape, names[i]) == nullptr) {
      continue;
    }
    SVGInterval range = {};
    if (!ChannelValueRange(shape, names[i], &range)) {
      return false;
    }
    lows[i] = std::min(staticValues[i], range.low);
    highs[i] = std::max(staticValues[i], range.high);
  }
  double minX = 0;
  double minY = 0;
  double maxX = 0;
  double maxY = 0;
  if (isRectangle) {
    minX = std::min(lows[0] - highs[2] * 0.5, lows[0] + lows[2] * 0.5);
    maxX = std::max(highs[0] - lows[2] * 0.5, highs[0] + highs[2] * 0.5);
    minY = std::min(lows[1] - highs[3] * 0.5, lows[1] + lows[3] * 0.5);
    maxY = std::max(highs[1] - lows[3] * 0.5, highs[1] + highs[3] * 0.5);
  } else {
    tgfx::Size minimum = {};
    if (!tgfx::ResolveEllipseExtent(tgfx::Size::Make(0.0f, 0.0f), &minimum)) {
      return false;
    }
    const double widthMax = std::max(highs[2], static_cast<double>(minimum.width));
    const double heightMax = std::max(highs[3], static_cast<double>(minimum.height));
    minX = lows[0] - widthMax * 0.5;
    maxX = highs[0] + widthMax * 0.5;
    minY = lows[1] - heightMax * 0.5;
    maxY = highs[1] + heightMax * 0.5;
  }
  return MakeOutwardRect(minX, minY, maxX, maxY, bounds);
}

Rect SVGAnimationWriter::EllipseAnimationBounds(const Ellipse* ellipse) const {
  if (_plan == nullptr || ellipse == nullptr) {
    return {};
  }
  Rect bounds = {};
  if (!ShapeAnimationBounds(ellipse, &bounds)) {
    return {};
  }
  return bounds;
}

namespace {

tgfx::StrokeAlign ToTGFXStrokeAlign(StrokeAlign align) {
  switch (align) {
    case StrokeAlign::Inside:
      return tgfx::StrokeAlign::Inside;
    case StrokeAlign::Outside:
      return tgfx::StrokeAlign::Outside;
    case StrokeAlign::Center:
    default:
      return tgfx::StrokeAlign::Center;
  }
}

bool ResolveStrokeAlignmentPlan(const Stroke* stroke, tgfx::StrokeAlignmentPlan* outPlan) {
  if (stroke == nullptr || outPlan == nullptr) {
    return false;
  }
  return tgfx::PlanStrokeAlignment(stroke->width, ToTGFXStrokeAlign(stroke->align), outPlan);
}

float ResolveAlignedStrokeInset(const Stroke* stroke) {
  if (stroke == nullptr) {
    return 0.0f;
  }
  tgfx::StrokeAlignmentPlan plan = {};
  if (!ResolveStrokeAlignmentPlan(stroke, &plan) || plan.coverage == tgfx::StrokeCoverageOp::None) {
    return 0.0f;
  }
  return StrokeAlignInset(stroke);
}

class ShapeTrackEvaluator : public SVGNumericTrackEvaluator {
 public:
  std::vector<const Channel*> channels = {};
  std::vector<double> staticValues = {};
  const Stroke* stroke = nullptr;
  bool isRectangle = true;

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
        isRectangle ? std::max({errors[0] + errors[2] / 2 + insetError,
                                errors[1] + errors[3] / 2 + insetError, errors[2] + 2 * insetError,
                                errors[3] + 2 * insetError, errors[4] + insetError})
                    : std::max({errors[0] + errors[2] / 2, errors[1] + errors[3] / 2, errors[2],
                                errors[3]});
    std::vector<double> candidates = {0, 1};
    double inset = ResolveAlignedStrokeInset(stroke);
    AddCross(a[2] / 2, b[2] / 2, a[3] / 2, b[3] / 2, &candidates);
    AddCross(a[2] / 2, b[2] / 2, inset, inset, &candidates);
    AddCross(a[3] / 2, b[3] / 2, inset, inset, &candidates);
    AddCross(a[4], b[4], inset, inset, &candidates);
    AddCross(a[4], b[4], a[2] / 2, b[2] / 2, &candidates);
    AddCross(a[4], b[4], a[3] / 2, b[3] / 2, &candidates);
    if (!isRectangle) {
      tgfx::Size minimum = {};
      if (!tgfx::ResolveEllipseExtent(tgfx::Size::Make(0.0f, 0.0f), &minimum)) {
        return std::numeric_limits<double>::infinity();
      }
      AddCross(a[2], b[2], minimum.width, minimum.width, &candidates);
      AddCross(a[3], b[3], minimum.height, minimum.height, &candidates);
    }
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
    const float centerX = static_cast<float>(inputs[0]);
    const float centerY = static_cast<float>(inputs[1]);
    const float sourceWidth = static_cast<float>(inputs[2]);
    const float sourceHeight = static_cast<float>(inputs[3]);
    if (!isRectangle) {
      if (!std::isfinite(centerX) || !std::isfinite(centerY)) {
        return {};
      }
      tgfx::Size extent = {};
      if (!tgfx::ResolveEllipseExtent(tgfx::Size::Make(sourceWidth, sourceHeight), &extent)) {
        return {};
      }
      const float halfWidth = extent.width * 0.5f;
      const float halfHeight = extent.height * 0.5f;
      return {static_cast<double>(centerX - halfWidth),
              static_cast<double>(centerY - halfHeight),
              static_cast<double>(extent.width),
              static_cast<double>(extent.height),
              0.0,
              inputs[0],
              inputs[1],
              static_cast<double>(halfWidth),
              static_cast<double>(halfHeight)};
    }
    float x = static_cast<float>(inputs[0] - inputs[2] / 2);
    float y = static_cast<float>(inputs[1] - inputs[3] / 2);
    float width = sourceWidth;
    float height = sourceHeight;
    float roundness = static_cast<float>(inputs[4]);
    if (ResolveAlignedStrokeInset(stroke) != 0.0f) {
      ApplyStrokeBoxInset(stroke, x, y, width, height, &roundness);
    }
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
                          SVGTrackBudget* budget, SmilTiming timing, SVGClockIdPool* clockIds) {
  SmilSequence sequence;
  sequence.initialValue = FormatNumber(compiled.initialValue[index]);
  sequence.finalValue = FormatNumber(compiled.finalValue[index]);
  sequence.clockId = ClockIdentity({}, budget, clockIds);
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
                             nullptr, clockIds);
}

struct GeometryAttributeBinding {
  const char* attributeName = nullptr;
  float scale = 1.0f;
  float offset = 0.0f;
  float minValue = std::numeric_limits<float>::lowest();
  float maxValue = std::numeric_limits<float>::max();
};

struct ShapeGeometryFastPath {
  const SVGAnimationBinding* binding = nullptr;
  std::vector<GeometryAttributeBinding> attributes = {};
};

bool AppendGeometryAttribute(ShapeGeometryFastPath* path, const char* attributeName, float scale,
                             float offset, float minValue = std::numeric_limits<float>::lowest(),
                             float maxValue = std::numeric_limits<float>::max()) {
  if (path == nullptr || attributeName == nullptr || !std::isfinite(scale) ||
      !std::isfinite(offset) || !std::isfinite(minValue) || !std::isfinite(maxValue) ||
      minValue > maxValue) {
    return false;
  }
  path->attributes.push_back({attributeName, scale, offset, minValue, maxValue});
  return true;
}

bool MapShapeGeometryAttributes(bool isRectangle, const char* channelName, const Point& position,
                                const Size& size, ShapeGeometryFastPath* path) {
  if (path == nullptr || channelName == nullptr) {
    return false;
  }
  float halfWidth = size.width * 0.5f;
  float halfHeight = size.height * 0.5f;
  if (isRectangle) {
    if (std::strcmp(channelName, "position.x") == 0) {
      return AppendGeometryAttribute(path, "x", 1.0f, -halfWidth);
    }
    if (std::strcmp(channelName, "position.y") == 0) {
      return AppendGeometryAttribute(path, "y", 1.0f, -halfHeight);
    }
    // A size change keeps the authored center, so the top-left x/y follow the half-size shift.
    if (std::strcmp(channelName, "size.width") == 0) {
      return AppendGeometryAttribute(path, "width", 1.0f, 0.0f) &&
             AppendGeometryAttribute(path, "x", -0.5f, position.x);
    }
    if (std::strcmp(channelName, "size.height") == 0) {
      return AppendGeometryAttribute(path, "height", 1.0f, 0.0f) &&
             AppendGeometryAttribute(path, "y", -0.5f, position.y);
    }
    if (std::strcmp(channelName, "roundness") == 0) {
      return AppendGeometryAttribute(path, "rx", 1.0f, 0.0f, 0.0f) &&
             AppendGeometryAttribute(path, "ry", 1.0f, 0.0f, 0.0f);
    }
    return false;
  }
  if (std::strcmp(channelName, "position.x") == 0) {
    return AppendGeometryAttribute(path, "cx", 1.0f, 0.0f);
  }
  if (std::strcmp(channelName, "position.y") == 0) {
    return AppendGeometryAttribute(path, "cy", 1.0f, 0.0f);
  }
  tgfx::Size minimum = {};
  if (!tgfx::ResolveEllipseExtent(tgfx::Size::Make(0.0f, 0.0f), &minimum)) {
    return false;
  }
  const float minRadius = minimum.width * 0.5f;
  if (std::strcmp(channelName, "size.width") == 0) {
    return AppendGeometryAttribute(path, "rx", 0.5f, 0.0f, minRadius);
  }
  if (std::strcmp(channelName, "size.height") == 0) {
    return AppendGeometryAttribute(path, "ry", 0.5f, 0.0f, minRadius);
  }
  return false;
}

bool BuildShapeGeometryFastPath(bool isRectangle, const Stroke* stroke, const Point& position,
                                const Size& size, const SVGAnimationBinding* binding,
                                const char* channelName, size_t bindingCount,
                                ShapeGeometryFastPath* path) {
  if (path == nullptr || binding == nullptr || binding->channel == nullptr ||
      binding->animation == nullptr || channelName == nullptr || bindingCount != 1) {
    return false;
  }
  if (stroke != nullptr) {
    tgfx::StrokeAlignmentPlan plan = {};
    if (!ResolveStrokeAlignmentPlan(stroke, &plan) ||
        plan.coverage != tgfx::StrokeCoverageOp::None) {
      return false;
    }
  }
  if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(size.width) ||
      !std::isfinite(size.height)) {
    return false;
  }
  if (!isRectangle && size.width == size.height) {
    return false;
  }
  path->binding = binding;
  path->attributes.clear();
  return MapShapeGeometryAttributes(isRectangle, channelName, position, size, path);
}

bool ResolveNativeShapeGeometryFastPath(const SVGAnimationWriter& writer, const Node* element,
                                        const Stroke* stroke, ShapeGeometryFastPath* path) {
  if (path == nullptr || element == nullptr) {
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
  const SVGAnimationBinding* primary = nullptr;
  const char* primaryChannelName = nullptr;
  const Animation* animation = nullptr;
  size_t bindingCount = 0;
  for (int i = 0; i < count; ++i) {
    auto* binding = writer.FindBinding(element, names[i]);
    if (binding == nullptr) {
      continue;
    }
    if (binding->channel == nullptr || binding->animation == nullptr ||
        binding->channel->valueType() != ChannelValueType::Float) {
      return false;
    }
    std::string reason;
    auto descriptor = DescribeSVGChannel(type, names[i]);
    if (!ValidateAnimationChannel(element, binding->channel, &reason) ||
        !ValidateSVGChannelOutput(descriptor, SVGChannelConsumer::Geometry,
                                  SVGChannelRepresentation::Attribute,
                                  binding->channel->valueType(), &reason)) {
      return false;
    }
    if (animation != nullptr && animation != binding->animation) {
      return false;
    }
    animation = binding->animation;
    primary = binding;
    primaryChannelName = names[i];
    ++bindingCount;
  }
  if (primary == nullptr) {
    return false;
  }
  const auto* rectangle = isRectangle ? static_cast<const Rectangle*>(element) : nullptr;
  const auto* ellipse = isRectangle ? nullptr : static_cast<const Ellipse*>(element);
  Point position = isRectangle ? rectangle->renderPosition() : ellipse->renderPosition();
  Size size = isRectangle ? rectangle->renderSize() : ellipse->renderSize();
  return BuildShapeGeometryFastPath(isRectangle, stroke, position, size, primary,
                                    primaryChannelName, bindingCount, path);
}

bool WriteShapeGeometryFastPath(XMLBuilder& out, SVGTrackBudget* budget, SVGClockIdPool* clockIds,
                                const ShapeGeometryFastPath& path) {
  if (budget == nullptr || clockIds == nullptr || path.binding == nullptr ||
      path.binding->channel == nullptr || path.binding->animation == nullptr ||
      path.attributes.empty()) {
    return false;
  }
  SmilTiming baseTiming = {};
  if (!ResolveTiming(*path.binding, &baseTiming)) {
    return false;
  }
  const SVGTrackClock clock = SVGTrackCompiler::Clock(*path.binding);
  for (size_t i = 0; i < path.attributes.size(); ++i) {
    const auto& attribute = path.attributes[i];
    SmilSequence sequence = {};
    if (!BuildFloatSequence(path.binding->channel, clock, attribute.scale, attribute.minValue,
                            attribute.maxValue, &sequence, budget, baseTiming.initialFrame,
                            clockIds, attribute.offset)) {
      return false;
    }
    if (i > 0 && !budget->reserve(sequence.gates.size() + 1, 0)) {
      return false;
    }
    SmilTiming timing = baseTiming;
    if (timing.mirror) {
      ApplyPingPong(&sequence);
      timing.durationSeconds *= 2.0;
    }
    if (!WriteAnimateElement(out, budget, attribute.attributeName, nullptr, false, sequence, timing,
                             nullptr, nullptr, clockIds)) {
      return false;
    }
  }
  return true;
}

}  // namespace

bool SVGAnimationWriter::HasNativeShapeGeometryFastPath(const Node* element) const {
  ShapeGeometryFastPath path = {};
  return ResolveNativeShapeGeometryFastPath(*this, element, nullptr, &path);
}

bool SVGAnimationWriter::WriteShapeGeometryAnimates(XMLBuilder& out, const Node* element,
                                                    const Stroke* stroke) {
  if (!HasShapeGeometryAnimates(element)) {
    return false;
  }
  if (stroke != nullptr) {
    tgfx::StrokeAlignmentPlan plan = {};
    if (!ResolveStrokeAlignmentPlan(stroke, &plan)) {
      _budget.reject("stroke alignment plan is invalid");
      return false;
    }
  }
  ShapeGeometryFastPath fastPath = {};
  if (ResolveNativeShapeGeometryFastPath(*this, element, stroke, &fastPath)) {
    return WriteShapeGeometryFastPath(out, &_budget, &_clockIdPool, fastPath);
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
  evaluator.isRectangle = isRectangle;
  for (int i = 0; i < count; ++i) {
    auto* binding = FindBinding(element, names[i]);
    if (binding == nullptr) {
      continue;
    }
    if (!ValidateOutput(element, names[i], SVGChannelConsumer::Geometry,
                        SVGChannelRepresentation::Attribute)) {
      return false;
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
      EmitNumericComponent(out, attributes[i], compiled, indexes[i], &_budget, timing,
                           &_clockIdPool);
    }
    return true;
  }
  bool circular = false;
  EmitNumericComponent(out, "cx", compiled, 5, &_budget, timing, &_clockIdPool);
  if (!_budget.reserve(compiled.segments.size() + 1, 0)) {
    return false;
  }
  EmitNumericComponent(out, "cy", compiled, 6, &_budget, timing, &_clockIdPool);
  if (!_budget.reserve(compiled.segments.size() + 1, 0)) {
    return false;
  }
  EmitNumericComponent(out, circular ? "r" : "rx", compiled, 7, &_budget, timing, &_clockIdPool);
  if (!circular) {
    if (!_budget.reserve(compiled.segments.size() + 1, 0)) {
      return false;
    }
    EmitNumericComponent(out, "ry", compiled, 8, &_budget, timing, &_clockIdPool);
  }
  return true;
}

bool SVGAnimationWriter::HasShapeTranslationAnimates(const Node* element) const {
  if (_plan == nullptr || element == nullptr) {
    return false;
  }
  const auto type = element->nodeType();
  if (type != NodeType::Rectangle && type != NodeType::Ellipse) {
    return false;
  }
  const auto* bindings = BindingsFor(element);
  if (bindings == nullptr || bindings->empty()) {
    return false;
  }
  bool hasPosition = false;
  for (const auto& binding : *bindings) {
    if (binding.channel == nullptr || binding.animation == nullptr ||
        binding.channel->valueType() != ChannelValueType::Float) {
      return false;
    }
    const auto& name = binding.channel->name;
    if (name != "position.x" && name != "position.y") {
      return false;
    }
    std::string reason;
    auto descriptor = DescribeSVGChannel(type, name);
    // position.x/y are certified with the Geometry consumer and Attribute representation; the
    // translate reuses that binding instead of widening the channel ledger to Transform.
    if (!ValidateAnimationChannel(element, binding.channel, &reason) ||
        !ValidateSVGChannelOutput(descriptor, SVGChannelConsumer::Geometry,
                                  SVGChannelRepresentation::Attribute, binding.channel->valueType(),
                                  &reason)) {
      return false;
    }
    hasPosition = true;
  }
  if (!hasPosition) {
    return false;
  }
  Point position = {};
  Size size = {};
  if (type == NodeType::Rectangle) {
    const auto* rectangle = static_cast<const Rectangle*>(element);
    position = rectangle->renderPosition();
    size = rectangle->renderSize();
  } else {
    const auto* ellipse = static_cast<const Ellipse*>(element);
    position = ellipse->renderPosition();
    size = ellipse->renderSize();
  }
  return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(size.width) &&
         std::isfinite(size.height);
}

bool SVGAnimationWriter::WriteShapeTranslationAnimates(XMLBuilder& out, const Node* element) {
  if (!HasShapeTranslationAnimates(element)) {
    return false;
  }
  if (!ValidateOutput(element, "position.x", SVGChannelConsumer::Geometry,
                      SVGChannelRepresentation::Attribute) ||
      !ValidateOutput(element, "position.y", SVGChannelConsumer::Geometry,
                      SVGChannelRepresentation::Attribute)) {
    return false;
  }
  const auto type = element->nodeType();
  const bool isRectangle = type == NodeType::Rectangle;
  const auto* rectangle = isRectangle ? static_cast<const Rectangle*>(element) : nullptr;
  const auto* ellipse = isRectangle ? nullptr : static_cast<const Ellipse*>(element);
  const Point position = isRectangle ? rectangle->renderPosition() : ellipse->renderPosition();
  const auto* xBinding = FindBinding(element, "position.x");
  const auto* yBinding = FindBinding(element, "position.y");
  SVGExpressionEvaluator expression;
  expression.setErrorMetric(SVGErrorMetric::Position);
  auto x = xBinding == nullptr ? expression.Constant(position.x) : expression.Keyframe(*xBinding);
  auto y = yBinding == nullptr ? expression.Constant(position.y) : expression.Keyframe(*yBinding);
  x = expression.Binary(SVGExpressionOperator::Subtract, x, expression.Constant(position.x));
  y = expression.Binary(SVGExpressionOperator::Subtract, y, expression.Constant(position.y));
  expression.Outputs({x, y});
  return WriteExpressionAttribute(out, expression, &_budget, "transform", "translate", false,
                                  &_clockIdPool);
}

bool SVGAnimationWriter::HasElementTransformAnimates(const SVGGroupTransformStep* steps,
                                                     size_t count) const {
  if (_plan == nullptr || steps == nullptr || count == 0) {
    return false;
  }
  const char* repeaterNames[] = {"offset",     "anchor.x", "anchor.y", "position.x",
                                 "position.y", "rotation", "scale.x",  "scale.y"};
  for (size_t i = 0; i < count; ++i) {
    const Node* source =
        steps[i].repeater != nullptr ? static_cast<const Node*>(steps[i].repeater) : steps[i].group;
    const char* const* names =
        steps[i].repeater != nullptr ? repeaterNames : GroupTransformChannelNames;
    size_t nameCount = steps[i].repeater != nullptr ? 8 : GroupTransformChannelCount;
    for (size_t j = 0; j < nameCount; ++j) {
      if (FindBinding(source, names[j]) != nullptr) {
        return true;
      }
    }
  }
  return false;
}

bool SVGAnimationWriter::BuildElementTransformPlan(const SVGGroupTransformStep* steps, size_t count,
                                                   const Matrix& staticTransform,
                                                   SVGTransformTrackPlan* plan) {
  if (_plan == nullptr || steps == nullptr || count == 0 || plan == nullptr) {
    return false;
  }
  TrackMetricTolerance tolerance(&_budget, _positionTolerance);
  return BuildGroupTransformPlan(this, steps, count, staticTransform, &_budget, _transformExtent,
                                 plan);
}

bool SVGAnimationWriter::WriteElementTransformPlan(XMLBuilder& out,
                                                   const SVGTransformTrackPlan& plan) {
  if (plan.parts.size() > 1) {
    return false;
  }
  return EmitTransformPlanInline(out, plan, &_budget, &_clockIdPool);
}

bool SVGAnimationWriter::WriteElementTransformAnimates(XMLBuilder& out,
                                                       const SVGGroupTransformStep* steps,
                                                       size_t count,
                                                       const Matrix& staticTransform) {
  if (_plan == nullptr || steps == nullptr || count == 0) {
    return false;
  }
  SVGTransformTrackPlan plan = {};
  if (!BuildElementTransformPlan(steps, count, staticTransform, &plan)) {
    return false;
  }
  if (plan.parts.size() <= 1) {
    return WriteElementTransformPlan(out, plan);
  }
  size_t hostCount = 0;
  if (!OpenTransformHosts(out, plan, FormatTransformMatrix(staticTransform), &hostCount)) {
    return false;
  }
  for (size_t i = 0; i < hostCount; ++i) {
    out.closeElement();
  }
  return true;
}

bool SVGAnimationWriter::WriteLayerOuterAnimates(XMLBuilder& out, const Layer* layer,
                                                 bool includeAlpha) {
  if (_plan == nullptr || layer == nullptr) {
    return false;
  }
  bool wrote = includeAlpha && WriteChannelAnimate(out, layer, "alpha", "opacity");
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
  sequence.clockId = ClockIdentity({}, &_budget, &_clockIdPool);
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

struct TransformOperation {
  const char* type = nullptr;
  size_t first = 0;
  size_t count = 0;
};

using TransformConstantError = SVGTransformConstantError;

size_t ExpressionSource(SVGExpressionEvaluator* expression, const SVGAnimationBinding* binding,
                        double fallback, bool documentClock, size_t component = 0) {
  if (binding == nullptr) {
    return expression->Constant(fallback);
  }
  return documentClock ? expression->Keyframe(*binding, component)
                       : expression->Keyframe(binding->channel, component);
}

class TransformExpressionEvaluator : public SVGNumericTrackEvaluator {
 public:
  SVGExpressionEvaluator expression = {};
  std::vector<size_t> parameters = {};
  std::vector<TransformOperation> operations = {};
  std::vector<TransformConstantError> constantErrors = {};
  double extent = 1;

  SVGErrorMetric errorMetric() const override {
    return SVGErrorMetric::Position;
  }

  void append(const char* type, const std::vector<size_t>& values) {
    operations.push_back({type, parameters.size(), values.size()});
    parameters.insert(parameters.end(), values.begin(), values.end());
    expression.Outputs(parameters);
  }

  bool appendConstant(const Matrix& matrix) {
    if (matrix.isIdentity()) {
      return true;
    }
    auto components = DecomposeAffine(matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty);
    double cosine = std::cos(static_cast<double>(components.rotation));
    double sine = std::sin(static_cast<double>(components.rotation));
    double tangent = std::tan(static_cast<double>(components.skew));
    double a = cosine * components.scaleX;
    double b = sine * components.scaleX;
    double c = (cosine * tangent - sine) * components.scaleY;
    double d = (sine * tangent + cosine) * components.scaleY;
    double error = std::max(std::fabs(matrix.a - a) + std::fabs(matrix.c - c) +
                                std::fabs(matrix.tx - components.translateX) / extent,
                            std::fabs(matrix.b - b) + std::fabs(matrix.d - d) +
                                std::fabs(matrix.ty - components.translateY) / extent);
    if (!std::isfinite(error)) {
      return false;
    }
    auto startOperation = operations.size();
    append("translate", {expression.Constant(components.translateX),
                         expression.Constant(components.translateY)});
    append("rotate", {expression.Constant(components.rotation * RADIANS_TO_DEGREES)});
    append("skewX", {expression.Constant(components.skew * RADIANS_TO_DEGREES)});
    append("scale",
           {expression.Constant(components.scaleX), expression.Constant(components.scaleY)});
    constantErrors.push_back({startOperation, operations.size() - 1, error});
    return true;
  }

  bool evaluate(double frame, std::vector<double>* values) const override {
    return expression.evaluate(frame, values);
  }

  double residualBound(double start, double end, const std::vector<double>& startValue,
                       const std::vector<double>& endValue) const override {
    std::vector<double> errors;
    std::vector<SVGExpressionBounds> bounds;
    if (!expression.residualBounds(start, end, startValue, endValue, &errors) ||
        !expression.bounds(start, end, &bounds)) {
      return std::numeric_limits<double>::infinity();
    }
    return propagated(bounds, errors, true);
  }

  double quantizationBound(double start, double end, const std::vector<double>& startValue,
                           const std::vector<double>& endValue) const override {
    std::vector<SVGExpressionBounds> bounds;
    if (!expression.bounds(start, end, &bounds) || startValue.size() != parameters.size() ||
        endValue.size() != parameters.size()) {
      return std::numeric_limits<double>::infinity();
    }
    std::vector<double> errors;
    for (size_t i = 0; i < parameters.size(); ++i) {
      auto magnitude = std::max({1.0, std::fabs(startValue[i]), std::fabs(endValue[i])});
      auto sourceError = std::max(
          std::fabs(std::strtod(FormatNumber(startValue[i]).c_str(), nullptr) - startValue[i]),
          std::fabs(std::strtod(FormatNumber(endValue[i]).c_str(), nullptr) - endValue[i]));
      auto timeError = 64 * std::numeric_limits<double>::epsilon() *
                       std::max(std::fabs(start), std::fabs(end)) *
                       std::max(std::fabs(bounds[i].firstDerivative.low),
                                std::fabs(bounds[i].firstDerivative.high));
      bool identity =
          bounds[i].value.low == 0 && bounds[i].value.high == 0 && bounds[i].roundoff == 0;
      if (bounds[i].value.low == 1 && bounds[i].value.high == 1 && bounds[i].roundoff == 0) {
        for (const auto& operation : operations) {
          identity = identity || (std::string(operation.type) == "scale" && operation.first <= i &&
                                  i < operation.first + operation.count);
        }
      }
      errors.push_back(
          identity ? 0
                   : std::nextafter(sourceError +
                                        8 * std::numeric_limits<double>::epsilon() * magnitude +
                                        timeError,
                                    std::numeric_limits<double>::infinity()));
    }
    return propagated(bounds, errors, false);
  }

 private:
  double propagated(const std::vector<SVGExpressionBounds>& bounds,
                    const std::vector<double>& errors, bool includeConstants) const {
    if (bounds.size() != parameters.size() || errors.size() != parameters.size()) {
      return std::numeric_limits<double>::infinity();
    }
    std::vector<SVGCompiledTransformPart> parts;
    for (const auto& operation : operations) {
      parts.push_back({operation.type, operation.first, operation.count});
    }
    return SVGTrackCompiler::TransformError(
        parts, bounds, errors, extent,
        includeConstants ? constantErrors : std::vector<SVGTransformConstantError>{});
  }
};

struct ExpressionMatrix3D {
  size_t values[4][4] = {};
};

size_t AddExpression(SVGExpressionEvaluator* expression, size_t a, size_t b) {
  return expression->Binary(SVGExpressionOperator::Add, a, b);
}

size_t SubtractExpression(SVGExpressionEvaluator* expression, size_t a, size_t b) {
  return expression->Binary(SVGExpressionOperator::Subtract, a, b);
}

size_t MultiplyExpression(SVGExpressionEvaluator* expression, size_t a, size_t b) {
  return expression->Binary(SVGExpressionOperator::Multiply, a, b);
}

size_t ScaleExpression(SVGExpressionEvaluator* expression, size_t value, double scale) {
  return MultiplyExpression(expression, value, expression->Constant(scale));
}

ExpressionMatrix3D ConstantMatrixExpression(SVGExpressionEvaluator* expression,
                                            const Matrix3D& matrix) {
  ExpressionMatrix3D result = {};
  for (size_t row = 0; row < 4; ++row) {
    for (size_t column = 0; column < 4; ++column) {
      result.values[row][column] = expression->Constant(matrix.getRowColumn(row, column));
    }
  }
  return result;
}

ExpressionMatrix3D MultiplyMatrixExpression(SVGExpressionEvaluator* expression,
                                            const ExpressionMatrix3D& a,
                                            const ExpressionMatrix3D& b) {
  ExpressionMatrix3D result = {};
  for (size_t row = 0; row < 4; ++row) {
    for (size_t column = 0; column < 4; ++column) {
      auto value = expression->Constant(0);
      for (size_t k = 0; k < 4; ++k) {
        value =
            AddExpression(expression, value,
                          MultiplyExpression(expression, a.values[row][k], b.values[k][column]));
      }
      result.values[row][column] = value;
    }
  }
  return result;
}

ExpressionMatrix3D TranslationMatrixExpression(SVGExpressionEvaluator* expression, size_t x,
                                               size_t y, size_t z) {
  auto result = ConstantMatrixExpression(expression, Matrix3D{});
  result.values[0][3] = x;
  result.values[1][3] = y;
  result.values[2][3] = z;
  return result;
}

ExpressionMatrix3D ComponentMatrixExpression(SVGExpressionEvaluator* expression,
                                             const std::vector<size_t>& components) {
  auto rotation = ConstantMatrixExpression(expression, Matrix3D{});
  for (size_t axis = 0; axis < 3; ++axis) {
    auto part = ConstantMatrixExpression(expression, Matrix3D{});
    auto angle = ScaleExpression(expression, components[3 + axis], DEGREES_TO_RADIANS);
    auto sine = expression->Unary(SVGExpressionOperator::Sin, angle);
    auto cosine = expression->Unary(SVGExpressionOperator::Cos, angle);
    size_t first = (axis + 1) % 3;
    size_t second = (axis + 2) % 3;
    part.values[first][first] = cosine;
    part.values[second][second] = cosine;
    part.values[first][second] = ScaleExpression(expression, sine, -1);
    part.values[second][first] = sine;
    rotation = MultiplyMatrixExpression(expression, part, rotation);
  }
  auto shear = ConstantMatrixExpression(expression, Matrix3D{});
  auto skewX = expression->Unary(SVGExpressionOperator::Tan,
                                 ScaleExpression(expression, components[9], DEGREES_TO_RADIANS));
  auto skewY = expression->Unary(SVGExpressionOperator::Tan,
                                 ScaleExpression(expression, components[10], DEGREES_TO_RADIANS));
  shear.values[0][0] = components[6];
  shear.values[1][1] = components[7];
  shear.values[2][2] = components[8];
  shear.values[0][1] = MultiplyExpression(expression, skewX, components[7]);
  shear.values[1][0] = MultiplyExpression(expression, skewY, components[6]);
  auto affine = MultiplyMatrixExpression(
      expression,
      TranslationMatrixExpression(expression, components[0], components[1], components[2]),
      MultiplyMatrixExpression(expression, rotation, shear));
  auto projection = ConstantMatrixExpression(expression, Matrix3D{});
  projection.values[3][2] = expression->Select(
      ScaleExpression(expression, components[11], -1), expression->Constant(0),
      expression->Binary(SVGExpressionOperator::Divide, expression->Constant(-1), components[11]));
  return MultiplyMatrixExpression(expression, projection, affine);
}

ExpressionMatrix3D MatrixChannelExpression(SVGExpressionEvaluator* expression,
                                           const SVGAnimationBinding& binding, bool documentClock,
                                           size_t z) {
  if (binding.channel->valueType() == ChannelValueType::Matrix3D) {
    ExpressionMatrix3D result = {};
    for (size_t row = 0; row < 4; ++row) {
      for (size_t column = 0; column < 4; ++column) {
        result.values[row][column] =
            ExpressionSource(expression, &binding, 0, documentClock, column * 4 + row);
      }
    }
    return result;
  }
  size_t values[6] = {};
  for (size_t i = 0; i < 6; ++i) {
    values[i] = ExpressionSource(expression, &binding, 0, documentClock, i);
  }
  auto angle = ScaleExpression(expression, values[2], DEGREES_TO_RADIANS);
  auto sine = expression->Unary(SVGExpressionOperator::Sin, angle);
  auto cosine = expression->Unary(SVGExpressionOperator::Cos, angle);
  auto tangent = expression->Unary(SVGExpressionOperator::Tan,
                                   ScaleExpression(expression, values[3], DEGREES_TO_RADIANS));
  auto result = ConstantMatrixExpression(expression, Matrix3D{});
  result.values[0][0] = MultiplyExpression(expression, cosine, values[4]);
  result.values[1][0] = MultiplyExpression(expression, sine, values[4]);
  result.values[0][1] = MultiplyExpression(
      expression,
      SubtractExpression(expression, MultiplyExpression(expression, cosine, tangent), sine),
      values[5]);
  result.values[1][1] = MultiplyExpression(
      expression, AddExpression(expression, MultiplyExpression(expression, sine, tangent), cosine),
      values[5]);
  result.values[0][3] = values[0];
  result.values[1][3] = values[1];
  result.values[2][3] = z;
  return result;
}

size_t VectorNormExpression(SVGExpressionEvaluator* expression, const std::vector<size_t>& values) {
  auto squared = expression->Constant(0);
  for (auto value : values) {
    squared = AddExpression(expression, squared, MultiplyExpression(expression, value, value));
  }
  return expression->Unary(SVGExpressionOperator::Sqrt, squared);
}

// Wraps an angle of at most one full turn into (-180, 180]. The single branch keeps the expression
// continuous and free of integer events, so the projection certificate never needs a Ceil crossing.
size_t WrapDegreesExpression(SVGExpressionEvaluator* expression, size_t angle) {
  auto half = SubtractExpression(expression, angle, expression->Constant(180));
  return expression->Select(half, angle,
                            SubtractExpression(expression, angle, expression->Constant(360)));
}

struct ExpressionCondition {
  size_t value = 0;
  double tolerance = 0;
};

bool DecomposeComponentExpression(SVGExpressionEvaluator* expression,
                                  const ExpressionMatrix3D& source, std::vector<size_t>* components,
                                  std::vector<ExpressionCondition>* affineConditions) {
  auto w = source.values[3][3];
  affineConditions->push_back({source.values[3][0], 0});
  affineConditions->push_back({source.values[3][1], 0});
  affineConditions->push_back({source.values[3][2], 0});
  size_t columns[3][3] = {};
  for (size_t column = 0; column < 3; ++column) {
    for (size_t row = 0; row < 3; ++row) {
      columns[column][row] =
          expression->Binary(SVGExpressionOperator::Divide, source.values[row][column], w);
    }
  }
  size_t scales[3] = {};
  size_t shears[3] = {};
  for (size_t column = 0; column < 3; ++column) {
    for (size_t previous = 0; previous < column; ++previous) {
      auto projection = expression->Constant(0);
      for (size_t row = 0; row < 3; ++row) {
        projection = AddExpression(
            expression, projection,
            MultiplyExpression(expression, columns[previous][row], columns[column][row]));
      }
      size_t index = column == 1 ? 0 : previous + 1;
      shears[index] = projection;
      for (size_t row = 0; row < 3; ++row) {
        columns[column][row] =
            SubtractExpression(expression, columns[column][row],
                               MultiplyExpression(expression, columns[previous][row], projection));
      }
    }
    scales[column] = VectorNormExpression(
        expression, {columns[column][0], columns[column][1], columns[column][2]});
    for (size_t row = 0; row < 3; ++row) {
      columns[column][row] =
          expression->Binary(SVGExpressionOperator::Divide, columns[column][row], scales[column]);
    }
  }
  auto determinant = expression->Constant(0);
  for (size_t row = 0; row < 3; ++row) {
    auto cross = SubtractExpression(
        expression,
        MultiplyExpression(expression, columns[0][(row + 1) % 3], columns[1][(row + 2) % 3]),
        MultiplyExpression(expression, columns[0][(row + 2) % 3], columns[1][(row + 1) % 3]));
    determinant = AddExpression(expression, determinant,
                                MultiplyExpression(expression, cross, columns[2][row]));
  }
  auto orientation =
      expression->Select(determinant, expression->Constant(1), expression->Constant(-1));
  scales[2] = MultiplyExpression(expression, scales[2], orientation);
  for (size_t row = 0; row < 3; ++row) {
    columns[2][row] = MultiplyExpression(expression, columns[2][row], orientation);
  }
  affineConditions->push_back({shears[1], 1e-6});
  affineConditions->push_back({shears[2], 1e-6});
  auto sinY = expression->Unary(SVGExpressionOperator::Clamp,
                                ScaleExpression(expression, columns[0][2], -1), -1, 1);
  auto y = expression->Unary(SVGExpressionOperator::Asin, sinY);
  auto cosine = expression->Unary(SVGExpressionOperator::Abs,
                                  expression->Unary(SVGExpressionOperator::Cos, y));
  auto x = expression->Binary(SVGExpressionOperator::Atan2, columns[1][2], columns[2][2]);
  auto z = expression->Binary(SVGExpressionOperator::Atan2, columns[0][1], columns[0][0]);
  auto gimbalX = expression->Binary(
      SVGExpressionOperator::Atan2,
      expression->Select(sinY, columns[1][0], ScaleExpression(expression, columns[1][0], -1)),
      columns[1][1]);
  auto gimbal = SubtractExpression(expression, cosine, expression->Constant(1e-6));
  x = expression->Select(gimbal, x, gimbalX);
  z = expression->Select(gimbal, z, expression->Constant(0));
  size_t first[3] = {ScaleExpression(expression, x, RADIANS_TO_DEGREES),
                     ScaleExpression(expression, y, RADIANS_TO_DEGREES),
                     ScaleExpression(expression, z, RADIANS_TO_DEGREES)};
  size_t second[3] = {
      WrapDegreesExpression(expression,
                            AddExpression(expression, first[0], expression->Constant(180))),
      WrapDegreesExpression(expression,
                            SubtractExpression(expression, expression->Constant(180), first[1])),
      WrapDegreesExpression(expression,
                            AddExpression(expression, first[2], expression->Constant(180)))};
  auto firstWeight =
      AddExpression(expression, expression->Unary(SVGExpressionOperator::Abs, first[0]),
                    expression->Unary(SVGExpressionOperator::Abs, first[2]));
  auto secondWeight =
      AddExpression(expression, expression->Unary(SVGExpressionOperator::Abs, second[0]),
                    expression->Unary(SVGExpressionOperator::Abs, second[2]));
  auto chooseFirst =
      AddExpression(expression, SubtractExpression(expression, secondWeight, firstWeight),
                    expression->Constant(1e-6));
  components->clear();
  for (size_t i = 0; i < 3; ++i) {
    components->push_back(
        expression->Binary(SVGExpressionOperator::Divide, source.values[i][3], w));
  }
  for (size_t i = 0; i < 3; ++i) {
    components->push_back(expression->Select(chooseFirst, first[i], second[i]));
  }
  components->insert(components->end(), std::begin(scales), std::end(scales));
  components->push_back(ScaleExpression(
      expression,
      expression->Unary(SVGExpressionOperator::Atan,
                        expression->Binary(SVGExpressionOperator::Divide, shears[0], scales[1])),
      RADIANS_TO_DEGREES));
  components->push_back(expression->Constant(0));
  components->push_back(expression->Constant(0));
  return true;
}

size_t DeterminantExpression(SVGExpressionEvaluator* expression, const size_t matrix[3][3]) {
  auto result = expression->Constant(0);
  for (size_t column = 0; column < 3; ++column) {
    auto minor = SubtractExpression(
        expression,
        MultiplyExpression(expression, matrix[1][(column + 1) % 3], matrix[2][(column + 2) % 3]),
        MultiplyExpression(expression, matrix[1][(column + 2) % 3], matrix[2][(column + 1) % 3]));
    result =
        AddExpression(expression, result, MultiplyExpression(expression, matrix[0][column], minor));
  }
  return result;
}

ExpressionMatrix3D AnchorMatrixExpression(SVGExpressionEvaluator* expression,
                                          const ExpressionMatrix3D& source,
                                          const size_t anchor[3]) {
  ExpressionMatrix3D result = source;
  size_t differences[3] = {};
  size_t linear[3][3] = {};
  for (size_t row = 0; row < 3; ++row) {
    auto transformed = expression->Constant(0);
    for (size_t column = 0; column < 3; ++column) {
      linear[row][column] = source.values[row][column];
      transformed =
          AddExpression(expression, transformed,
                        MultiplyExpression(expression, linear[row][column], anchor[column]));
    }
    differences[row] = SubtractExpression(expression, anchor[row], transformed);
    result.values[row][3] = AddExpression(expression, source.values[row][3], differences[row]);
  }
  auto determinant = DeterminantExpression(expression, linear);
  auto magnitude = expression->Constant(1);
  for (size_t column = 0; column < 3; ++column) {
    magnitude = MultiplyExpression(
        expression, magnitude,
        VectorNormExpression(expression,
                             {linear[0][column], linear[1][column], linear[2][column]}));
  }
  auto singular = SubtractExpression(expression, ScaleExpression(expression, magnitude, 1e-6),
                                     expression->Unary(SVGExpressionOperator::Abs, determinant));
  auto perspective = expression->Constant(0);
  for (size_t i = 0; i < 3; ++i) {
    perspective = AddExpression(expression, perspective,
                                expression->Unary(SVGExpressionOperator::Abs, source.values[3][i]));
  }
  auto bottom = source.values[3][3];
  for (size_t i = 0; i < 3; ++i) {
    size_t replaced[3][3] = {};
    for (size_t row = 0; row < 3; ++row) {
      for (size_t column = 0; column < 3; ++column) {
        replaced[row][column] = column == i ? source.values[3][row] : linear[column][row];
      }
    }
    auto solved = expression->Binary(SVGExpressionOperator::Divide,
                                     DeterminantExpression(expression, replaced), determinant);
    bottom =
        AddExpression(expression, bottom, MultiplyExpression(expression, solved, differences[i]));
  }
  result.values[3][3] =
      expression->Select(ScaleExpression(expression, perspective, -1), source.values[3][3],
                         expression->Select(singular, source.values[3][3], bottom));
  return result;
}

void AppendProjectedExpression(TransformExpressionEvaluator* evaluator,
                               const ExpressionMatrix3D& matrix) {
  auto* expression = &evaluator->expression;
  auto w = matrix.values[3][3];
  size_t a = expression->Binary(SVGExpressionOperator::Divide, matrix.values[0][0], w);
  size_t b = expression->Binary(SVGExpressionOperator::Divide, matrix.values[1][0], w);
  size_t c = expression->Binary(SVGExpressionOperator::Divide, matrix.values[0][1], w);
  size_t d = expression->Binary(SVGExpressionOperator::Divide, matrix.values[1][1], w);
  auto scaleX = VectorNormExpression(expression, {a, b});
  auto secondNorm = VectorNormExpression(expression, {c, d});
  auto rotation = expression->Binary(SVGExpressionOperator::Atan2, b, a);
  auto fallback = expression->Select(
      ScaleExpression(expression, secondNorm, -1), expression->Constant(0),
      expression->Binary(SVGExpressionOperator::Atan2, ScaleExpression(expression, c, -1), d));
  rotation = expression->Select(ScaleExpression(expression, scaleX, -1), fallback, rotation);
  auto sine = expression->Unary(SVGExpressionOperator::Sin, rotation);
  auto cosine = expression->Unary(SVGExpressionOperator::Cos, rotation);
  auto scaleY = SubtractExpression(expression, MultiplyExpression(expression, cosine, d),
                                   MultiplyExpression(expression, sine, c));
  auto shear = AddExpression(expression, MultiplyExpression(expression, cosine, c),
                             MultiplyExpression(expression, sine, d));
  auto skew = expression->Select(
      ScaleExpression(expression, scaleX, -1), expression->Constant(0),
      expression->Unary(SVGExpressionOperator::Atan,
                        expression->Binary(SVGExpressionOperator::Divide, shear, scaleX)));
  evaluator->append("translate",
                    {expression->Binary(SVGExpressionOperator::Divide, matrix.values[0][3], w),
                     expression->Binary(SVGExpressionOperator::Divide, matrix.values[1][3], w)});
  evaluator->append("rotate", {ScaleExpression(expression, rotation, RADIANS_TO_DEGREES)});
  evaluator->append("scale", {scaleX, scaleY});
  evaluator->append("skewX", {ScaleExpression(expression, skew, RADIANS_TO_DEGREES)});
}

bool AppendGroupExpression(TransformExpressionEvaluator* evaluator,
                           const SVGAnimationWriter* writer, const Group* group,
                           bool documentClock) {
  auto* expression = &evaluator->expression;
  auto position = group->renderPosition();
  const double defaults[] = {position.x,      position.y,      group->anchor.x,
                             group->anchor.y, group->rotation, group->scale.x,
                             group->scale.y,  group->skew,     group->skewAxis};
  size_t values[GroupTransformChannelCount] = {};
  for (size_t i = 0; i < GroupTransformChannelCount; ++i) {
    values[i] =
        ExpressionSource(expression, writer->FindBinding(group, GroupTransformChannelNames[i]),
                         defaults[i], documentClock);
  }
  evaluator->append("translate", {values[0], values[1]});
  evaluator->append("rotate", {SubtractExpression(expression, values[4], values[8])});
  evaluator->append("skewX", {ScaleExpression(expression, values[7], -1)});
  evaluator->append("rotate", {values[8]});
  evaluator->append("scale", {values[5], values[6]});
  evaluator->append("translate", {ScaleExpression(expression, values[2], -1),
                                  ScaleExpression(expression, values[3], -1)});
  return true;
}

struct RepeaterTransformExpressionOps {
  TransformExpressionEvaluator* evaluator = nullptr;
  SVGExpressionEvaluator* expression = nullptr;

  size_t constant(double value) const {
    return expression->Constant(value);
  }

  size_t add(size_t left, size_t right) const {
    return AddExpression(expression, left, right);
  }

  size_t multiply(size_t left, size_t right) const {
    return MultiplyExpression(expression, left, right);
  }

  size_t power(size_t base, size_t exponent) const {
    return expression->Binary(SVGExpressionOperator::IntegerPower, base, exponent);
  }

  size_t negate(size_t value) const {
    return ScaleExpression(expression, value, -1);
  }

  void translate(size_t x, size_t y) const {
    evaluator->append("translate", {x, y});
  }

  void rotate(size_t angle) const {
    evaluator->append("rotate", {angle});
  }

  void scale(size_t x, size_t y) const {
    evaluator->append("scale", {x, y});
  }
};

void AppendRepeaterExpression(TransformExpressionEvaluator* evaluator,
                              const SVGAnimationWriter* writer, const Repeater* repeater,
                              size_t copyIndex, bool documentClock) {
  auto* expression = &evaluator->expression;
  const char* names[] = {"offset",     "anchor.x", "anchor.y", "position.x",
                         "position.y", "rotation", "scale.x",  "scale.y"};
  const double defaults[] = {repeater->offset,     repeater->anchor.x,   repeater->anchor.y,
                             repeater->position.x, repeater->position.y, repeater->rotation,
                             repeater->scale.x,    repeater->scale.y};
  size_t values[8] = {};
  for (size_t i = 0; i < 8; ++i) {
    values[i] = ExpressionSource(expression, writer->FindBinding(repeater, names[i]), defaults[i],
                                 documentClock);
  }
  RepeaterTransformExpressionOps ops = {evaluator, expression};
  const auto progress = tgfx::evaluation::BuildRepeaterCopyProgress(&ops, copyIndex, values[0]);
  const auto terms = tgfx::evaluation::BuildRepeaterCopyTransformTerms(
      &ops, values[1], values[2], values[3], values[4], values[5], values[6], values[7],
      progress.progress);
  tgfx::evaluation::EmitRepeaterCopyTransform(terms, &ops);
}

std::string ComponentValues(const std::vector<double>& values, size_t first, size_t count) {
  std::vector<double> component;
  for (size_t i = first; i < first + count; ++i) {
    component.push_back(values[i]);
  }
  return FormatNumericValue(component);
}

struct TransformScalarRecipe {
  std::vector<std::pair<size_t, double>> terms = {};
  double offset = 0;
};

struct TransformOperationRecipe {
  std::string type = {};
  size_t count = 0;
  std::vector<TransformScalarRecipe> components = {};
};

size_t TransformComponentCount(const std::string& type) {
  if (type == "translate" || type == "scale") {
    return 2;
  }
  if (type == "rotate" || type == "skewX" || type == "skewY") {
    return 1;
  }
  return 0;
}

bool RecipeIsConstant(const TransformScalarRecipe& recipe) {
  return recipe.terms.empty();
}

bool OperationIsConstant(const TransformOperationRecipe& operation) {
  for (const auto& component : operation.components) {
    if (!RecipeIsConstant(component)) {
      return false;
    }
  }
  return true;
}

bool TransformPartIsConstant(const SVGCompiledNumericTrack& track,
                             const SVGCompiledTransformPart& part, std::vector<double>* value) {
  if (value == nullptr || part.first > track.initialValue.size() ||
      part.count > track.initialValue.size() - part.first) {
    return false;
  }
  value->assign(track.initialValue.begin() + part.first,
                track.initialValue.begin() + part.first + part.count);
  const std::vector<double>* vectors[] = {&track.finalValue};
  for (const auto& vector : vectors) {
    if (vector->size() < part.first + part.count) {
      return false;
    }
    for (size_t k = 0; k < part.count; ++k) {
      if ((*vector)[part.first + k] != (*value)[k]) {
        return false;
      }
    }
  }
  for (const auto& segment : track.segments) {
    for (const auto* vector : {&segment.startValue, &segment.endValue}) {
      if (vector->size() < part.first + part.count) {
        return false;
      }
      for (size_t k = 0; k < part.count; ++k) {
        if ((*vector)[part.first + k] != (*value)[k]) {
          return false;
        }
      }
    }
  }
  for (const auto& event : track.events) {
    if (event.value.size() < part.first + part.count) {
      return false;
    }
    for (size_t k = 0; k < part.count; ++k) {
      if (event.value[part.first + k] != (*value)[k]) {
        return false;
      }
    }
  }
  return true;
}

bool TransformPartIsIdentity(const std::string& type, const std::vector<double>& value) {
  if (type == "translate") {
    return value[0] == 0 && value[1] == 0;
  }
  if (type == "rotate" || type == "skewX" || type == "skewY") {
    return value[0] == 0;
  }
  if (type == "scale") {
    return value[0] == 1 && value[1] == 1;
  }
  return false;
}

bool MergeTransformRecipes(TransformOperationRecipe* left, const TransformOperationRecipe& right) {
  if (left->type != right.type || left->count != right.count || !OperationIsConstant(*left) ||
      !OperationIsConstant(right)) {
    return false;
  }
  if (left->type == "translate" || left->type == "rotate") {
    for (size_t k = 0; k < left->count; ++k) {
      left->components[k].offset += right.components[k].offset;
    }
    return true;
  }
  if (left->type == "scale") {
    for (size_t k = 0; k < left->count; ++k) {
      left->components[k].offset *= right.components[k].offset;
    }
    return true;
  }
  if (left->type == "skewX" || left->type == "skewY") {
    double first = left->components[0].offset * DEGREES_TO_RADIANS;
    double second = right.components[0].offset * DEGREES_TO_RADIANS;
    double tangent = std::tan(first) + std::tan(second);
    if (!std::isfinite(tangent)) {
      return false;
    }
    left->components[0].offset = std::atan(tangent) * RADIANS_TO_DEGREES;
    return true;
  }
  return false;
}

bool EvaluateTransformRecipes(const std::vector<TransformScalarRecipe>& recipes,
                              const std::vector<double>& source, std::vector<double>* output) {
  if (output == nullptr) {
    return false;
  }
  output->clear();
  output->reserve(recipes.size());
  for (const auto& recipe : recipes) {
    double value = recipe.offset;
    for (const auto& term : recipe.terms) {
      if (term.first >= source.size()) {
        return false;
      }
      value += term.second * source[term.first];
    }
    if (!std::isfinite(value)) {
      return false;
    }
    output->push_back(value);
  }
  return true;
}

bool EvaluateTrackRecipes(const std::vector<TransformScalarRecipe>& recipes,
                          const SVGCompiledNumericTrack& source, SVGCompiledNumericTrack* result) {
  if (result == nullptr) {
    return false;
  }
  result->clock = source.clock;
  result->metric = source.metric;
  result->certificates = source.certificates;
  result->segments.clear();
  result->events.clear();
  if (!EvaluateTransformRecipes(recipes, source.initialValue, &result->initialValue) ||
      !EvaluateTransformRecipes(recipes, source.finalValue, &result->finalValue)) {
    return false;
  }
  for (const auto& segment : source.segments) {
    SVGNumericSegment output = {};
    output.startFrame = segment.startFrame;
    output.endFrame = segment.endFrame;
    if (!EvaluateTransformRecipes(recipes, segment.startValue, &output.startValue) ||
        !EvaluateTransformRecipes(recipes, segment.endValue, &output.endValue)) {
      return false;
    }
    result->segments.push_back(std::move(output));
  }
  for (const auto& event : source.events) {
    SVGNumericTrackEvent output = {};
    output.frame = event.frame;
    if (!EvaluateTransformRecipes(recipes, event.value, &output.value)) {
      return false;
    }
    if (!event.leftValue.empty() &&
        !EvaluateTransformRecipes(recipes, event.leftValue, &output.leftValue)) {
      return false;
    }
    result->events.push_back(std::move(output));
  }
  return true;
}

bool BuildTransformPartSequence(const SVGCompiledNumericTrack& compiled,
                                const SVGCompiledTransformPart& part,
                                const SVGSourceKeySpan& sourceSpan, SmilSequence* sequence) {
  if (sequence == nullptr || part.first > compiled.initialValue.size() ||
      part.count > compiled.initialValue.size() - part.first ||
      part.first > compiled.finalValue.size() ||
      part.count > compiled.finalValue.size() - part.first) {
    return false;
  }
  for (const auto& segment : compiled.segments) {
    if (part.first > segment.startValue.size() ||
        part.count > segment.startValue.size() - part.first ||
        part.first > segment.endValue.size() || part.count > segment.endValue.size() - part.first) {
      return false;
    }
  }
  for (const auto& event : compiled.events) {
    if (part.first > event.value.size() || part.count > event.value.size() - part.first) {
      return false;
    }
  }
  sequence->initialValue = ComponentValues(compiled.initialValue, part.first, part.count);
  sequence->finalValue = ComponentValues(compiled.finalValue, part.first, part.count);
  for (const auto& event : compiled.events) {
    AppendSmilEvent(sequence, event.frame, compiled.clock,
                    ComponentValues(event.value, part.first, part.count));
  }
  for (const auto& segment : compiled.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / compiled.clock.endFrame();
    gate.end = segment.endFrame / compiled.clock.endFrame();
    gate.startValue = ComponentValues(segment.startValue, part.first, part.count);
    gate.endValue = ComponentValues(segment.endValue, part.first, part.count);
    gate.kind = gate.startValue == gate.endValue ? SVGCompiledSegmentKind::Hold
                                                 : SVGCompiledSegmentKind::Linear;
    gate.tickAligned = ReachableContentFrame(segment.startFrame, compiled.clock) &&
                       ReachableContentFrame(segment.endFrame, compiled.clock);
    sequence->gates.push_back(std::move(gate));
  }
  if (sourceSpan.valid) {
    AdoptSourceKeySpan(sourceSpan, sequence);
  }
  return true;
}

bool EmitTransformPart(XMLBuilder& out, const SVGCompiledNumericTrack& compiled,
                       const SVGCompiledTransformPart& part, bool additiveReplace,
                       SVGTrackBudget* budget, SmilTiming timing, const std::string& targetId,
                       const SVGSourceKeySpan& sourceSpan, SVGClockIdPool* clockIds) {
  if (budget == nullptr) {
    return false;
  }
  SmilSequence sequence = {};
  sequence.targetId = targetId;
  sequence.clockId = ClockIdentity({}, budget, clockIds);
  if (!BuildTransformPartSequence(compiled, part, sourceSpan, &sequence)) {
    return false;
  }
  SmilTiming partTiming = timing;
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    partTiming.durationSeconds *= 2;
  }
  if (!partTiming.paused && partTiming.beginUs > 0 && SequenceIsConstant(sequence)) {
    return WriteDelayedConstantTransform(out, "transform", part.type.c_str(), additiveReplace,
                                         sequence.initialValue, partTiming, sequence.targetId);
  }
  return WriteAnimateElement(out, budget, "transform", part.type.c_str(), additiveReplace, sequence,
                             partTiming, nullptr, nullptr, clockIds);
}

bool EmitTransformPlanInline(XMLBuilder& out, const SVGTransformTrackPlan& plan,
                             SVGTrackBudget* budget, SVGClockIdPool* clockIds) {
  if (budget == nullptr) {
    return false;
  }
  if (plan.parts.empty()) {
    return true;
  }
  if (plan.parts.size() > 1) {
    return false;
  }
  SmilTiming timing = {};
  if (!ResolveTiming(plan.track.clock, &timing)) {
    budget->reject("transform plan has an invalid output clock");
    return false;
  }
  return EmitTransformPart(out, plan.track, plan.parts[0], true, budget, timing, std::string(),
                           plan.sourceKeySpan, clockIds);
}

}  // namespace

bool SVGAnimationWriter::OpenTransformHosts(XMLBuilder& out, const SVGTransformTrackPlan& plan,
                                            const std::string& baseTransform, size_t* hostCount) {
  if (hostCount == nullptr) {
    return false;
  }
  *hostCount = 0;
  if (plan.parts.empty()) {
    return true;
  }
  SmilTiming timing = {};
  if (!ResolveTiming(plan.track.clock, &timing)) {
    _budget.reject("transform host plan has an invalid output clock");
    return false;
  }
  for (size_t i = 1; i < plan.parts.size(); ++i) {
    if (!_budget.reserve(plan.track.segments.size() + 1, 0)) {
      return false;
    }
  }
  size_t opened = 0;
  for (size_t i = 0; i < plan.parts.size(); ++i) {
    out.openElement("g");
    if (i == 0 && !baseTransform.empty()) {
      out.addAttribute("transform", baseTransform);
    }
    out.closeElementStart();
    if (!EmitTransformPart(out, plan.track, plan.parts[i], i == 0, &_budget, timing, std::string(),
                           plan.sourceKeySpan, &_clockIdPool)) {
      return false;
    }
    ++opened;
  }
  *hostCount = opened;
  return true;
}

bool SVGAnimationWriter::OpenTransformHostElements(XMLBuilder& out,
                                                   const SVGTransformTrackPlan& plan,
                                                   const std::string& baseTransform,
                                                   const std::vector<std::string>& hostIds) {
  if (hostIds.size() != plan.parts.size()) {
    return false;
  }
  for (size_t i = 0; i < hostIds.size(); ++i) {
    out.openElement("g");
    if (!hostIds[i].empty()) {
      out.addAttribute("id", hostIds[i]);
    }
    if (i == 0 && !baseTransform.empty()) {
      out.addAttribute("transform", baseTransform);
    }
    out.closeElementStart();
  }
  return !out.failed();
}

bool SVGAnimationWriter::WriteTransformHostAnimates(XMLBuilder& out,
                                                    const SVGTransformTrackPlan& plan,
                                                    const std::vector<std::string>& hostIds) {
  if (hostIds.size() != plan.parts.size()) {
    return false;
  }
  if (plan.parts.empty()) {
    return true;
  }
  SmilTiming timing = {};
  if (!ResolveTiming(plan.track.clock, &timing)) {
    _budget.reject("transform host plan has an invalid output clock");
    return false;
  }
  for (size_t i = 1; i < plan.parts.size(); ++i) {
    if (!_budget.reserve(plan.track.segments.size() + 1, 0)) {
      return false;
    }
  }
  for (size_t i = 0; i < plan.parts.size(); ++i) {
    if (!EmitTransformPart(out, plan.track, plan.parts[i], i == 0, &_budget, timing, hostIds[i],
                           plan.sourceKeySpan, &_clockIdPool)) {
      return false;
    }
  }
  return true;
}

bool SVGAnimationWriter::SimplifyTransformTrack(const SVGCompiledNumericTrack& source,
                                                const std::vector<SVGCompiledTransformPart>& parts,
                                                SVGTransformTrackPlan* plan) {
  if (plan == nullptr) {
    return false;
  }
  *plan = {};
  std::vector<TransformOperationRecipe> operations = {};
  for (const auto& part : parts) {
    size_t count = TransformComponentCount(part.type);
    if (count == 0 || part.count != count) {
      return false;
    }
    std::vector<double> constant = {};
    bool isConstant = TransformPartIsConstant(source, part, &constant);
    if (isConstant && TransformPartIsIdentity(part.type, constant)) {
      continue;
    }
    TransformOperationRecipe operation = {};
    operation.type = part.type;
    operation.count = part.count;
    operation.components.resize(part.count);
    for (size_t k = 0; k < part.count; ++k) {
      if (isConstant) {
        operation.components[k].offset = constant[k];
      } else {
        operation.components[k].terms.push_back({part.first + k, 1});
      }
    }
    if (!operations.empty() && MergeTransformRecipes(&operations.back(), operation)) {
      continue;
    }
    operations.push_back(std::move(operation));
  }
  std::vector<TransformScalarRecipe> flatRecipes = {};
  std::vector<SVGCompiledTransformPart> simplifiedParts = {};
  for (const auto& operation : operations) {
    size_t first = flatRecipes.size();
    flatRecipes.insert(flatRecipes.end(), operation.components.begin(), operation.components.end());
    simplifiedParts.push_back({operation.type, first, operation.count});
  }
  if (flatRecipes.empty()) {
    plan->parts.clear();
    plan->track = {};
    plan->track.clock = source.clock;
    plan->track.metric = source.metric;
    return true;
  }
  if (!EvaluateTrackRecipes(flatRecipes, source, &plan->track)) {
    return false;
  }
  plan->parts = std::move(simplifiedParts);
  return true;
}

namespace {

bool BuildGroupTransformPlan(const SVGAnimationWriter* writer, const SVGGroupTransformStep* steps,
                             size_t count, const Matrix& staticTransform, SVGTrackBudget* budget,
                             double extent, SVGTransformTrackPlan* plan) {
  if (steps == nullptr || count == 0 || plan == nullptr) {
    return false;
  }
  const SVGAnimationBinding* primary = nullptr;
  bool documentClock = false;
  std::vector<const Channel*> channels;
  const char* repeaterNames[] = {"offset",     "anchor.x", "anchor.y", "position.x",
                                 "position.y", "rotation", "scale.x",  "scale.y"};
  for (size_t i = 0; i < count; ++i) {
    const Node* source =
        steps[i].repeater != nullptr ? static_cast<const Node*>(steps[i].repeater) : steps[i].group;
    const char* const* names =
        steps[i].repeater != nullptr ? repeaterNames : GroupTransformChannelNames;
    size_t nameCount = steps[i].repeater != nullptr ? 8 : GroupTransformChannelCount;
    for (size_t j = 0; j < nameCount; ++j) {
      const auto* binding = writer->FindBinding(source, names[j]);
      if (binding == nullptr) {
        continue;
      }
      auto descriptor = DescribeSVGChannel(source->nodeType(), names[j]);
      std::string reason;
      if (!ValidateSVGChannelOutput(descriptor,
                                    steps[i].repeater != nullptr ? SVGChannelConsumer::Geometry
                                                                 : SVGChannelConsumer::GroupPose,
                                    steps[i].repeater != nullptr
                                        ? SVGChannelRepresentation::SampledData
                                        : SVGChannelRepresentation::Transform,
                                    binding->channel->valueType(), &reason)) {
        budget->reject(reason);
        return false;
      }
      channels.push_back(binding->channel);
      documentClock = documentClock || SVGTrackCompiler::RequiresDocumentClock(binding->channel) ||
                      (primary != nullptr && !SameSourceClock(primary, binding));
      primary = primary == nullptr ? binding : primary;
    }
  }
  if (primary == nullptr) {
    return false;
  }
  TransformExpressionEvaluator evaluator;
  evaluator.extent = extent;
  if (!evaluator.appendConstant(steps[0].prefix)) {
    budget->reject("group prefix has no exact SVG operation chain");
    return false;
  }
  for (size_t i = 0; i < count; ++i) {
    if (steps[i].repeater != nullptr) {
      AppendRepeaterExpression(&evaluator, writer, steps[i].repeater, steps[i].copyIndex,
                               documentClock);
    } else {
      AppendGroupExpression(&evaluator, writer, steps[i].group, documentClock);
    }
    Matrix inverse;
    auto previous = steps[i].prefix * BuildGroupMatrix(steps[i].group);
    if (!InvertAffine(previous, &inverse) ||
        !evaluator.appendConstant(inverse *
                                  (i + 1 < count ? steps[i + 1].prefix : staticTransform))) {
      budget->reject("flattened group constants require an original-space absolute transform");
      return false;
    }
  }
  SVGTrackClock clock = SVGTrackCompiler::Clock(*primary);
  std::vector<double> boundaries;
  if (documentClock && !evaluator.expression.resolveClock(budget, &clock, &boundaries)) {
    return false;
  }
  SVGCompiledNumericTrack compiled;
  if (!SVGTrackCompiler::CompileLinear(evaluator,
                                       documentClock ? std::vector<const Channel*>{} : channels,
                                       clock, budget, &compiled, boundaries)) {
    return false;
  }
  SmilTiming timing;
  if (!ResolveTiming(clock, &timing)) {
    budget->reject("group expression has an invalid output clock");
    return false;
  }
  std::vector<SVGCompiledTransformPart> parts = {};
  for (const auto& operation : evaluator.operations) {
    parts.push_back({operation.type, operation.first, operation.count});
  }
  if (!SVGAnimationWriter::SimplifyTransformTrack(compiled, parts, plan)) {
    budget->reject("group transform operations have no valid SVG representation");
    return false;
  }
  if (!documentClock && channels.size() == 1) {
    MarkTransformPlanSourceKeySpan(channels.front(), clock, plan);
  }
  return true;
}

bool OperationMatrixExpression(TransformExpressionEvaluator* evaluator,
                               std::vector<size_t>* values) {
  auto* expression = &evaluator->expression;
  auto result = ConstantMatrixExpression(expression, Matrix3D{});
  for (const auto& operation : evaluator->operations) {
    if (operation.first + operation.count > evaluator->parameters.size()) {
      return false;
    }
    auto matrix = ConstantMatrixExpression(expression, Matrix3D{});
    auto first = evaluator->parameters[operation.first];
    const auto& type = operation.type;
    if (std::string(type) == "translate") {
      matrix.values[0][3] = first;
      matrix.values[1][3] = evaluator->parameters[operation.first + 1];
    } else if (std::string(type) == "scale") {
      matrix.values[0][0] = first;
      matrix.values[1][1] = evaluator->parameters[operation.first + 1];
    } else if (std::string(type) == "rotate") {
      auto radians = ScaleExpression(expression, first, DEGREES_TO_RADIANS);
      auto sine = expression->Unary(SVGExpressionOperator::Sin, radians);
      auto cosine = expression->Unary(SVGExpressionOperator::Cos, radians);
      matrix.values[0][0] = cosine;
      matrix.values[1][1] = cosine;
      matrix.values[0][1] = ScaleExpression(expression, sine, -1);
      matrix.values[1][0] = sine;
    } else {
      auto tangent = expression->Unary(SVGExpressionOperator::Tan,
                                       ScaleExpression(expression, first, DEGREES_TO_RADIANS));
      if (std::string(type) == "skewX") {
        matrix.values[0][1] = tangent;
      } else if (std::string(type) == "skewY") {
        matrix.values[1][0] = tangent;
      } else {
        return false;
      }
    }
    result = MultiplyMatrixExpression(expression, result, matrix);
  }
  *values = {result.values[0][0], result.values[1][0], result.values[0][1],
             result.values[1][1], result.values[0][3], result.values[1][3]};
  return true;
}

}  // namespace

bool SVGAnimationWriter::BuildGroupMatrixExpression(const Group* group,
                                                    SVGExpressionEvaluator* expression,
                                                    std::vector<size_t>* matrix) {
  if (group == nullptr || expression == nullptr || matrix == nullptr) {
    _budget.reject("group matrix expression requires a source and output");
    return false;
  }
  for (const auto* name : GroupTransformChannelNames) {
    if (!ValidateOutput(group, name, SVGChannelConsumer::GroupPose,
                        SVGChannelRepresentation::Transform)) {
      return false;
    }
  }
  TransformExpressionEvaluator evaluator;
  evaluator.expression = *expression;
  if (!AppendGroupExpression(&evaluator, this, group, true) ||
      !OperationMatrixExpression(&evaluator, matrix)) {
    _budget.reject("group matrix has no complete source expression");
    return false;
  }
  *expression = std::move(evaluator.expression);
  return true;
}

bool SVGAnimationWriter::BuildRepeaterMatrixExpression(const Repeater* repeater, size_t copyIndex,
                                                       SVGExpressionEvaluator* expression,
                                                       std::vector<size_t>* matrix) {
  if (repeater == nullptr || expression == nullptr || matrix == nullptr || copyIndex > INT32_MAX) {
    _budget.reject("copy matrix expression requires a finite source and output");
    return false;
  }
  const char* names[] = {"offset",     "anchor.x", "anchor.y", "position.x",
                         "position.y", "rotation", "scale.x",  "scale.y"};
  for (const auto* name : names) {
    if (!ValidateOutput(repeater, name, SVGChannelConsumer::Geometry,
                        SVGChannelRepresentation::SampledData)) {
      return false;
    }
  }
  TransformExpressionEvaluator evaluator;
  evaluator.expression = *expression;
  AppendRepeaterExpression(&evaluator, this, repeater, copyIndex, true);
  if (!OperationMatrixExpression(&evaluator, matrix)) {
    _budget.reject("copy matrix has no complete source expression");
    return false;
  }
  *expression = std::move(evaluator.expression);
  return true;
}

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

bool SVGAnimationWriter::BuildLayerComponentTransformPlan(const Layer* layer,
                                                          LayerTransformPlan* plan) {
  if (plan == nullptr) {
    return false;
  }
  plan->layer = layer;
  if (layer != nullptr) {
    const auto* xBinding = FindBinding(layer, "x");
    const auto* yBinding = FindBinding(layer, "y");
    auto layout = layer->layoutPosition();
    double layoutX = std::isnan(layout.x) ? 0 : layout.x;
    double layoutY = std::isnan(layout.y) ? 0 : layout.y;
    double staticX = layer->x;
    double staticY = layer->y;
    double constantValue = 0;
    bool xConstant = TryGetConstantFloatChannelValue(
        xBinding != nullptr ? xBinding->channel : nullptr, &constantValue);
    if (xConstant) {
      staticX = constantValue;
    }
    bool yConstant = TryGetConstantFloatChannelValue(
        yBinding != nullptr ? yBinding->channel : nullptr, &constantValue);
    if (yConstant) {
      staticY = constantValue;
    }
    bool xAnimates = xBinding != nullptr && !xConstant;
    bool yAnimates = yBinding != nullptr && !yConstant;
    // With an identity linear part the anchor and its inverse cancel, so the local transform is
    // exactly one layout-offset translate of the single animated axis.
    bool unitLinear = layer->rotationZ == 0 && layer->skewX == 0 && layer->skewY == 0 &&
                      layer->scaleX == 1 && layer->scaleY == 1;
    bool staticLinear =
        FindBinding(layer, "rotation.z") == nullptr && FindBinding(layer, "scale.x") == nullptr &&
        FindBinding(layer, "scale.y") == nullptr && FindBinding(layer, "skew.x") == nullptr &&
        FindBinding(layer, "skew.y") == nullptr;
    bool singleAxis = xAnimates != yAnimates;
    bool fixedAnchor =
        FindBinding(layer, "anchor.x") == nullptr && FindBinding(layer, "anchor.y") == nullptr;
    bool finiteGeometry = std::isfinite(staticX) && std::isfinite(staticY) &&
                          std::isfinite(layer->anchor.x) && std::isfinite(layer->anchor.y) &&
                          std::isfinite(layoutX) && std::isfinite(layoutY);
    if (unitLinear && staticLinear && singleAxis && fixedAnchor && finiteGeometry) {
      const auto* binding = xAnimates ? xBinding : yBinding;
      if (binding != nullptr && HasNativeSourceEasing(binding->channel)) {
        SmilTiming timing = {};
        if (ResolveTiming(*binding, &timing)) {
          SmilSequence sequence = {};
          if (BuildTranslateSequence(*binding, xAnimates, staticX, staticY, layoutX, layoutY,
                                     timing.initialFrame, &sequence, &_budget, &_clockIdPool)) {
            if (timing.mirror) {
              ApplyPingPong(&sequence);
              timing.durationSeconds *= 2;
            }
            plan->exactTranslate = true;
            plan->exactSequence = std::move(sequence);
            plan->exactTiming = timing;
            plan->valid = true;
            return true;
          }
          if (failed()) {
            return false;
          }
        }
      }
    }
  }
  const char* names[] = {"x",      "y",      "rotation.z", "scale.x", "scale.y",
                         "skew.x", "skew.y", "anchor.x",   "anchor.y"};
  const double defaults[] = {layer->x,      layer->y,        layer->rotationZ,
                             layer->scaleX, layer->scaleY,   layer->skewX,
                             layer->skewY,  layer->anchor.x, layer->anchor.y};
  const SVGAnimationBinding* primary = nullptr;
  bool documentClock = false;
  for (const auto* name : names) {
    const auto* binding = FindBinding(layer, name);
    if (binding != nullptr) {
      documentClock = documentClock || SVGTrackCompiler::RequiresDocumentClock(binding->channel) ||
                      (primary != nullptr && !SameSourceClock(primary, binding));
      primary = primary == nullptr ? binding : primary;
    }
  }
  if (primary == nullptr) {
    return false;
  }
  TransformExpressionEvaluator evaluator;
  evaluator.extent = _transformExtent;
  auto* expression = &evaluator.expression;
  size_t values[9] = {};
  std::vector<const Channel*> channels;
  for (size_t i = 0; i < 9; ++i) {
    const auto* binding = FindBinding(layer, names[i]);
    values[i] = ExpressionSource(expression, binding, defaults[i], documentClock);
    if (binding != nullptr) {
      channels.push_back(binding->channel);
    }
  }
  auto layout = layer->layoutPosition();
  evaluator.append("translate",
                   {AddExpression(expression, AddExpression(expression, values[0], values[7]),
                                  expression->Constant(std::isnan(layout.x) ? 0 : layout.x)),
                    AddExpression(expression, AddExpression(expression, values[1], values[8]),
                                  expression->Constant(std::isnan(layout.y) ? 0 : layout.y))});
  evaluator.append("rotate", {values[2]});
  evaluator.append("skewX", {values[5]});
  auto skewX = expression->Unary(SVGExpressionOperator::Tan,
                                 ScaleExpression(expression, values[5], DEGREES_TO_RADIANS));
  auto skewY = expression->Unary(SVGExpressionOperator::Tan,
                                 ScaleExpression(expression, values[6], DEGREES_TO_RADIANS));
  auto correction = SubtractExpression(expression, expression->Constant(1),
                                       MultiplyExpression(expression, skewX, skewY));
  evaluator.append("scale", {correction, expression->Constant(1)});
  evaluator.append("skewY", {values[6]});
  evaluator.append("scale", {values[3], values[4]});
  evaluator.append("translate", {ScaleExpression(expression, values[7], -1),
                                 ScaleExpression(expression, values[8], -1)});
  SVGTrackClock clock = SVGTrackCompiler::Clock(*primary);
  std::vector<double> boundaries;
  if (documentClock && !expression->resolveClock(&_budget, &clock, &boundaries)) {
    return false;
  }
  SVGCompiledNumericTrack compiled;
  if (!SVGTrackCompiler::CompileLinear(evaluator,
                                       documentClock ? std::vector<const Channel*>{} : channels,
                                       clock, &_budget, &compiled, boundaries)) {
    return false;
  }
  std::vector<SVGCompiledTransformPart> parts = {};
  for (const auto& operation : evaluator.operations) {
    parts.push_back({operation.type, operation.first, operation.count});
  }
  SmilTiming timing;
  if (!ResolveTiming(clock, &timing)) {
    RejectTrack("component pose has an invalid output clock.", layer);
    return false;
  }
  if (!SimplifyTransformTrack(compiled, parts, &plan->numeric)) {
    RejectTrack("component pose has no valid SVG transform decomposition.", layer);
    return false;
  }
  plan->valid = true;
  return true;
}

bool SVGAnimationWriter::BuildLayerMatrixTransformPlan(const Layer* layer,
                                                       LayerTransformPlan* plan) {
  if (plan == nullptr) {
    return false;
  }
  plan->layer = layer;
  const auto* binding = FindBinding(layer, "matrix");
  if (binding == nullptr) {
    return false;
  }
  const auto* anchorX = FindBinding(layer, "anchor.x");
  const auto* anchorY = FindBinding(layer, "anchor.y");
  bool documentClock =
      SVGTrackCompiler::RequiresDocumentClock(binding->channel) ||
      (anchorX != nullptr && (SVGTrackCompiler::RequiresDocumentClock(anchorX->channel) ||
                              !SameSourceClock(binding, anchorX))) ||
      (anchorY != nullptr && (SVGTrackCompiler::RequiresDocumentClock(anchorY->channel) ||
                              !SameSourceClock(binding, anchorY)));
  TransformExpressionEvaluator evaluator;
  evaluator.extent = _transformExtent;
  auto* expression = &evaluator.expression;
  auto x = ExpressionSource(expression, anchorX, layer->anchor.x, documentClock);
  auto y = ExpressionSource(expression, anchorY, layer->anchor.y, documentClock);
  size_t matrix[6] = {};
  for (size_t i = 0; i < 6; ++i) {
    matrix[i] = ExpressionSource(expression, binding, 0, documentClock, i);
  }
  auto layout = layer->layoutPosition();
  evaluator.append("translate",
                   {AddExpression(expression, AddExpression(expression, x, matrix[0]),
                                  expression->Constant(std::isnan(layout.x) ? 0 : layout.x)),
                    AddExpression(expression, AddExpression(expression, y, matrix[1]),
                                  expression->Constant(std::isnan(layout.y) ? 0 : layout.y))});
  evaluator.append("rotate", {matrix[2]});
  evaluator.append("skewX", {matrix[3]});
  evaluator.append("scale", {matrix[4], matrix[5]});
  evaluator.append("translate",
                   {ScaleExpression(expression, x, -1), ScaleExpression(expression, y, -1)});
  SVGTrackClock clock = SVGTrackCompiler::Clock(*binding);
  std::vector<double> boundaries;
  if (documentClock && !expression->resolveClock(&_budget, &clock, &boundaries)) {
    return false;
  }
  std::vector<const Channel*> channels = {binding->channel,
                                          anchorX != nullptr ? anchorX->channel : nullptr,
                                          anchorY != nullptr ? anchorY->channel : nullptr};
  SVGCompiledNumericTrack compiled;
  if (!SVGTrackCompiler::CompileLinear(evaluator,
                                       documentClock ? std::vector<const Channel*>{} : channels,
                                       clock, &_budget, &compiled, boundaries)) {
    return false;
  }
  std::vector<SVGCompiledTransformPart> parts = {};
  for (const auto& operation : evaluator.operations) {
    parts.push_back({operation.type, operation.first, operation.count});
  }
  SmilTiming timing;
  if (!ResolveTiming(clock, &timing)) {
    RejectTrack("matrix pose has an invalid output clock.", layer);
    return false;
  }
  if (!SimplifyTransformTrack(compiled, parts, &plan->numeric)) {
    RejectTrack("matrix pose has no valid SVG transform decomposition.", layer);
    return false;
  }
  if (!documentClock && anchorX == nullptr && anchorY == nullptr) {
    MarkTransformPlanSourceKeySpan(binding->channel, clock, &plan->numeric);
  }
  plan->valid = true;
  return true;
}

enum class OrderedProjectionState { Valid, Split, Rejected };

OrderedProjectionState CheckOrderedProjectionBounds(
    const SVGExpressionEvaluator& expression, const std::vector<ExpressionCondition>& conditions,
    double start, double end, std::string* reason) {
  std::vector<SVGExpressionBounds> bounds;
  if (!expression.bounds(start, end, &bounds)) {
    return OrderedProjectionState::Split;
  }
  for (size_t j = 0; j < conditions.size(); ++j) {
    double uncertainty =
        bounds[j].value.low == 0 && bounds[j].value.high == 0 ? 0 : bounds[j].roundoff;
    if (bounds[j].value.low - uncertainty < -conditions[j].tolerance ||
        bounds[j].value.high + uncertainty > conditions[j].tolerance) {
      *reason =
          "ordered pose requires a non-affine projection or a non-representable source "
          "decomposition (class B).";
      return OrderedProjectionState::Rejected;
    }
  }
  const auto& w = bounds.back().value;
  auto uncertainty = bounds.back().roundoff;
  if (w.low - uncertainty <= 0 && w.high + uncertainty >= 0) {
    *reason = "ordered pose crosses a zero homogeneous divisor.";
    return OrderedProjectionState::Rejected;
  }
  return OrderedProjectionState::Valid;
}

// Interval dependency can hide a constant branch on a wide interval, so an inconclusive bound is
// subdivided instead of rejecting the whole projection. The split depth shares the export budget.
bool CheckOrderedProjectionInterval(const SVGExpressionEvaluator& expression,
                                    const std::vector<ExpressionCondition>& conditions,
                                    double start, double end, size_t depth, size_t maxDepth,
                                    std::string* reason) {
  auto state = CheckOrderedProjectionBounds(expression, conditions, start, end, reason);
  if (state == OrderedProjectionState::Valid) {
    return true;
  }
  if (state == OrderedProjectionState::Rejected) {
    return false;
  }
  double middle = start + (end - start) / 2;
  if (depth >= maxDepth || middle <= start || middle >= end) {
    *reason = "ordered affine projection lacks continuous source bounds.";
    return false;
  }
  return CheckOrderedProjectionInterval(expression, conditions, start, middle, depth + 1, maxDepth,
                                        reason) &&
         CheckOrderedProjectionInterval(expression, conditions, middle, end, depth + 1, maxDepth,
                                        reason);
}

bool SVGAnimationWriter::BuildLayerOrderedTransformPlan(const Layer* layer,
                                                        LayerTransformPlan* plan) {
  if (plan == nullptr) {
    return false;
  }
  plan->layer = layer;
  const auto* bindings = BindingsFor(layer);
  if (bindings == nullptr || bindings->empty()) {
    return false;
  }
  TransformExpressionEvaluator evaluator;
  evaluator.extent = _transformExtent;
  auto* expression = &evaluator.expression;
  const char* names[] = {"x",          "y",          "z",       "rotation.x",
                         "rotation.y", "rotation.z", "scale.x", "scale.y",
                         "scale.z",    "skew.x",     "skew.y",  "perspective"};
  Matrix3DComponents initial = {};
  Matrix3D initialPose = {};
  LayerTransformComponents(layer, &initial, &initialPose);
  std::vector<size_t> components;
  for (auto value : initial.translate) {
    components.push_back(expression->Constant(value));
  }
  for (auto value : initial.rotation) {
    components.push_back(expression->Constant(value));
  }
  for (auto value : initial.scale) {
    components.push_back(expression->Constant(value));
  }
  for (auto value : initial.skew) {
    components.push_back(expression->Constant(value));
  }
  components.push_back(expression->Constant(initial.perspective));
  bool hasComponents = layer->matrix.isIdentity() && layer->matrix3D.isIdentity();
  auto pose = hasComponents ? ComponentMatrixExpression(expression, components)
                            : ConstantMatrixExpression(expression,
                                                       ComposeLayerTransform3DWithoutAnchor(layer));
  size_t anchor[3] = {expression->Constant(layer->anchor.x), expression->Constant(layer->anchor.y),
                      expression->Constant(layer->anchorZ)};
  std::vector<ExpressionCondition> conditions;
  for (const auto& binding : *bindings) {
    const auto& name = binding.channel->name;
    if (!SVGAnimationPlan::IsTransformChannel(layer->nodeType(), name)) {
      continue;
    }
    if (!ValidateOutput(layer, name.c_str(), SVGChannelConsumer::LayerPose,
                        SVGChannelRepresentation::Transform)) {
      return false;
    }
    if (IsLayerChannelMaskedByStaticTransform(layer, name)) {
      continue;
    }
    if (name == "anchor.x" || name == "anchor.y" || name == "anchor.z") {
      size_t axis = name == "anchor.x" ? 0 : (name == "anchor.y" ? 1 : 2);
      anchor[axis] = expression->Keyframe(binding);
      continue;
    }
    if (name == "matrix" || name == "matrix3D") {
      size_t z = hasComponents ? components[2]
                               : expression->Binary(SVGExpressionOperator::Divide,
                                                    pose.values[2][3], pose.values[3][3]);
      pose = MatrixChannelExpression(expression, binding, true, z);
      hasComponents = false;
      continue;
    }
    size_t component = 0;
    while (component < 12 && name != names[component]) {
      ++component;
    }
    if (component == 12) {
      RejectTrack("ordered pose has no operator for the declared transform channel.", layer);
      return false;
    }
    if (component < 3 && !hasComponents) {
      for (size_t i = 0; i < 3; ++i) {
        conditions.push_back({pose.values[3][i], 0});
      }
      auto w = pose.values[3][3];
      for (size_t row = 0; row < 4; ++row) {
        for (size_t column = 0; column < 4; ++column) {
          pose.values[row][column] =
              expression->Binary(SVGExpressionOperator::Divide, pose.values[row][column], w);
        }
      }
      pose.values[component][3] = expression->Keyframe(binding);
      continue;
    }
    if (!hasComponents &&
        !DecomposeComponentExpression(expression, pose, &components, &conditions)) {
      RejectTrack("ordered component write has no source-equivalent decomposition.", layer);
      return false;
    }
    hasComponents = true;
    components[component] = expression->Keyframe(binding);
    pose = ComponentMatrixExpression(expression, components);
  }
  pose = AnchorMatrixExpression(expression, pose, anchor);
  auto layout = layer->layoutPosition();
  pose = MultiplyMatrixExpression(
      expression,
      TranslationMatrixExpression(
          expression, expression->Constant(std::isnan(layout.x) ? 0 : layout.x),
          expression->Constant(std::isnan(layout.y) ? 0 : layout.y), expression->Constant(0)),
      pose);
  conditions.push_back({pose.values[3][0], 0});
  conditions.push_back({pose.values[3][1], 0});
  std::vector<size_t> activeRoots = {pose.values[0][0], pose.values[1][0], pose.values[0][1],
                                     pose.values[1][1], pose.values[0][3], pose.values[1][3],
                                     pose.values[3][3]};
  for (const auto& condition : conditions) {
    activeRoots.push_back(condition.value);
  }
  expression->Outputs(activeRoots);
  SVGTrackClock clock;
  std::vector<double> boundaries;
  if (!expression->resolveClock(&_budget, &clock, &boundaries)) {
    return false;
  }
  std::vector<size_t> conditionRoots;
  for (const auto& condition : conditions) {
    conditionRoots.push_back(condition.value);
  }
  conditionRoots.push_back(pose.values[3][3]);
  expression->Outputs(conditionRoots);
  for (size_t i = 0; i + 1 < boundaries.size(); ++i) {
    std::string reason;
    if (!CheckOrderedProjectionInterval(*expression, conditions, boundaries[i], boundaries[i + 1],
                                        0, std::max<size_t>(_budget.maxDepth, 1), &reason)) {
      RejectTrack(reason, layer);
      return false;
    }
  }
  AppendProjectedExpression(&evaluator, pose);
  TrackMetricTolerance tolerance(&_budget, _positionTolerance);
  SVGCompiledNumericTrack compiled;
  if (!SVGTrackCompiler::CompileLinear(evaluator, {}, clock, &_budget, &compiled, boundaries)) {
    return false;
  }
  std::vector<SVGCompiledTransformPart> parts = {};
  for (const auto& operation : evaluator.operations) {
    parts.push_back({operation.type, operation.first, operation.count});
  }
  SmilTiming timing;
  if (!ResolveTiming(clock, &timing)) {
    RejectTrack("ordered pose clock cannot be represented.", layer);
    return false;
  }
  if (!SimplifyTransformTrack(compiled, parts, &plan->numeric)) {
    RejectTrack("ordered pose has no valid SVG transform decomposition.", layer);
    return false;
  }
  plan->valid = true;
  return true;
}

bool SVGAnimationWriter::BuildLayerTransformPlan(const Layer* layer, LayerTransformPlan* plan) {
  if (layer == nullptr || !HasTransformAnimation(layer) || plan == nullptr) {
    return false;
  }
  plan->layer = layer;
  TrackMetricTolerance tolerance(&_budget, _positionTolerance);
  bool affineComponents = layer->rotationX == 0 && layer->rotationY == 0 && layer->perspective == 0;
  const auto* bindings = BindingsFor(layer);
  const auto* matrix = FindBinding(layer, "matrix");
  bool ordered = false;
  for (const auto& binding : *bindings) {
    auto descriptor = DescribeSVGChannel(layer->nodeType(), binding.channel->name);
    if (descriptor.consumer != SVGChannelConsumer::LayerPose) {
      continue;
    }
    if (!ValidateOutput(layer, binding.channel->name.c_str(), SVGChannelConsumer::LayerPose,
                        SVGChannelRepresentation::Transform)) {
      return false;
    }
    const auto& name = binding.channel->name;
    affineComponents = affineComponents && name != "matrix3D" && name != "rotation.x" &&
                       name != "rotation.y" && name != "perspective" && name != "anchor.z" &&
                       name != "z" && name != "scale.z";
    ordered = ordered || (matrix != nullptr && name != "matrix" && name != "anchor.x" &&
                          name != "anchor.y" && name != "z");
  }
  if (affineComponents && matrix != nullptr && !ordered && layer->matrix3D.isIdentity()) {
    return BuildLayerMatrixTransformPlan(layer, plan);
  }
  if (affineComponents && matrix == nullptr && layer->matrix.isIdentity() &&
      layer->matrix3D.isIdentity()) {
    return BuildLayerComponentTransformPlan(layer, plan);
  }
  return BuildLayerOrderedTransformPlan(layer, plan);
}

bool SVGAnimationWriter::PrepareLayerTransform(const Layer* layer, bool* hosted) {
  if (hosted != nullptr) {
    *hosted = false;
  }
  _pendingLayerTransform.reset();
  if (layer == nullptr || !HasTransformAnimation(layer)) {
    return false;
  }
  auto plan = std::make_unique<LayerTransformPlan>();
  plan->layer = layer;
  if (!BuildLayerTransformPlan(layer, plan.get())) {
    _pendingLayerTransform = std::move(plan);
    return false;
  }
  if (hosted != nullptr) {
    *hosted = !plan->exactTranslate && plan->numeric.parts.size() > 1;
  }
  _pendingLayerTransform = std::move(plan);
  return true;
}

namespace {

bool TransformTrackInitialMatrix(const SVGTransformTrackPlan& plan, Matrix* result) {
  if (result == nullptr) {
    return false;
  }
  Matrix matrix = Matrix::Identity();
  const auto& values = plan.track.initialValue;
  for (const auto& part : plan.parts) {
    if (part.first > values.size() || part.count > values.size() - part.first) {
      return false;
    }
    for (size_t index = 0; index < part.count; ++index) {
      if (!std::isfinite(values[part.first + index])) {
        return false;
      }
    }
    Matrix partMatrix = Matrix::Identity();
    if (part.type == "translate" && part.count == 2) {
      partMatrix = Matrix::Translate(static_cast<float>(values[part.first]),
                                     static_cast<float>(values[part.first + 1]));
    } else if (part.type == "scale" && part.count == 2) {
      partMatrix = Matrix::Scale(static_cast<float>(values[part.first]),
                                 static_cast<float>(values[part.first + 1]));
    } else if (part.type == "rotate" && part.count == 1) {
      partMatrix = Matrix::Rotate(static_cast<float>(values[part.first]));
    } else if (part.type == "skewX" && part.count == 1) {
      partMatrix.c =
          std::tan(static_cast<float>(values[part.first]) * 3.14159265358979323846f / 180.0f);
    } else if (part.type == "skewY" && part.count == 1) {
      partMatrix.b =
          std::tan(static_cast<float>(values[part.first]) * 3.14159265358979323846f / 180.0f);
    } else {
      return false;
    }
    matrix = matrix * partMatrix;
  }
  *result = matrix;
  return std::isfinite(matrix.a) && std::isfinite(matrix.b) && std::isfinite(matrix.c) &&
         std::isfinite(matrix.d) && std::isfinite(matrix.tx) && std::isfinite(matrix.ty);
}

}  // namespace

bool SVGAnimationWriter::EmitLayerTransformHosts(XMLBuilder& out, const LayerTransformPlan& plan,
                                                 size_t* hostCount) {
  if (hostCount == nullptr) {
    return false;
  }
  *hostCount = 0;
  if (!plan.valid) {
    return false;
  }
  if (plan.exactTranslate) {
    return WriteAnimateElement(out, &_budget, "transform", "translate", true, plan.exactSequence,
                               plan.exactTiming, nullptr, nullptr, &_clockIdPool);
  }
  if (plan.numeric.parts.size() <= 1) {
    return EmitTransformPlanInline(out, plan.numeric, &_budget, &_clockIdPool);
  }
  Matrix baseMatrix = BuildLayerMatrix(plan.layer);
  if (!TransformTrackInitialMatrix(plan.numeric, &baseMatrix)) {
    baseMatrix = BuildLayerMatrix(plan.layer);
  }
  std::string baseTransform = FormatTransformMatrix(baseMatrix);
  size_t opened = 0;
  if (!OpenTransformHosts(out, plan.numeric, baseTransform, &opened)) {
    return false;
  }
  *hostCount = opened;
  return true;
}

bool SVGAnimationWriter::WriteLayerTransformHosts(XMLBuilder& out, const Layer* layer,
                                                  size_t* hostCount) {
  if (hostCount == nullptr) {
    return false;
  }
  *hostCount = 0;
  if (layer == nullptr || !HasTransformAnimation(layer)) {
    return false;
  }
  std::unique_ptr<LayerTransformPlan> owned = nullptr;
  const LayerTransformPlan* plan = nullptr;
  if (_pendingLayerTransform != nullptr && _pendingLayerTransform->layer == layer) {
    owned = std::move(_pendingLayerTransform);
    plan = owned.get();
  } else {
    owned = std::make_unique<LayerTransformPlan>();
    owned->layer = layer;
    if (!BuildLayerTransformPlan(layer, owned.get())) {
      return false;
    }
    plan = owned.get();
  }
  return EmitLayerTransformHosts(out, *plan, hostCount);
}

bool SVGAnimationWriter::WriteLayerTransformAnimates(XMLBuilder& out, const Layer* layer) {
  if (layer == nullptr || !HasTransformAnimation(layer)) {
    return false;
  }
  size_t hostCount = 0;
  if (!WriteLayerTransformHosts(out, layer, &hostCount)) {
    return false;
  }
  for (size_t i = 0; i < hostCount; ++i) {
    out.closeElement();
  }
  return true;
}

Matrix SVGAnimationWriter::LayerTransformBaseMatrix(const Layer* layer) {
  if (layer == nullptr) {
    return {};
  }
  std::unique_ptr<LayerTransformPlan> owned = nullptr;
  const LayerTransformPlan* plan = nullptr;
  if (_pendingLayerTransform != nullptr && _pendingLayerTransform->layer == layer) {
    plan = _pendingLayerTransform.get();
  } else {
    owned = std::make_unique<LayerTransformPlan>();
    owned->layer = layer;
    if (!BuildLayerTransformPlan(layer, owned.get()) || !owned->valid) {
      return BuildLayerMatrix(layer);
    }
    plan = owned.get();
  }
  if (plan == nullptr || !plan->valid) {
    return BuildLayerMatrix(layer);
  }
  if (plan->exactTranslate || plan->numeric.parts.empty()) {
    return BuildLayerMatrix(layer);
  }
  Matrix result = BuildLayerMatrix(layer);
  if (!TransformTrackInitialMatrix(plan->numeric, &result)) {
    return BuildLayerMatrix(layer);
  }
  return result;
}

bool SVGAnimationWriter::WriteVisibilityAnimate(XMLBuilder& out, const Node* target) {
  auto* binding = FindBinding(target, "visible");
  if (binding == nullptr) {
    return false;
  }
  if (!ValidateOutput(target, "visible", SVGChannelConsumer::LayerComposite,
                      SVGChannelRepresentation::Visibility)) {
    return false;
  }
  if (binding->channel->valueType() != ChannelValueType::Bool) {
    RejectTrack("visibility animation requires a bool payload.", target);
    return false;
  }
  SmilTiming timing;
  if (!ResolveTiming(*binding, &timing)) {
    RejectTrack("visibility animation has an invalid content clock.", target);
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
  sequence.clockId = ClockIdentity({}, &_budget, &_clockIdPool);
  for (const auto& event : compiled.events) {
    AppendSmilEvent(&sequence, event.frame, compiled.clock,
                    std::get<bool>(event.value) ? "visible" : "hidden");
  }
  for (const auto& segment : compiled.segments) {
    SmilGate gate = {};
    gate.start = segment.startFrame / compiled.clock.endFrame();
    gate.end = segment.endFrame / compiled.clock.endFrame();
    gate.startValue = std::get<bool>(segment.startValue) ? "visible" : "hidden";
    gate.endValue = gate.startValue;
    gate.kind = SVGCompiledSegmentKind::Hold;
    gate.tickAligned = true;
    sequence.gates.push_back(std::move(gate));
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "visibility", nullptr, false, sequence, timing, nullptr,
                             nullptr, &_clockIdPool);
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
  auto representation = std::string(attributeName) == "opacity"
                            ? SVGChannelRepresentation::Opacity
                            : SVGChannelRepresentation::Attribute;
  if (!ValidateOutput(target, channelName, descriptor.consumer, representation)) {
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
  float sequenceScale = 1.0f;
  if (!integer && std::strcmp(channelName, "width") == 0 && target != nullptr &&
      target->nodeType() == NodeType::Stroke) {
    const auto* stroke = static_cast<const Stroke*>(target);
    tgfx::StrokeAlignmentPlan plan = {};
    if (!ResolveStrokeAlignmentPlan(stroke, &plan)) {
      _budget.reject("stroke alignment plan is invalid");
      return false;
    }
    if (plan.widthScale > 0.0f) {
      sequenceScale = plan.widthScale;
    }
  }
  SmilSequence sequence;
  bool built = integer
                   ? BuildIntSequence(target, binding->channel, SVGTrackCompiler::Clock(*binding),
                                      &_budget, &sequence, &_clockIdPool)
                   : BuildFloatSequence(binding->channel, SVGTrackCompiler::Clock(*binding),
                                        sequenceScale, minValue, maxValue, &sequence, &_budget,
                                        timing.initialFrame, &_clockIdPool);
  if (!built) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, attributeName, nullptr, false, sequence, timing,
                             nullptr, nullptr, &_clockIdPool);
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
    const auto widthChange = ClassifyStrokeDashWidth(stroke);
    if (widthChange == SVGStrokeDashWidthChange::FixedNative) {
      if (!WriteStrokeDashArrayAnimates(out, stroke)) {
        return false;
      }
      wrote = true;
    }
    if (widthChange != SVGStrokeDashWidthChange::AdaptiveConflict &&
        widthChange != SVGStrokeDashWidthChange::FixedUnsupported) {
      wrote = WriteChannelAnimate(out, stroke, "width", "stroke-width") || wrote;
    }
    wrote = WriteChannelAnimate(out, stroke, "dashOffset", "stroke-dashoffset") || wrote;
    wrote = WriteChannelAnimate(out, stroke, "miterLimit", "stroke-miterlimit") || wrote;
  }
  return wrote && !failed();
}

bool SVGAnimationWriter::WriteStrokeDashArrayAnimates(XMLBuilder& out, const Stroke* stroke) {
  if (stroke == nullptr || _plan == nullptr) {
    return false;
  }
  const auto* binding = FindBinding(stroke, "width");
  if (binding == nullptr) {
    return false;
  }
  SmilSequence sequence = {};
  SmilTiming timing = {};
  if (!BuildFixedStrokeDashSequence(this, stroke, binding, &sequence, &timing)) {
    return false;
  }
  return WriteAnimateElement(out, &_budget, "stroke-dasharray", nullptr, false, sequence, timing,
                             nullptr, nullptr, &_clockIdPool) &&
         !out.failed();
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

bool SVGAnimationWriter::StopColorTrackMixesColorSpaces(const ColorStop* stop) const {
  if (!HasStopColorAnimates(stop)) {
    return false;
  }
  auto* binding = FindBinding(stop, "color");
  if (binding->channel->valueType() != ChannelValueType::Color) {
    return false;
  }
  const auto* channel = static_cast<const TypedChannel<Color>*>(binding->channel);
  bool srgb = false;
  bool p3 = false;
  for (const auto& keyframe : channel->keyframes) {
    srgb = srgb || keyframe.value.colorSpace == ColorSpace::SRGB;
    p3 = p3 || keyframe.value.colorSpace == ColorSpace::DisplayP3;
  }
  return srgb && p3;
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
                           &alphaSequence, &_budget, timing.initialFrame, &_clockIdPool)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&colorSequence);
    ApplyPingPong(&alphaSequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "stop-color", nullptr, false, colorSequence, timing,
                             nullptr, nullptr, &_clockIdPool) &&
         WriteAnimateElement(out, &_budget, "stop-opacity", nullptr, false, alphaSequence, timing,
                             nullptr, nullptr, &_clockIdPool);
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
  const auto* radius = FindBinding(gradient, "radius");
  if (radius != nullptr) {
    // A negative radius is invalid in SVG and cannot be baked either; rejecting the track is the
    // only representation that does not invent a different gradient.
    std::vector<SVGInterval> ranges = {};
    if (!SVGTrackCompiler::Range(radius->channel, 0, radius->animation->duration, &ranges) ||
        ranges.empty()) {
      _budget.reject("radial gradient radius has no finite source range");
      return false;
    }
    if (ranges.front().low < 0) {
      _budget.reject("radial gradient radius reaches a negative value");
      return false;
    }
  }
  return WriteChannelAnimate(out, gradient, "radius", "r") || wrote;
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
  sequence.clockId = ClockIdentity({}, &_budget, &_clockIdPool);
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
  return WriteAnimateElement(out, &_budget, "d", nullptr, false, sequence, timing, nullptr, nullptr,
                             &_clockIdPool);
}

namespace {

bool SetTextVariantFailure(std::string* failure, const std::string& message) {
  if (failure != nullptr) {
    *failure = message;
  }
  return false;
}

bool CheckTextVariantSampleQuota(SVGTrackBudget* budget, size_t keyCount, size_t trackCount,
                                 std::string* failure) {
  if (budget == nullptr || trackCount == 0) {
    return true;
  }
  const std::string message = "Text.text variant opacity tracks exceed the output sample budget.";
  if (keyCount == 0 || keyCount > budget->maxSamplesPerTrack) {
    budget->reject(message);
    return SetTextVariantFailure(failure, message);
  }
  size_t remaining = budget->maxTotalSamples;
  remaining = budget->totalSamples >= remaining ? 0 : remaining - budget->totalSamples;
  if (budget->shared != nullptr) {
    remaining = std::min(remaining, budget->shared->remaining(SVGBudgetKind::Samples));
  }
  if (trackCount > remaining / keyCount) {
    budget->reject(message);
    return SetTextVariantFailure(failure, message);
  }
  return true;
}

bool IsWhitespaceOnlyVariant(const std::string& content) {
  for (char value : content) {
    if (value != ' ' && value != '\t' && value != '\r' && value != '\n') {
      return false;
    }
  }
  return true;
}

bool ReadTextVariantValue(const KeyValue& value, std::string* result) {
  const auto* text = std::get_if<std::string>(&value);
  if (text == nullptr || result == nullptr) {
    return false;
  }
  *result = *text;
  return true;
}

bool ActiveTextVariantAt(const std::vector<double>& times, const std::vector<std::string>& values,
                         double time, std::string* result) {
  if (times.empty() || times.size() != values.size() || result == nullptr) {
    return false;
  }
  size_t active = 0;
  for (size_t index = 0; index < times.size(); ++index) {
    if (times[index] <= time) {
      active = index;
    } else {
      break;
    }
  }
  *result = values[active];
  return true;
}

bool BuildTextVariantSchedule(const SVGCompiledTrack& compiled, double endFrame,
                              std::vector<double>* keyTimes, std::vector<std::string>* texts,
                              std::string* failure) {
  if (compiled.events.empty() || !std::isfinite(endFrame) || endFrame <= 0.0) {
    return SetTextVariantFailure(failure, "Text.text variant track has no finite schedule.");
  }
  std::vector<double> builtTimes = {};
  std::vector<std::string> builtTexts = {};
  for (const auto& event : compiled.events) {
    std::string value;
    if (!ReadTextVariantValue(event.value, &value) || !std::isfinite(event.frame) ||
        event.frame < 0.0 || event.frame > endFrame) {
      return SetTextVariantFailure(failure, "Text.text variant track has an invalid event.");
    }
    const double time = event.frame / endFrame;
    if (builtTimes.empty()) {
      if (time != 0.0) {
        return SetTextVariantFailure(failure, "Text.text variant track must begin at frame zero.");
      }
      builtTimes.push_back(0.0);
      builtTexts.push_back(value);
      continue;
    }
    if (value == builtTexts.back()) {
      continue;
    }
    if (!(time > builtTimes.back())) {
      return SetTextVariantFailure(failure,
                                   "Text.text variant track has ambiguous switch boundaries.");
    }
    builtTimes.push_back(time);
    builtTexts.push_back(value);
  }
  if (builtTimes.empty()) {
    return SetTextVariantFailure(failure, "Text.text variant track has no hold values.");
  }
  double previousEnd = 0.0;
  for (const auto& segment : compiled.segments) {
    std::string startValue;
    std::string endValue;
    if (segment.kind != SVGCompiledSegmentKind::Hold ||
        !ReadTextVariantValue(segment.startValue, &startValue) ||
        !ReadTextVariantValue(segment.endValue, &endValue) || startValue != endValue ||
        !std::isfinite(segment.startFrame) || !std::isfinite(segment.endFrame) ||
        segment.startFrame < 0.0 || segment.endFrame > endFrame ||
        segment.startFrame > segment.endFrame || segment.startFrame != previousEnd) {
      return SetTextVariantFailure(failure,
                                   "Text.text variant track is not a contiguous hold sequence.");
    }
    std::string active;
    if (!ActiveTextVariantAt(builtTimes, builtTexts, segment.startFrame / endFrame, &active) ||
        active != startValue) {
      return SetTextVariantFailure(failure,
                                   "Text.text variant track does not match its compiled holds.");
    }
    previousEnd = segment.endFrame;
  }
  if (previousEnd != endFrame) {
    return SetTextVariantFailure(failure, "Text.text variant track does not cover its clock.");
  }
  if (builtTimes.back() < 1.0) {
    builtTimes.push_back(1.0);
    builtTexts.push_back(builtTexts.back());
  }
  for (size_t index = 0; index < builtTimes.size(); ++index) {
    if (!std::isfinite(builtTimes[index]) || builtTimes[index] < 0.0 || builtTimes[index] > 1.0 ||
        (index > 0 && !(builtTimes[index] > builtTimes[index - 1]))) {
      return SetTextVariantFailure(failure, "Text.text variant key times are not ordered.");
    }
  }
  if (builtTimes.front() != 0.0 || builtTimes.back() != 1.0) {
    return SetTextVariantFailure(failure, "Text.text variant key times must span the clock.");
  }
  *keyTimes = std::move(builtTimes);
  *texts = std::move(builtTexts);
  return true;
}

bool ShapeTextVariant(const Text* text, Text* probe, const std::string& content,
                      LayoutContext* context, const TextLayoutParams& params,
                      SVGTextVariant* variant, std::string* failure) {
  variant->text = content;
  variant->layoutRuns.clear();
  variant->empty = true;
  if (content.empty()) {
    return true;
  }
  if (content.find('\n') != std::string::npos || content.find('\r') != std::string::npos) {
    return SetTextVariantFailure(failure, "Text.text variant cannot switch multiline content.");
  }
  TextGlyphParams glyph = MakeGlyphParams(text);
  if (!glyph.valid || !SetGlyphParamsString(glyph, "text", content)) {
    return SetTextVariantFailure(failure, "Text.text variant cannot reserve its shaping input.");
  }
  if (probe == nullptr) {
    return SetTextVariantFailure(failure, "Text.text variant has no shaping probe.");
  }
  TextLayoutResult result = TextLayout::Layout({{probe, glyph}}, params, context, false);
  if (result.status == TextLayoutStatus::Failed) {
    return SetTextVariantFailure(failure, "Text.text variant shaping failed.");
  }
  const auto status = result.getTextStatus(probe);
  if (status == TextLayoutStatus::Failed || status == TextLayoutStatus::Uninitialized) {
    return SetTextVariantFailure(failure, "Text.text variant shaping failed.");
  }
  if (status == TextLayoutStatus::ValidEmpty) {
    return true;
  }
  auto runs = result.extractLayoutRuns(probe);
  if (runs.empty()) {
    return SetTextVariantFailure(failure, "Text.text variant produced no layout runs.");
  }
  size_t glyphCount = 0;
  for (const auto& run : runs) {
    if (run.font.getTypeface() == nullptr) {
      return SetTextVariantFailure(failure, "Text.text variant has no resolved typeface.");
    }
    if (run.glyphs.size() > std::numeric_limits<size_t>::max() - glyphCount) {
      return SetTextVariantFailure(failure, "Text.text variant glyph count is not representable.");
    }
    glyphCount += run.glyphs.size();
  }
  if (glyphCount == 0 || IsWhitespaceOnlyVariant(content)) {
    return true;
  }
  variant->layoutRuns = std::move(runs);
  variant->empty = false;
  return true;
}

}  // namespace

bool SVGAnimationWriter::HasTextContentAnimates(const Node* text) const {
  if (_plan == nullptr || text == nullptr || text->nodeType() != NodeType::Text) {
    return false;
  }
  const auto* bindings = BindingsFor(text);
  if (bindings == nullptr) {
    return false;
  }
  for (const auto& binding : *bindings) {
    if (binding.channel != nullptr && binding.channel->name == "text") {
      return true;
    }
  }
  return false;
}

bool SVGAnimationWriter::BuildTextVariantAnimation(const Text* text,
                                                   SVGTextVariantAnimation* animation,
                                                   std::string* failure) {
  if (text == nullptr || animation == nullptr || _plan == nullptr) {
    return SetTextVariantFailure(failure, "Text.text variant animation has no target or plan.");
  }
  const auto* bindings = BindingsFor(text);
  if (bindings == nullptr) {
    return SetTextVariantFailure(failure, "Text.text variant animation has no runtime bindings.");
  }
  const SVGAnimationBinding* textBinding = nullptr;
  size_t textCount = 0;
  for (const auto& binding : *bindings) {
    if (binding.channel != nullptr && binding.channel->name == "text") {
      ++textCount;
      textBinding = &binding;
    }
  }
  if (textCount != 1 || textBinding == nullptr) {
    return SetTextVariantFailure(
        failure, "Text.text animation requires a single independent string binding.");
  }
  std::string validation;
  if (!ValidateSVGTextTextHold(text, *textBinding, &validation)) {
    return SetTextVariantFailure(failure, validation);
  }
  SmilTiming timing = {};
  if (!ResolveTiming(*textBinding, &timing) || timing.paused || timing.mirror ||
      timing.repeatIndefinite || timing.phase != 0.0 || timing.repeatStartSeconds != 0.0 ||
      timing.repeatStartUs != 0 || timing.beginUs != 0 || !timing.begin.empty() ||
      timing.durationUs <= 0) {
    return SetTextVariantFailure(
        failure, "Text.text animation requires a playing once clock with zero offset.");
  }
  SVGTrackClock clock = SVGTrackCompiler::Clock(*textBinding);
  const double endFrame = clock.endFrame();
  if (!std::isfinite(endFrame) || endFrame <= 0.0) {
    return SetTextVariantFailure(failure, "Text.text animation has no finite content clock.");
  }
  SVGCompiledTrack compiled = {};
  if (!SVGTrackCompiler::CompileForTarget(text, textBinding->channel, clock, &_budget, &compiled)) {
    const std::string reason = _budget.failureReason;
    return SetTextVariantFailure(
        failure, reason.empty() ? "Text.text variant track cannot be compiled." : reason);
  }
  std::vector<double> keyTimes = {};
  std::vector<std::string> boundaryTexts = {};
  if (!BuildTextVariantSchedule(compiled, endFrame, &keyTimes, &boundaryTexts, failure)) {
    return false;
  }
  const size_t keyCount = keyTimes.size();
  std::unordered_map<std::string_view, size_t> variantIndex = {};
  variantIndex.reserve(boundaryTexts.size());
  std::vector<const std::string*> variantContents = {};
  variantContents.reserve(boundaryTexts.size());
  for (const auto& content : boundaryTexts) {
    auto inserted = variantIndex.emplace(std::string_view(content), variantContents.size());
    if (inserted.second) {
      variantContents.push_back(&content);
    }
  }
  const size_t variantCount = variantContents.size();
  if (variantCount == 0) {
    return SetTextVariantFailure(failure, "Text.text variant track has no hold values.");
  }
  if (!CheckTextVariantSampleQuota(&_budget, keyCount, variantCount > 1 ? variantCount : 0,
                                   failure)) {
    return false;
  }
  animation->variants.resize(variantCount);
  std::shared_ptr<AllocationBudget> layoutBudget =
      _budget.shared != nullptr ? std::shared_ptr<AllocationBudget>(_budget.shared)
                                : GetAllocationBudget();
  ScopedAllocationBudget layoutBudgetScope(layoutBudget);
  const TextLayoutParams params = MakeStandaloneParams(text);
  LayoutContext context(
      textBinding->contextDoc == nullptr ? nullptr : &textBinding->contextDoc->fontConfig());
  auto probeDocument = PAGXDocument::Make(0, 0);
  auto* probe = probeDocument == nullptr ? nullptr : probeDocument->makeNode<Text>();
  for (size_t index = 0; index < variantCount; ++index) {
    SVGTextVariant& variant = animation->variants[index];
    if (!ShapeTextVariant(text, probe, *variantContents[index], &context, params, &variant,
                          failure)) {
      return false;
    }
    size_t glyphCount = 0;
    for (const auto& run : variant.layoutRuns) {
      if (run.glyphs.size() > std::numeric_limits<size_t>::max() - glyphCount) {
        return SetTextVariantFailure(failure,
                                     "Text.text variant glyph count is not representable.");
      }
      glyphCount += run.glyphs.size();
    }
    if (glyphCount > 0 && _budget.shared != nullptr &&
        !_budget.shared->consume(SVGBudgetKind::Glyphs, glyphCount, ActiveInstancePath(), text)) {
      return SetTextVariantFailure(failure, _budget.shared->failureReason());
    }
  }
  animation->activeVariant.clear();
  animation->activeVariant.reserve(keyCount);
  std::vector<size_t> activeCounts(variantCount, 0);
  for (const auto& content : boundaryTexts) {
    auto found = variantIndex.find(std::string_view(content));
    if (found == variantIndex.end() || found->second >= variantCount) {
      return SetTextVariantFailure(failure, "Text.text variant schedule is not indexed.");
    }
    animation->activeVariant.push_back(found->second);
    ++activeCounts[found->second];
  }
  size_t mixedTracks = 0;
  for (size_t index = 0; index < variantCount; ++index) {
    auto& variant = animation->variants[index];
    variant.mixed = activeCounts[index] > 0 && activeCounts[index] < keyCount;
    if (!variant.empty && variant.mixed) {
      ++mixedTracks;
    }
  }
  if (!CheckTextVariantSampleQuota(&_budget, keyCount, mixedTracks, failure)) {
    return false;
  }
  animation->keyTimes = std::move(keyTimes);
  animation->durationSeconds = timing.durationSeconds;
  animation->durationUs = timing.durationUs;
  return true;
}

const SVGTextVariantAnimation* SVGAnimationWriter::PrepareTextVariantAnimation(const Text* text) {
  if (_plan == nullptr || text == nullptr || text->nodeType() != NodeType::Text) {
    return nullptr;
  }
  const std::string scope = ActiveInstancePath();
  for (const auto& cached : _textVariantAnimations) {
    if (cached != nullptr && cached->source == text && cached->instancePath == scope) {
      return cached->valid ? cached.get() : nullptr;
    }
  }
  auto animation = std::make_unique<SVGTextVariantAnimation>();
  animation->source = text;
  animation->instancePath = scope;
  std::string failure;
  if (!BuildTextVariantAnimation(text, animation.get(), &failure)) {
    if (failure.empty()) {
      failure = "Text.text animation cannot be represented as discrete variants.";
    }
    _textVariantAnimations.push_back(std::move(animation));
    RejectTrack(failure, text, "text");
    return nullptr;
  }
  animation->valid = true;
  auto* result = animation.get();
  _textVariantAnimations.push_back(std::move(animation));
  return result;
}

bool SVGAnimationWriter::WriteTextVariantOpacityAnimate(XMLBuilder& out,
                                                        const SVGTextVariantAnimation& animation,
                                                        size_t variantIndex) {
  if (!animation.valid || variantIndex >= animation.variants.size() ||
      animation.keyTimes.size() < 2 ||
      animation.activeVariant.size() != animation.keyTimes.size()) {
    return false;
  }
  const size_t keyCount = animation.keyTimes.size();
  std::vector<std::string> values = {};
  values.reserve(keyCount);
  const bool firstVisible = animation.activeVariant.front() == variantIndex;
  bool mixed = false;
  for (size_t key = 0; key < keyCount; ++key) {
    const bool visible = animation.activeVariant[key] == variantIndex;
    mixed = mixed || (visible != firstVisible);
    values.emplace_back(visible ? "1" : "0");
  }
  if (!mixed || !_budget.reserve(values.size(), 0)) {
    return false;
  }
  SmilSequence sequence = {};
  sequence.discrete = true;
  sequence.compactDiscrete = true;
  sequence.initialValue = values.front();
  sequence.finalValue = values.back();
  sequence.values = std::move(values);
  sequence.keyTimes = animation.keyTimes;
  SmilTiming timing = {};
  timing.durationSeconds = animation.durationSeconds;
  timing.durationUs = animation.durationUs;
  return WriteAnimateElement(out, &_budget, "opacity", nullptr, false, sequence, timing, nullptr,
                             nullptr, &_clockIdPool);
}

bool SVGAnimationWriter::RejectTextVariantScope(const Text* text, const std::string& reason) {
  if (text == nullptr) {
    return false;
  }
  RejectTrack(reason, text, "text");
  return _strict;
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
  if (!ValidateOutput(node, "x", SVGChannelConsumer::PreparedText,
                      SVGChannelRepresentation::Transform) ||
      !ValidateOutput(node, "y", SVGChannelConsumer::PreparedText,
                      SVGChannelRepresentation::Transform)) {
    return false;
  }
  const auto* text = static_cast<const Text*>(node);
  auto position = text->renderPosition();
  SVGExpressionEvaluator expression;
  auto x = xBinding == nullptr ? expression.Constant(position.x) : expression.Keyframe(*xBinding);
  auto y = yBinding == nullptr ? expression.Constant(position.y) : expression.Keyframe(*yBinding);
  x = expression.Binary(SVGExpressionOperator::Subtract, x, expression.Constant(position.x));
  y = expression.Binary(SVGExpressionOperator::Subtract, y, expression.Constant(position.y));
  expression.Outputs({x, y});
  return WriteExpressionAttribute(out, expression, &_budget, "transform", "translate", true,
                                  &_clockIdPool);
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
                                 SVGTrackBudget* budget, SVGClockIdPool* clockIds) {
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
  sequence.clockId = ClockIdentity({}, budget, clockIds);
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
  return WriteAnimateElement(out, budget, "d", nullptr, false, sequence, timing, nullptr, nullptr,
                             clockIds);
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
    return WritePolystarRoundnessTrack(out, polystar, *list, &_budget, &_clockIdPool);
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
    sequence.compactDiscrete = topologySensitive;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "d", nullptr, false, sequence, timing, nullptr, nullptr,
                             &_clockIdPool);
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
  sequence.compactDiscrete = track.discrete;
  if (!track.discrete) {
    sequence.initialValue = track.values.front();
    sequence.finalValue = track.values.back();
    sequence.gates.reserve(track.values.size() - 1);
    for (size_t i = 0; i + 1 < track.values.size(); ++i) {
      SmilGate gate = {};
      gate.start = track.keyTimes[i];
      gate.end = track.keyTimes[i + 1];
      gate.startValue = track.values[i];
      gate.endValue = track.values[i + 1];
      gate.kind = gate.startValue == gate.endValue ? SVGCompiledSegmentKind::Hold
                                                   : SVGCompiledSegmentKind::Linear;
      gate.tickAligned = true;
      sequence.gates.push_back(std::move(gate));
    }
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "d", nullptr, false, sequence, timing, nullptr, nullptr,
                             &_clockIdPool);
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

static void CollectResolvedShapePaths(const std::vector<Element*>& elements,
                                      std::vector<const Path*>* paths) {
  if (paths == nullptr) {
    return;
  }
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    auto type = element->nodeType();
    if (type == NodeType::Path) {
      paths->push_back(static_cast<const Path*>(element));
    } else if (type == NodeType::Group || type == NodeType::TextBox) {
      CollectResolvedShapePaths(static_cast<const Group*>(element)->elements, paths);
    }
  }
}

static bool BuildPathDataWithPoints(const PathData& source, const std::vector<Point>& points,
                                    PathData* result) {
  if (result == nullptr || points.size() != source.points().size()) {
    return false;
  }
  size_t pointIndex = 0;
  for (auto verb : source.verbs()) {
    size_t count = static_cast<size_t>(PathData::PointsPerVerb(verb));
    if (count > points.size() - std::min(pointIndex, points.size())) {
      return false;
    }
    switch (verb) {
      case PathVerb::Move:
        result->moveTo(points[pointIndex].x, points[pointIndex].y);
        break;
      case PathVerb::Line:
        result->lineTo(points[pointIndex].x, points[pointIndex].y);
        break;
      case PathVerb::Quad:
        result->quadTo(points[pointIndex].x, points[pointIndex].y, points[pointIndex + 1].x,
                       points[pointIndex + 1].y);
        break;
      case PathVerb::Cubic:
        result->cubicTo(points[pointIndex].x, points[pointIndex].y, points[pointIndex + 1].x,
                        points[pointIndex + 1].y, points[pointIndex + 2].x,
                        points[pointIndex + 2].y);
        break;
      case PathVerb::Close:
        result->close();
        break;
    }
    pointIndex += count;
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
  if (context.scope == nullptr || context.sources == nullptr || context.sampled == nullptr ||
      context.trims == nullptr || context.corners == nullptr || result == nullptr ||
      context.resolver == nullptr) {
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
      if (path->data == nullptr) {
        return false;
      }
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
  std::vector<const Path*> resolvedPaths = {};
  CollectResolvedShapePaths(resolved, &resolvedPaths);
  for (const auto* path : resolvedPaths) {
    if (!SameSourceSet(context.resolver->sourcesOf(path), sources)) {
      continue;
    }
    if (path->data == nullptr) {
      return false;
    }
    const ShapeGeometryOverride* pointOverride = nullptr;
    for (const auto& override : overrides) {
      if (override.hasPoints && override.target == path) {
        pointOverride = &override;
        break;
      }
    }
    if (pointOverride != nullptr) {
      PathData data = PathDataFromSVGString("");
      if (!BuildPathDataWithPoints(*path->data, pointOverride->points, &data) || data.isEmpty()) {
        return false;
      }
      auto renderPos = path->renderPosition();
      auto scale = path->renderScale();
      if (renderPos.x != 0.0f || renderPos.y != 0.0f || scale != 1.0f) {
        data.transform(Matrix::Translate(renderPos.x, renderPos.y) * Matrix::Scale(scale, scale));
      }
      result->d = PathDataToSVGString(data);
      result->points = data.points();
      result->verbs = data.verbs();
      return !result->d.empty();
    }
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
  // The refined values are path coordinates, so the position tolerance decides whether a linear
  // blend between two baked frames is exact; the stricter scalar tolerance would over-subdivide
  // every frame of a sampled geometry track.
  if (stable && error <= _positionTolerance) {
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

bool SVGAnimationWriter::BuildShapeDataTrack(const Element* source,
                                             const std::vector<Element*>& scope,
                                             ModifierResolver* resolver,
                                             SVGSampledDataTrack* track) {
  if (_plan == nullptr || source == nullptr || track == nullptr) {
    return false;
  }
  std::vector<const Element*> sources = {source};
  std::vector<SVGSampledShapeBinding> sampled = {};
  std::vector<TrimPath*> animatedTrims = {};
  std::vector<RoundCorner*> animatedCorners = {};
  auto* sourceBindings = BindingsFor(source);
  bool sourceIsGeometry =
      source->nodeType() == NodeType::Rectangle || source->nodeType() == NodeType::Ellipse ||
      source->nodeType() == NodeType::Path || source->nodeType() == NodeType::Polystar;
  if (sourceIsGeometry && sourceBindings != nullptr && HasBakedShapeAnimates(source)) {
    for (const auto& binding : *sourceBindings) {
      sampled.push_back({source, &binding});
    }
  }
  if (!sourceIsGeometry) {
    for (auto* element : scope) {
      if (element == nullptr) {
        continue;
      }
      auto type = element->nodeType();
      if (type != NodeType::Rectangle && type != NodeType::Ellipse && type != NodeType::Path &&
          type != NodeType::Polystar) {
        continue;
      }
      auto* list = BindingsFor(element);
      if (list == nullptr || !HasBakedShapeAnimates(element)) {
        continue;
      }
      for (const auto& binding : *list) {
        sampled.push_back({element, &binding});
      }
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
  return BuildSampledShapeDataTrack(sources, sampled, scope, animatedTrims, animatedCorners,
                                    resolver, nullptr, track);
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
  return BuildSampledShapeDataTrack(sources, sampled, scope, animatedTrims, animatedCorners,
                                    resolver, baked, track);
}

bool SVGAnimationWriter::BuildSampledShapeDataTrack(
    const std::vector<const Element*>& sources, const std::vector<SVGSampledShapeBinding>& sampled,
    const std::vector<Element*>& scope, const std::vector<TrimPath*>& animatedTrims,
    const std::vector<RoundCorner*>& animatedCorners, ModifierResolver* resolver, const Path* baked,
    SVGSampledDataTrack* track) {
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
  // A static TrimPath/RoundCorner still makes the emitted `d` a non-linear function of an animated
  // source geometry: the modifier re-parameterizes the path, so the linear blend of the source keys
  // is not the source frame. Such a scope needs the topology probe and midpoint certificate below,
  // but not the every-frame partition reserved for an animated modifier parameter.
  bool staticOutlineModifier = false;
  for (const auto* element : scope) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::TrimPath) {
      auto* trim = static_cast<const TrimPath*>(element);
      staticOutlineModifier =
          std::find(animatedTrims.begin(), animatedTrims.end(), trim) == animatedTrims.end();
    } else if (element->nodeType() == NodeType::RoundCorner) {
      auto* corner = static_cast<const RoundCorner*>(element);
      staticOutlineModifier = std::find(animatedCorners.begin(), animatedCorners.end(), corner) ==
                              animatedCorners.end();
    }
    if (staticOutlineModifier) {
      break;
    }
  }
  for (const auto& entry : sampled) {
    if (entry.target != nullptr && entry.target->nodeType() == NodeType::Polystar &&
        entry.binding->channel->name == "pointCount") {
      topologySensitive = true;
      break;
    }
  }
  // A static modifier is usually structure-stable, so it needs midpoint-refined keys rather than
  // the every-frame partition used for a modifier whose own parameter is animated; the probe below
  // still falls back to per-frame keys if the verb sequence actually changes.
  bool needsShapeRefinement = topologySensitive || staticOutlineModifier;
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
  if (needsShapeRefinement) {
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
  // A static modifier that still changes the verb structure needs one key per frame; a stable one
  // is refined between its source keys instead of exploding into an every-frame track.
  if (staticOutlineModifier && !topologyStable) {
    auto bounds = std::minmax_element(frames.begin(), frames.end());
    double first = *bounds.first;
    double last = *bounds.second;
    size_t count = static_cast<size_t>(std::max(0.0, last - first)) + 1;
    size_t cap = std::max<size_t>(2, MaxSamplesForTrack());
    if (count > cap) {
      _budget.reject("static-modifier d track exceeds the per-track sample budget");
      return false;
    }
    for (double frame = first; frame <= last; frame += 1.0) {
      frames.push_back(frame);
    }
    frames.push_back(last);
    std::sort(frames.begin(), frames.end());
    frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  }
  if (!_budget.reserve(frames.size(), 0)) {
    return false;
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
  if (needsShapeRefinement && topologyStable) {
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
  bool singleSourceTrim = !animatedTrims.empty() && animatedCorners.empty() &&
                          sources.size() == 1 && sources.front() != nullptr &&
                          sources.front()->nodeType() != NodeType::Polystar;
  track->discrete = allHold || (needsShapeRefinement && !topologyStable && !singleSourceTrim);
  return true;
}

bool SVGAnimationWriter::WriteWrapTransformHosts(XMLBuilder& out, const Node* node,
                                                 const Matrix& parent, const Matrix& staticMatrix,
                                                 size_t* hostCount) {
  if (hostCount == nullptr) {
    return false;
  }
  *hostCount = 0;
  if (_plan == nullptr || node == nullptr) {
    return false;
  }
  const auto* group = static_cast<const Group*>(node);
  Matrix inverse = {};
  if (!InvertAffine(staticMatrix, &inverse)) {
    _budget.reject("wrapped transform requires an invertible static content matrix");
    return false;
  }
  const SVGAnimationBinding* primary = nullptr;
  bool documentClock = false;
  std::vector<const Channel*> channels;
  for (const auto* name : GroupTransformChannelNames) {
    const auto* binding = FindBinding(group, name);
    if (binding == nullptr) {
      continue;
    }
    if (!ValidateOutput(group, name, SVGChannelConsumer::GroupPose,
                        SVGChannelRepresentation::Transform)) {
      return false;
    }
    channels.push_back(binding->channel);
    documentClock = documentClock || SVGTrackCompiler::RequiresDocumentClock(binding->channel) ||
                    (primary != nullptr && !SameSourceClock(primary, binding));
    primary = primary == nullptr ? binding : primary;
  }
  if (primary == nullptr) {
    return false;
  }
  TransformExpressionEvaluator evaluator;
  evaluator.extent =
      std::max({1.0,
                _transformExtent * (std::fabs(staticMatrix.a) + std::fabs(staticMatrix.c)) +
                    std::fabs(staticMatrix.tx),
                _transformExtent * (std::fabs(staticMatrix.b) + std::fabs(staticMatrix.d)) +
                    std::fabs(staticMatrix.ty)});
  if (!std::isfinite(evaluator.extent)) {
    RejectTrack("wrapped source extent exceeds finite document-space representation.", group);
    return false;
  }
  if (!evaluator.appendConstant(parent) ||
      !AppendGroupExpression(&evaluator, this, group, documentClock) ||
      !evaluator.appendConstant(inverse)) {
    RejectTrack("wrapped transform constants lack an exact SVG operation chain.", group);
    return false;
  }
  TrackMetricTolerance tolerance(&_budget, _positionTolerance);
  SVGTrackClock clock = SVGTrackCompiler::Clock(*primary);
  std::vector<double> boundaries;
  if (documentClock && !evaluator.expression.resolveClock(&_budget, &clock, &boundaries)) {
    return false;
  }
  SVGCompiledNumericTrack compiled;
  if (!SVGTrackCompiler::CompileLinear(evaluator,
                                       documentClock ? std::vector<const Channel*>{} : channels,
                                       clock, &_budget, &compiled, boundaries)) {
    return false;
  }
  SmilTiming timing;
  if (!ResolveTiming(clock, &timing)) {
    RejectTrack("wrapped transform has an invalid source clock.", group);
    return false;
  }
  std::vector<SVGCompiledTransformPart> parts = {};
  for (const auto& operation : evaluator.operations) {
    parts.push_back({operation.type, operation.first, operation.count});
  }
  SVGTransformTrackPlan plan = {};
  if (!SimplifyTransformTrack(compiled, parts, &plan)) {
    RejectTrack("wrapped transform operations have no valid SVG representation.", group);
    return false;
  }
  if (!documentClock && channels.size() == 1) {
    MarkTransformPlanSourceKeySpan(channels.front(), clock, &plan);
  }
  if (plan.parts.size() <= 1) {
    return EmitTransformPlanInline(out, plan, &_budget, &_clockIdPool);
  }
  size_t opened = 0;
  if (!OpenTransformHosts(out, plan, std::string(), &opened)) {
    return false;
  }
  *hostCount = opened;
  return true;
}

bool SVGAnimationWriter::WriteWrapTransformAnimates(XMLBuilder& out, const Node* node,
                                                    const Matrix& parent,
                                                    const Matrix& staticMatrix) {
  size_t hostCount = 0;
  if (!WriteWrapTransformHosts(out, node, parent, staticMatrix, &hostCount)) {
    return false;
  }
  for (size_t i = 0; i < hostCount; ++i) {
    out.closeElement();
  }
  return true;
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
  if (!ValidateOutput(owner, "color", SVGChannelConsumer::Filter,
                      SVGChannelRepresentation::Attribute)) {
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
  bool wideGamut = std::get<Color>(compiled.initialValue).colorSpace != ColorSpace::SRGB;
  for (const auto& event : compiled.events) {
    wideGamut = wideGamut || std::get<Color>(event.value).colorSpace != ColorSpace::SRGB;
  }
  if (wideGamut) {
    // feColorMatrix constants are sRGB component rows; a P3 track has no equivalent matrix entry.
    RejectTrack("shadow colour animation cannot represent a Display P3 source in feColorMatrix.",
                owner);
    return false;
  }
  SmilSequence sequence;
  sequence.initialValue = ShadowColorMatrixValue(std::get<Color>(compiled.initialValue));
  sequence.finalValue = ShadowColorMatrixValue(std::get<Color>(compiled.events.back().value));
  sequence.clockId = ClockIdentity({}, &_budget, &_clockIdPool);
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
                             nullptr, &_clockIdPool);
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
                            &_budget, &sequence, &_clockIdPool)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "radius", nullptr, false, sequence, timing, nullptr,
                             nullptr, &_clockIdPool);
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
  if (!ValidateOutput(noise, "size", SVGChannelConsumer::Filter,
                      SVGChannelRepresentation::Attribute)) {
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
                            &_budget, &sequence, &_clockIdPool)) {
    return false;
  }
  if (timing.mirror) {
    ApplyPingPong(&sequence);
    timing.durationSeconds *= 2.0;
  }
  return WriteAnimateElement(out, &_budget, "baseFrequency", nullptr, false, sequence, timing,
                             nullptr, nullptr, &_clockIdPool);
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
                              &_budget, timing.initialFrame, &_clockIdPool, true)) {
        if (timing.mirror) {
          ApplyPingPong(&colorSequence);
          ApplyPingPong(&alphaSequence);
          timing.durationSeconds *= 2.0;
        }
        WriteAnimateElement(out, &_budget, paintAttribute, nullptr, false, colorSequence, timing,
                            nullptr, nullptr, &_clockIdPool);
        wrote = true;
        // Fill.alpha owns fill-opacity when both are animated; the color's own alpha then only
        // survives through the Fill.alpha baseline.
        if (alphaBinding == nullptr) {
          std::string opacityAttribute = std::string(paintAttribute) + "-opacity";
          WriteAnimateElement(out, &_budget, opacityAttribute.c_str(), nullptr, false,
                              alphaSequence, timing, nullptr, nullptr, &_clockIdPool);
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
        built =
            BuildProductSequence(factors, alphaMultiplier, SVGTrackCompiler::Clock(*alphaBinding),
                                 &_budget, &sequence, &_clockIdPool);
      } else {
        const auto* channel = static_cast<const TypedChannel<float>*>(alphaBinding->channel);
        built = BuildFloatSequence(
            channel, SVGTrackCompiler::Clock(*alphaBinding), colorAlpha * alphaMultiplier,
            std::numeric_limits<float>::lowest(), std::numeric_limits<float>::max(), &sequence,
            &_budget, timing.initialFrame, &_clockIdPool);
      }
      if (built) {
        if (timing.mirror) {
          ApplyPingPong(&sequence);
          timing.durationSeconds *= 2.0;
        }
        std::string opacityAttribute = std::string(paintAttribute) + "-opacity";
        WriteAnimateElement(out, &_budget, opacityAttribute.c_str(), nullptr, false, sequence,
                            timing, nullptr, nullptr, &_clockIdPool);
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
