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

#include "pagx/svg/SMILAnimationParser.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>
#include "pagx/DocumentAccess.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/svg/SVGParserContext.h"
#include "pagx/svg/SVGPathParser.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/PathMeasure.h"

namespace pagx {

// Bounds for values read from untrusted SVG. An unbounded duration, repeat count or rotation angle
// would otherwise expand into an unlimited number of keyframes.
static constexpr double kMaxDurationSeconds = 86400.0;
static constexpr double kMaxRepeatCount = 1000.0;
static constexpr int kMaxRotationSteps = 10000;
// Tiling an indefinite loop up to a far begin time would otherwise expand into millions of
// keyframes; stop well before that and let the tail hold the last value.
static constexpr size_t kMaxTiledKeyframes = 200000;
// Internal parse resolution: one output frame is split into this many ticks so sub-frame SMIL
// segments stay distinct until composition is quantized to the output clock.
static constexpr double kSubFrameTicks = 1048576.0;
// Internal float channel carrying an animated feFlood flood-opacity track until it is merged into
// the owning shadow filter's Color channel.
static constexpr char FilterColorAlphaChannelName[] = "__pagx_color_alpha";

static void ReportUnsupportedTextureAnimation(PAGXDocument* doc, const DOMNode* node,
                                              const std::string& attributeName) {
  if (doc == nullptr) {
    return;
  }
  auto message = "TextureFilter animation for '" + attributeName +
                 "' is not supported; the static filter "
                 "parameters are kept.";
  auto position = node != nullptr ? "line " + std::to_string(node->line) + ": " : std::string();
  doc->errors.push_back("warning: " + position + message);
  doc->diagnostics.push_back({node != nullptr ? node->line : -1, std::move(message)});
}

static bool IsTextureFilterAnimationTarget(const AnimatedNodeInfo& nodeInfo) {
  return nodeInfo.targetFilter != nullptr &&
         nodeInfo.targetFilter->nodeType() == NodeType::TextureFilter;
}

// Two keyframes on the same frame describe an instantaneous jump (opacity 1 -> 0 -> 1 within one
// frame). Marking the earlier key as Hold is not enough: tracks keyed by frame deduplicate by
// timestamp and drop the later key, leaving a constant track. Shifting the earlier key one frame
// back keeps both keys distinct in any implementation. Float property channels only (alpha and
// friends); same-frame jumps on matrix channels are not verified yet.
// Keeps keyframe times strictly increasing. A fractional repeat tail can round onto the previous
// period's last key, and a same-frame jump can leave several keys on one timestamp; tracks keyed by
// time would drop all but one of them.
template <typename T>
static void EnsureStrictlyIncreasingTimes(std::vector<Keyframe<T>>* keyframes) {
  if (keyframes == nullptr) {
    return;
  }
  for (size_t i = 1; i < keyframes->size(); ++i) {
    if ((*keyframes)[i].time <= (*keyframes)[i - 1].time) {
      (*keyframes)[i].time = (*keyframes)[i - 1].time + 1;
    }
  }
}

static void ShiftSameTimeFloatKeyframes(TypedChannel<float>* channel) {
  if (channel == nullptr || channel->keyframes.size() < 2) {
    return;
  }
  for (size_t i = 1; i < channel->keyframes.size(); ++i) {
    if (channel->keyframes[i].time == channel->keyframes[i - 1].time) {
      channel->keyframes[i - 1].interpolation = KeyframeInterpolationType::Hold;
      if (channel->keyframes[i - 1].time > 0) {
        channel->keyframes[i - 1].time -= 1;
      } else {
        channel->keyframes[i].time += 1;
      }
    }
  }
  EnsureStrictlyIncreasingTimes(&channel->keyframes);
}

static void SkipWhitespaceAndComma(const char*& ptr, const char* end) {
  while (ptr < end && (std::isspace(static_cast<unsigned char>(*ptr)) != 0 || *ptr == ',')) {
    ++ptr;
  }
}

double SMILAnimationParser::parseSMILClockValue(const std::string& value) {
  if (value.empty()) {
    return 0.0;
  }
  if (value == "indefinite") {
    return -1.0;
  }

  // Timecolon form: HH:MM:SS.ss (hours optional) or MM:SS.ss.
  if (value.find(':') != std::string::npos) {
    int hours = 0;
    int minutes = 0;
    double seconds = 0.0;
    auto firstColon = value.find(':');
    auto secondColon = value.find(':', firstColon + 1);
    if (secondColon != std::string::npos) {
      hours = std::atoi(value.substr(0, firstColon).c_str());
      minutes = std::atoi(value.substr(firstColon + 1, secondColon - firstColon - 1).c_str());
      seconds = std::atof(value.substr(secondColon + 1).c_str());
    } else {
      minutes = std::atoi(value.substr(0, firstColon).c_str());
      seconds = std::atof(value.substr(firstColon + 1).c_str());
    }
    return hours * 3600.0 + minutes * 60.0 + seconds;
  }

  // Suffix form: numeric value followed by an optional unit.
  // Detect the longest matching unit suffix first so "ms" wins over "s".
  if (value.size() >= 2 && value.compare(value.size() - 2, 2, "ms") == 0) {
    return std::atof(value.substr(0, value.size() - 2).c_str()) / 1000.0;
  }
  if (value.size() >= 3 && value.compare(value.size() - 3, 3, "min") == 0) {
    return std::atof(value.substr(0, value.size() - 3).c_str()) * 60.0;
  }
  if (value.size() >= 1 && value.back() == 's') {
    return std::atof(value.substr(0, value.size() - 1).c_str());
  }
  if (value.size() >= 1 && value.back() == 'h') {
    return std::atof(value.substr(0, value.size() - 1).c_str()) * 3600.0;
  }

  // Bare number means seconds per SMIL spec.
  return std::atof(value.c_str());
}

std::vector<double> SMILAnimationParser::parseKeyTimes(const std::string& value) {
  std::vector<double> result = {};
  if (value.empty()) {
    return result;
  }
  size_t pos = 0;
  while (pos < value.size()) {
    while (pos < value.size() && (std::isspace(static_cast<unsigned char>(value[pos])) != 0)) {
      ++pos;
    }
    if (pos >= value.size()) {
      break;
    }
    char* endPtr = nullptr;
    double num = std::strtod(value.c_str() + pos, &endPtr);
    if (endPtr == value.c_str() + pos || !std::isfinite(num) || num < 0.0 || num > 1.0) {
      return {};
    }
    result.push_back(num);
    pos = static_cast<size_t>(endPtr - value.c_str());
    while (pos < value.size() && (std::isspace(static_cast<unsigned char>(value[pos])) != 0)) {
      ++pos;
    }
    if (pos < value.size() && value[pos] == ';') {
      ++pos;
    }
  }
  if (result.empty()) {
    return result;
  }
  if (result.front() != 0.0 || result.back() != 1.0) {
    return {};
  }
  for (size_t i = 1; i < result.size(); ++i) {
    if (result[i] < result[i - 1]) {
      return {};
    }
  }
  return result;
}

std::vector<BezierControlPoints> SMILAnimationParser::parseKeySplines(const std::string& value) {
  std::vector<BezierControlPoints> result = {};
  if (value.empty()) {
    return result;
  }
  size_t pos = 0;
  while (pos < value.size()) {
    float nums[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    int filled = 0;
    while (pos < value.size() && filled < 4) {
      while (pos < value.size() && (std::isspace(static_cast<unsigned char>(value[pos])) != 0)) {
        ++pos;
      }
      if (pos >= value.size() || value[pos] == ';') {
        break;
      }
      char* endPtr = nullptr;
      double num = std::strtod(value.c_str() + pos, &endPtr);
      if (endPtr == value.c_str() + pos || !std::isfinite(num)) {
        return {};
      }
      nums[filled++] = static_cast<float>(num);
      pos = static_cast<size_t>(endPtr - value.c_str());
    }
    if (filled != 4) {
      return {};
    }
    // X components must stay within [0,1] so the bezier is a proper easing curve; all four
    // components must be finite so a malformed spline cannot poison the keyframe evaluator.
    if (!std::isfinite(nums[0]) || !std::isfinite(nums[1]) || !std::isfinite(nums[2]) ||
        !std::isfinite(nums[3]) || nums[0] < 0.0f || nums[0] > 1.0f || nums[2] < 0.0f ||
        nums[2] > 1.0f) {
      return {};
    }
    BezierControlPoints controls = {};
    controls.p1x = nums[0];
    controls.p1y = nums[1];
    controls.p2x = nums[2];
    controls.p2y = nums[3];
    result.push_back(controls);
    while (pos < value.size() && (std::isspace(static_cast<unsigned char>(value[pos])) != 0)) {
      ++pos;
    }
    if (pos < value.size() && value[pos] == ';') {
      ++pos;
    }
  }
  return result;
}

// Splits a semicolon-separated values string into trimmed tokens. Used for SMIL `values`,
// `keyTimes`, and similar list attributes.
static std::vector<std::string> SplitSemicolons(const std::string& value) {
  std::vector<std::string> result = {};
  if (value.empty()) {
    return result;
  }
  size_t start = 0;
  while (start <= value.size()) {
    auto sep = value.find(';', start);
    if (sep == std::string::npos) {
      sep = value.size();
    }
    std::string token = value.substr(start, sep - start);
    // Trim whitespace.
    auto first = token.find_first_not_of(" \t\n\r");
    auto last = token.find_last_not_of(" \t\n\r");
    if (first != std::string::npos) {
      result.push_back(token.substr(first, last - first + 1));
    }
    start = sep + 1;
  }
  return result;
}

// Parses a single SMIL transform value token ("tx,ty" or "angle" or "angle cx cy") into a list
// of floats. Space and comma are both accepted as separators. Used by parseAnimateTransform to
// extract per-keyframe parameters for each transform type.
static std::vector<float> ParseFloatParams(const std::string& token) {
  std::vector<float> result = {};
  if (token.empty()) {
    return result;
  }
  const char* ptr = token.c_str();
  const char* end = ptr + token.length();
  while (ptr < end) {
    SkipWhitespaceAndComma(ptr, end);
    if (ptr >= end) {
      break;
    }
    char* endPtr = nullptr;
    float num = std::strtof(ptr, &endPtr);
    if (endPtr == ptr) {
      break;
    }
    result.push_back(num);
    ptr = endPtr;
  }
  return result;
}

// Reads one axis of an SVG stdDeviation token. A single value applies to both axes.
static float ParseStdDeviationAxisValue(const std::string& token, size_t axisIndex) {
  auto params = ParseFloatParams(token);
  if (params.empty()) {
    return 0.0f;
  }
  if (axisIndex < params.size()) {
    return params[axisIndex];
  }
  return axisIndex == 1 ? params[0] : 0.0f;
}

static Color ParseShadowColorMatrixColor(const std::string& token) {
  auto params = ParseFloatParams(token);
  if (params.size() < 19) {
    return Color{0.0f, 0.0f, 0.0f, 1.0f, ColorSpace::SRGB};
  }
  return Color{params[4], params[9], params[14], params[18], ColorSpace::SRGB};
}

static bool HasSiblingAttributeAnimate(const std::shared_ptr<DOMNode>& element,
                                       const char* attributeName) {
  if (element == nullptr || element->parent == nullptr || attributeName == nullptr) {
    return false;
  }
  for (auto child = element->parent->getFirstChild(); child; child = child->getNextSibling()) {
    if (child.get() == element.get() ||
        (child->name != "animate" && child->name != "set")) {
      continue;
    }
    const auto* name = child->findAttribute("attributeName");
    if (name != nullptr && *name == attributeName) {
      return true;
    }
  }
  return false;
}

// Computes the bezier handles for keyframe i given the interpolation mode and splines list.
// Returns {bezierOut, bezierIn} via out params; both are zero when interpolation is not Bezier
// or i is the last keyframe.
// A segment i runs from keyframe i to i + 1. The evaluator reads the easing handles as
// keyframe[i].bezierOut and keyframe[i + 1].bezierIn, so p1 belongs to the segment start and p2 to
// the segment end; writing both onto keyframe i leaves the end handle at its default.
static void ComputeBezierOutHandle(KeyframeInterpolationType interpolation,
                                   const std::vector<BezierControlPoints>& splines, size_t i,
                                   size_t keyframeCount, Point* outBezierOut) {
  *outBezierOut = {};
  if (interpolation == KeyframeInterpolationType::Bezier && i < keyframeCount - 1 &&
      i < splines.size()) {
    outBezierOut->x = static_cast<float>(splines[i].p1x);
    outBezierOut->y = static_cast<float>(splines[i].p1y);
  }
}

static void ComputeBezierInHandle(KeyframeInterpolationType interpolation,
                                  const std::vector<BezierControlPoints>& splines, size_t i,
                                  Point* outBezierIn) {
  *outBezierIn = {};
  if (interpolation == KeyframeInterpolationType::Bezier && i > 0 && i - 1 < splines.size()) {
    outBezierIn->x = static_cast<float>(splines[i - 1].p2x);
    outBezierIn->y = static_cast<float>(splines[i - 1].p2y);
  }
}

// Reads repeatCount attribute: returns -1.0 for "indefinite", 1.0 when absent or unparseable,
// otherwise the count. A positive fractional count truncates the final repetition at that offset
// (repeatCount="1.5" plays one and a half iterations), so it is kept instead of raised to 1.
static double ParseRepeatCount(const std::string& value) {
  if (value == "indefinite") {
    return -1.0;
  }
  if (value.empty()) {
    return 1.0;
  }
  double count = std::atof(value.c_str());
  if (!std::isfinite(count) || count <= 0.0) {
    // SMIL treats a non-positive repeatCount as an error and ignores it.
    return 1.0;
  }
  return count;
}

// Resolves the effective repeat count from repeatCount and repeatDur. SMIL: repeatDur specifies
// the total duration of the repetitions, so the equivalent count is repeatDur / dur. When both
// are set, the one that expires first wins; "indefinite" repeatCount wins outright. Returns -1.0
// for indefinite, otherwise a count >= 1.0.
static double ClampRepeatCount(double count) {
  if (!std::isfinite(count) || count < 0.0) {
    return count;
  }
  return count > kMaxRepeatCount ? kMaxRepeatCount : count;
}

static double ResolveRepeatCount(const std::string& repeatCountStr, const std::string& repeatDurStr,
                                 double durSeconds) {
  double count = ParseRepeatCount(repeatCountStr);
  if (count < 0.0) {
    // repeatCount="indefinite": SMIL takes the smaller of repeatCount and repeatDur, so a finite
    // repeatDur turns the endless count into a real one instead of looping forever.
    if (repeatDurStr.empty() || repeatDurStr == "indefinite") {
      return -1.0;
    }
    const double repeatDurSeconds = SMILAnimationParser::parseSMILClockValue(repeatDurStr);
    if (durSeconds > 0.0 && repeatDurSeconds > 0.0) {
      return ClampRepeatCount(repeatDurSeconds / durSeconds);
    }
    return -1.0;
  }
  // repeatDur="indefinite" is the duration-side spelling of an endless repeat.
  if (repeatDurStr == "indefinite") {
    return repeatCountStr.empty() ? -1.0 : ClampRepeatCount(count);
  }
  double repeatDurSeconds = SMILAnimationParser::parseSMILClockValue(repeatDurStr);
  if (repeatDurSeconds > 0.0 && durSeconds > 0.0) {
    // A repeatDur shorter than one iteration is a truncated first pass, so the fraction is kept
    // rather than clamped to 1; callers end the track at that point.
    double fromDur = repeatDurSeconds / durSeconds;
    // repeatCount unset (count == 1 with an empty attribute) → repeatDur alone; both set → the
    // earlier expiry wins (the smaller count).
    if (repeatCountStr.empty() || fromDur < count) {
      count = fromDur;
    }
  }
  return ClampRepeatCount(count);
}

// A finite `end` bounds a repeatCount="indefinite" animation: SMIL stops the active duration at
// `end`, so the parser plays the iterations that fit before it instead of a single cycle that ends
// early. Shared by every parse entry so <animate>, <animateTransform> and <animateMotion> agree.
static double BoundRepeatCountByEnd(double repeatCount, const ResolvedTiming& timing,
                                    double durSeconds) {
  if (repeatCount >= 0.0 || durSeconds <= 0.0 || timing.endSeconds < 0.0) {
    return repeatCount;
  }
  if (timing.endSeconds <= timing.beginSeconds) {
    return 0.0;
  }
  return ClampRepeatCount((timing.endSeconds - timing.beginSeconds) / durSeconds);
}

// A single syncbase reference parsed from a begin/end list item:
//   id                    → target's begin
//   id.begin (+offset)    → target's begin + offset
//   id.end   (+offset)    → target's active end (begin + dur * repeats) + offset
//   id.repeat(n) (+offset)→ target's begin + dur * n + offset
struct SyncBaseRef {
  bool valid = false;
  std::string targetId = {};
  int eventKind = 0;  // 0 = begin, 1 = end, 2 = repeat(n)
  int repeatIndex = 1;
  double offsetSeconds = 0;
};

// True when the trimmed token looks like a clock value (starts with a digit, sign, or dot).
// Interactive offsets like "click" and "accessKey(...)" fail this test.
static bool IsClockToken(const std::string& token) {
  auto first = token.find_first_not_of(" \t");
  if (first == std::string::npos) {
    return false;
  }
  char c = token[first];
  return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.';
}

// SMIL interactive event names; these have no PAGX equivalent and are ignored as begin/end
// offsets. Without this check a bare "click" would be mistaken for a syncbase target id.
static bool IsInteractiveEvent(const std::string& s) {
  return s == "click" || s == "focusin" || s == "focusout" || s == "activate" || s == "mousedown" ||
         s == "mouseup" || s == "mouseover" || s == "mousemove" || s == "mouseout" ||
         s == "beginEvent" || s == "endEvent" || s == "repeatEvent" ||
         s.compare(0, 10, "accessKey(") == 0;
}

// Parses one begin/end list item. Returns a valid SyncBaseRef for syncbase syntax; clock values
// and interactive offsets (click/accessKey) are not syncbases (the caller handles those).
static SyncBaseRef ParseSyncBase(const std::string& token) {
  SyncBaseRef ref = {};
  std::string s = token;
  // Trim whitespace.
  auto first = s.find_first_not_of(" \t");
  if (first == std::string::npos) {
    return ref;
  }
  auto last = s.find_last_not_of(" \t");
  s = s.substr(first, last - first + 1);

  // Split the trailing +/- clock offset, if any. The sign must follow the event suffix and be
  // followed by a clock value: a hyphen inside a legal id ("fade-in.end") is part of the id.
  double offset = 0;
  for (size_t i = 1; i < s.size(); ++i) {
    if (s[i] != '+' && s[i] != '-') {
      continue;
    }
    if (!IsClockToken(s.substr(i + 1))) {
      continue;
    }
    // The sign only starts an offset when an event suffix precedes it, so a hyphen inside a legal
    // id ("fade-in.end") stays part of the id while "base.begin+0.5s" still splits.
    if (s.substr(0, i).rfind('.') == std::string::npos) {
      continue;
    }
    offset = SMILAnimationParser::parseSMILClockValue(s.substr(i));
    s = s.substr(0, i);
    break;
  }
  auto dot = s.rfind('.');
  if (dot == std::string::npos || dot == 0 || dot + 1 >= s.size()) {
    // A bare id (no event suffix) is a valid syncbase defaulting to the target's begin. Clock
    // values ("1s") and interactive event names ("click") must not be mistaken for ids.
    if (!s.empty() && s.find_first_of(" \t()") == std::string::npos && !IsClockToken(s) &&
        !IsInteractiveEvent(s)) {
      ref.valid = true;
      ref.targetId = s;
      ref.eventKind = 0;
      ref.offsetSeconds = offset;
    }
    return ref;
  }
  ref.targetId = s.substr(0, dot);
  auto event = s.substr(dot + 1);
  if (event == "begin") {
    ref.valid = true;
    ref.eventKind = 0;
  } else if (event == "end") {
    ref.valid = true;
    ref.eventKind = 1;
  } else if (event.compare(0, 7, "repeat(") == 0 && event.back() == ')') {
    ref.valid = true;
    ref.eventKind = 2;
    ref.repeatIndex = std::max(1, atoi(event.substr(7, event.size() - 8).c_str()));
  }
  ref.offsetSeconds = offset;
  return ref;
}

// Truncates a channel's keyframes at endFrame: evaluates the channel at endFrame, drops
// keyframes beyond it, and appends a Hold keyframe carrying the evaluated value so fill="freeze"
// holds the end-time value and fill="remove" (whose base-value keyframe is added later at
// endFrame+1 by AddBaseValueKeyframes) reverts from there.
// Truncates one typed channel at endFrame. When a keyframe already sits on endFrame its value is
// overwritten instead of appended, so tracks keyed by timestamp do not drop a duplicate key.
template <typename T>
static void ApplyEndTimeLimitTo(TypedChannel<T>* channel, Frame endFrame) {
  if (channel == nullptr || channel->keyframes.empty() ||
      channel->keyframes.back().time <= endFrame) {
    return;
  }
  auto value = std::get<T>(channel->evaluateAt(endFrame));
  while (!channel->keyframes.empty() && channel->keyframes.back().time > endFrame) {
    channel->keyframes.pop_back();
  }
  if (!channel->keyframes.empty() && channel->keyframes.back().time == endFrame) {
    channel->keyframes.back().value = value;
    channel->keyframes.back().interpolation = KeyframeInterpolationType::Hold;
    return;
  }
  Keyframe<T> key = {};
  key.time = endFrame;
  key.value = value;
  key.interpolation = KeyframeInterpolationType::Hold;
  channel->keyframes.push_back(key);
}

// One authored key mapped into the wrapped phase domain. `sourceTime` keeps the original
// timestamp so the two keys that land on the loop seam can be ordered.
template <typename T>
struct ShiftedKeyframe {
  Frame time = 0;
  Frame sourceTime = 0;
  Keyframe<T> key = {};
};

template <typename T>
static bool ShiftedKeyframeLess(const ShiftedKeyframe<T>& a, const ShiftedKeyframe<T>& b) {
  if (a.time != b.time) {
    return a.time < b.time;
  }
  // Both loop endpoints can land on the seam frame; the pre-wrap value (the later source time)
  // comes first so the jump at the seam keeps its direction.
  return a.sourceTime > b.sourceTime;
}

// Boundary key for a shifted track: the value the authored curve has at the timestamp this
// boundary maps to.
template <typename T>
static Keyframe<T> MakePhaseBoundaryKeyframe(TypedChannel<T>* channel, Frame time,
                                             Frame sampleTime) {
  Keyframe<T> key = {};
  key.time = time;
  key.value = std::get<T>(channel->evaluateAt(sampleTime));
  key.interpolation = KeyframeInterpolationType::Linear;
  return key;
}

// Rotates a typed track by phaseShift of one iteration: g(t) = f((t + offset) mod dur). A negative
// begin on a looping animation means it already started before frame 0, so every authored key
// moves back by `offset` (wrapped into [0, dur]) and keeps its value; both boundaries are pinned so
// the runtime never clamps a frame to a value from the wrong side of the seam.
template <typename T>
static void ShiftChannelPhase(TypedChannel<T>* channel, Frame durFrames, double phaseShift) {
  if (channel == nullptr || channel->keyframes.empty() || phaseShift <= 0.0 || durFrames <= 0) {
    return;
  }
  const auto offset = static_cast<Frame>(std::round(phaseShift * static_cast<double>(durFrames)));
  if (offset <= 0 || offset >= durFrames) {
    return;
  }
  std::vector<ShiftedKeyframe<T>> entries = {};
  entries.reserve(channel->keyframes.size());
  for (const auto& key : channel->keyframes) {
    ShiftedKeyframe<T> entry = {};
    entry.sourceTime = key.time;
    entry.time = key.time - offset;
    if (entry.time < 0) {
      entry.time += durFrames;
    }
    entry.key = key;
    entries.push_back(entry);
  }
  std::stable_sort(entries.begin(), entries.end(), ShiftedKeyframeLess<T>);
  std::vector<Keyframe<T>> shifted = {};
  shifted.reserve(entries.size() + 2);
  for (const auto& entry : entries) {
    auto key = entry.key;
    key.time = entry.time;
    if (!shifted.empty() && key.time <= shifted.back().time) {
      // Two source keys collapsing onto one frame: keep both by moving the later one one frame on.
      key.time = shifted.back().time + 1;
    }
    shifted.push_back(key);
  }
  if (shifted.front().time > 0) {
    auto head = MakePhaseBoundaryKeyframe(channel, 0, offset);
    if (shifted.front().interpolation == KeyframeInterpolationType::Hold) {
      head.interpolation = KeyframeInterpolationType::Hold;
    }
    shifted.insert(shifted.begin(), head);
  }
  if (shifted.back().time < durFrames) {
    // g(dur) wraps back onto the phase start, so the tail is the same value as the head.
    shifted.push_back(MakePhaseBoundaryKeyframe(channel, durFrames, offset));
  }
  channel->keyframes = std::move(shifted);
}

static void ApplyEndTimeLimit(Channel* channel, ChannelValueType valueType, Frame endFrame) {
  switch (valueType) {
    case ChannelValueType::Float:
      ApplyEndTimeLimitTo(static_cast<TypedChannel<float>*>(channel), endFrame);
      break;
    case ChannelValueType::Color:
      ApplyEndTimeLimitTo(static_cast<TypedChannel<Color>*>(channel), endFrame);
      break;
    case ChannelValueType::Matrix:
      ApplyEndTimeLimitTo(static_cast<TypedChannel<Matrix>*>(channel), endFrame);
      break;
    case ChannelValueType::Bool:
      ApplyEndTimeLimitTo(static_cast<TypedChannel<bool>*>(channel), endFrame);
      break;
    default:
      break;
  }
}

// Timing info for one SMIL animation element, gathered in a pre-scan and used to solve
// syncbase references (begin="id.end") across all elements before any parsing happens.
struct TimingInfo {
  const DOMNode* element = nullptr;
  std::string id = {};
  double durSeconds = 0;
  double repeatCount = 1;  // >= 1, or -1 for indefinite
  // begin list: the earliest clock item and the first syncbase item.
  bool hasClockBegin = false;
  double clockBegin = 0;
  SyncBaseRef beginSync = {};
  bool hasBeginSync = false;
  bool beginResolved = false;
  double resolvedBegin = 0;
  // end: single value (first item of the list).
  bool hasClockEnd = false;
  double clockEnd = -1;
  SyncBaseRef endSync = {};
  bool hasEndSync = false;
  bool endResolved = false;
  double resolvedEnd = -1;
  // Member of a syncbase cycle: its begin comes from the previous lap, and the timeline loops.
  bool cyclic = false;
};

// The active duration of a timing target: dur * repeats. Indefinite repeats and missing dur
// fall back to a single dur (the sync event time is approximate in those rare cases).
static double ActiveDuration(const TimingInfo& info) {
  if (info.durSeconds <= 0) {
    return 0;
  }
  double active = info.repeatCount < 0 ? info.durSeconds : info.durSeconds * info.repeatCount;
  // An end attribute shortens the active duration: `id.end` must point at the time the target
  // really stops, not at begin + dur * repeats. The comparison is in document time.
  if (info.endResolved && info.resolvedEnd >= 0.0) {
    double limit = info.resolvedEnd - info.resolvedBegin;
    if (limit >= 0.0 && limit < active) {
      active = limit;
    }
  }
  return active;
}

// Computes the document time a syncbase reference points at, given its (already resolved)
// target.
static double SyncEventTime(const TimingInfo& target, const SyncBaseRef& ref) {
  double base = target.resolvedBegin;
  if (ref.eventKind == 1) {
    base += ActiveDuration(target);
  } else if (ref.eventKind == 2) {
    base += target.durSeconds * static_cast<double>(ref.repeatIndex);
  }
  return base + ref.offsetSeconds;
}

// Pre-scans every SMIL element in the document, parses begin/end, and solves syncbase
// references to fixed-point (chains like a.end -> b.end -> c resolve in dependency order;
// cycles fall back to 0). Interactive offsets resolve to their clock component or 0. Returns
// per-element resolved timing consumed by the parse functions.
// Clamps a clock value read from an untrusted attribute. inf/NaN would make round() undefined, and
// an unbounded time would expand into an unbounded number of keyframes.
static double SanitizeClockValue(double seconds) {
  if (!std::isfinite(seconds)) {
    return 0.0;
  }
  if (seconds > kMaxDurationSeconds) {
    return kMaxDurationSeconds;
  }
  if (seconds < -kMaxDurationSeconds) {
    return -kMaxDurationSeconds;
  }
  return seconds;
}

std::unordered_map<const DOMNode*, ResolvedTiming> SMILAnimationParser::ResolveAllTimings(
    SVGParserContext& ctx,
    const std::unordered_map<const DOMNode*, SMILAnimationGroup>& smilAnimations) {
  std::vector<TimingInfo> infos = {};
  std::unordered_map<std::string, size_t> idToIndex = {};

  // Collect timing info for every animation element (id, dur, repeatCount, begin/end lists).
  for (const auto& pair : smilAnimations) {
    const auto& group = pair.second;
    std::vector<const std::vector<std::shared_ptr<DOMNode>>*> elements = {
        &group.animates, &group.sets, &group.animateTransforms, &group.animateMotions};
    for (const auto* list : elements) {
      for (const auto& el : *list) {
        if (el == nullptr) {
          continue;
        }
        TimingInfo info = {};
        info.element = el.get();
        info.id = ctx.getAttribute(el, "id");
        info.durSeconds = SanitizeClockValue(parseSMILClockValue(ctx.getAttribute(el, "dur")));
        info.repeatCount = ResolveRepeatCount(ctx.getAttribute(el, "repeatCount"),
                                              ctx.getAttribute(el, "repeatDur"), info.durSeconds);

        auto beginTokens = SplitSemicolons(ctx.getAttribute(el, "begin"));
        for (const auto& token : beginTokens) {
          SyncBaseRef sync = ParseSyncBase(token);
          if (sync.valid) {
            if (!info.hasBeginSync) {
              info.beginSync = sync;
              info.hasBeginSync = true;
            }
            continue;
          }
          if (IsClockToken(token)) {
            double t = SanitizeClockValue(parseSMILClockValue(token));
            if (!info.hasClockBegin || t < info.clockBegin) {
              info.clockBegin = t;
              info.hasClockBegin = true;
            }
          }
          // Interactive offsets (click, accessKey) have no PAGX equivalent: skipped.
        }

        auto endTokens = SplitSemicolons(ctx.getAttribute(el, "end"));
        if (!endTokens.empty()) {
          SyncBaseRef sync = ParseSyncBase(endTokens.front());
          if (sync.valid) {
            info.endSync = sync;
            info.hasEndSync = true;
          } else if (IsClockToken(endTokens.front())) {
            info.clockEnd = SanitizeClockValue(parseSMILClockValue(endTokens.front()));
            info.hasClockEnd = true;
          }
        }

        if (!info.id.empty()) {
          idToIndex[info.id] = infos.size();
        }
        infos.push_back(std::move(info));
      }
    }
  }

  // Clock `end` values depend on nothing, so they are resolved before the begin fixed point:
  // `begin="a.end"` has to see a's real end, which ActiveDuration folds into the active duration.
  // Syncbase `end` values still need begin times and stay in the pass after the begins.
  for (auto& info : infos) {
    if (info.hasClockEnd) {
      info.resolvedEnd = info.clockEnd;
      info.endResolved = true;
    }
  }

  // Solve begin times to a fixed point.
  bool progress = true;
  while (progress) {
    progress = false;
    for (auto& info : infos) {
      if (info.beginResolved) {
        continue;
      }
      bool blocked = false;
      double best = 0;
      bool hasCandidate = false;
      if (info.hasClockBegin) {
        best = info.clockBegin;
        hasCandidate = true;
      }
      if (info.hasBeginSync) {
        auto it = idToIndex.find(info.beginSync.targetId);
        if (it == idToIndex.end()) {
          // Unknown target id: treat the offset alone as the begin time.
          double t = info.beginSync.offsetSeconds;
          if (!hasCandidate || t < best) {
            best = t;
            hasCandidate = true;
          }
        } else if (infos[it->second].beginResolved) {
          double t = SyncEventTime(infos[it->second], info.beginSync);
          if (!hasCandidate || t < best) {
            best = t;
            hasCandidate = true;
          }
        } else {
          blocked = true;
        }
      }
      if (!blocked && (hasCandidate || (!info.hasClockBegin && !info.hasBeginSync))) {
        // No begin attribute at all resolves to 0.
        info.resolvedBegin = hasCandidate ? best : 0;
        info.beginResolved = true;
        progress = true;
      }
    }
  }
  // Cyclic references (A.begin = B.end, B.begin = A.end) cannot be solved by the fixed point
  // above. Anchor the members that carry a clock value, then let the cascade resolve the rest:
  // the sequence runs one lap after another and repeats, so the timeline loops.
  bool saw_cycle = false;
  for (auto& info : infos) {
    if (info.beginResolved || !info.hasClockBegin) {
      continue;
    }
    info.resolvedBegin = info.clockBegin;
    info.beginResolved = true;
    info.cyclic = true;
    saw_cycle = true;
  }
  if (saw_cycle) {
    progress = true;
    while (progress) {
      progress = false;
      for (auto& info : infos) {
        if (info.beginResolved || !info.hasBeginSync) {
          continue;
        }
        auto it = idToIndex.find(info.beginSync.targetId);
        if (it == idToIndex.end() || !infos[it->second].beginResolved) {
          continue;
        }
        info.resolvedBegin = SyncEventTime(infos[it->second], info.beginSync);
        info.beginResolved = true;
        info.cyclic = true;
        progress = true;
      }
    }
  }
  // Remaining members are a cycle without any clock anchor: keep the previous 0 fallback.
  for (auto& info : infos) {
    if (!info.beginResolved) {
      info.resolvedBegin = 0;
      info.beginResolved = true;
      info.cyclic = true;
    }
  }

  // Solve end times (single value each: clock or syncbase).
  progress = true;
  while (progress) {
    progress = false;
    for (auto& info : infos) {
      if (info.endResolved) {
        continue;
      }
      if (info.hasClockEnd) {
        info.resolvedEnd = info.clockEnd;
        info.endResolved = true;
        progress = true;
        continue;
      }
      if (!info.hasEndSync) {
        info.endResolved = true;
        continue;
      }
      auto it = idToIndex.find(info.endSync.targetId);
      if (it == idToIndex.end()) {
        info.resolvedEnd = info.endSync.offsetSeconds;
        info.endResolved = true;
        progress = true;
      } else if (infos[it->second].beginResolved) {
        info.resolvedEnd = SyncEventTime(infos[it->second], info.endSync);
        info.endResolved = true;
        progress = true;
      }
    }
  }

  std::unordered_map<const DOMNode*, ResolvedTiming> result = {};
  for (const auto& info : infos) {
    ResolvedTiming timing = {};
    timing.beginSeconds = info.resolvedBegin;
    timing.endSeconds = info.endResolved ? info.resolvedEnd : -1;
    timing.cyclic = info.cyclic;
    result[info.element] = timing;
  }
  return result;
}

// Expands a float-typed channel's keyframes to repeat the animation repeatCount times.
// accumulate="sum" offsets repetition k by the final value of one full iteration (SMIL accumulates
// the previous iteration's end value, not its delta), so a sequence that starts at a non-zero value
// keeps climbing: cx 10→20 repeats as 20→30, never as 30→40. The fractional tail copies the keys
// the remainder round actually covers and ends at the value the authored curve has at the cut.
static void ExpandFloatRepeatCount(Channel* channel, Frame durFrames, Frame beginFrames,
                                   double repeatCount, bool accumulate) {
  auto* ch = static_cast<TypedChannel<float>*>(channel);
  auto original = ch->keyframes;
  if (original.empty() || repeatCount <= 1.0) {
    return;
  }
  int fullRepeats = static_cast<int>(std::floor(repeatCount));
  double fraction = repeatCount - std::floor(repeatCount);
  float step = 0.0f;
  if (accumulate && original.size() >= 2) {
    step = original.back().value;
  }
  // The tail value must come from the authored curve at the cut: interpolating first→last reads
  // the wrong value for a multi-keyframe sequence (values 0;1;0 cut at 0.5 ends at 1, not 0).
  TypedChannel<float> source = {};
  source.keyframes = original;
  ch->keyframes.clear();
  for (int k = 0; k < fullRepeats; ++k) {
    float offset = static_cast<float>(k) * step;
    Frame timeOffset = static_cast<Frame>(k) * durFrames;
    for (size_t idx = 0; idx < original.size(); ++idx) {
      auto key = original[idx];
      key.time += timeOffset;
      if (accumulate) {
        key.value += offset;
      }
      ch->keyframes.push_back(key);
    }
  }
  if (fraction > 0.0 && original.size() >= 2) {
    int k = fullRepeats;
    float offset = static_cast<float>(k) * step;
    Frame timeOffset = static_cast<Frame>(k) * durFrames;
    Frame cutTime = beginFrames + timeOffset + static_cast<Frame>(std::round(fraction * durFrames));
    // Copy the keys of the truncated remainder round, stopping at the cut; the key that lands on
    // the cut is re-emitted below with the value the curve has there.
    for (const auto& originalKey : original) {
      auto key = originalKey;
      key.time += timeOffset;
      if (key.time >= cutTime) {
        break;
      }
      if (!ch->keyframes.empty() && key.time <= ch->keyframes.back().time) {
        continue;
      }
      if (accumulate) {
        key.value += offset;
      }
      ch->keyframes.push_back(key);
    }
    Keyframe<float> key = {};
    key.time = cutTime;
    if (!ch->keyframes.empty() && key.time <= ch->keyframes.back().time) {
      // round(fraction * durFrames) can collapse onto the previous period end.
      key.time = ch->keyframes.back().time + 1;
    }
    key.value = std::get<float>(source.evaluateAt(
                    beginFrames + static_cast<Frame>(std::round(fraction * durFrames)))) +
                offset;
    key.interpolation = KeyframeInterpolationType::Linear;
    ch->keyframes.push_back(key);
  }
}

// Expands a Color-typed channel's keyframes similarly to ExpandFloatRepeatCount, accumulating
// each color channel independently.
static void ExpandColorRepeatCount(Channel* channel, Frame durFrames, Frame beginFrames,
                                   double repeatCount, bool accumulate) {
  auto* ch = static_cast<TypedChannel<Color>*>(channel);
  auto original = ch->keyframes;
  if (original.empty() || repeatCount <= 1.0) {
    return;
  }
  int fullRepeats = static_cast<int>(std::floor(repeatCount));
  double fraction = repeatCount - std::floor(repeatCount);
  Color step = {0, 0, 0, 0};
  if (accumulate && original.size() >= 2) {
    step.red = original.back().value.red;
    step.green = original.back().value.green;
    step.blue = original.back().value.blue;
    step.alpha = original.back().value.alpha;
  }
  TypedChannel<Color> source = {};
  source.keyframes = original;
  ch->keyframes.clear();
  for (int k = 0; k < fullRepeats; ++k) {
    Frame timeOffset = static_cast<Frame>(k) * durFrames;
    for (size_t idx = 0; idx < original.size(); ++idx) {
      auto key = original[idx];
      key.time += timeOffset;
      if (accumulate) {
        key.value.red += static_cast<float>(k) * step.red;
        key.value.green += static_cast<float>(k) * step.green;
        key.value.blue += static_cast<float>(k) * step.blue;
        key.value.alpha += static_cast<float>(k) * step.alpha;
      }
      ch->keyframes.push_back(key);
    }
  }
  if (fraction > 0.0 && original.size() >= 2) {
    int k = fullRepeats;
    Frame timeOffset = static_cast<Frame>(k) * durFrames;
    Frame cutTime = beginFrames + timeOffset + static_cast<Frame>(std::round(fraction * durFrames));
    for (const auto& originalKey : original) {
      auto key = originalKey;
      key.time += timeOffset;
      if (key.time >= cutTime) {
        // The key on the cut is re-emitted below from the curve.
        break;
      }
      if (!ch->keyframes.empty() && key.time <= ch->keyframes.back().time) {
        continue;
      }
      if (accumulate) {
        key.value.red += static_cast<float>(k) * step.red;
        key.value.green += static_cast<float>(k) * step.green;
        key.value.blue += static_cast<float>(k) * step.blue;
        key.value.alpha += static_cast<float>(k) * step.alpha;
      }
      ch->keyframes.push_back(key);
    }
    Keyframe<Color> key = {};
    key.time = cutTime;
    if (!ch->keyframes.empty() && key.time <= ch->keyframes.back().time) {
      // round(fraction * durFrames) can collapse onto the previous period end.
      key.time = ch->keyframes.back().time + 1;
    }
    key.value = std::get<Color>(
        source.evaluateAt(beginFrames + static_cast<Frame>(std::round(fraction * durFrames))));
    if (accumulate) {
      key.value.red += static_cast<float>(k) * step.red;
      key.value.green += static_cast<float>(k) * step.green;
      key.value.blue += static_cast<float>(k) * step.blue;
      key.value.alpha += static_cast<float>(k) * step.alpha;
    }
    key.interpolation = KeyframeInterpolationType::Linear;
    ch->keyframes.push_back(key);
  }
}

// Copies one iteration of a matrix/bool track into the expanded channel, then closes the
// fractional remainder round at the value the authored track has when the repetition is cut.
template <typename T>
static void ExpandTypedRepeatCount(TypedChannel<T>* ch, Frame durFrames, Frame beginFrames,
                                   double repeatCount) {
  auto original = ch->keyframes;
  if (original.empty() || repeatCount <= 1.0) {
    return;
  }
  int fullRepeats = static_cast<int>(std::floor(repeatCount));
  double fraction = repeatCount - std::floor(repeatCount);
  TypedChannel<T> source = {};
  source.keyframes = original;
  ch->keyframes.clear();
  for (int k = 0; k < fullRepeats; ++k) {
    Frame timeOffset = static_cast<Frame>(k) * durFrames;
    for (size_t idx = 0; idx < original.size(); ++idx) {
      auto key = original[idx];
      key.time += timeOffset;
      ch->keyframes.push_back(key);
    }
  }
  if (fraction > 0.0 && original.size() >= 2) {
    int k = fullRepeats;
    Frame timeOffset = static_cast<Frame>(k) * durFrames;
    Frame cutTime = beginFrames + timeOffset + static_cast<Frame>(std::round(fraction * durFrames));
    // Copy the keys the remainder round covers, so a multi-keyframe sequence keeps its shape
    // instead of collapsing into a single interpolated endpoint.
    for (const auto& originalKey : original) {
      auto key = originalKey;
      key.time += timeOffset;
      if (key.time >= cutTime) {
        // The key on the cut is re-emitted below from the curve.
        break;
      }
      if (!ch->keyframes.empty() && key.time <= ch->keyframes.back().time) {
        continue;
      }
      ch->keyframes.push_back(key);
    }
    Keyframe<T> key = {};
    key.time = cutTime;
    if (!ch->keyframes.empty() && key.time <= ch->keyframes.back().time) {
      // round(fraction * durFrames) can collapse onto the previous period end.
      key.time = ch->keyframes.back().time + 1;
    }
    key.value = std::get<T>(
        source.evaluateAt(beginFrames + static_cast<Frame>(std::round(fraction * durFrames))));
    key.interpolation = KeyframeInterpolationType::Linear;
    ch->keyframes.push_back(key);
  }
}

// Dispatches repeatCount expansion to the correct TypedChannel<T> specialization based on
// valueType. Non-numeric types (bool/string) repeat without accumulation.
static void ExpandRepeatCount(Channel* channel, ChannelValueType valueType, Frame durFrames,
                              Frame beginFrames, double repeatCount, bool accumulate) {
  if (repeatCount <= 1.0) {
    return;
  }
  if (repeatCount > kMaxRepeatCount) {
    repeatCount = kMaxRepeatCount;
  }
  switch (valueType) {
    case ChannelValueType::Float:
      ExpandFloatRepeatCount(channel, durFrames, beginFrames, repeatCount, accumulate);
      break;
    case ChannelValueType::Color:
      ExpandColorRepeatCount(channel, durFrames, beginFrames, repeatCount, accumulate);
      break;
    case ChannelValueType::Matrix: {
      // Matrix repeats copy keyframes without accumulation. animateTransform accumulate on a
      // baked matrix is intentionally ignored, matching animateMotion's accumulate behaviour.
      ExpandTypedRepeatCount(static_cast<TypedChannel<Matrix>*>(channel), durFrames, beginFrames,
                             repeatCount);
      break;
    }
    case ChannelValueType::Bool: {
      ExpandTypedRepeatCount(static_cast<TypedChannel<bool>*>(channel), durFrames, beginFrames,
                             repeatCount);
      break;
    }
    default:
      break;
  }
}

// Recomputes keyTimes so that time is distributed proportionally to the distance between
// adjacent values (calcMode="paced"). Only supports float and Color value types; other types
// fall back to uniform distribution. Returns true when keyTimes were recomputed.
static bool ComputePacedKeyTimes(const std::vector<KeyValue>& values, ChannelValueType valueType,
                                 std::vector<double>* outKeyTimes) {
  if (values.size() < 2 || outKeyTimes == nullptr) {
    return false;
  }
  std::vector<double> distances = {};
  double totalDist = 0.0;
  for (size_t i = 1; i < values.size(); ++i) {
    double d = 0.0;
    if (valueType == ChannelValueType::Float) {
      d = std::abs(std::get<float>(values[i]) - std::get<float>(values[i - 1]));
    } else if (valueType == ChannelValueType::Color) {
      const auto& c0 = std::get<Color>(values[i - 1]);
      const auto& c1 = std::get<Color>(values[i]);
      double dr = c1.red - c0.red;
      double dg = c1.green - c0.green;
      double db = c1.blue - c0.blue;
      d = std::sqrt(dr * dr + dg * dg + db * db);
    } else {
      return false;
    }
    distances.push_back(d);
    totalDist += d;
  }
  if (totalDist <= 0.0) {
    return false;
  }
  outKeyTimes->resize(values.size());
  (*outKeyTimes)[0] = 0.0;
  double cumul = 0.0;
  for (size_t i = 0; i < distances.size(); ++i) {
    cumul += distances[i];
    (*outKeyTimes)[i + 1] = cumul / totalDist;
  }
  return true;
}

// Builds a Matrix from one animateTransform keyframe's parameter list. type selects the transform
// kind; params carries the numeric arguments as parsed by ParseFloatParams:
//   translate tx [ty]         -> Translate(tx, ty ?: tx)
//   scale    sx [sy]           -> Scale(sx, sy ?: sx)
//   rotate   angle [cx cy]    -> Translate(cx,cy) * Rotate(angle) * Translate(-cx,-cy)
//   skewX    angle             -> matrix with c = tan(angle)
//   skewY    angle             -> matrix with b = tan(angle)
static Matrix TransformParamsToMatrix(const std::string& type, const std::vector<float>& params) {
  if (type == "translate") {
    float tx = (params.size() > 0) ? params[0] : 0.0f;
    float ty = (params.size() > 1) ? params[1] : 0.0f;
    return Matrix::Translate(tx, ty);
  }
  if (type == "scale") {
    float sx = (params.size() > 0) ? params[0] : 1.0f;
    float sy = (params.size() > 1) ? params[1] : sx;
    return Matrix::Scale(sx, sy);
  }
  if (type == "rotate") {
    float angle = (params.size() > 0) ? params[0] : 0.0f;
    if (params.size() >= 3) {
      float cx = params[1];
      float cy = params[2];
      return Matrix::Translate(cx, cy) * Matrix::Rotate(angle) * Matrix::Translate(-cx, -cy);
    }
    return Matrix::Rotate(angle);
  }
  if (type == "skewX") {
    float angle = (params.size() > 0) ? params[0] : 0.0f;
    float t = std::tan(angle * 3.14159265358979323846f / 180.0f);
    Matrix m = {};
    m.c = t;
    return m;
  }
  if (type == "skewY") {
    float angle = (params.size() > 0) ? params[0] : 0.0f;
    float t = std::tan(angle * 3.14159265358979323846f / 180.0f);
    Matrix m = {};
    m.b = t;
    return m;
  }
  return Matrix::Identity();
}

static bool SameTransformParams(const std::vector<std::vector<float>>& paramSets) {
  if (paramSets.empty() || paramSets.front().empty()) {
    return false;
  }
  const auto& first = paramSets.front();
  for (size_t i = 1; i < paramSets.size(); ++i) {
    const auto& set = paramSets[i];
    if (set.size() != first.size()) {
      return false;
    }
    for (size_t j = 0; j < set.size(); ++j) {
      const float scale = std::max(1.0f, std::fabs(first[j]));
      if (std::fabs(set[j] - first[j]) > scale * 1e-5f) {
        return false;
      }
    }
  }
  return true;
}

// Reads the static (base) value of a Layer-level or content-node channel from the PAGX node tree.
// Used by fill="remove" and begin-offset logic to restore the element's pre-animation state.
// For Color channels, only SolidColor sources are supported; gradients/patterns fall back to
// opaque black.
static KeyValue ReadBaseValue(const ChannelTarget& target) {
  if (target.node == nullptr) {
    return 0.0f;
  }
  auto nodeType = target.node->nodeType();
  if (target.valueType == ChannelValueType::Float) {
    if (nodeType == NodeType::Layer) {
      auto* layer = static_cast<Layer*>(target.node);
      if (target.channelName == "alpha") return layer->alpha;
      if (target.channelName == "x") return layer->x;
      if (target.channelName == "y") return layer->y;
    } else if (nodeType == NodeType::Fill) {
      auto* fill = static_cast<Fill*>(target.node);
      if (target.channelName == "alpha") return fill->alpha;
    } else if (nodeType == NodeType::Stroke) {
      auto* stroke = static_cast<Stroke*>(target.node);
      if (target.channelName == "width") return stroke->width;
      if (target.channelName == "alpha") return stroke->alpha;
      if (target.channelName == "dashOffset") return stroke->dashOffset;
      if (target.channelName == "miterLimit") return stroke->miterLimit;
    } else if (nodeType == NodeType::Ellipse) {
      auto* ellipse = static_cast<Ellipse*>(target.node);
      if (target.channelName == "position.x") return ellipse->position.x;
      if (target.channelName == "position.y") return ellipse->position.y;
      if (target.channelName == "size.width") return ellipse->size.width;
      if (target.channelName == "size.height") return ellipse->size.height;
    } else if (nodeType == NodeType::Rectangle) {
      auto* rect = static_cast<Rectangle*>(target.node);
      if (target.channelName == "position.x") return rect->position.x;
      if (target.channelName == "position.y") return rect->position.y;
      if (target.channelName == "size.width") return rect->size.width;
      if (target.channelName == "size.height") return rect->size.height;
      if (target.channelName == "roundness") return rect->roundness;
    } else if (nodeType == NodeType::Group) {
      auto* group = static_cast<Group*>(target.node);
      if (target.channelName == "position.x") return group->position.x;
      if (target.channelName == "position.y") return group->position.y;
      if (target.channelName == "rotation") return group->rotation;
      if (target.channelName == "scale.x") return group->scale.x;
      if (target.channelName == "scale.y") return group->scale.y;
      if (target.channelName == "skew") return group->skew;
      if (target.channelName == "anchor.x") return group->anchor.x;
      if (target.channelName == "anchor.y") return group->anchor.y;
    } else if (nodeType == NodeType::BlurFilter) {
      auto* f = static_cast<BlurFilter*>(target.node);
      if (target.channelName == "blurX") return f->blurX;
      if (target.channelName == "blurY") return f->blurY;
    } else if (nodeType == NodeType::DropShadowFilter) {
      auto* f = static_cast<DropShadowFilter*>(target.node);
      if (target.channelName == "blurX") return f->blurX;
      if (target.channelName == "blurY") return f->blurY;
      if (target.channelName == "offsetX") return f->offsetX;
      if (target.channelName == "offsetY") return f->offsetY;
      if (target.channelName == FilterColorAlphaChannelName) return f->color.alpha;
    } else if (nodeType == NodeType::InnerShadowFilter) {
      auto* f = static_cast<InnerShadowFilter*>(target.node);
      if (target.channelName == "blurX") return f->blurX;
      if (target.channelName == "blurY") return f->blurY;
      if (target.channelName == "offsetX") return f->offsetX;
      if (target.channelName == "offsetY") return f->offsetY;
      if (target.channelName == FilterColorAlphaChannelName) return f->color.alpha;
    } else if (nodeType == NodeType::DropShadowStyle) {
      auto* f = static_cast<DropShadowStyle*>(target.node);
      if (target.channelName == "blurX") return f->blurX;
      if (target.channelName == "blurY") return f->blurY;
      if (target.channelName == "offsetX") return f->offsetX;
      if (target.channelName == "offsetY") return f->offsetY;
    } else if (nodeType == NodeType::InnerShadowStyle) {
      auto* f = static_cast<InnerShadowStyle*>(target.node);
      if (target.channelName == "blurX") return f->blurX;
      if (target.channelName == "blurY") return f->blurY;
      if (target.channelName == "offsetX") return f->offsetX;
      if (target.channelName == "offsetY") return f->offsetY;
    }
    return 0.0f;
  }
  if (target.valueType == ChannelValueType::Color) {
    ColorSource* source = nullptr;
    if (nodeType == NodeType::Fill) {
      source = static_cast<Fill*>(target.node)->color;
    } else if (nodeType == NodeType::Stroke) {
      source = static_cast<Stroke*>(target.node)->color;
    }
    if (source != nullptr && source->nodeType() == NodeType::SolidColor) {
      return static_cast<SolidColor*>(source)->color;
    }
    if (nodeType == NodeType::DropShadowFilter) {
      return static_cast<DropShadowFilter*>(target.node)->color;
    }
    if (nodeType == NodeType::InnerShadowFilter) {
      return static_cast<InnerShadowFilter*>(target.node)->color;
    }
    if (nodeType == NodeType::DropShadowStyle) {
      return static_cast<DropShadowStyle*>(target.node)->color;
    }
    if (nodeType == NodeType::InnerShadowStyle) {
      return static_cast<InnerShadowStyle*>(target.node)->color;
    }
    return Color{0.0f, 0.0f, 0.0f, 1.0f};
  }
  if (target.valueType == ChannelValueType::Bool) {
    if (nodeType == NodeType::Layer && target.channelName == "visible") {
      return static_cast<Layer*>(target.node)->visible;
    }
    return false;
  }
  return 0.0f;
}

// PAGX channels replace the property when evaluated, while an additive="sum" track only carries
// deltas. When a channel has no replace segment to merge into, the target's static value has to be
// folded into the track: without it the target collapses to the delta at frame 0, and an animation
// with begin>0 shows that delta before it starts (the runtime clamps to the first keyframe).
static void FoldStaticBaseIntoAdditiveChannel(Channel* channel, Node* targetNode,
                                              const std::string& targetId) {
  if (channel == nullptr || targetNode == nullptr) {
    return;
  }
  ChannelTarget target = {};
  target.node = targetNode;
  target.nodeId = targetId;
  target.channelName = channel->name;
  target.valueType = channel->valueType();
  const KeyValue baseValue = ReadBaseValue(target);
  switch (channel->valueType()) {
    case ChannelValueType::Float: {
      auto* ch = static_cast<TypedChannel<float>*>(channel);
      if (ch->keyframes.empty()) {
        return;
      }
      const float base = std::get<float>(baseValue);
      for (auto& key : ch->keyframes) {
        key.value += base;
      }
      if (ch->keyframes.front().time > 0) {
        Keyframe<float> key = {};
        key.time = 0;
        key.value = base;
        key.interpolation = KeyframeInterpolationType::Hold;
        ch->keyframes.insert(ch->keyframes.begin(), key);
      }
      break;
    }
    case ChannelValueType::Color: {
      auto* ch = static_cast<TypedChannel<Color>*>(channel);
      if (ch->keyframes.empty()) {
        return;
      }
      const Color base = std::get<Color>(baseValue);
      for (auto& key : ch->keyframes) {
        key.value.red += base.red;
        key.value.green += base.green;
        key.value.blue += base.blue;
        key.value.alpha += base.alpha;
      }
      if (ch->keyframes.front().time > 0) {
        Keyframe<Color> key = {};
        key.time = 0;
        key.value = base;
        key.interpolation = KeyframeInterpolationType::Hold;
        ch->keyframes.insert(ch->keyframes.begin(), key);
      }
      break;
    }
    case ChannelValueType::Bool: {
      auto* ch = static_cast<TypedChannel<bool>*>(channel);
      if (ch->keyframes.empty()) {
        return;
      }
      const bool base = std::get<bool>(baseValue);
      for (auto& key : ch->keyframes) {
        key.value = key.value || base;
      }
      if (ch->keyframes.front().time > 0) {
        Keyframe<bool> key = {};
        key.time = 0;
        key.value = base;
        key.interpolation = KeyframeInterpolationType::Hold;
        ch->keyframes.insert(ch->keyframes.begin(), key);
      }
      break;
    }
    default:
      // Matrix folding needs the layer's full static pose and is applied by buildAnimation;
      // string/int channels have no additive arithmetic.
      break;
  }
}

static bool FloatKeyframeTimeLess(const Keyframe<float>& a, const Keyframe<float>& b) {
  return a.time < b.time;
}

static bool ColorKeyframeTimeLess(const Keyframe<Color>& a, const Keyframe<Color>& b) {
  return a.time < b.time;
}

static bool BoolKeyframeTimeLess(const Keyframe<bool>& a, const Keyframe<bool>& b) {
  return a.time < b.time;
}

static bool MatrixKeyframeTimeLess(const Keyframe<Matrix>& a, const Keyframe<Matrix>& b) {
  return a.time < b.time;
}

// Sorts a channel's keyframes by time after inserting base-value keyframes out of order
// (e.g. a begin-offset Hold keyframe at frame 0 appended after the animation keyframes).
static void SortKeyframes(Channel* channel, ChannelValueType valueType) {
  switch (valueType) {
    case ChannelValueType::Float: {
      auto* ch = static_cast<TypedChannel<float>*>(channel);
      std::sort(ch->keyframes.begin(), ch->keyframes.end(), FloatKeyframeTimeLess);
      break;
    }
    case ChannelValueType::Color: {
      auto* ch = static_cast<TypedChannel<Color>*>(channel);
      std::sort(ch->keyframes.begin(), ch->keyframes.end(), ColorKeyframeTimeLess);
      break;
    }
    case ChannelValueType::Bool: {
      auto* ch = static_cast<TypedChannel<bool>*>(channel);
      std::sort(ch->keyframes.begin(), ch->keyframes.end(), BoolKeyframeTimeLess);
      break;
    }
    case ChannelValueType::Matrix: {
      auto* ch = static_cast<TypedChannel<Matrix>*>(channel);
      std::sort(ch->keyframes.begin(), ch->keyframes.end(), MatrixKeyframeTimeLess);
      break;
    }
    default:
      break;
  }
}

// Forward declaration: AppendKeyframe is defined later in this file but AddBaseValueKeyframes
// (below) needs to call it.
static void AppendKeyframe(Channel* channel, ChannelValueType valueType, Frame time, KeyValue value,
                           KeyframeInterpolationType interpolation, Point bezierOut,
                           Point bezierIn);

// Appends base-value Hold keyframes for fill="remove" and begin-offset semantics, then sorts
// the channel's keyframes by time. Called after all animation keyframes (including repeatCount
// expansion) have been generated.
// - When beginFrames > 0: inserts a Hold keyframe at frame 0 with baseValue so the element
//   shows its static state before the animation starts.
// - When fillFreeze is false (SMIL default "remove"): inserts a Hold keyframe at endFrame+1
//   with baseValue so the element reverts to its static state after the animation ends. The +1
//   offset avoids colliding with the last animation keyframe at endFrame, which would otherwise
//   be shadowed by the base-value keyframe during evaluation.
// An indefinite repeat never reaches its end, so the "revert to base value" keyframe must not be
// emitted: it would sit one frame past the animation and remain active for the rest of the
// timeline (which is longer when other objects run longer), teleporting the target back to its
// static pose mid-loop.
// True when the animation repeats without end. A finite `end` truncates the active duration and a
// finite `repeatDur` bounds it, so `repeatCount="indefinite"` combined with either one is a finite
// animation that only looks endless in the repeatCount spelling.
static bool IsIndefiniteRepeat(const std::shared_ptr<DOMNode>& element) {
  if (element == nullptr) {
    return false;
  }
  const auto* end = element->findAttribute("end");
  if (end != nullptr && !end->empty() && *end != "indefinite") {
    return false;
  }
  const auto* repeatDur = element->findAttribute("repeatDur");
  const bool repeatDurEndless =
      repeatDur == nullptr || repeatDur->empty() || *repeatDur == "indefinite";
  if (!repeatDurEndless) {
    return false;
  }
  const auto* repeatCount = element->findAttribute("repeatCount");
  if (repeatCount != nullptr && *repeatCount == "indefinite") {
    return true;
  }
  return repeatDur != nullptr && *repeatDur == "indefinite";
}

static bool BaseValueMatchesFirstKey(Channel* channel, ChannelValueType valueType,
                                     const KeyValue& baseValue) {
  if (channel == nullptr) {
    return false;
  }
  switch (valueType) {
    case ChannelValueType::Float: {
      const auto* base = std::get_if<float>(&baseValue);
      const auto* typed = static_cast<const TypedChannel<float>*>(channel);
      return base != nullptr && !typed->keyframes.empty() &&
             typed->keyframes.front().value == *base;
    }
    case ChannelValueType::Color: {
      const auto* base = std::get_if<Color>(&baseValue);
      const auto* typed = static_cast<const TypedChannel<Color>*>(channel);
      return base != nullptr && !typed->keyframes.empty() &&
             typed->keyframes.front().value == *base;
    }
    case ChannelValueType::Bool: {
      const auto* base = std::get_if<bool>(&baseValue);
      const auto* typed = static_cast<const TypedChannel<bool>*>(channel);
      return base != nullptr && !typed->keyframes.empty() &&
             typed->keyframes.front().value == *base;
    }
    case ChannelValueType::Matrix: {
      const auto* base = std::get_if<Matrix>(&baseValue);
      const auto* typed = static_cast<const TypedChannel<Matrix>*>(channel);
      return base != nullptr && !typed->keyframes.empty() &&
             typed->keyframes.front().value == *base;
    }
    default:
      return false;
  }
}

static void AddBaseValueKeyframes(Channel* channel, ChannelValueType valueType, KeyValue baseValue,
                                  Frame beginFrames, Frame endFrame, bool fillFreeze,
                                  bool additive = false, bool skipBeginBase = false,
                                  bool matchFirstKey = false) {
  // An additive channel has no meaningful pre-begin value of its own: its frame-0 base key would
  // become part of the additive segment and shift the merge window back to 0.
  bool redundantBeginBase =
      skipBeginBase || (matchFirstKey && BaseValueMatchesFirstKey(channel, valueType, baseValue));
  if (beginFrames > 0 && !additive && !redundantBeginBase) {
    AppendKeyframe(channel, valueType, 0, baseValue, KeyframeInterpolationType::Hold, {}, {});
  }
  if (!fillFreeze && endFrame > 0) {
    // An additive channel stores deltas, so after the animation ends it must fall back to the
    // identity delta; writing the static base here would make the runtime compose base + base.
    KeyValue endValue = baseValue;
    if (additive) {
      switch (valueType) {
        case ChannelValueType::Float:
          endValue = 0.0f;
          break;
        case ChannelValueType::Color:
          endValue = Color{0.0f, 0.0f, 0.0f, 0.0f};
          break;
        case ChannelValueType::Matrix:
          endValue = Matrix::Identity();
          break;
        default:
          break;
      }
    }
    AppendKeyframe(channel, valueType, endFrame + 1, endValue, KeyframeInterpolationType::Hold, {},
                   {});
  }
  if (beginFrames > 0 || (!fillFreeze && endFrame > 0)) {
    SortKeyframes(channel, valueType);
  }
}

// Finds the first element of the given NodeType in a Layer's contents. Returns nullptr when not
// found.
namespace {

// Depth-first search for the first element of `type`. A referenced leaf shape can sit inside a
// Group (a <use> with x/y wraps it to carry the instance offset), so a flat scan of the layer's
// contents would miss the animation target entirely.
Element* FindElementOfType(Element* element, NodeType type) {
  if (element == nullptr) {
    return nullptr;
  }
  if (element->nodeType() == type) {
    return element;
  }
  if (element->nodeType() != NodeType::Group) {
    return nullptr;
  }
  auto* group = static_cast<Group*>(element);
  for (auto* child : group->elements) {
    if (auto* found = FindElementOfType(child, type)) {
      return found;
    }
  }
  return nullptr;
}

}  // namespace

Element* SMILAnimationParser::findContentNode(const AnimatedNodeInfo& nodeInfo, NodeType type) {
  if (nodeInfo.targetLayer != nullptr) {
    for (auto* el : nodeInfo.targetLayer->contents) {
      if (auto* found = FindElementOfType(el, type)) {
        return found;
      }
    }
  }
  return nullptr;
}

// Ensures the given content node has an id, allocating one via ctx when missing, and records the
// mapping in nodeInfo.contentNodeIds so buildAnimation can resolve the target later.
std::string SMILAnimationParser::ensureContentNodeId(SVGParserContext& ctx, PAGXDocument* doc,
                                                     Element* node,
                                                     const AnimatedNodeInfo& nodeInfo,
                                                     const char* prefix) {
  if (node == nullptr) {
    return {};
  }
  auto it = nodeInfo.contentNodeIds.find(node);
  if (it != nodeInfo.contentNodeIds.end()) {
    return it->second;
  }
  std::string id = node->id;
  if (id.empty()) {
    id = ctx.generateUniqueId(prefix);
    node->id = id;
  }
  // PAGAnimation::resolveTargets resolves targets through findNode, so a content node carrying an
  // id assigned by the importer still has to be registered for the animation to apply.
  if (doc->findNode(id) != node) {
    detail::DocumentAccess::RegisterNode(*doc, node, id);
  }
  return id;
}

ChannelTarget SMILAnimationParser::resolveAnimateTarget(SVGParserContext& ctx, PAGXDocument* doc,
                                                        const std::string& attributeName,
                                                        const AnimatedNodeInfo& nodeInfo) {
  ChannelTarget target = {};
  // Filter primitive animations: <animate> on feGaussianBlur/feOffset drives the PAGX filter
  // node's blur/offset channels. stdDeviation maps to blurX+blurY (a single animate drives
  // both channels, mirroring how `r` drives both size.width and size.height on a circle); the
  // two-value "sx sy" form is split in parseAnimate's stdDeviation special case.
  if (nodeInfo.targetStyle != nullptr) {
    if (attributeName == "stdDeviation") {
      target.node = nodeInfo.targetStyle;
      target.nodeId = nodeInfo.targetId;
      target.channelName = nodeInfo.filterBlurAxis == 2 ? "blurY" : "blurX";
      target.valueType = ChannelValueType::Float;
      return target;
    }
    if (attributeName == "dx") {
      target.node = nodeInfo.targetStyle;
      target.nodeId = nodeInfo.targetId;
      target.channelName = "offsetX";
      target.valueType = ChannelValueType::Float;
      return target;
    }
    if (attributeName == "dy") {
      target.node = nodeInfo.targetStyle;
      target.nodeId = nodeInfo.targetId;
      target.channelName = "offsetY";
      target.valueType = ChannelValueType::Float;
      return target;
    }
    if (attributeName == "values") {
      target.node = nodeInfo.targetStyle;
      target.nodeId = nodeInfo.targetId;
      target.channelName = "color";
      target.valueType = ChannelValueType::Color;
      return target;
    }
    return target;
  }
  if (nodeInfo.targetFilter != nullptr) {
    if (attributeName == "stdDeviation") {
      target.node = nodeInfo.targetFilter;
      target.nodeId = nodeInfo.targetId;
      target.channelName = nodeInfo.filterBlurAxis == 2 ? "blurY" : "blurX";
      target.valueType = ChannelValueType::Float;
      return target;
    }
    if (attributeName == "dx") {
      target.node = nodeInfo.targetFilter;
      target.nodeId = nodeInfo.targetId;
      target.channelName = "offsetX";
      target.valueType = ChannelValueType::Float;
      return target;
    }
    if (attributeName == "dy") {
      target.node = nodeInfo.targetFilter;
      target.nodeId = nodeInfo.targetId;
      target.channelName = "offsetY";
      target.valueType = ChannelValueType::Float;
      return target;
    }
    if ((attributeName == "flood-color" || attributeName == "flood-opacity") &&
        (nodeInfo.targetFilter->nodeType() == NodeType::DropShadowFilter ||
         nodeInfo.targetFilter->nodeType() == NodeType::InnerShadowFilter)) {
      target.node = nodeInfo.targetFilter;
      target.nodeId = nodeInfo.targetId;
      target.channelName =
          attributeName == "flood-color" ? "color" : FilterColorAlphaChannelName;
      target.valueType =
          attributeName == "flood-color" ? ChannelValueType::Color : ChannelValueType::Float;
      return target;
    }
    // Unsupported filter attributeName — fall through to return empty target.
    return target;
  }
  if (attributeName == "opacity") {
    target.node = nodeInfo.targetLayer;
    target.nodeId = nodeInfo.targetId;
    target.channelName = "alpha";
    target.valueType = ChannelValueType::Float;
    return target;
  }
  if (attributeName == "display" || attributeName == "visibility") {
    target.node = nodeInfo.targetLayer;
    target.nodeId = nodeInfo.targetId;
    target.channelName = "visible";
    target.valueType = ChannelValueType::Bool;
    return target;
  }
  if (attributeName == "fill" || attributeName == "fill-opacity") {
    auto* fill = static_cast<Fill*>(findContentNode(nodeInfo, NodeType::Fill));
    target.node = fill;
    target.nodeId = ensureContentNodeId(ctx, doc, fill, nodeInfo, "anim_fill");
    target.channelName = (attributeName == "fill") ? "color" : "alpha";
    target.valueType =
        (attributeName == "fill") ? ChannelValueType::Color : ChannelValueType::Float;
    return target;
  }
  if (attributeName == "stroke" || attributeName == "stroke-opacity" ||
      attributeName == "stroke-width" || attributeName == "stroke-dashoffset" ||
      attributeName == "stroke-miterlimit") {
    auto* stroke = static_cast<Stroke*>(findContentNode(nodeInfo, NodeType::Stroke));
    target.node = stroke;
    target.nodeId = ensureContentNodeId(ctx, doc, stroke, nodeInfo, "anim_stroke");
    if (attributeName == "stroke") {
      target.channelName = "color";
      target.valueType = ChannelValueType::Color;
    } else if (attributeName == "stroke-opacity") {
      target.channelName = "alpha";
      target.valueType = ChannelValueType::Float;
    } else if (attributeName == "stroke-width") {
      target.channelName = "width";
      target.valueType = ChannelValueType::Float;
    } else if (attributeName == "stroke-dashoffset") {
      target.channelName = "dashOffset";
      target.valueType = ChannelValueType::Float;
    } else {
      target.channelName = "miterLimit";
      target.valueType = ChannelValueType::Float;
    }
    return target;
  }
  // cx/cy/r are ellipse-only geometry attributes.
  if (attributeName == "cx" || attributeName == "cy" || attributeName == "r") {
    auto* ellipse = static_cast<Ellipse*>(findContentNode(nodeInfo, NodeType::Ellipse));
    target.node = ellipse;
    target.nodeId = ensureContentNodeId(ctx, doc, ellipse, nodeInfo, "anim_shape");
    if (attributeName == "cx") {
      target.channelName = "position.x";
    } else if (attributeName == "cy") {
      target.channelName = "position.y";
    } else {
      target.channelName = "size.width";
    }
    target.valueType = ChannelValueType::Float;
    return target;
  }
  // x/y/width/height are rectangle-only geometry attributes.
  if (attributeName == "x" || attributeName == "y" || attributeName == "width" ||
      attributeName == "height") {
    auto* rect = static_cast<Rectangle*>(findContentNode(nodeInfo, NodeType::Rectangle));
    target.node = rect;
    target.nodeId = ensureContentNodeId(ctx, doc, rect, nodeInfo, "anim_shape");
    if (attributeName == "x") {
      target.channelName = "position.x";
    } else if (attributeName == "y") {
      target.channelName = "position.y";
    } else if (attributeName == "width") {
      target.channelName = "size.width";
    } else {
      target.channelName = "size.height";
    }
    target.valueType = ChannelValueType::Float;
    return target;
  }
  // rx/ry are ambiguous: on <ellipse> they are radii (size), on <rect> they are corner roundness.
  // Route by the actual content node type so <rect rx> animates roundness instead of being
  // dropped by the ellipse branch above.
  if (attributeName == "rx" || attributeName == "ry") {
    auto* ellipse = static_cast<Ellipse*>(findContentNode(nodeInfo, NodeType::Ellipse));
    if (ellipse != nullptr) {
      target.node = ellipse;
      target.nodeId = ensureContentNodeId(ctx, doc, ellipse, nodeInfo, "anim_shape");
      target.channelName = (attributeName == "rx") ? "size.width" : "size.height";
      target.valueType = ChannelValueType::Float;
      return target;
    }
    auto* rect = static_cast<Rectangle*>(findContentNode(nodeInfo, NodeType::Rectangle));
    target.node = rect;
    target.nodeId = ensureContentNodeId(ctx, doc, rect, nodeInfo, "anim_shape");
    target.channelName = "roundness";
    target.valueType = ChannelValueType::Float;
    return target;
  }
  // Unsupported attributeName (including "transform" which should use animateTransform).
  return target;
}

KeyValue SMILAnimationParser::parseValue(SVGParserContext& ctx, const std::string& str,
                                         ChannelValueType valueType) {
  switch (valueType) {
    case ChannelValueType::Float: {
      return std::strtof(str.c_str(), nullptr);
    }
    case ChannelValueType::Color: {
      return ctx.parseColor(str);
    }
    case ChannelValueType::Bool: {
      // SVG display/visibility use string values ("none"/"inline", "visible"/"hidden") that
      // must map to bool for the Layer.visible channel. "true"/"1" are also accepted.
      return str == "true" || str == "1" || str == "inline" || str == "visible";
    }
    case ChannelValueType::Int: {
      return static_cast<int>(std::strtol(str.c_str(), nullptr, 10));
    }
    default:
      return str;
  }
}

KeyValue SMILAnimationParser::ParseTrackToken(SVGParserContext& ctx,
                                              const AnimatedNodeInfo& nodeInfo,
                                              const std::string& attributeName,
                                              const ChannelTarget& target,
                                              const std::string& str) {
  if (attributeName == "stdDeviation" && nodeInfo.filterBlurAxis == 2 &&
      target.valueType == ChannelValueType::Float) {
    return ParseStdDeviationAxisValue(str, 1);
  }
  if (nodeInfo.targetStyle != nullptr && attributeName == "values" &&
      target.valueType == ChannelValueType::Color &&
      (nodeInfo.targetStyle->nodeType() == NodeType::DropShadowStyle ||
       nodeInfo.targetStyle->nodeType() == NodeType::InnerShadowStyle)) {
    return ParseShadowColorMatrixColor(str);
  }
  return parseValue(ctx, str, target.valueType);
}

// Creates a TypedChannel<T> for the given value type, populated with the supplied keyframes.
// The keyframe times, values, interpolation modes, and bezier handles must already be aligned.
static Channel* CreateChannelForType(PAGXDocument* doc, ChannelValueType valueType,
                                     const std::string& name) {
  switch (valueType) {
    case ChannelValueType::Float: {
      auto* ch = doc->makeNode<TypedChannel<float>>();
      ch->name = name;
      return ch;
    }
    case ChannelValueType::Bool: {
      auto* ch = doc->makeNode<TypedChannel<bool>>();
      ch->name = name;
      return ch;
    }
    case ChannelValueType::Int: {
      auto* ch = doc->makeNode<TypedChannel<int>>();
      ch->name = name;
      return ch;
    }
    case ChannelValueType::String: {
      auto* ch = doc->makeNode<TypedChannel<std::string>>();
      ch->name = name;
      return ch;
    }
    case ChannelValueType::Color: {
      auto* ch = doc->makeNode<TypedChannel<Color>>();
      ch->name = name;
      return ch;
    }
    case ChannelValueType::Matrix: {
      auto* ch = doc->makeNode<TypedChannel<Matrix>>();
      ch->name = name;
      return ch;
    }
    default:
      return nullptr;
  }
}

// Appends a keyframe to the correct TypedChannel<T> specialization by dispatching on valueType.
// The KeyValue is unpacked into the matching T before storing.
static void AppendKeyframe(Channel* channel, ChannelValueType valueType, Frame time, KeyValue value,
                           KeyframeInterpolationType interpolation, Point bezierOut,
                           Point bezierIn) {
  switch (valueType) {
    case ChannelValueType::Float: {
      auto* ch = static_cast<TypedChannel<float>*>(channel);
      Keyframe<float> key = {};
      key.time = time;
      key.value = std::get<float>(value);
      key.interpolation = interpolation;
      key.bezierOut = bezierOut;
      key.bezierIn = bezierIn;
      ch->keyframes.push_back(key);
      break;
    }
    case ChannelValueType::Bool: {
      auto* ch = static_cast<TypedChannel<bool>*>(channel);
      Keyframe<bool> key = {};
      key.time = time;
      key.value = std::get<bool>(value);
      key.interpolation = interpolation;
      ch->keyframes.push_back(key);
      break;
    }
    case ChannelValueType::Int: {
      auto* ch = static_cast<TypedChannel<int>*>(channel);
      Keyframe<int> key = {};
      key.time = time;
      key.value = std::get<int>(value);
      key.interpolation = interpolation;
      ch->keyframes.push_back(key);
      break;
    }
    case ChannelValueType::String: {
      auto* ch = static_cast<TypedChannel<std::string>*>(channel);
      Keyframe<std::string> key = {};
      key.time = time;
      key.value = std::get<std::string>(value);
      key.interpolation = interpolation;
      ch->keyframes.push_back(key);
      break;
    }
    case ChannelValueType::Color: {
      auto* ch = static_cast<TypedChannel<Color>*>(channel);
      Keyframe<Color> key = {};
      key.time = time;
      key.value = std::get<Color>(value);
      key.interpolation = interpolation;
      key.bezierOut = bezierOut;
      key.bezierIn = bezierIn;
      ch->keyframes.push_back(key);
      break;
    }
    case ChannelValueType::Matrix: {
      auto* ch = static_cast<TypedChannel<Matrix>*>(channel);
      Keyframe<Matrix> key = {};
      key.time = time;
      key.value = std::get<Matrix>(value);
      key.interpolation = interpolation;
      key.bezierOut = bezierOut;
      key.bezierIn = bezierIn;
      ch->keyframes.push_back(key);
      break;
    }
    default:
      break;
  }
}

// Parse an `animateMotion` keyPoints list. Unlike keyTimes the values need not ascend — a motion
// can travel to one end of the path and come back — so only the [0, 1] range is enforced.
static std::vector<double> ParseKeyPointList(const std::string& text) {
  std::vector<double> points = {};
  const char* cursor = text.c_str();
  while (*cursor != '\0') {
    if (*cursor == ';' || std::isspace(static_cast<unsigned char>(*cursor)) != 0) {
      ++cursor;
      continue;
    }
    char* end = nullptr;
    const double value = std::strtod(cursor, &end);
    if (end == cursor || value < -1e-6 || value > 1.0 + 1e-6) {
      return {};
    }
    points.push_back(value);
    cursor = end;
  }
  return points;
}

// SVG `pathLength` normalises dash values into the author's coordinate space. The static
// dasharray/dashoffset are scaled back to user units when the Stroke is created, so animated
// stroke-dashoffset keyframes need the same scale; otherwise the dash phase jumps at frame 0.
void SMILAnimationParser::ScaleDashOffsetKeyframes(const std::shared_ptr<DOMNode>& element,
                                                   std::vector<Channel*>& channels,
                                                   SVGParserContext& ctx) {
  if (element == nullptr) {
    return;
  }
  const std::string path_length = ctx.getAttribute(element, "pathLength");
  const float author_length = path_length.empty() ? 0.0f : strtof(path_length.c_str(), nullptr);
  if (author_length <= 0.0f) {
    return;
  }
  const float real_length = ctx.computePathTotalLength(element);
  if (real_length <= 0.0f) {
    return;
  }
  const float scale = real_length / author_length;
  for (auto* ch : channels) {
    auto* float_channel = static_cast<TypedChannel<float>*>(ch);
    for (auto& key : float_channel->keyframes) {
      key.value *= scale;
    }
  }
}

// Applies value * factor + offset to every keyframe of a float channel.
static void ScaleFloatChannelKeyframes(Channel* channel, float factor, float offset) {
  auto* floatChannel = static_cast<TypedChannel<float>*>(channel);
  for (auto& key : floatChannel->keyframes) {
    key.value = key.value * factor + offset;
  }
}

void SMILAnimationParser::ApplyAttributeUnitConversions(SVGParserContext& ctx, PAGXDocument* doc,
                                                        const std::string& attributeName,
                                                        const AnimatedNodeInfo& nodeInfo,
                                                        const ChannelTarget& target,
                                                        std::vector<Channel*>& channels) {
  if (channels.empty() || target.valueType != ChannelValueType::Float) {
    return;
  }

  // `r` drives both axes of an ellipse, and the PAGX Ellipse channel stores diameters.
  if (attributeName == "r") {
    auto* heightChannel = CreateChannelForType(doc, ChannelValueType::Float, "size.height");
    if (heightChannel != nullptr) {
      auto* widthChannel = static_cast<TypedChannel<float>*>(channels.front());
      for (const auto& key : widthChannel->keyframes) {
        AppendKeyframe(heightChannel, ChannelValueType::Float, key.time, key.value,
                       key.interpolation, key.bezierOut, key.bezierIn);
      }
      channels.push_back(heightChannel);
    }
    for (auto* channel : channels) {
      ScaleFloatChannelKeyframes(channel, 2.0f, 0.0f);
    }
    return;
  }

  // `rx`/`ry` are radii on an <ellipse>; on a <rect> they drive roundness (a pixel value).
  if ((attributeName == "rx" || attributeName == "ry") && target.node != nullptr &&
      target.node->nodeType() == NodeType::Ellipse) {
    ScaleFloatChannelKeyframes(channels.front(), 2.0f, 0.0f);
    return;
  }

  // SVG rects are anchored at the top-left corner while a PAGX Rectangle is anchored at its
  // center: `x`/`y` values shift by half the static size.
  if (attributeName == "x" || attributeName == "y") {
    auto* rect = static_cast<Rectangle*>(findContentNode(nodeInfo, NodeType::Rectangle));
    if (rect != nullptr) {
      const float offset =
          (attributeName == "x") ? rect->size.width / 2.0f : rect->size.height / 2.0f;
      ScaleFloatChannelKeyframes(channels.front(), 1.0f, offset);
    }
    return;
  }

  if (attributeName != "stroke-dashoffset") {
    return;
  }
  // SVG `pathLength` normalises dash values into the author's coordinate space. The static
  // dasharray/dashoffset are scaled back to user units when the Stroke is created, so animated
  // stroke-dashoffset keyframes need the same scale; otherwise the dash phase jumps at frame 0.
  ScaleDashOffsetKeyframes(nodeInfo.domElement, channels, ctx);
  // <circle>/<ellipse> need the same phase+direction correction that addFillStroke applies to the
  // static Stroke.dashOffset (90-degree phase alignment with SVG's 3 o'clock start + tgfx's
  // reverse-path dashOffset direction). Without it the animated dasharray draws in the mirror
  // direction from the SVG side, producing symmetric arc frames rather than a matching animation.
  auto element = nodeInfo.domElement;
  if (element == nullptr || (element->name != "circle" && element->name != "ellipse")) {
    return;
  }
  float rx = 0.0f;
  float ry = 0.0f;
  if (element->name == "circle") {
    rx = ry = ctx.parseLength(ctx.getAttribute(element, "r"), ctx.getViewBoxWidth());
  } else {
    rx = ctx.parseLength(ctx.getAttribute(element, "rx"), ctx.getViewBoxWidth());
    ry = ctx.parseLength(ctx.getAttribute(element, "ry"), ctx.getViewBoxHeight());
  }
  const float sum = rx + ry;
  if (sum <= 0.0f) {
    return;
  }
  // Ramanujan's first approximation; exact when rx == ry.
  const float h = (rx - ry) * (rx - ry) / (sum * sum);
  const float perimeter =
      static_cast<float>(M_PI) * sum * (1.0f + 3.0f * h / (10.0f + std::sqrt(4.0f - 3.0f * h)));
  const float correction = perimeter / 4.0f;
  for (auto* channel : channels) {
    ScaleFloatChannelKeyframes(channel, 1.0f, -correction);
  }
}

bool SMILAnimationParser::IsAdditiveDeltaTrack(SVGParserContext& ctx,
                                               const std::shared_ptr<DOMNode>& element) {
  // additive="sum" merges a track's values as deltas onto the target's own value. Only a `values`
  // list or a from+ pair carries raw values that need that composition: a to-only track is absolute
  // (SMIL ignores additive on to-animations) and a by-only track already resolves to base →
  // base + by, so folding the static value into those would add it a second time.
  if (element == nullptr || ctx.getAttribute(element, "additive") != "sum") {
    return false;
  }
  return !ctx.getAttribute(element, "values").empty() || !ctx.getAttribute(element, "from").empty();
}

KeyValue SMILAnimationParser::ReadAttributeBase(SVGParserContext& ctx,
                                                const AnimatedNodeInfo& nodeInfo,
                                                const ChannelTarget& target,
                                                const std::string& attributeName) {
  // to-only/by-only start from the element's current value. That base has to be composed in
  // SVG-attribute space: some PAGX channels use a different unit (radius -> diameter, rect x ->
  // center) and the attribute conversions only run over the finished keyframes, so starting from
  // the runtime value would convert the base a second time.
  if (nodeInfo.domElement != nullptr) {
    std::string attribute = ctx.getAttribute(nodeInfo.domElement, attributeName);
    if (!attribute.empty()) {
      if (attributeName == "stdDeviation" && nodeInfo.filterBlurAxis == 2) {
        return ParseStdDeviationAxisValue(attribute, 1);
      }
      if (attributeName == "values" && nodeInfo.targetStyle != nullptr &&
          target.valueType == ChannelValueType::Color) {
        return ParseShadowColorMatrixColor(attribute);
      }
      return parseValue(ctx, attribute, target.valueType);
    }
  }
  // Attribute not written on the element: colors, alpha and visibility share their unit with the
  // PAGX channel, so the static value is the right base there; geometric attributes default to 0
  // in SVG and are converted together with the animated values.
  if (target.valueType == ChannelValueType::Color || target.valueType == ChannelValueType::Bool ||
      attributeName == "opacity" || attributeName == "fill-opacity" ||
      attributeName == "stroke-opacity" || attributeName == "stroke-width" ||
      attributeName == "stroke-miterlimit" || attributeName == "flood-opacity") {
    return ReadBaseValue(target);
  }
  return parseValue(ctx, "0", target.valueType);
}

void SMILAnimationParser::AppendSizeAnchorChannel(PAGXDocument* doc,
                                                  const AnimatedNodeInfo& nodeInfo,
                                                  const std::string& attributeName,
                                                  std::vector<Channel*>& channels) {
  if ((attributeName != "width" && attributeName != "height") || channels.empty()) {
    return;
  }
  auto* rect = static_cast<Rectangle*>(findContentNode(nodeInfo, NodeType::Rectangle));
  if (rect == nullptr) {
    return;
  }
  // SVG rects grow from their top-left corner while a PAGX Rectangle is anchored at its center, so
  // animating size alone would expand both edges. Mirror the size keys onto a position channel to
  // pin the animated edge to the static corner.
  const bool horizontal = (attributeName == "width");
  const float anchor = horizontal ? rect->position.x - rect->size.width * 0.5f
                                  : rect->position.y - rect->size.height * 0.5f;
  auto* sizeChannel = static_cast<TypedChannel<float>*>(channels.front());
  auto* anchorChannel =
      CreateChannelForType(doc, ChannelValueType::Float, horizontal ? "position.x" : "position.y");
  for (const auto& key : sizeChannel->keyframes) {
    AppendKeyframe(anchorChannel, ChannelValueType::Float, key.time, anchor + key.value * 0.5f,
                   key.interpolation, key.bezierOut, key.bezierIn);
  }
  channels.push_back(anchorChannel);
}

static bool SameKeyValueForConstantTrack(const KeyValue& a, const KeyValue& b,
                                          ChannelValueType valueType) {
  switch (valueType) {
    case ChannelValueType::Float: {
      const auto* left = std::get_if<float>(&a);
      const auto* right = std::get_if<float>(&b);
      if (left == nullptr || right == nullptr) {
        return false;
      }
      if (std::isnan(*left) && std::isnan(*right)) {
        return true;
      }
      const float scale = std::max(1.0f, std::max(std::fabs(*left), std::fabs(*right)));
      return std::fabs(*left - *right) <= 1e-6f * scale;
    }
    case ChannelValueType::Color: {
      const auto* left = std::get_if<Color>(&a);
      const auto* right = std::get_if<Color>(&b);
      if (left == nullptr || right == nullptr) {
        return false;
      }
      return left->red == right->red && left->green == right->green &&
             left->blue == right->blue && left->alpha == right->alpha;
    }
    case ChannelValueType::Bool: {
      const auto* left = std::get_if<bool>(&a);
      const auto* right = std::get_if<bool>(&b);
      return left != nullptr && right != nullptr && *left == *right;
    }
    case ChannelValueType::Matrix: {
      const auto* left = std::get_if<Matrix>(&a);
      const auto* right = std::get_if<Matrix>(&b);
      if (left == nullptr || right == nullptr) {
        return false;
      }
      return left->a == right->a && left->b == right->b && left->c == right->c &&
             left->d == right->d && left->tx == right->tx && left->ty == right->ty;
    }
    case ChannelValueType::Int: {
      const auto* left = std::get_if<int>(&a);
      const auto* right = std::get_if<int>(&b);
      return left != nullptr && right != nullptr && *left == *right;
    }
    case ChannelValueType::String: {
      const auto* left = std::get_if<std::string>(&a);
      const auto* right = std::get_if<std::string>(&b);
      return left != nullptr && right != nullptr && *left == *right;
    }
    default:
      return false;
  }
}

static bool AllKeyValuesEqual(const std::vector<KeyValue>& values, ChannelValueType valueType) {
  if (values.empty()) {
    return false;
  }
  for (size_t index = 1; index < values.size(); ++index) {
    if (!SameKeyValueForConstantTrack(values.front(), values[index], valueType)) {
      return false;
    }
  }
  return true;
}

static bool KeyValuesAreFinite(const std::vector<KeyValue>& values, ChannelValueType valueType) {
  if (valueType != ChannelValueType::Float) {
    return true;
  }
  for (const auto& value : values) {
    const auto* number = std::get_if<float>(&value);
    if (number == nullptr || !std::isfinite(*number)) {
      return false;
    }
  }
  return true;
}

static bool KeySplinesCoverSegments(const std::vector<BezierControlPoints>& splines,
                                    size_t keyCount) {
  return keyCount >= 2 && splines.size() == keyCount - 1;
}

std::vector<Channel*> SMILAnimationParser::parseAnimate(
    SVGParserContext& ctx, PAGXDocument* doc, const std::shared_ptr<DOMNode>& animElement,
    const AnimatedNodeInfo& nodeInfo, float frameRate, const ResolvedTiming& timing,
    Frame& outEndFrame, std::string& outTargetId) {
  std::vector<Channel*> channels = {};
  outTargetId = nodeInfo.targetId;
  if (!animElement) {
    return channels;
  }

  auto attributeName = ctx.getAttribute(animElement, "attributeName");
  if (attributeName.empty()) {
    return channels;
  }

  if (nodeInfo.targetFilter != nullptr &&
      nodeInfo.targetFilter->nodeType() == NodeType::TextureFilter) {
    ReportUnsupportedTextureAnimation(doc, animElement.get(), attributeName);
    return channels;
  }

  auto target = resolveAnimateTarget(ctx, doc, attributeName, nodeInfo);
  if (target.node == nullptr) {
    // attributeName not supported (e.g. "transform"); skip this animation.
    return channels;
  }
  outTargetId = target.nodeId;

  // Parse timing attributes.
  auto durStr = ctx.getAttribute(animElement, "dur");
  const bool indefiniteDuration = durStr == "indefinite";
  double durSeconds = parseSMILClockValue(durStr);
  if (!indefiniteDuration && (!std::isfinite(durSeconds) || durSeconds <= 0.0)) {
    // No duration: cannot build keyframes.
    return channels;
  }
  if (durSeconds > kMaxDurationSeconds) {
    durSeconds = kMaxDurationSeconds;
  }
  Frame durFrames = 0;
  if (!indefiniteDuration) {
    durFrames = static_cast<Frame>(std::round(durSeconds * frameRate));
    if (durFrames < 1) {
      // A sub-frame duration would collapse every keyframe onto frame 0.
      durFrames = 1;
    }
  }

  // begin comes pre-resolved by buildAnimation (syncbase references like "id.end" solved against
  // their targets). Negative values keep negative keyframe times: the animation started before
  // the timeline origin, so evaluation at time 0 lands mid-animation via the natural clamp.
  Frame beginFrames = static_cast<Frame>(std::round(timing.beginSeconds * frameRate));
  // A negative begin on an indefinitely repeating animation is a phase offset: fold it into the
  // values and start the track at frame 0, matching the transform and motion paths.
  double phaseShift = 0.0;
  if (beginFrames < 0 && durFrames > 0 && IsIndefiniteRepeat(animElement)) {
    phaseShift = std::fmod(static_cast<double>(-beginFrames) / static_cast<double>(durFrames), 1.0);
    beginFrames = 0;
  }

  // Parse values: either explicit `values` list or from/to/by.
  auto valuesStr = ctx.getAttribute(animElement, "values");
  auto fromStr = ctx.getAttribute(animElement, "from");
  auto toStr = ctx.getAttribute(animElement, "to");
  auto byStr = ctx.getAttribute(animElement, "by");

  std::vector<KeyValue> keyValues = {};
  if (!valuesStr.empty()) {
    auto tokens = SplitSemicolons(valuesStr);
    for (const auto& token : tokens) {
      keyValues.push_back(ParseTrackToken(ctx, nodeInfo, attributeName, target, token));
    }
  } else if (!fromStr.empty() && !toStr.empty()) {
    keyValues.push_back(ParseTrackToken(ctx, nodeInfo, attributeName, target, fromStr));
    keyValues.push_back(ParseTrackToken(ctx, nodeInfo, attributeName, target, toStr));
  } else if (!fromStr.empty() && !byStr.empty()) {
    // to = from + by (numeric only; by is ignored for non-numeric types).
    KeyValue fromValue = ParseTrackToken(ctx, nodeInfo, attributeName, target, fromStr);
    KeyValue byValue = ParseTrackToken(ctx, nodeInfo, attributeName, target, byStr);
    keyValues.push_back(fromValue);
    if (target.valueType == ChannelValueType::Float) {
      keyValues.push_back(std::get<float>(fromValue) + std::get<float>(byValue));
    } else {
      // For non-numeric types, by is not meaningful; fall back to from→to semantics with by as to.
      keyValues.push_back(byValue);
    }
  } else if (!toStr.empty()) {
    // to-only: SMIL animates from the element's current value to `to`.
    keyValues.push_back(ReadAttributeBase(ctx, nodeInfo, target, attributeName));
    keyValues.push_back(ParseTrackToken(ctx, nodeInfo, attributeName, target, toStr));
  } else if (!byStr.empty()) {
    // by-only: from the base value to base + by (numeric additive types only).
    KeyValue byBase = ReadAttributeBase(ctx, nodeInfo, target, attributeName);
    KeyValue byValue = ParseTrackToken(ctx, nodeInfo, attributeName, target, byStr);
    keyValues.push_back(byBase);
    if (target.valueType == ChannelValueType::Float) {
      keyValues.push_back(std::get<float>(byBase) + std::get<float>(byValue));
    } else if (target.valueType == ChannelValueType::Color) {
      Color c = std::get<Color>(byBase);
      const Color& by = std::get<Color>(byValue);
      c.red += by.red;
      c.green += by.green;
      c.blue += by.blue;
      c.alpha += by.alpha;
      keyValues.push_back(c);
    } else {
      keyValues.push_back(byValue);
    }
  } else {
    return channels;
  }

  if (!KeyValuesAreFinite(keyValues, target.valueType)) {
    return channels;
  }
  if (attributeName == "flood-color" && target.valueType == ChannelValueType::Color &&
      target.node != nullptr &&
      (target.node->nodeType() == NodeType::DropShadowFilter ||
       target.node->nodeType() == NodeType::InnerShadowFilter) &&
      !HasSiblingAttributeAnimate(animElement, "flood-opacity")) {
    // SMIL animates flood-color and flood-opacity separately while the PAGX shadow stores one
    // color. Animated flood-color tokens normally omit alpha, so fold the static shadow alpha
    // (from flood-opacity) back in instead of turning the shadow opaque.
    const float staticAlpha =
        target.node->nodeType() == NodeType::DropShadowFilter
            ? static_cast<DropShadowFilter*>(target.node)->color.alpha
            : static_cast<InnerShadowFilter*>(target.node)->color.alpha;
    if (std::isfinite(staticAlpha) && staticAlpha >= 0.0f && staticAlpha <= 1.0f) {
      for (auto& value : keyValues) {
        auto* color = std::get_if<Color>(&value);
        if (color != nullptr) {
          color->alpha = std::clamp(color->alpha * staticAlpha, 0.0f, 1.0f);
        }
      }
    }
  }
  if (indefiniteDuration) {
    // An indefinite simple duration cannot advance through a finite curve: only a constant
    // sequence is defined and held forever like a <set>. Reject moving curves instead of
    // inventing a finite cycle or a wrong interpolation.
    if (!AllKeyValuesEqual(keyValues, target.valueType)) {
      return channels;
    }
    auto* constantChannel = CreateChannelForType(doc, target.valueType, target.channelName);
    if (constantChannel == nullptr) {
      return channels;
    }
    AppendKeyframe(constantChannel, target.valueType, beginFrames, keyValues.front(),
                   KeyframeInterpolationType::Hold, {}, {});
    channels.push_back(constantChannel);
    ApplyAttributeUnitConversions(ctx, doc, attributeName, nodeInfo, target, channels);
    AppendSizeAnchorChannel(doc, nodeInfo, attributeName, channels);
    return channels;
  }

  if (keyValues.size() < 2) {
    return channels;
  }

  // Parse keyTimes.
  auto keyTimesStr = ctx.getAttribute(animElement, "keyTimes");
  auto keyTimes = parseKeyTimes(keyTimesStr);
  const bool hasExplicitKeyTimes =
      !keyTimes.empty() && keyTimes.size() == keyValues.size();
  if (!hasExplicitKeyTimes) {
    // Default: uniform distribution in [0, 1]; discrete overrides this below.
    keyTimes.resize(keyValues.size());
    for (size_t i = 0; i < keyValues.size(); ++i) {
      keyTimes[i] = static_cast<double>(i) / static_cast<double>(keyValues.size() - 1);
    }
  }

  // Parse calcMode and keySplines.
  auto calcMode = ctx.getAttribute(animElement, "calcMode");
  KeyframeInterpolationType interpolation = KeyframeInterpolationType::Linear;
  std::vector<BezierControlPoints> splines = {};
  if (calcMode == "discrete") {
    interpolation = KeyframeInterpolationType::Hold;
    if (!hasExplicitKeyTimes) {
      // Each discrete value owns one equal slot. The linear default (i / (n - 1)) would show the
      // last value only at the very end of the animation instead of for the last 1/n of it.
      for (size_t i = 0; i < keyTimes.size(); ++i) {
        keyTimes[i] = static_cast<double>(i) / static_cast<double>(keyTimes.size());
      }
    }
  } else if (calcMode == "spline") {
    interpolation = KeyframeInterpolationType::Bezier;
    splines = parseKeySplines(ctx.getAttribute(animElement, "keySplines"));
    if (!KeySplinesCoverSegments(splines, keyValues.size())) {
      // Missing, extra or malformed keySplines would otherwise leave zeroed bezier handles and
      // bend the track with an invented ease. Fall back to the linear rule instead.
      interpolation = KeyframeInterpolationType::Linear;
      splines.clear();
    }
  } else if (calcMode == "paced") {
    // Recompute keyTimes based on value distance so the animation progresses at constant speed.
    interpolation = KeyframeInterpolationType::Linear;
    std::vector<double> pacedKeyTimes = {};
    if (ComputePacedKeyTimes(keyValues, target.valueType, &pacedKeyTimes)) {
      keyTimes = pacedKeyTimes;
    }
  }

  // Build the primary channel.
  auto* primaryChannel = CreateChannelForType(doc, target.valueType, target.channelName);
  if (primaryChannel == nullptr) {
    return channels;
  }
  for (size_t i = 0; i < keyValues.size(); ++i) {
    Frame time = beginFrames + static_cast<Frame>(std::round(keyTimes[i] * durFrames));
    Point bezierOut = {};
    Point bezierIn = {};
    if (interpolation == KeyframeInterpolationType::Bezier) {
      if (i < keyValues.size() - 1 && i < splines.size()) {
        bezierOut = {static_cast<float>(splines[i].p1x), static_cast<float>(splines[i].p1y)};
      }
      if (i > 0 && i - 1 < splines.size()) {
        bezierIn = {static_cast<float>(splines[i - 1].p2x), static_cast<float>(splines[i - 1].p2y)};
      }
    }
    AppendKeyframe(primaryChannel, target.valueType, time, keyValues[i], interpolation, bezierOut,
                   bezierIn);
  }
  if (target.valueType == ChannelValueType::Float) {
    ShiftSameTimeFloatKeyframes(static_cast<TypedChannel<float>*>(primaryChannel));
  }
  channels.push_back(primaryChannel);

  // Attribute-space keyframe values -> PAGX channel units (radius -> diameter incl. the companion
  // axis, rect corner -> center, dash phase). Shared with <set> so both write the same units.
  ApplyAttributeUnitConversions(ctx, doc, attributeName, nodeInfo, target, channels);

  // Special case: "stdDeviation" on a filter drives both blurX and blurY. SVG's stdDeviation
  // accepts "x" (uniform) or "x y" (per-axis). parseValue only reads the first number, so
  // primaryChannel (blurX) already holds the first value; here we build blurY from the second
  // value (or copy blurX when only one value was given per token). Re-parses the raw values/from
  // /to strings so the second number is not lost.
  if (attributeName == "stdDeviation" && target.valueType == ChannelValueType::Float &&
      target.node != nullptr && nodeInfo.filterBlurAxis == 0) {
    auto nt = target.node->nodeType();
    if (nt == NodeType::BlurFilter || nt == NodeType::DropShadowFilter ||
        nt == NodeType::InnerShadowFilter || nt == NodeType::DropShadowStyle ||
        nt == NodeType::InnerShadowStyle) {
      auto* blurYChannel = CreateChannelForType(doc, ChannelValueType::Float, "blurY");
      if (blurYChannel != nullptr) {
        // Collect the raw value tokens in document order (values, or from+to).
        std::vector<std::string> rawTokens = {};
        if (!valuesStr.empty()) {
          rawTokens = SplitSemicolons(valuesStr);
        } else if (!fromStr.empty() && !toStr.empty()) {
          rawTokens.push_back(fromStr);
          rawTokens.push_back(toStr);
        }
        // rawTokens aligns 1:1 with primaryChannel->keyframes (same order, same count).
        auto* blurXChannel = static_cast<TypedChannel<float>*>(primaryChannel);
        for (size_t i = 0; i < blurXChannel->keyframes.size(); ++i) {
          float yVal = blurXChannel->keyframes[i].value;  // default: same as x
          if (i < rawTokens.size()) {
            auto params = ParseFloatParams(rawTokens[i]);
            if (params.size() >= 2) {
              yVal = params[1];
            }
          }
          const auto& srcKey = blurXChannel->keyframes[i];
          AppendKeyframe(blurYChannel, ChannelValueType::Float, srcKey.time, yVal,
                         srcKey.interpolation, srcKey.bezierOut, srcKey.bezierIn);
        }
        channels.push_back(blurYChannel);
      }
    }
  }

  // Fold the negative-begin phase into the values so the track starts at frame 0.
  if (phaseShift > 0.0) {
    for (auto* ch : channels) {
      if (ch->valueType() == ChannelValueType::Float) {
        ShiftChannelPhase(static_cast<TypedChannel<float>*>(ch), durFrames, phaseShift);
      } else if (ch->valueType() == ChannelValueType::Color) {
        ShiftChannelPhase(static_cast<TypedChannel<Color>*>(ch), durFrames, phaseShift);
      }
    }
  }

  // Expand repeatCount (resolved against repeatDur): integer N replicates the keyframe sequence
  // N times with time offset. accumulate="sum" offsets each repetition's values by
  // k*(lastValue - firstValue). "indefinite" is handled by buildAnimation (sets LoopMode::Loop),
  // not expanded here.
  double repeatCount = ResolveRepeatCount(ctx.getAttribute(animElement, "repeatCount"),
                                          ctx.getAttribute(animElement, "repeatDur"), durSeconds);
  repeatCount = BoundRepeatCountByEnd(repeatCount, timing, durSeconds);
  // SMIL ignores accumulate on a to-animation: there is no per-iteration delta to add, the end
  // value is the animation's target.
  const bool toOnly = valuesStr.empty() && fromStr.empty() && !toStr.empty() && byStr.empty();
  bool accumulate = (ctx.getAttribute(animElement, "accumulate") == "sum") && !toOnly;
  if (repeatCount > 1.0) {
    for (auto* ch : channels) {
      ExpandRepeatCount(ch, target.valueType, durFrames, beginFrames, repeatCount, accumulate);
    }
    outEndFrame = beginFrames + static_cast<Frame>(durFrames * repeatCount);
  } else if (repeatCount > 0.0 && repeatCount < 1.0) {
    // A repeatDur shorter than one iteration truncates the single pass.
    Frame limit = beginFrames + static_cast<Frame>(std::round(repeatCount * durFrames));
    for (auto* ch : channels) {
      ApplyEndTimeLimit(ch, target.valueType, limit);
    }
    outEndFrame = limit;
  } else {
    outEndFrame = beginFrames + durFrames;
  }

  // end limits the active duration: keyframes beyond it are truncated and a Hold keyframe with
  // the end-time value is appended, so freeze holds that value and remove reverts from there.
  // endSeconds < 0 means "no end constraint" (see ResolvedTiming). Comparing it directly against a
  // negative begin made the sentinel look like a real end time: begin=-1.3s satisfied -1 > -1.3 and
  // the parser truncated the track to -60, leaving every later sample past the last keyframe.
  if (timing.endSeconds >= 0.0 && timing.endSeconds > timing.beginSeconds) {
    Frame endLimit = static_cast<Frame>(std::round(timing.endSeconds * frameRate));
    if (endLimit < outEndFrame) {
      for (auto* ch : channels) {
        ApplyEndTimeLimit(ch, target.valueType, endLimit);
      }
      outEndFrame = endLimit;
    }
  }

  AppendSizeAnchorChannel(doc, nodeInfo, attributeName, channels);
  return channels;
}
std::vector<Channel*> SMILAnimationParser::parseSet(SVGParserContext& ctx, PAGXDocument* doc,
                                                    const std::shared_ptr<DOMNode>& setElement,
                                                    const AnimatedNodeInfo& nodeInfo,
                                                    float frameRate, const ResolvedTiming& timing,
                                                    Frame& outEndFrame, std::string& outTargetId) {
  std::vector<Channel*> channels = {};
  outTargetId = nodeInfo.targetId;
  if (!setElement) {
    return channels;
  }

  auto attributeName = ctx.getAttribute(setElement, "attributeName");
  if (attributeName.empty()) {
    return channels;
  }

  auto toStr = ctx.getAttribute(setElement, "to");
  if (toStr.empty()) {
    // SMIL 2.0 spec (Section 3.5.2): when <set> has no `to` attribute, "no animation occurs".
    // Skipping is the normative behavior, not a missing fallback.
    return channels;
  }

  if (nodeInfo.targetFilter != nullptr &&
      nodeInfo.targetFilter->nodeType() == NodeType::TextureFilter) {
    ReportUnsupportedTextureAnimation(doc, setElement.get(), attributeName);
    return channels;
  }

  auto target = resolveAnimateTarget(ctx, doc, attributeName, nodeInfo);
  if (target.node == nullptr) {
    return channels;
  }
  outTargetId = target.nodeId;

  // begin comes pre-resolved by buildAnimation (syncbase references solved); negative values
  // mean the set applied before the timeline origin.
  Frame beginFrames = static_cast<Frame>(std::round(timing.beginSeconds * frameRate));

  auto durStr = ctx.getAttribute(setElement, "dur");
  double durSeconds = parseSMILClockValue(durStr);

  auto* channel = CreateChannelForType(doc, target.valueType, target.channelName);
  if (channel == nullptr) {
    return channels;
  }

  KeyValue value = ParseTrackToken(ctx, nodeInfo, attributeName, target, toStr);
  AppendKeyframe(channel, target.valueType, beginFrames, value, KeyframeInterpolationType::Hold, {},
                 {});

  // The `to` value is authored in SVG-attribute space, so it needs the same attribute -> channel
  // conversions <animate> applies (radius -> diameter incl. the companion axis, rect corner ->
  // center, dash phase). Running them before the base-value keyframes keeps this track and the
  // static value in the same unit.
  std::vector<Channel*> setChannels = {channel};
  ApplyAttributeUnitConversions(ctx, doc, attributeName, nodeInfo, target, setChannels);

  // Compute end frame and determine fill mode. <set> defaults to fill="remove": when dur is
  // set the element reverts to base value after begin+dur. When dur is absent the <set> effect
  // is permanent (treated as freeze), matching SMIL semantics for indefinite-duration <set>.
  Frame endFrame = beginFrames;
  if (durSeconds > 0.0) {
    endFrame = beginFrames + static_cast<Frame>(std::round(durSeconds * frameRate));
  } else if (timing.endSeconds >= 0.0 && timing.endSeconds > timing.beginSeconds) {
    // A <set> without dur is indefinite, but a finite end still bounds its active duration; with
    // the default fill="remove" the value must revert after that end instead of holding forever.
    endFrame = static_cast<Frame>(std::round(timing.endSeconds * frameRate));
  }
  // end limits the active duration: the set value holds until end, then remove reverts.
  // endSeconds < 0 means "no end constraint" (see ResolvedTiming). Comparing it directly against a
  // negative begin made the sentinel look like a real end time: begin=-1.3s satisfied -1 > -1.3 and
  // the parser truncated the track to -60, leaving every later sample past the last keyframe.
  if (timing.endSeconds >= 0.0 && timing.endSeconds > timing.beginSeconds) {
    Frame endLimit = static_cast<Frame>(std::round(timing.endSeconds * frameRate));
    if (endLimit < endFrame) {
      endFrame = endLimit;
    }
  }
  outEndFrame = endFrame;

  AppendSizeAnchorChannel(doc, nodeInfo, attributeName, setChannels);

  channels = std::move(setChannels);
  return channels;
}

std::vector<Channel*> SMILAnimationParser::parseAnimateTransform(
    SVGParserContext& ctx, PAGXDocument* doc, const std::shared_ptr<DOMNode>& animElement,
    const AnimatedNodeInfo& nodeInfo, float frameRate, const ResolvedTiming& timing,
    Frame& outEndFrame) {
  std::vector<Channel*> channels = {};
  if (!animElement || nodeInfo.targetLayer == nullptr) {
    return channels;
  }

  // The Layer node exposes a runtime "matrix" channel (TypedChannel<Matrix>) that replaces the
  // layer's static matrix when applied, affecting both contents and children. Bake each
  // animateTransform keyframe into a full Matrix and drive the Layer's matrix channel directly —
  // for shape elements as well as <g> elements. This matches SMIL additive="replace" (default)
  // semantics: the baked matrix replaces the layer's static transform. For additive="sum" each
  // keyframe is pre-composed with the layer's static matrix (static * animated) so the animation
  // adds on top of it. Multiple animateTransform elements with additive="sum" are composed as a
  // matrix product during buildAnimation. Known limitation: matrix decomposition interpolation
  // cannot recover multi-turn rotation (rotate 0->720 collapses to the shortest arc).
  auto type = ctx.getAttribute(animElement, "type");
  if (type.empty()) {
    return channels;
  }

  // Parse values: either explicit `values` list or from/to.
  auto valuesStr = ctx.getAttribute(animElement, "values");
  auto fromStr = ctx.getAttribute(animElement, "from");
  auto toStr = ctx.getAttribute(animElement, "to");

  std::vector<std::vector<float>> paramSets = {};
  if (!valuesStr.empty()) {
    auto tokens = SplitSemicolons(valuesStr);
    for (const auto& token : tokens) {
      paramSets.push_back(ParseFloatParams(token));
    }
  } else if (!fromStr.empty() && !toStr.empty()) {
    paramSets.push_back(ParseFloatParams(fromStr));
    paramSets.push_back(ParseFloatParams(toStr));
  } else {
    return channels;
  }
  for (const auto& params : paramSets) {
    for (float value : params) {
      if (!std::isfinite(value)) {
        return channels;
      }
    }
  }

  // Parse timing attributes (same logic as parseAnimate, inlined to keep this method
  // self-contained and avoid exposing internal timing structs in the header).
  auto durStr = ctx.getAttribute(animElement, "dur");
  double durSeconds = parseSMILClockValue(durStr);
  bool additive = (ctx.getAttribute(animElement, "additive") == "sum");
  if (!std::isfinite(durSeconds)) {
    return channels;
  }
  if (durStr == "indefinite") {
    if (!SameTransformParams(paramSets)) {
      return channels;
    }
    Matrix m = TransformParamsToMatrix(type, paramSets.front());
    if (!additive && ctx.contentMatrixLayer() == nodeInfo.targetLayer) {
      m = ctx.getContentMatrix() * m;
    }
    auto* constant = CreateChannelForType(doc, ChannelValueType::Matrix, "matrix");
    if (constant == nullptr) {
      return channels;
    }
    constant->pivotInterpolation = true;
    Frame beginTicks = static_cast<Frame>(std::round(timing.beginSeconds * frameRate));
    Frame endTicks = beginTicks;
    if (timing.endSeconds >= 0.0 && timing.endSeconds > timing.beginSeconds) {
      endTicks = static_cast<Frame>(std::round(timing.endSeconds * frameRate));
    }
    AppendKeyframe(constant, ChannelValueType::Matrix, beginTicks, m,
                   KeyframeInterpolationType::Hold, {}, {});
    channels.push_back(constant);
    outEndFrame = endTicks;
    return channels;
  }
  if (durSeconds <= 0.0 || paramSets.size() < 2) {
    return channels;
  }
  if (durSeconds > kMaxDurationSeconds) {
    durSeconds = kMaxDurationSeconds;
  }
  Frame durFrames = static_cast<Frame>(std::round(durSeconds * frameRate));
  if (durFrames < 1) {
    // A sub-frame duration would collapse every keyframe onto frame 0.
    durFrames = 1;
  }

  // begin comes pre-resolved by buildAnimation (syncbase references solved). A negative begin on a
  // looping animation is a phase offset rather than a negative timeline: fold it into the sampled
  // parameters so the track starts at frame 0 and covers the whole cycle.
  Frame beginFrames = static_cast<Frame>(std::round(timing.beginSeconds * frameRate));
  double phaseShift = 0.0;
  if (beginFrames < 0 && durFrames > 0 && IsIndefiniteRepeat(animElement)) {
    phaseShift = std::fmod(static_cast<double>(-beginFrames) / static_cast<double>(durFrames), 1.0);
    beginFrames = 0;
  }

  auto keyTimesStr = ctx.getAttribute(animElement, "keyTimes");
  auto keyTimes = parseKeyTimes(keyTimesStr);
  const bool hasExplicitKeyTimes =
      !keyTimes.empty() && keyTimes.size() == paramSets.size();
  if (!hasExplicitKeyTimes) {
    keyTimes.resize(paramSets.size());
    for (size_t i = 0; i < paramSets.size(); ++i) {
      keyTimes[i] = static_cast<double>(i) / static_cast<double>(paramSets.size() - 1);
    }
  }

  auto calcMode = ctx.getAttribute(animElement, "calcMode");
  KeyframeInterpolationType interpolation = KeyframeInterpolationType::Linear;
  std::vector<BezierControlPoints> splines = {};
  if (calcMode == "discrete") {
    interpolation = KeyframeInterpolationType::Hold;
    if (!hasExplicitKeyTimes) {
      for (size_t i = 0; i < keyTimes.size(); ++i) {
        keyTimes[i] = static_cast<double>(i) / static_cast<double>(keyTimes.size());
      }
    }
  } else if (calcMode == "spline") {
    interpolation = KeyframeInterpolationType::Bezier;
    splines = parseKeySplines(ctx.getAttribute(animElement, "keySplines"));
    if (!KeySplinesCoverSegments(splines, paramSets.size())) {
      interpolation = KeyframeInterpolationType::Linear;
      splines.clear();
    }
  }

  // Rotate interpolation on the matrix channel goes through DecomposeAffine/MixDecomposed,
  // which recovers rotation via atan2 confined to (-pi, pi] and interpolates the shortest arc.
  // A Linear keyframe pair whose angle delta exceeds 180 degrees therefore loses winding:
  // 0->360 bakes both endpoints to the identity matrix (the tween never rotates), and 0->270
  // is recovered as -90 (reversed direction). Split such segments into <=180-degree steps at
  // bake time so every interpolated step stays inside the shortest-arc window; time is split
  // proportionally to keep the angular velocity constant, and rotation centers (when the
  // three-parameter form is used) are linearly interpolated across the inserted keyframes.
  // Only Linear interpolation is split: Bezier-eased multi-turn rotations stay unsplit (rare;
  // splitting would need spline subdivision) and keep the shortest-arc limitation, while Hold
  // never interpolates so it has no winding to lose.
  if (type == "rotate" && interpolation == KeyframeInterpolationType::Linear &&
      paramSets.size() >= 2) {
    std::vector<std::vector<float>> expandedParams = {};
    std::vector<double> expandedTimes = {};
    expandedParams.reserve(paramSets.size() * 2);
    expandedTimes.reserve(paramSets.size() * 2);
    expandedParams.push_back(paramSets.front());
    expandedTimes.push_back(keyTimes.front());
    for (size_t i = 1; i < paramSets.size(); ++i) {
      float prevAngle = (paramSets[i - 1].size() > 0) ? paramSets[i - 1][0] : 0.0f;
      float curAngle = (paramSets[i].size() > 0) ? paramSets[i][0] : 0.0f;
      float delta = curAngle - prevAngle;
      if (std::abs(delta) < 180.0f) {
        expandedParams.push_back(paramSets[i]);
        expandedTimes.push_back(keyTimes[i]);
        continue;
      }
      float prevCX = (paramSets[i - 1].size() >= 3) ? paramSets[i - 1][1] : 0.0f;
      float prevCY = (paramSets[i - 1].size() >= 3) ? paramSets[i - 1][2] : 0.0f;
      float curCX = (paramSets[i].size() >= 3) ? paramSets[i][1] : 0.0f;
      float curCY = (paramSets[i].size() >= 3) ? paramSets[i][2] : 0.0f;
      bool hasCenter = paramSets[i - 1].size() >= 3 || paramSets[i].size() >= 3;
      // The step bound is 179 rather than 180 degrees: an inserted keyframe at exactly 180
      // degrees sits on the atan2 ±pi boundary, where float sin(pi) is a tiny negative number,
      // the keyframe decomposes to -pi instead of +pi, and the shortest-arc wrap (which uses
      // strict inequality) leaves the diff unwrapped — reversing that step's direction.
      // 179 degrees only guards winding loss; linear matrix interpolation still cuts a chord
      // across the arc between keys, so a 120-degree step renders the shape inside its orbit
      // (radius shrinks up to 13%). Cap the step at 20 degrees as well: the chord sagitta stays
      // sub-pixel for typical orbit radii, and a full turn becomes 18 keys.
      constexpr float kMaxRotateStep = 20.0f;
      int steps = static_cast<int>(std::ceil(std::abs(delta) / kMaxRotateStep));
      if (steps > kMaxRotationSteps) {
        steps = kMaxRotationSteps;
      }
      for (int k = 1; k <= steps; ++k) {
        float t = static_cast<float>(k) / static_cast<float>(steps);
        std::vector<float> params = {};
        params.push_back(prevAngle + delta * t);
        if (hasCenter) {
          params.push_back(prevCX + (curCX - prevCX) * t);
          params.push_back(prevCY + (curCY - prevCY) * t);
        }
        expandedParams.push_back(std::move(params));
        expandedTimes.push_back(keyTimes[i - 1] + (keyTimes[i] - keyTimes[i - 1]) * t);
      }
    }
    paramSets = std::move(expandedParams);
    keyTimes = std::move(expandedTimes);
  }

  // Bake each keyframe's transform params into a full Matrix on a single "matrix" channel
  // targeting the Layer. The runtime evaluates Matrix keyframes with decomposition interpolation
  // (LerpKeyframeValue<Matrix>) and applies keySplines bezier easing through the same
  // EvaluateKeyframeSequence path as scalar channels.
  auto* ch = CreateChannelForType(doc, ChannelValueType::Matrix, "matrix");
  // SVG transform animations rotate and scale about the element's anchor, so the transient
  // translation must keep that fixed point. CSS-style matrix animations keep the linear spelling;
  // motion samples interpolate linearly between path samples and do not opt in.
  ch->pivotInterpolation = true;
  for (size_t i = 0; i < paramSets.size(); ++i) {
    Matrix m = TransformParamsToMatrix(type, paramSets[i]);
    if (additive) {
      // SMIL additive="sum": the animated transform post-multiplies the base value. The static pose
      // is applied once after all sum tracks are merged; baking it per track would multiply it in
      // repeatedly (S*A*S*B) and the merge cannot divide it back out for singular matrices.
    } else if (ctx.contentMatrixLayer() == nodeInfo.targetLayer) {
      // The viewBox mapping was pre-multiplied onto this very layer. A replaced pose must keep it,
      // otherwise the animation drops the viewBox scale/offset as soon as it starts. When the
      // animated layer was hoisted under a pivot parent, the mapping lives on that parent and
      // applying it here would square it.
      m = ctx.getContentMatrix() * m;
    }
    Point bo = {}, bi = {};
    ComputeBezierOutHandle(interpolation, splines, i, paramSets.size(), &bo);
    ComputeBezierInHandle(interpolation, splines, i, &bi);
    Frame time = beginFrames + static_cast<Frame>(std::round(keyTimes[i] * durFrames));
    AppendKeyframe(ch, ChannelValueType::Matrix, time, m, interpolation, bo, bi);
  }
  channels.push_back(ch);

  // Fold a negative begin on a looping transform into the authored keyframes after baking so the
  // phase wrap keeps each key's interpolation and bezier handles instead of resampling linearly.
  if (phaseShift > 0.0) {
    ShiftChannelPhase(static_cast<TypedChannel<Matrix>*>(ch), durFrames, phaseShift);
  }

  double repeatCount = ResolveRepeatCount(ctx.getAttribute(animElement, "repeatCount"),
                                          ctx.getAttribute(animElement, "repeatDur"), durSeconds);
  repeatCount = BoundRepeatCountByEnd(repeatCount, timing, durSeconds);
  if (repeatCount > 1.0) {
    ExpandRepeatCount(ch, ChannelValueType::Matrix, durFrames, beginFrames, repeatCount, false);
    outEndFrame = beginFrames + static_cast<Frame>(durFrames * repeatCount);
  } else if (repeatCount > 0.0 && repeatCount < 1.0) {
    // A repeatDur shorter than one iteration truncates the single pass.
    Frame limit = beginFrames + static_cast<Frame>(std::round(repeatCount * durFrames));
    ApplyEndTimeLimit(ch, ChannelValueType::Matrix, limit);
    outEndFrame = limit;
  } else {
    outEndFrame = beginFrames + durFrames;
  }

  // end limits the active duration: matrix keyframes beyond it are truncated with a Hold
  // keyframe carrying the end-time value.
  // endSeconds < 0 means "no end constraint" (see ResolvedTiming). Comparing it directly against a
  // negative begin made the sentinel look like a real end time: begin=-1.3s satisfied -1 > -1.3 and
  // the parser truncated the track to -60, leaving every later sample past the last keyframe.
  if (timing.endSeconds >= 0.0 && timing.endSeconds > timing.beginSeconds) {
    Frame endLimit = static_cast<Frame>(std::round(timing.endSeconds * frameRate));
    if (endLimit < outEndFrame) {
      ApplyEndTimeLimit(ch, ChannelValueType::Matrix, endLimit);
      outEndFrame = endLimit;
    }
  }

  return channels;
}

// Ramer–Douglas–Peucker over sampled path positions: keeps the curvature-defining samples and
// drops the ones that lie within `tolerance` of the chord, so a smooth arc does not need a keyframe
// every few units.
static void SimplifyMotionSamples(const std::vector<tgfx::Point>& points, size_t first, size_t last,
                                  float tolerance, std::vector<char>* keep) {
  if (last <= first + 1) {
    return;
  }
  const tgfx::Point& a = points[first];
  const tgfx::Point& b = points[last];
  const float dx = b.x - a.x;
  const float dy = b.y - a.y;
  const float lengthSquared = dx * dx + dy * dy;
  float maxDistance = 0.0f;
  size_t farthest = first;
  for (size_t i = first + 1; i < last; ++i) {
    const tgfx::Point& p = points[i];
    float distance = 0.0f;
    if (lengthSquared <= 1e-6f) {
      distance = std::hypot(p.x - a.x, p.y - a.y);
    } else {
      // Distance to the segment, not to its infinite line: a path that folds back on itself
      // (M0 0 L100 0 L20 0) puts its extreme point on the line's extension, and measuring against
      // the extension would drop that point and flatten the turn.
      float t = (dx * (p.x - a.x) + dy * (p.y - a.y)) / lengthSquared;
      t = std::max(0.0f, std::min(1.0f, t));
      distance = std::hypot(p.x - (a.x + dx * t), p.y - (a.y + dy * t));
    }
    if (distance > maxDistance) {
      maxDistance = distance;
      farthest = i;
    }
  }
  if (maxDistance <= tolerance || farthest == first) {
    return;
  }
  (*keep)[farthest] = 1;
  SimplifyMotionSamples(points, first, farthest, tolerance, keep);
  SimplifyMotionSamples(points, farthest, last, tolerance, keep);
}

std::vector<Channel*> SMILAnimationParser::parseAnimateMotion(
    SVGParserContext& ctx, PAGXDocument* doc, const std::shared_ptr<DOMNode>& animElement,
    const AnimatedNodeInfo& nodeInfo, float frameRate, const ResolvedTiming& timing,
    Frame& outEndFrame) {
  std::vector<Channel*> channels = {};
  if (!animElement || nodeInfo.targetLayer == nullptr) {
    return channels;
  }

  // Like parseAnimateTransform, motion animations bake path position (and optional rotation)
  // into a Matrix per keyframe on the Layer's runtime "matrix" channel — for shape elements as
  // well as <g> elements. additive="sum" pre-composes the layer's static matrix.

  // Resolve the motion path: either the `path` attribute on <animateMotion> itself, or an
  // <mpath href="#id"> child referencing a <path> element in defs.
  std::string pathStr = ctx.getAttribute(animElement, "path");
  if (pathStr.empty()) {
    auto child = animElement->getFirstChild();
    while (child) {
      if (child->name == "mpath") {
        std::string href = ctx.getHrefAttribute(child);
        std::string refId = ctx.resolveUrl(href);
        auto definition = ctx.findDefinition(refId);
        if (definition != nullptr) {
          pathStr = ctx.getAttribute(definition, "d");
        }
        break;
      }
      child = child->getNextSibling();
    }
  }
  if (pathStr.empty()) {
    return channels;
  }

  // Parse timing.
  auto durStr = ctx.getAttribute(animElement, "dur");
  double durSeconds = parseSMILClockValue(durStr);
  if (!std::isfinite(durSeconds) || durSeconds <= 0.0) {
    return channels;
  }
  if (durSeconds > kMaxDurationSeconds) {
    durSeconds = kMaxDurationSeconds;
  }
  Frame durFrames = static_cast<Frame>(std::round(durSeconds * frameRate));
  if (durFrames < 1) {
    // A sub-frame duration would collapse every keyframe onto frame 0.
    durFrames = 1;
  }

  // begin comes pre-resolved by buildAnimation (syncbase references solved).
  Frame beginFrames = static_cast<Frame>(std::round(timing.beginSeconds * frameRate));
  // A negative begin on a looping animation is a phase offset, not a shift of the whole timeline:
  // keeping the keyframes at negative times leaves every sample after the last keyframe, so the
  // player clamps to it and the element freezes. Fold the offset into the path progress and start
  // the track at frame 0 so the loop covers the full cycle.
  double phaseShift = 0.0;
  if (beginFrames < 0 && durFrames > 0 && IsIndefiniteRepeat(animElement)) {
    phaseShift = std::fmod(static_cast<double>(-beginFrames) / static_cast<double>(durFrames), 1.0);
    beginFrames = 0;
  }

  // Build tgfx::Path from the SVG path data string.
  auto pathData = PathDataFromSVGString(pathStr);
  tgfx::Path tgfxPath = ToTGFX(pathData);
  auto pathMeasure = tgfx::PathMeasure::MakeFrom(tgfxPath);
  if (pathMeasure == nullptr) {
    return channels;
  }
  float totalLength = pathMeasure->getLength();
  if (totalLength <= 0.0f) {
    return channels;
  }

  // Parse keyPoints: optional list of normalized [0,1] offsets along the path, one per keyframe.
  // When absent, path positions are sampled uniformly.
  // keyPoints may move back and forth along the path (a knob that travels to one end and
  // returns), so this list is parsed without the monotonic requirement of keyTimes.
  std::vector<double> keyPoints = ParseKeyPointList(ctx.getAttribute(animElement, "keyPoints"));
  // A single keyPoint cannot describe a motion track: drop it and fall back to uniform sampling.
  if (keyPoints.size() < 2) {
    keyPoints.clear();
  }
  // keyTimes places the keyPoints samples on the timeline; a mismatched list falls back to an even
  // distribution instead of reading past the end.
  std::vector<double> motionKeyTimes = {};
  if (!keyPoints.empty()) {
    motionKeyTimes = parseKeyTimes(ctx.getAttribute(animElement, "keyTimes"));
    if (motionKeyTimes.size() != keyPoints.size()) {
      motionKeyTimes.clear();
    }
  }

  // Control poses of the motion: each one anchors a path progress to a normalized time. Without
  // keyPoints the element sweeps the whole path once; with keyPoints each authored point pins one
  // progress/time pair, and the span between two of them is sampled along the path (below).
  struct MotionControl {
    double progress = 0.0;
    double time = 0.0;
  };
  std::vector<MotionControl> controls = {};
  if (keyPoints.empty()) {
    // A loop phase shift slides the whole sweep along the path. Progress keeps advancing past 1.0
    // so the sequence stays monotonic across the wrap; the distance is taken modulo the path
    // length, and without a shift the final sample must stay on the path end rather than wrap.
    controls.push_back({phaseShift, 0.0});
    controls.push_back({phaseShift + 1.0, 1.0});
  } else {
    for (size_t i = 0; i < keyPoints.size(); ++i) {
      const double time = motionKeyTimes.empty()
                              ? static_cast<double>(i) / static_cast<double>(keyPoints.size() - 1)
                              : motionKeyTimes[i];
      controls.push_back({keyPoints[i], time});
    }
  }

  // Parse rotate attribute: "auto" / "auto-reverse" / <number> (default "0").
  std::string rotateStr = ctx.getAttribute(animElement, "rotate", "0");
  bool rotateAuto = (rotateStr == "auto");
  bool rotateAutoReverse = (rotateStr == "auto-reverse");
  float fixedRotation = 0.0f;
  bool hasFixedRotation = false;
  if (!rotateAuto && !rotateAutoReverse) {
    fixedRotation = std::strtof(rotateStr.c_str(), nullptr);
    hasFixedRotation = true;
  }

  // Bake each path sample into Translate(pos) * Rotate(angle) (rotation only when auto/auto-
  // reverse; fixed rotation is also baked into each keyframe's matrix). A single "matrix"
  // channel targets the Layer; fill="remove" reverts to the layer's static matrix.
  bool additive = (ctx.getAttribute(animElement, "additive") == "sum");
  const auto& staticMatrix = nodeInfo.targetLayer->matrix;
  auto* ch = CreateChannelForType(doc, ChannelValueType::Matrix, "matrix");
  struct MotionKey {
    Frame time = 0;
    Matrix matrix = {};
    tgfx::Point position = {};
    /// Authored control pose: kept through simplification so the curve is pinned at these points.
    bool control = false;
  };
  std::vector<MotionKey> samples;
  for (size_t segment = 0; segment + 1 < controls.size(); ++segment) {
    const auto& start = controls[segment];
    const auto& end = controls[segment + 1];
    const double deltaProgress = end.progress - start.progress;
    // Adaptive density: one sample per 10 user units of the span, clamped so a short hop still has
    // enough samples to describe a curve while a long sweep does not explode into thousands of keys.
    double spanLength = std::abs(deltaProgress) * static_cast<double>(totalLength);
    int steps = static_cast<int>(std::ceil(spanLength / 10.0));
    if (steps < 8) {
      steps = 8;
    }
    if (steps > 128) {
      steps = 128;
    }
    // The first sample of every later span repeats the previous span's endpoint.
    for (int i = (segment == 0 ? 0 : 1); i <= steps; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(steps);
      const double progress = start.progress + deltaProgress * u;
      double pathProgress = phaseShift > 0.0 ? progress - std::floor(progress) : progress;
      if (pathProgress < 0.0) {
        pathProgress = 0.0;
      } else if (pathProgress > 1.0) {
        pathProgress = 1.0;
      }
      const float distance = static_cast<float>(pathProgress) * totalLength;
      tgfx::Point pos = {};
      tgfx::Point tan = {};
      if (!pathMeasure->getPosTan(distance, &pos, &tan)) {
        continue;
      }
      Matrix m = Matrix::Translate(pos.x, pos.y);
      if (rotateAuto || rotateAutoReverse) {
        float angle = atan2f(tan.y, tan.x) * 180.0f / static_cast<float>(M_PI);
        if (rotateAutoReverse) {
          angle += 180.0f;
        }
        m = m * Matrix::Rotate(angle);
      } else if (hasFixedRotation) {
        m = m * Matrix::Rotate(fixedRotation);
      }
      if (!additive) {
        // animateMotion supplements the element's own transform even without additive="sum"; SVG
        // never lets a motion path replace the base transform. staticMatrix already carries the
        // viewBox mapping, so no separate content-matrix step is needed here.
        m = staticMatrix * m;
      }
      const double sampleTime = start.time + (end.time - start.time) * u;
      Frame time = beginFrames + static_cast<Frame>(std::round(sampleTime * durFrames));
      const bool isControl = (segment == 0 && i == 0) || (i == steps);
      if (!samples.empty() && samples.back().time == time) {
        // Several samples can round onto one frame; an authored control pose wins over a sampled
        // interior key, and the later sample wins otherwise.
        if (isControl || !samples.back().control) {
          samples.back() = {time, m, pos, isControl};
        }
        continue;
      }
      samples.push_back({time, m, pos, isControl});
    }
  }
  if (samples.size() >= 3) {
    std::vector<tgfx::Point> positions;
    positions.reserve(samples.size());
    std::vector<char> keep(samples.size(), 0);
    for (size_t i = 0; i < samples.size(); ++i) {
      positions.push_back(samples[i].position);
      if (samples[i].control) {
        keep[i] = 1;
      }
    }
    keep.front() = 1;
    keep.back() = 1;
    // Simplify each span between two control poses: interior samples that stay within a pixel of
    // the chord are dropped, the authored poses themselves never are.
    size_t spanStart = 0;
    for (size_t i = 1; i < samples.size(); ++i) {
      if (keep[i] == 0) {
        continue;
      }
      SimplifyMotionSamples(positions, spanStart, i, 1.0f, &keep);
      spanStart = i;
    }
    std::vector<MotionKey> simplified;
    simplified.reserve(samples.size());
    for (size_t i = 0; i < samples.size(); ++i) {
      if (keep[i]) {
        simplified.push_back(samples[i]);
      }
    }
    if (simplified.size() >= 2) {
      samples = std::move(simplified);
    }
  }
  for (const auto& sample : samples) {
    AppendKeyframe(ch, ChannelValueType::Matrix, sample.time, sample.matrix,
                   KeyframeInterpolationType::Linear, {}, {});
  }
  channels.push_back(ch);

  double repeatCount = ResolveRepeatCount(ctx.getAttribute(animElement, "repeatCount"),
                                          ctx.getAttribute(animElement, "repeatDur"), durSeconds);
  repeatCount = BoundRepeatCountByEnd(repeatCount, timing, durSeconds);
  if (repeatCount > 1.0) {
    ExpandRepeatCount(ch, ChannelValueType::Matrix, durFrames, beginFrames, repeatCount, false);
    outEndFrame = beginFrames + static_cast<Frame>(durFrames * repeatCount);
  } else if (repeatCount > 0.0 && repeatCount < 1.0) {
    // A repeatDur shorter than one iteration truncates the single pass.
    Frame limit = beginFrames + static_cast<Frame>(std::round(repeatCount * durFrames));
    ApplyEndTimeLimit(ch, ChannelValueType::Matrix, limit);
    outEndFrame = limit;
  } else {
    outEndFrame = beginFrames + durFrames;
  }
  // end limits the active duration: matrix keyframes beyond it are truncated with a Hold
  // keyframe carrying the end-time value.
  // endSeconds < 0 means "no end constraint" (see ResolvedTiming). Comparing it directly against a
  // negative begin made the sentinel look like a real end time: begin=-1.3s satisfied -1 > -1.3 and
  // the parser truncated the track to -60, leaving every later sample past the last keyframe.
  if (timing.endSeconds >= 0.0 && timing.endSeconds > timing.beginSeconds) {
    Frame endLimit = static_cast<Frame>(std::round(timing.endSeconds * frameRate));
    if (endLimit < outEndFrame) {
      ApplyEndTimeLimit(ch, ChannelValueType::Matrix, endLimit);
      outEndFrame = endLimit;
    }
  }
  return channels;
}

namespace {
static bool SmilNearlyEqual(float a, float b);
static bool SmilNearlyEqual(const Color& a, const Color& b);
static bool SmilNearlyEqual(bool a, bool b);
static bool SmilNearlyEqual(const Matrix& a, const Matrix& b);
}  // namespace

template <typename T>
static bool KeyframeTimeAscending(const Keyframe<T>& a, const Keyframe<T>& b) {
  return a.time < b.time;
}

// An element with repeatCount="indefinite" only carries one cycle of keyframes, while the timeline
// runs for the longest animation in the document (a 3s orbit next to a 4s spin lasts 4s). Tile the
// cycle so the object keeps moving until the timeline loops instead of freezing on its last pose.
template <typename T>
static void TileTypedChannelFrom(TypedChannel<T>* channel, Frame period, Frame cycleStart,
                                 Frame maxEnd) {
  if (channel == nullptr || period <= 0 || channel->keyframes.empty()) {
    return;
  }
  const Frame cycleEnd = cycleStart + period;
  if (maxEnd <= cycleEnd) {
    return;
  }
  // A tiled copy of the first keyframe lands exactly on the cycle's last keyframe, and runtime
  // evaluation rejects a channel whose keyframe times are not unique (the whole track then falls
  // back to the static pose, which looks like "nothing animates"). Drop such duplicates.
  std::vector<Keyframe<T>> result = channel->keyframes;
  std::unordered_set<Frame> usedTimes = {};
  for (const auto& keyframe : result) {
    usedTimes.insert(keyframe.time);
  }
  Keyframe<T> startKey = {};
  bool hasStartKey = false;
  Keyframe<T> endKey = {};
  bool hasEndKey = false;
  for (const auto& keyframe : channel->keyframes) {
    if (keyframe.time == cycleStart) {
      startKey = keyframe;
      hasStartKey = true;
    } else if (keyframe.time == cycleEnd) {
      endKey = keyframe;
      hasEndKey = true;
    }
  }
  if (!hasStartKey) {
    return;
  }
  if (!hasEndKey) {
    endKey = channel->keyframes.back();
    endKey.time = cycleEnd;
    endKey.interpolation = KeyframeInterpolationType::Hold;
    endKey.bezierOut = {};
    result.push_back(endKey);
    usedTimes.insert(cycleEnd);
    hasEndKey = true;
  }
  if (!hasStartKey || !hasEndKey) {
    return;
  }
  const bool seamDiscontinuous = !SmilNearlyEqual(startKey.value, endKey.value);
  // The seam key carries both the approaching curve's incoming handle and the outgoing curve's
  // start easing, so the repeated cycle keeps the authored spline across the seam.
  for (auto& keyframe : result) {
    if (keyframe.time == cycleEnd) {
      keyframe.interpolation =
          seamDiscontinuous ? KeyframeInterpolationType::Hold : startKey.interpolation;
      keyframe.bezierOut = seamDiscontinuous ? Point{} : startKey.bezierOut;
      break;
    }
  }
  std::vector<Keyframe<T>> base = {};
  for (const auto& keyframe : channel->keyframes) {
    if (keyframe.time > cycleStart && keyframe.time < cycleEnd) {
      base.push_back(keyframe);
    }
  }
  const Frame available = maxEnd - cycleStart;
  for (Frame offset = period; offset <= available; offset += period) {
    if (result.size() >= kMaxTiledKeyframes) {
      break;
    }
    for (const auto& source : base) {
      const Frame time = source.time + offset;
      if (time > maxEnd) {
        break;
      }
      if (!usedTimes.insert(time).second) {
        continue;
      }
      auto copy = source;
      copy.time = time;
      result.push_back(copy);
      if (result.size() >= kMaxTiledKeyframes) {
        break;
      }
    }
    const Frame seamTime = cycleEnd + offset;
    if (seamTime <= maxEnd && usedTimes.insert(seamTime).second &&
        result.size() < kMaxTiledKeyframes) {
      Keyframe<T> seam = endKey;
      seam.time = seamTime;
      seam.interpolation =
          seamDiscontinuous ? KeyframeInterpolationType::Hold : startKey.interpolation;
      seam.bezierOut = seamDiscontinuous ? Point{} : startKey.bezierOut;
      result.push_back(seam);
    }
    if (seamDiscontinuous && result.size() < kMaxTiledKeyframes) {
      const Frame nextTime = cycleStart + offset + 1;
      if (nextTime <= maxEnd && usedTimes.insert(nextTime).second) {
        Keyframe<T> startCopy = startKey;
        startCopy.time = nextTime;
        result.push_back(startCopy);
      }
    }
  }
  std::sort(result.begin(), result.end(), KeyframeTimeAscending<T>);
  channel->keyframes = std::move(result);
}

static void TileChannelKeyframesFrom(Channel* channel, Frame period, Frame cycleStart,
                                     Frame maxEnd) {
  if (channel == nullptr) {
    return;
  }
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      TileTypedChannelFrom(static_cast<TypedChannel<float>*>(channel), period, cycleStart, maxEnd);
      break;
    case ChannelValueType::Color:
      TileTypedChannelFrom(static_cast<TypedChannel<Color>*>(channel), period, cycleStart, maxEnd);
      break;
    case ChannelValueType::Matrix:
      TileTypedChannelFrom(static_cast<TypedChannel<Matrix>*>(channel), period, cycleStart, maxEnd);
      break;
    case ChannelValueType::Bool:
      TileTypedChannelFrom(static_cast<TypedChannel<bool>*>(channel), period, cycleStart, maxEnd);
      break;
    default:
      break;
  }
}

namespace {

enum class SmilElementKind { Animate, Set, AnimateTransform, AnimateMotion };

struct SmilContributionTiming {
  Frame beginTick = 0;
  Frame activeEndTick = 0;
  Frame timelineEndTick = 0;
  Frame periodTick = 0;
  Frame priorityBeginTick = 0;
  Frame durationTick = 0;
  double repeatCount = 1.0;
  bool repeatIndefinite = false;
  bool infiniteActive = false;
  bool fillFreeze = false;
  bool sourceKeyTrack = false;
};

struct SmilChannelContribution {
  Channel* channel = nullptr;
  SmilContributionTiming timing = {};
  int documentOrder = 0;
  bool additive = false;
  std::string targetId = {};
};

struct OrderedSmilElement {
  SmilElementKind kind = SmilElementKind::Animate;
  std::shared_ptr<DOMNode> node = nullptr;
};

struct SmilTimingAttributes {
  std::string dur = {};
  std::string repeatCount = {};
  std::string repeatDur = {};
  std::string fill = {};
};

template <typename T>
struct SmilValueTraits;
template <>
struct SmilValueTraits<float> {
  static float Identity() {
    return 0.0f;
  }
};
template <>
struct SmilValueTraits<Color> {
  static Color Identity() {
    return Color{0.0f, 0.0f, 0.0f, 0.0f};
  }
};
template <>
struct SmilValueTraits<bool> {
  static bool Identity() {
    return false;
  }
};
template <>
struct SmilValueTraits<Matrix> {
  static Matrix Identity() {
    return Matrix::Identity();
  }
};

static float SmilCombineSum(float base, float sum) {
  return base + sum;
}

static Color SmilCombineSum(const Color& base, const Color& sum) {
  Color result = {base.red + sum.red, base.green + sum.green, base.blue + sum.blue,
                  base.alpha + sum.alpha};
  return result;
}

static bool SmilCombineSum(bool base, bool sum) {
  return base || sum;
}

static Matrix SmilCombineSum(const Matrix& base, const Matrix& sum) {
  return base * sum;
}

static bool SmilNearlyEqual(float a, float b) {
  const float scale = std::max(1.0f, std::max(std::fabs(a), std::fabs(b)));
  return std::fabs(a - b) <= scale * 1e-4f;
}

static bool SmilNearlyEqual(const Color& a, const Color& b) {
  return SmilNearlyEqual(a.red, b.red) && SmilNearlyEqual(a.green, b.green) &&
         SmilNearlyEqual(a.blue, b.blue) && SmilNearlyEqual(a.alpha, b.alpha);
}

static bool SmilNearlyEqual(bool a, bool b) {
  return a == b;
}

static bool SmilNearlyEqual(const Matrix& a, const Matrix& b) {
  return SmilNearlyEqual(a.a, b.a) && SmilNearlyEqual(a.b, b.b) && SmilNearlyEqual(a.c, b.c) &&
         SmilNearlyEqual(a.d, b.d) && SmilNearlyEqual(a.tx, b.tx) && SmilNearlyEqual(a.ty, b.ty);
}

static bool IsPureTranslationMatrix(const Matrix& m) {
  return std::fabs(m.a - 1.0f) <= 1e-4f && std::fabs(m.b) <= 1e-4f && std::fabs(m.c) <= 1e-4f &&
         std::fabs(m.d - 1.0f) <= 1e-4f;
}

template <typename T>
static T EvaluateChannelAtTick(const TypedChannel<T>* channel, double tick) {
  const Frame frame = static_cast<Frame>(std::llround(tick));
  return std::get<T>(channel->evaluateAt(frame));
}

static SmilContributionTiming ComputeContributionTiming(const std::shared_ptr<DOMNode>& element,
                                                        const ResolvedTiming& timing,
                                                        float parseRate, SmilElementKind kind,
                                                        const SmilTimingAttributes& attrs) {
  SmilContributionTiming result = {};
  if (element == nullptr) {
    return result;
  }
  result.priorityBeginTick = static_cast<Frame>(std::round(timing.beginSeconds * parseRate));
  const std::string& durStr = attrs.dur;
  const double durSeconds = SMILAnimationParser::parseSMILClockValue(durStr);
  if (kind == SmilElementKind::Set) {
    const Frame beginTick = static_cast<Frame>(std::round(timing.beginSeconds * parseRate));
    result.beginTick = beginTick;
    if (durSeconds > 0.0) {
      Frame durTicks = static_cast<Frame>(std::round(durSeconds * parseRate));
      if (durTicks < 1) {
        durTicks = 1;
      }
      double repeatCount = ResolveRepeatCount(attrs.repeatCount, attrs.repeatDur, durSeconds);
      repeatCount = BoundRepeatCountByEnd(repeatCount, timing, durSeconds);
      const bool repeatIndefinite = repeatCount < 0.0;
      Frame endTick = beginTick + durTicks;
      if (repeatCount > 1.0) {
        endTick = beginTick + static_cast<Frame>(static_cast<double>(durTicks) * repeatCount);
      } else if (repeatCount > 0.0 && repeatCount < 1.0) {
        endTick =
            beginTick + static_cast<Frame>(std::round(repeatCount * static_cast<double>(durTicks)));
      }
      if (timing.endSeconds >= 0.0 && timing.endSeconds > timing.beginSeconds) {
        const Frame endLimit = static_cast<Frame>(std::round(timing.endSeconds * parseRate));
        if (endLimit < endTick) {
          endTick = endLimit;
        }
      }
      result.activeEndTick = endTick;
      result.timelineEndTick = endTick;
      result.durationTick = durTicks;
      result.repeatCount = repeatCount;
      result.repeatIndefinite = repeatIndefinite;
      if (repeatIndefinite) {
        result.periodTick = durTicks;
      }
      result.fillFreeze = (attrs.fill == "freeze") || IsIndefiniteRepeat(element);
    } else if (timing.endSeconds >= 0.0 && timing.endSeconds > timing.beginSeconds) {
      const Frame endTick = static_cast<Frame>(std::round(timing.endSeconds * parseRate));
      result.activeEndTick = endTick;
      result.timelineEndTick = endTick;
      result.fillFreeze = false;
    } else {
      result.infiniteActive = true;
      result.fillFreeze = true;
      result.activeEndTick = beginTick;
      result.timelineEndTick = beginTick;
    }
    return result;
  }
  if (durStr == "indefinite") {
    const Frame beginTick = static_cast<Frame>(std::round(timing.beginSeconds * parseRate));
    result.beginTick = beginTick;
    if (timing.endSeconds >= 0.0 && timing.endSeconds > timing.beginSeconds) {
      const Frame endTick = static_cast<Frame>(std::round(timing.endSeconds * parseRate));
      result.activeEndTick = endTick;
      result.timelineEndTick = endTick;
      result.fillFreeze = attrs.fill == "freeze";
    } else {
      result.infiniteActive = true;
      result.fillFreeze = true;
      result.activeEndTick = beginTick;
      result.timelineEndTick = beginTick;
    }
    return result;
  }
  if (!std::isfinite(durSeconds) || durSeconds <= 0.0) {
    return result;
  }
  const double effectiveDur = durSeconds > kMaxDurationSeconds ? kMaxDurationSeconds : durSeconds;
  Frame durTicks = static_cast<Frame>(std::round(effectiveDur * parseRate));
  if (durTicks < 1) {
    durTicks = 1;
  }
  Frame beginTick = static_cast<Frame>(std::round(timing.beginSeconds * parseRate));
  if (beginTick < 0 && IsIndefiniteRepeat(element)) {
    beginTick = 0;
  }
  result.beginTick = beginTick;
  double repeatCount = ResolveRepeatCount(attrs.repeatCount, attrs.repeatDur, effectiveDur);
  repeatCount = BoundRepeatCountByEnd(repeatCount, timing, effectiveDur);
  if (repeatCount <= 0.0) {
    result.activeEndTick = beginTick;
    result.timelineEndTick = beginTick;
    result.fillFreeze = attrs.fill == "freeze";
    return result;
  }
  const bool repeatIndefinite = repeatCount < 0.0;
  Frame outEnd = beginTick + durTicks;
  if (repeatCount > 1.0) {
    outEnd = beginTick + static_cast<Frame>(static_cast<double>(durTicks) * repeatCount);
  } else if (repeatCount > 0.0 && repeatCount < 1.0) {
    outEnd =
        beginTick + static_cast<Frame>(std::round(repeatCount * static_cast<double>(durTicks)));
  }
  if (timing.endSeconds >= 0.0 && timing.endSeconds > timing.beginSeconds) {
    const Frame endLimit = static_cast<Frame>(std::round(timing.endSeconds * parseRate));
    if (endLimit < outEnd) {
      outEnd = endLimit;
    }
  }
  result.timelineEndTick = outEnd;
  result.activeEndTick = outEnd;
  result.repeatIndefinite = repeatIndefinite;
  result.durationTick = durTicks;
  result.repeatCount = repeatCount;
  result.fillFreeze = (attrs.fill == "freeze") || IsIndefiniteRepeat(element);
  if (repeatIndefinite) {
    result.periodTick = durTicks;
    result.fillFreeze = true;
  }
  return result;
}

template <typename T>
static bool EvaluateContributionAt(const SmilChannelContribution* contribution, double tick,
                                   bool inclusiveEnd, T* value) {
  if (contribution == nullptr || contribution->channel == nullptr || value == nullptr) {
    return false;
  }
  const auto* channel = static_cast<const TypedChannel<T>*>(contribution->channel);
  const auto& timing = contribution->timing;
  if (timing.repeatIndefinite) {
    if (timing.periodTick <= 0 || tick < static_cast<double>(timing.beginTick)) {
      return false;
    }
    const double period = static_cast<double>(timing.periodTick);
    const double local = tick - static_cast<double>(timing.beginTick);
    const double laps = std::floor(local / period);
    double wrapped = local - laps * period;
    if (wrapped < 0.0) {
      wrapped = 0.0;
    }
    double sample = static_cast<double>(timing.beginTick) + wrapped;
    if (wrapped == 0.0 && local > 0.0) {
      // At an exact iteration boundary the seam key holds the end-of-cycle limit so a keyframe
      // segment approaching the boundary keeps its authored end value; the next tick starts the
      // new iteration.
      sample = static_cast<double>(timing.beginTick) + period;
    }
    *value = EvaluateChannelAtTick(channel, sample);
    return true;
  }
  if (tick < static_cast<double>(timing.beginTick)) {
    return false;
  }
  if (timing.infiniteActive) {
    *value = EvaluateChannelAtTick(channel, tick);
    return true;
  }
  const double endTick = static_cast<double>(timing.activeEndTick);
  if (tick < endTick) {
    *value = EvaluateChannelAtTick(channel, tick);
    return true;
  }
  if (tick == endTick) {
    if (timing.fillFreeze || inclusiveEnd) {
      *value = EvaluateChannelAtTick(channel, endTick);
      return true;
    }
    return false;
  }
  if (timing.fillFreeze) {
    *value = EvaluateChannelAtTick(channel, endTick);
    return true;
  }
  return false;
}

template <typename T>
struct ActiveEffectValue {
  const SmilChannelContribution* contribution = nullptr;
  T value = {};
  Frame priorityBeginTick = 0;
};

template <typename T>
struct CompositeState {
  std::vector<ActiveEffectValue<T>> active = {};
  const SmilChannelContribution* replaceContribution = nullptr;
};

// SMIL sandwich priority uses the begin time of the iteration in effect, not the first begin.
static Frame EffectivePriorityBeginTick(const SmilChannelContribution* contribution, double tick) {
  const auto& timing = contribution->timing;
  const Frame tickValue = static_cast<Frame>(std::llround(tick));
  if (timing.repeatIndefinite && timing.periodTick > 0) {
    if (tickValue <= timing.priorityBeginTick) {
      return timing.priorityBeginTick;
    }
    const Frame lap = (tickValue - timing.priorityBeginTick) / timing.periodTick;
    return timing.priorityBeginTick + lap * timing.periodTick;
  }
  if (timing.durationTick > 0 && timing.repeatCount > 1.0 + 1e-9) {
    if (tickValue <= timing.priorityBeginTick) {
      return timing.priorityBeginTick;
    }
    Frame lap = (tickValue - timing.priorityBeginTick) / timing.durationTick;
    Frame maxLap = static_cast<Frame>(std::ceil(timing.repeatCount)) - 1;
    if (maxLap < 0) {
      maxLap = 0;
    }
    if (lap > maxLap) {
      lap = maxLap;
    }
    return timing.priorityBeginTick + lap * timing.durationTick;
  }
  return timing.priorityBeginTick;
}

template <typename T>
static void CollectCompositeState(const std::vector<SmilChannelContribution*>& contributions,
                                  double tick, bool inclusiveEnd, CompositeState<T>* state) {
  state->active.clear();
  state->replaceContribution = nullptr;
  for (auto* contribution : contributions) {
    if (contribution == nullptr) {
      continue;
    }
    T value = {};
    if (!EvaluateContributionAt<T>(contribution, tick, inclusiveEnd, &value)) {
      continue;
    }
    if (inclusiveEnd && contribution->additive && !contribution->timing.fillFreeze &&
        !contribution->timing.infiniteActive && !contribution->timing.repeatIndefinite &&
        tick == static_cast<double>(contribution->timing.activeEndTick)) {
      bool otherActiveSum = false;
      for (auto* other : contributions) {
        if (other == nullptr || other == contribution || !other->additive) {
          continue;
        }
        T otherValue = {};
        if (EvaluateContributionAt<T>(other, tick, false, &otherValue)) {
          otherActiveSum = true;
          break;
        }
      }
      if (otherActiveSum) {
        continue;
      }
    }
    ActiveEffectValue<T> entry = {};
    entry.contribution = contribution;
    entry.value = value;
    entry.priorityBeginTick = EffectivePriorityBeginTick(contribution, tick);
    size_t position = state->active.size();
    while (position > 0) {
      const auto& previous = state->active[position - 1];
      const bool previousBefore =
          previous.priorityBeginTick < entry.priorityBeginTick ||
          (previous.priorityBeginTick == entry.priorityBeginTick &&
           previous.contribution->documentOrder < contribution->documentOrder);
      if (previousBefore) {
        break;
      }
      --position;
    }
    state->active.insert(state->active.begin() + static_cast<std::ptrdiff_t>(position), entry);
  }
  for (size_t i = state->active.size(); i > 0; --i) {
    if (!state->active[i - 1].contribution->additive) {
      state->replaceContribution = state->active[i - 1].contribution;
      break;
    }
  }
}

template <typename T>
static size_t EffectiveActiveStart(const CompositeState<T>& state) {
  for (size_t i = state.active.size(); i > 0; --i) {
    if (!state.active[i - 1].contribution->additive) {
      return i - 1;
    }
  }
  return 0;
}

template <typename T>
static T CombineStateValue(const CompositeState<T>& state, const T& baseValue, bool hasReplace) {
  T result = hasReplace ? baseValue : SmilValueTraits<T>::Identity();
  for (const auto& entry : state.active) {
    if (entry.contribution->additive) {
      result = SmilCombineSum(result, entry.value);
    } else {
      result = entry.value;
    }
  }
  return result;
}

template <typename T>
static T EvaluateCompositeAt(const std::vector<SmilChannelContribution*>& contributions,
                             const T& baseValue, bool hasReplace, double tick, bool inclusiveEnd) {
  CompositeState<T> state = {};
  CollectCompositeState<T>(contributions, tick, inclusiveEnd, &state);
  return CombineStateValue(state, baseValue, hasReplace);
}

template <typename T>
struct SmilSegmentInfo {
  bool valid = false;
  KeyframeInterpolationType interpolation = KeyframeInterpolationType::Hold;
  Frame leftTime = 0;
  Frame rightTime = 0;
  T leftValue = {};
  T rightValue = {};
  Point bezierOut = {};
  Point bezierIn = {};
};

template <typename T>
static SmilSegmentInfo<T> FindSegmentInfo(const TypedChannel<T>* channel, double tick) {
  SmilSegmentInfo<T> info = {};
  if (channel == nullptr || channel->keyframes.empty()) {
    return info;
  }
  const auto& keys = channel->keyframes;
  size_t right = 0;
  while (right < keys.size() && static_cast<double>(keys[right].time) <= tick) {
    ++right;
  }
  if (right == 0 || right >= keys.size()) {
    return info;
  }
  const size_t left = right - 1;
  if (keys[right].time <= keys[left].time) {
    return info;
  }
  info.valid = true;
  info.interpolation = keys[left].interpolation;
  info.leftTime = keys[left].time;
  info.rightTime = keys[right].time;
  info.leftValue = keys[left].value;
  info.rightValue = keys[right].value;
  info.bezierOut = keys[left].bezierOut;
  info.bezierIn = keys[right].bezierIn;
  return info;
}

template <typename T>
static bool SegmentIsConstant(const SmilSegmentInfo<T>& segment) {
  if (!segment.valid || segment.interpolation == KeyframeInterpolationType::Hold ||
      segment.interpolation == KeyframeInterpolationType::None) {
    return true;
  }
  if (segment.interpolation == KeyframeInterpolationType::Bezier) {
    return SmilNearlyEqual(segment.leftValue, segment.rightValue);
  }
  return false;
}

template <typename T>
static SmilSegmentInfo<T> ContributionSegmentInfo(const SmilChannelContribution* contribution,
                                                  double tick) {
  const auto* channel = static_cast<const TypedChannel<T>*>(contribution->channel);
  return FindSegmentInfo<T>(channel, tick);
}

static bool SegmentValuesAreExactlyEqual(float a, float b) {
  return a == b;
}

static bool SegmentValuesAreExactlyEqual(const Color& a, const Color& b) {
  return a.colorSpace == b.colorSpace && a.red == b.red && a.green == b.green &&
         a.blue == b.blue && a.alpha == b.alpha;
}

static bool SegmentValuesAreExactlyEqual(bool a, bool b) {
  return a == b;
}

static bool SegmentValuesAreExactlyEqual(const Matrix& a, const Matrix& b) {
  return a.a == b.a && a.b == b.b && a.c == b.c && a.d == b.d && a.tx == b.tx && a.ty == b.ty;
}

template <typename T>
static bool SegmentIsStaticallyConstant(const SmilSegmentInfo<T>& segment) {
  if (!segment.valid || segment.interpolation == KeyframeInterpolationType::Hold ||
      segment.interpolation == KeyframeInterpolationType::None) {
    return true;
  }
  return SegmentValuesAreExactlyEqual(segment.leftValue, segment.rightValue);
}

// True only when every active contribution that can affect the result is provably a hold or a
// constant-value segment at the sample point. Cancellation or a midpoint that merely happens to
// equal the left key is not enough evidence for a hold.
template <typename T>
static bool CompositeIsStaticallyConstant(
    const std::vector<SmilChannelContribution*>& contributions, const T& baseValue,
    bool hasReplace, double tick) {
  (void)baseValue;
  (void)hasReplace;
  CompositeState<T> state = {};
  CollectCompositeState<T>(contributions, tick, false, &state);
  if (state.active.empty()) {
    return true;
  }
  const size_t start = EffectiveActiveStart(state);
  for (size_t index = start; index < state.active.size(); ++index) {
    const auto segment = ContributionSegmentInfo<T>(state.active[index].contribution, tick);
    if (!SegmentIsStaticallyConstant(segment)) {
      return false;
    }
  }
  return true;
}

template <typename T>
static bool StateHasChangingBezier(const CompositeState<T>& state, double tick) {
  const size_t start = EffectiveActiveStart(state);
  for (size_t i = start; i < state.active.size(); ++i) {
    const auto segment = ContributionSegmentInfo<T>(state.active[i].contribution, tick);
    if (segment.valid && segment.interpolation == KeyframeInterpolationType::Bezier &&
        !SmilNearlyEqual(segment.leftValue, segment.rightValue)) {
      return true;
    }
  }
  return false;
}

template <typename T>
static bool TryMapSingleContribution(PAGXDocument* doc, const SmilChannelContribution* contribution,
                                     const std::string& channelName, const KeyValue& baseValue,
                                     ChannelValueType valueType, double ticksPerFrame,
                                     TypedChannel<T>** outChannel) {
  *outChannel = nullptr;
  const auto* source = static_cast<const TypedChannel<T>*>(contribution->channel);
  if (source == nullptr || source->keyframes.empty()) {
    return false;
  }
  std::vector<Keyframe<T>> mapped = {};
  mapped.reserve(source->keyframes.size());
  for (size_t i = 0; i < source->keyframes.size(); ++i) {
    const auto& key = source->keyframes[i];
    Frame targetFrame =
        static_cast<Frame>(std::llround(static_cast<double>(key.time) / ticksPerFrame));
    if (!mapped.empty()) {
      if (targetFrame < mapped.back().time) {
        return false;
      }
      if (targetFrame == mapped.back().time) {
        const Frame previousTick = source->keyframes[i - 1].time;
        const bool sameTick = key.time == previousTick;
        if (!sameTick) {
          const Frame tickGap = key.time - previousTick;
          const bool microShift = tickGap > 0 && tickGap <= 2;
          const bool isLast = (i + 1 == source->keyframes.size());
          if (!microShift && !isLast) {
            return false;
          }
          targetFrame = mapped.back().time + 1;
        }
      }
    }
    Keyframe<T> mappedKey = key;
    mappedKey.time = targetFrame;
    mapped.push_back(mappedKey);
  }
  auto* dest = doc->makeNode<TypedChannel<T>>();
  if (dest == nullptr) {
    return false;
  }
  dest->name = channelName;
  dest->pivotInterpolation = source->pivotInterpolation;
  dest->keyframes = std::move(mapped);
  const Frame beginFrame = static_cast<Frame>(
      std::llround(static_cast<double>(contribution->timing.beginTick) / ticksPerFrame));
  const Frame endFrame = static_cast<Frame>(
      std::llround(static_cast<double>(contribution->timing.activeEndTick) / ticksPerFrame));
  if (contribution->additive && !contribution->timing.sourceKeyTrack && !dest->keyframes.empty() &&
      dest->keyframes.front().time > 0) {
    Keyframe<T> head = {};
    head.time = 0;
    head.value = SmilValueTraits<T>::Identity();
    head.interpolation = KeyframeInterpolationType::Hold;
    dest->keyframes.insert(dest->keyframes.begin(), head);
  }
  KeyValue effectiveBase = baseValue;
  if (contribution->timing.sourceKeyTrack && !dest->keyframes.empty()) {
    effectiveBase = dest->keyframes.front().value;
  }
  AddBaseValueKeyframes(dest, valueType, effectiveBase, beginFrame, endFrame,
                        contribution->timing.fillFreeze, contribution->additive, false,
                        contribution->timing.sourceKeyTrack);
  *outChannel = dest;
  return true;
}

static bool TryTickToFrame(Frame tick, double ticksPerFrame, double epsilon, Frame* frame) {
  const double value = static_cast<double>(tick) / ticksPerFrame;
  const double rounded = std::round(value);
  if (std::fabs(value - rounded) > epsilon) {
    return false;
  }
  *frame = static_cast<Frame>(rounded);
  return true;
}

static Frame CeilFrameFromTicks(Frame tick, double ticksPerFrame) {
  const double value = static_cast<double>(tick) / ticksPerFrame;
  const double rounded = std::round(value);
  if (std::fabs(value - rounded) <= 1e-5) {
    return static_cast<Frame>(rounded);
  }
  return static_cast<Frame>(std::ceil(value));
}

template <typename T>
static bool CollectAlignedFrames(const std::vector<SmilChannelContribution*>& contributions,
                                 double ticksPerFrame, std::vector<Frame>* frames) {
  constexpr double kFrameEpsilon = 1e-5;
  for (auto* contribution : contributions) {
    if (contribution == nullptr || contribution->channel == nullptr) {
      return false;
    }
    const auto& timing = contribution->timing;
    Frame beginFrame = 0;
    if (!TryTickToFrame(timing.beginTick, ticksPerFrame, kFrameEpsilon, &beginFrame)) {
      return false;
    }
    frames->push_back(beginFrame);
    if (!timing.infiniteActive) {
      Frame endFrame = 0;
      if (!TryTickToFrame(timing.activeEndTick, ticksPerFrame, kFrameEpsilon, &endFrame)) {
        return false;
      }
      frames->push_back(endFrame);
    }
    const auto* channel = static_cast<const TypedChannel<T>*>(contribution->channel);
    bool hasKeyFrame = false;
    Frame previousFrame = 0;
    for (const auto& key : channel->keyframes) {
      Frame frame = 0;
      if (!TryTickToFrame(key.time, ticksPerFrame, kFrameEpsilon, &frame)) {
        return false;
      }
      if (hasKeyFrame && frame <= previousFrame) {
        return false;
      }
      hasKeyFrame = true;
      previousFrame = frame;
      frames->push_back(frame);
    }
  }
  return !frames->empty();
}

template <typename T>
static TypedChannel<T>* TryComposeAlignedChannel(
    PAGXDocument* doc, const std::string& channelName,
    const std::vector<SmilChannelContribution*>& contributions, const T& baseValue, bool hasReplace,
    double ticksPerFrame) {
  std::vector<Frame> frames = {};
  if (!CollectAlignedFrames<T>(contributions, ticksPerFrame, &frames)) {
    return nullptr;
  }
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  if (frames.front() > 0) {
    frames.insert(frames.begin(), 0);
  }
  std::vector<Frame> revertFrames = {};
  for (auto* contribution : contributions) {
    if (contribution == nullptr || contribution->timing.repeatIndefinite ||
        contribution->timing.infiniteActive || contribution->timing.fillFreeze) {
      continue;
    }
    Frame endFrame = 0;
    if (!TryTickToFrame(contribution->timing.activeEndTick, ticksPerFrame, 1e-5, &endFrame)) {
      continue;
    }
    const double endTick = static_cast<double>(endFrame) * ticksPerFrame;
    const double nextTick = static_cast<double>(endFrame + 1) * ticksPerFrame;
    if (!contribution->additive) {
      CompositeState<T> state = {};
      CollectCompositeState<T>(contributions, endTick, true, &state);
      if (state.replaceContribution != contribution) {
        continue;
      }
      const T atEnd = CombineStateValue(state, baseValue, hasReplace);
      const T atNext = EvaluateCompositeAt<T>(contributions, baseValue, hasReplace, nextTick, true);
      if (!SmilNearlyEqual(atEnd, atNext)) {
        revertFrames.push_back(endFrame + 1);
      }
      continue;
    }
    bool anotherSumStarts = false;
    for (auto* other : contributions) {
      if (other == nullptr || other == contribution || !other->additive) {
        continue;
      }
      if (other->timing.beginTick == contribution->timing.activeEndTick) {
        anotherSumStarts = true;
        break;
      }
    }
    if (anotherSumStarts) {
      continue;
    }
    const T atEnd = EvaluateCompositeAt<T>(contributions, baseValue, hasReplace, endTick, true);
    const T atNext = EvaluateCompositeAt<T>(contributions, baseValue, hasReplace, nextTick, true);
    if (!SmilNearlyEqual(atEnd, atNext)) {
      revertFrames.push_back(endFrame + 1);
    }
  }
  frames.insert(frames.end(), revertFrames.begin(), revertFrames.end());
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  const std::vector<Frame> baseFrames = frames;
  std::vector<Frame> extraFrames = {};
  std::vector<Frame> forcedHoldFrames = {};
  for (size_t i = 1; i < baseFrames.size(); ++i) {
    const Frame frame = baseFrames[i];
    const double tick = static_cast<double>(frame) * ticksPerFrame;
    const T leftLimit =
        EvaluateCompositeAt<T>(contributions, baseValue, hasReplace, tick - 1.0, false);
    const T rightValue = EvaluateCompositeAt<T>(contributions, baseValue, hasReplace, tick, true);
    if (SmilNearlyEqual(leftLimit, rightValue)) {
      continue;
    }
    const T earlierValue =
        EvaluateCompositeAt<T>(contributions, baseValue, hasReplace, tick - ticksPerFrame, false);
    if (SmilNearlyEqual(earlierValue, leftLimit)) {
      continue;
    }
    CompositeState<T> leftState = {};
    CollectCompositeState<T>(contributions, tick - 0.5 * ticksPerFrame, false, &leftState);
    if (StateHasChangingBezier<T>(leftState, tick - 0.5 * ticksPerFrame)) {
      return nullptr;
    }
    extraFrames.push_back(frame - 1);
    forcedHoldFrames.push_back(frame - 1);
  }
  frames.insert(frames.end(), extraFrames.begin(), extraFrames.end());
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  const Frame lastFrame = frames.back();
  const T lastValue = EvaluateCompositeAt<T>(contributions, baseValue, hasReplace,
                                             static_cast<double>(lastFrame) * ticksPerFrame, true);
  const T afterValue =
      EvaluateCompositeAt<T>(contributions, baseValue, hasReplace,
                             static_cast<double>(lastFrame + 1) * ticksPerFrame, false);
  if (!SmilNearlyEqual(lastValue, afterValue)) {
    frames.push_back(lastFrame + 1);
  }
  std::vector<Keyframe<T>> keys(frames.size());
  for (size_t i = 0; i < frames.size(); ++i) {
    keys[i].time = frames[i];
    keys[i].value = EvaluateCompositeAt<T>(contributions, baseValue, hasReplace,
                                           static_cast<double>(frames[i]) * ticksPerFrame, true);
    keys[i].interpolation = KeyframeInterpolationType::Linear;
  }
  for (size_t i = 0; i + 1 < frames.size(); ++i) {
    const Frame frame = frames[i];
    bool forcedHold = false;
    for (Frame forced : forcedHoldFrames) {
      if (forced == frame) {
        forcedHold = true;
        break;
      }
    }
    if (forcedHold) {
      keys[i].interpolation = KeyframeInterpolationType::Hold;
      continue;
    }
    const Frame nextFrame = frames[i + 1];
    if (nextFrame <= frame) {
      keys[i].interpolation = KeyframeInterpolationType::Hold;
      continue;
    }
    const double midTick =
        (static_cast<double>(frame) + static_cast<double>(nextFrame - frame) * 0.5) * ticksPerFrame;
    CompositeState<T> state = {};
    CollectCompositeState<T>(contributions, midTick, false, &state);
    if (state.active.empty()) {
      keys[i].interpolation = KeyframeInterpolationType::Hold;
      continue;
    }
    const size_t activeStart = EffectiveActiveStart(state);
    bool anyBezierChanging = false;
    bool anyLinearChanging = false;
    int changingCount = 0;
    const SmilChannelContribution* bezierContribution = nullptr;
    SmilSegmentInfo<T> bezierSegment = {};
    for (size_t activeIndex = activeStart; activeIndex < state.active.size(); ++activeIndex) {
      const auto& effect = state.active[activeIndex];
      const SmilSegmentInfo<T> segment = ContributionSegmentInfo<T>(effect.contribution, midTick);
      if (SegmentIsConstant(segment)) {
        continue;
      }
      ++changingCount;
      if (segment.interpolation == KeyframeInterpolationType::Bezier) {
        anyBezierChanging = true;
        bezierContribution = effect.contribution;
        bezierSegment = segment;
      } else if (segment.interpolation == KeyframeInterpolationType::Linear) {
        anyLinearChanging = true;
      }
    }
    if (anyBezierChanging) {
      if (changingCount != 1 || bezierContribution == nullptr) {
        return nullptr;
      }
      if constexpr (std::is_same<T, bool>::value) {
        return nullptr;
      } else if constexpr (std::is_same<T, Matrix>::value) {
        if (!IsPureTranslationMatrix(bezierSegment.leftValue) ||
            !IsPureTranslationMatrix(bezierSegment.rightValue)) {
          return nullptr;
        }
        for (size_t activeIndex = activeStart; activeIndex < state.active.size(); ++activeIndex) {
          const auto& effect = state.active[activeIndex];
          if (effect.contribution == bezierContribution || !effect.contribution->additive) {
            continue;
          }
          if (!IsPureTranslationMatrix(effect.value)) {
            return nullptr;
          }
        }
      }
      Frame leftFrame = 0;
      Frame rightFrame = 0;
      if (!TryTickToFrame(bezierSegment.leftTime, ticksPerFrame, 1e-5, &leftFrame) ||
          !TryTickToFrame(bezierSegment.rightTime, ticksPerFrame, 1e-5, &rightFrame) ||
          leftFrame != frame || rightFrame != nextFrame) {
        return nullptr;
      }
      keys[i].interpolation = KeyframeInterpolationType::Bezier;
      keys[i].bezierOut = bezierSegment.bezierOut;
      keys[i + 1].bezierIn = bezierSegment.bezierIn;
      continue;
    }
    if constexpr (std::is_same<T, bool>::value) {
      keys[i].interpolation = KeyframeInterpolationType::Hold;
    } else {
      keys[i].interpolation =
          anyLinearChanging ? KeyframeInterpolationType::Linear : KeyframeInterpolationType::Hold;
    }
  }
  auto* out = doc->makeNode<TypedChannel<T>>();
  if (out == nullptr) {
    return nullptr;
  }
  out->name = channelName;
  for (const auto* contribution : contributions) {
    if (contribution->channel != nullptr && contribution->channel->pivotInterpolation) {
      out->pivotInterpolation = true;
      break;
    }
  }
  out->keyframes = std::move(keys);
  return out;
}

template <typename T>
static TypedChannel<T>* ComposeSampledChannel(
    PAGXDocument* doc, const std::string& channelName,
    const std::vector<SmilChannelContribution*>& contributions, const T& baseValue, bool hasReplace,
    double ticksPerFrame) {
  bool hasBounds = false;
  Frame minTick = 0;
  Frame maxTick = 0;
  for (auto* contribution : contributions) {
    if (contribution == nullptr || contribution->channel == nullptr) {
      continue;
    }
    const auto& timing = contribution->timing;
    const Frame candidates[4] = {timing.beginTick, timing.activeEndTick, timing.timelineEndTick,
                                 timing.beginTick + timing.periodTick};
    for (Frame candidate : candidates) {
      if (!hasBounds || candidate < minTick) {
        minTick = candidate;
      }
      if (!hasBounds || candidate > maxTick) {
        maxTick = candidate;
      }
      hasBounds = true;
    }
    const auto* channel = static_cast<const TypedChannel<T>*>(contribution->channel);
    for (const auto& key : channel->keyframes) {
      if (!hasBounds || key.time < minTick) {
        minTick = key.time;
      }
      if (!hasBounds || key.time > maxTick) {
        maxTick = key.time;
      }
      hasBounds = true;
    }
  }
  if (!hasBounds) {
    return nullptr;
  }
  Frame startFrame = 0;
  if (minTick <= 0) {
    const double startValue = static_cast<double>(minTick) / ticksPerFrame;
    startFrame = static_cast<Frame>(std::floor(startValue + 1e-6));
  }
  Frame endFrame = CeilFrameFromTicks(maxTick, ticksPerFrame);
  if (endFrame < startFrame) {
    endFrame = startFrame;
  }
  auto* out = doc->makeNode<TypedChannel<T>>();
  if (out == nullptr) {
    return nullptr;
  }
  out->name = channelName;
  for (const auto* contribution : contributions) {
    if (contribution->channel != nullptr && contribution->channel->pivotInterpolation) {
      out->pivotInterpolation = true;
      break;
    }
  }
  const Frame frameCount = endFrame - startFrame + 1;
  if (frameCount > 0) {
    const size_t reserveCount =
        static_cast<size_t>(std::min<Frame>(frameCount, static_cast<Frame>(kMaxTiledKeyframes)));
    out->keyframes.reserve(reserveCount);
  }
  // Keep dense fallback tracks within the existing keyframe budget.
  Frame sampleStep = 1;
  if (frameCount > static_cast<Frame>(kMaxTiledKeyframes)) {
    sampleStep = (frameCount + static_cast<Frame>(kMaxTiledKeyframes) - 1) /
                 static_cast<Frame>(kMaxTiledKeyframes);
  }
  for (Frame frame = startFrame; frame <= endFrame;) {
    Keyframe<T> key = {};
    key.time = frame;
    key.value = EvaluateCompositeAt<T>(contributions, baseValue, hasReplace,
                                       static_cast<double>(frame) * ticksPerFrame, true);
    key.interpolation = KeyframeInterpolationType::Linear;
    out->keyframes.push_back(key);
    if (frame == endFrame || sampleStep > endFrame - frame) {
      break;
    }
    frame += sampleStep;
  }
  if (!out->keyframes.empty() && out->keyframes.back().time != endFrame) {
    Keyframe<T> key = {};
    key.time = endFrame;
    key.value = EvaluateCompositeAt<T>(contributions, baseValue, hasReplace,
                                       static_cast<double>(endFrame) * ticksPerFrame, true);
    key.interpolation = KeyframeInterpolationType::Linear;
    out->keyframes.push_back(key);
  }
  if (sampleStep == 1) {
    for (size_t i = 0; i + 1 < out->keyframes.size(); ++i) {
      auto& key = out->keyframes[i];
      const auto& next = out->keyframes[i + 1];
      if (next.time != key.time + 1) {
        continue;
      }
      const double midTick = (static_cast<double>(key.time) + 0.5) * ticksPerFrame;
      if (CompositeIsStaticallyConstant<T>(contributions, baseValue, hasReplace, midTick)) {
        // A held value that jumps on the next frame must stay a step: linear interpolation would
        // ramp across the frame instead of keeping the authored discrete/held value.
        key.interpolation = KeyframeInterpolationType::Hold;
      }
    }
  }
  const T lastValue = EvaluateCompositeAt<T>(contributions, baseValue, hasReplace,
                                             static_cast<double>(endFrame) * ticksPerFrame, true);
  const T afterValue =
      EvaluateCompositeAt<T>(contributions, baseValue, hasReplace,
                             static_cast<double>(endFrame + 1) * ticksPerFrame, false);
  if (!SmilNearlyEqual(lastValue, afterValue)) {
    Keyframe<T> tail = {};
    tail.time = endFrame + 1;
    tail.value = afterValue;
    tail.interpolation = KeyframeInterpolationType::Hold;
    out->keyframes.push_back(tail);
  }
  return out;
}

template <typename T>
static TypedChannel<T>* ComposeTypedChannel(
    PAGXDocument* doc, const std::string& channelName,
    const std::vector<SmilChannelContribution*>& contributions, const KeyValue& baseValue,
    bool hasReplace, double ticksPerFrame, ChannelValueType valueType) {
  if (contributions.size() == 1) {
    TypedChannel<T>* direct = nullptr;
    if (TryMapSingleContribution<T>(doc, contributions.front(), channelName, baseValue, valueType,
                                    ticksPerFrame, &direct)) {
      return direct;
    }
  }
  const T& base = std::get<T>(baseValue);
  TypedChannel<T>* aligned =
      TryComposeAlignedChannel<T>(doc, channelName, contributions, base, hasReplace, ticksPerFrame);
  if (aligned != nullptr) {
    return aligned;
  }
  return ComposeSampledChannel<T>(doc, channelName, contributions, base, hasReplace, ticksPerFrame);
}

static Channel* ComposeChannelGroup(PAGXDocument* doc, const std::string& channelName,
                                    const std::vector<SmilChannelContribution*>& contributions,
                                    float frameRate, float parseRate, bool* outHasReplace) {
  if (outHasReplace != nullptr) {
    *outHasReplace = false;
  }
  if (contributions.empty() || contributions.front()->channel == nullptr) {
    return nullptr;
  }
  const ChannelValueType valueType = contributions.front()->channel->valueType();
  bool hasReplace = false;
  for (const auto* contribution : contributions) {
    if (contribution != nullptr && !contribution->additive) {
      hasReplace = true;
      break;
    }
  }
  if (outHasReplace != nullptr) {
    *outHasReplace = hasReplace;
  }
  const std::string targetId = contributions.front()->targetId;
  Node* targetNode = doc->findNode(targetId);
  KeyValue baseValue = {};
  if (valueType == ChannelValueType::Matrix) {
    Matrix matrix = Matrix::Identity();
    if (targetNode != nullptr && targetNode->nodeType() == NodeType::Layer) {
      matrix = static_cast<Layer*>(targetNode)->matrix;
    }
    baseValue = matrix;
  } else if (targetNode != nullptr) {
    ChannelTarget target = {};
    target.node = targetNode;
    target.nodeId = targetId;
    target.channelName = channelName;
    target.valueType = valueType;
    baseValue = ReadBaseValue(target);
  } else if (valueType == ChannelValueType::Color) {
    baseValue = Color{0.0f, 0.0f, 0.0f, 1.0f};
  } else if (valueType == ChannelValueType::Bool) {
    baseValue = false;
  } else {
    baseValue = 0.0f;
  }
  const double ticksPerFrame = static_cast<double>(parseRate) / static_cast<double>(frameRate);
  switch (valueType) {
    case ChannelValueType::Float:
      return ComposeTypedChannel<float>(doc, channelName, contributions, baseValue, hasReplace,
                                        ticksPerFrame, valueType);
    case ChannelValueType::Color:
      return ComposeTypedChannel<Color>(doc, channelName, contributions, baseValue, hasReplace,
                                        ticksPerFrame, valueType);
    case ChannelValueType::Bool:
      return ComposeTypedChannel<bool>(doc, channelName, contributions, baseValue, hasReplace,
                                       ticksPerFrame, valueType);
    case ChannelValueType::Matrix:
      return ComposeTypedChannel<Matrix>(doc, channelName, contributions, baseValue, hasReplace,
                                         ticksPerFrame, valueType);
    default:
      return nullptr;
  }
}

static bool ContainsDomNode(const std::vector<std::shared_ptr<DOMNode>>& list,
                            const DOMNode* node) {
  for (const auto& item : list) {
    if (item.get() == node) {
      return true;
    }
  }
  return false;
}

static bool OrderedContainsNode(const std::vector<OrderedSmilElement>& items, const DOMNode* node) {
  for (const auto& item : items) {
    if (item.node.get() == node) {
      return true;
    }
  }
  return false;
}

static std::vector<OrderedSmilElement> CollectOrderedSmilElements(
    const SMILAnimationGroup& group, const std::shared_ptr<DOMNode>& parent) {
  std::vector<OrderedSmilElement> result = {};
  if (parent != nullptr) {
    for (auto child = parent->getFirstChild(); child; child = child->getNextSibling()) {
      SmilElementKind kind = SmilElementKind::Animate;
      bool matched = false;
      if (ContainsDomNode(group.animates, child.get())) {
        kind = SmilElementKind::Animate;
        matched = true;
      } else if (ContainsDomNode(group.sets, child.get())) {
        kind = SmilElementKind::Set;
        matched = true;
      } else if (ContainsDomNode(group.animateTransforms, child.get())) {
        kind = SmilElementKind::AnimateTransform;
        matched = true;
      } else if (ContainsDomNode(group.animateMotions, child.get())) {
        kind = SmilElementKind::AnimateMotion;
        matched = true;
      }
      if (matched) {
        OrderedSmilElement item = {};
        item.kind = kind;
        item.node = child;
        result.push_back(std::move(item));
      }
    }
  }
  for (const auto& element : group.animates) {
    if (!OrderedContainsNode(result, element.get())) {
      OrderedSmilElement item = {};
      item.kind = SmilElementKind::Animate;
      item.node = element;
      result.push_back(std::move(item));
    }
  }
  for (const auto& element : group.sets) {
    if (!OrderedContainsNode(result, element.get())) {
      OrderedSmilElement item = {};
      item.kind = SmilElementKind::Set;
      item.node = element;
      result.push_back(std::move(item));
    }
  }
  for (const auto& element : group.animateTransforms) {
    if (!OrderedContainsNode(result, element.get())) {
      OrderedSmilElement item = {};
      item.kind = SmilElementKind::AnimateTransform;
      item.node = element;
      result.push_back(std::move(item));
    }
  }
  for (const auto& element : group.animateMotions) {
    if (!OrderedContainsNode(result, element.get())) {
      OrderedSmilElement item = {};
      item.kind = SmilElementKind::AnimateMotion;
      item.node = element;
      result.push_back(std::move(item));
    }
  }
  return result;
}

template <typename T>
static void TrimTypedChannelAfterFrame(TypedChannel<T>* channel, Frame maxFrame) {
  if (channel == nullptr) {
    return;
  }
  while (!channel->keyframes.empty() && channel->keyframes.back().time > maxFrame) {
    channel->keyframes.pop_back();
  }
}

static void TrimChannelAfterFrame(Channel* channel, Frame maxFrame) {
  if (channel == nullptr) {
    return;
  }
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      TrimTypedChannelAfterFrame(static_cast<TypedChannel<float>*>(channel), maxFrame);
      break;
    case ChannelValueType::Color:
      TrimTypedChannelAfterFrame(static_cast<TypedChannel<Color>*>(channel), maxFrame);
      break;
    case ChannelValueType::Bool:
      TrimTypedChannelAfterFrame(static_cast<TypedChannel<bool>*>(channel), maxFrame);
      break;
    case ChannelValueType::Matrix:
      TrimTypedChannelAfterFrame(static_cast<TypedChannel<Matrix>*>(channel), maxFrame);
      break;
    default:
      break;
  }
}

}  // namespace

Frame SMILAnimationParser::RepeatPeriodFrames(SVGParserContext& ctx,
                                              const std::shared_ptr<DOMNode>& element,
                                              float frameRate) {
  auto durSeconds = parseSMILClockValue(ctx.getAttribute(element, "dur"));
  if (!std::isfinite(durSeconds) || durSeconds <= 0.0) {
    return 0;
  }
  return static_cast<Frame>(std::round(durSeconds * frameRate));
}

// Orders the per-element animation entries by their first target id so the emitted
// AnimationObject list does not depend on unordered_map iteration order.
struct AnimatedEntryLess {
  using Entry = std::pair<const DOMNode* const, std::vector<AnimatedNodeInfo>>;

  bool operator()(const Entry* a, const Entry* b) const {
    const std::string& left = a->second.empty() ? EmptyId() : a->second.front().targetId;
    const std::string& right = b->second.empty() ? EmptyId() : b->second.front().targetId;
    return left < right;
  }

 private:
  static const std::string& EmptyId() {
    static const std::string empty = {};
    return empty;
  }
};

// Reserved id prefixes shared with SVGAnimationWriter for inset source-key sequences. The clock
// host is a self-targeted no-op animation; track and prelude ids mark the animated and fill roles.
static constexpr char SourceKeyClockIdPrefix[] = "pagx_key_clock_";
static constexpr char SourceKeyTrackIdPrefix[] = "pagx_key_track_";
static constexpr char SourceKeyPreludeIdPrefix[] = "pagx_key_prelude_";

static bool IdHasPrefix(const std::string& id, const char* prefix) {
  if (prefix == nullptr) {
    return false;
  }
  const size_t prefixLength = std::strlen(prefix);
  return id.size() >= prefixLength && id.compare(0, prefixLength, prefix) == 0;
}

static std::string ElementAttribute(const std::shared_ptr<DOMNode>& element, const char* name) {
  if (element == nullptr || name == nullptr) {
    return {};
  }
  const auto* value = element->findAttribute(name);
  return value != nullptr ? *value : std::string();
}

static bool ElementIdHasPrefix(const std::shared_ptr<DOMNode>& element, const char* prefix) {
  return IdHasPrefix(ElementAttribute(element, "id"), prefix);
}

static bool BeginReferencesClock(const std::shared_ptr<DOMNode>& element,
                                 const std::unordered_set<std::string>& clockIds,
                                 bool requireZeroOffset) {
  auto tokens = SplitSemicolons(ElementAttribute(element, "begin"));
  for (const auto& token : tokens) {
    SyncBaseRef ref = ParseSyncBase(token);
    if (!ref.valid || ref.eventKind != 0 || (requireZeroOffset && ref.offsetSeconds != 0.0)) {
      continue;
    }
    if (IdHasPrefix(ref.targetId, SourceKeyClockIdPrefix) || clockIds.count(ref.targetId) != 0) {
      return true;
    }
  }
  return false;
}

static bool IsClockHostBeginWhitelisted(const std::shared_ptr<DOMNode>& element,
                                        const std::string& id) {
  const auto tokens = SplitSemicolons(ElementAttribute(element, "begin"));
  if (tokens.size() == 1) {
    return tokens[0] == "0s";
  }
  if (tokens.size() == 2) {
    return tokens[0] == "0s" && tokens[1] == id + ".end";
  }
  return false;
}

// A structural clock host is the exact self-targeted no-op emitter shape: a visibility animate on
// href="#id" with values="visible;visible", begin="0s" or "0s;id.end", a finite positive dur and
// fill="freeze", carrying no other SMIL semantics. A short generated id may replace the legacy
// pagx_key_clock_ prefix only when this exact shape is referenced by another element's begin and
// the id is unique in the document. The old prefix remains accepted independently for old files.
static bool IsStructuralClockHost(const std::shared_ptr<DOMNode>& element) {
  if (element == nullptr || element->name != "animate") {
    return false;
  }
  const std::string id = ElementAttribute(element, "id");
  if (id.empty()) {
    return false;
  }
  static const char* const allowedAttributes[] = {
      "id", "href", "xlink:href", "attributeName", "values", "begin", "dur", "fill"};
  for (const auto& attribute : element->attributes) {
    bool allowed = false;
    for (const auto* allowedName : allowedAttributes) {
      if (attribute.name == allowedName) {
        allowed = true;
        break;
      }
    }
    if (!allowed) {
      return false;
    }
  }
  auto href = ElementAttribute(element, "href");
  if (href.empty()) {
    href = ElementAttribute(element, "xlink:href");
  }
  if (href != "#" + id || ElementAttribute(element, "attributeName") != "visibility" ||
      ElementAttribute(element, "values") != "visible;visible" ||
      ElementAttribute(element, "fill") != "freeze") {
    return false;
  }
  if (!IsClockHostBeginWhitelisted(element, id)) {
    return false;
  }
  const std::string dur = ElementAttribute(element, "dur");
  if (dur.empty() || dur == "indefinite") {
    return false;
  }
  const double seconds = SMILAnimationParser::parseSMILClockValue(dur);
  return std::isfinite(seconds) && seconds > 0.0;
}

static void AppendGroupSmilElements(const SMILAnimationGroup& group,
                                    std::vector<std::shared_ptr<DOMNode>>* out) {
  if (out == nullptr) {
    return;
  }
  for (const auto* list :
       {&group.animates, &group.sets, &group.animateTransforms, &group.animateMotions}) {
    for (const auto& element : *list) {
      if (element != nullptr) {
        out->push_back(element);
      }
    }
  }
}

static std::unordered_set<std::string> CollectSourceKeyClockIds(
    const std::unordered_map<const DOMNode*, SMILAnimationGroup>& smilAnimations) {
  std::vector<std::shared_ptr<DOMNode>> elements = {};
  for (const auto& entry : smilAnimations) {
    AppendGroupSmilElements(entry.second, &elements);
  }
  std::unordered_map<std::string, int> idCounts = {};
  for (const auto& element : elements) {
    const std::string id = ElementAttribute(element, "id");
    if (!id.empty()) {
      idCounts[id] += 1;
    }
  }
  std::unordered_set<std::string> referencedBeginIds = {};
  for (const auto& element : elements) {
    const std::string id = ElementAttribute(element, "id");
    for (const auto& token : SplitSemicolons(ElementAttribute(element, "begin"))) {
      SyncBaseRef ref = ParseSyncBase(token);
      if (ref.valid && ref.eventKind == 0 && !ref.targetId.empty() &&
          (element == nullptr || id != ref.targetId)) {
        referencedBeginIds.insert(ref.targetId);
      }
    }
  }
  std::unordered_set<std::string> clockIds = {};
  for (const auto& element : elements) {
    const std::string id = ElementAttribute(element, "id");
    if (id.empty()) {
      continue;
    }
    if (IdHasPrefix(id, SourceKeyClockIdPrefix)) {
      clockIds.insert(id);
      continue;
    }
    if (idCounts[id] == 1 && referencedBeginIds.count(id) != 0 &&
        IsStructuralClockHost(element)) {
      clockIds.insert(id);
    }
  }
  return clockIds;
}

static bool IsSourceKeyClockHostElement(const std::shared_ptr<DOMNode>& element,
                                        const std::unordered_set<std::string>& clockIds) {
  if (element == nullptr) {
    return false;
  }
  if (ElementIdHasPrefix(element, SourceKeyClockIdPrefix)) {
    return true;
  }
  const std::string id = ElementAttribute(element, "id");
  return !id.empty() && clockIds.count(id) != 0 && IsStructuralClockHost(element);
}

static bool ClockRestartsOnSelfEnd(const std::shared_ptr<DOMNode>& element) {
  const std::string id = ElementAttribute(element, "id");
  if (id.empty()) {
    return false;
  }
  auto tokens = SplitSemicolons(ElementAttribute(element, "begin"));
  for (const auto& token : tokens) {
    SyncBaseRef ref = ParseSyncBase(token);
    if (ref.valid && ref.eventKind == 1 && ref.targetId == id) {
      return true;
    }
  }
  return false;
}

static bool IsSourceKeyTrackElement(const std::shared_ptr<DOMNode>& element,
                                    const std::unordered_set<std::string>& clockIds) {
  if (element == nullptr) {
    return false;
  }
  if (ElementIdHasPrefix(element, SourceKeyTrackIdPrefix)) {
    return true;
  }
  if (IsSourceKeyClockHostElement(element, clockIds) ||
      ElementIdHasPrefix(element, SourceKeyPreludeIdPrefix)) {
    return false;
  }
  const auto* values = element->findAttribute("values");
  if (values == nullptr || values->empty()) {
    return false;
  }
  return BeginReferencesClock(element, clockIds, false);
}

static bool IsSourceKeyPreludeElement(SmilElementKind kind,
                                      const std::shared_ptr<DOMNode>& element,
                                      const std::unordered_set<std::string>& clockIds) {
  if (element == nullptr) {
    return false;
  }
  if (ElementIdHasPrefix(element, SourceKeyPreludeIdPrefix)) {
    return true;
  }
  if (kind != SmilElementKind::Set && kind != SmilElementKind::AnimateTransform) {
    return false;
  }
  if (ElementAttribute(element, "fill") != "remove") {
    return false;
  }
  if (element->findAttribute("values") != nullptr ||
      element->findAttribute("keyTimes") != nullptr) {
    return false;
  }
  return BeginReferencesClock(element, clockIds, true);
}

static bool ResolveIndefiniteTile(const std::vector<SmilChannelContribution*>& contributions,
                                  double ticksPerFrame, Frame* periodFrames,
                                  Frame* cycleStartFrames) {
  if (contributions.empty() || periodFrames == nullptr || cycleStartFrames == nullptr) {
    return false;
  }
  Frame periodTick = 0;
  Frame beginTick = 0;
  bool hasFirst = false;
  for (const auto* contribution : contributions) {
    if (contribution == nullptr || !contribution->timing.repeatIndefinite) {
      return false;
    }
    const auto& timing = contribution->timing;
    if (timing.periodTick <= 0) {
      return false;
    }
    if (!hasFirst) {
      periodTick = timing.periodTick;
      beginTick = timing.beginTick;
      hasFirst = true;
      continue;
    }
    if (timing.periodTick != periodTick || timing.beginTick != beginTick) {
      return false;
    }
  }
  Frame period = 0;
  Frame cycleStart = 0;
  if (!TryTickToFrame(periodTick, ticksPerFrame, 1e-5, &period) || period <= 0 ||
      !TryTickToFrame(beginTick, ticksPerFrame, 1e-5, &cycleStart)) {
    return false;
  }
  *periodFrames = period;
  *cycleStartFrames = cycleStart;
  return true;
}

static void ReportFilterColorAlphaDiagnostic(PAGXDocument* doc, const std::string& targetId,
                                           const std::string& message) {
  if (doc == nullptr) {
    return;
  }
  const std::string fullMessage =
      "filter target '" + targetId + "': " + message;
  doc->errors.push_back("warning: " + fullMessage);
  doc->diagnostics.push_back({-1, fullMessage});
}

static Color ColorWithAlphaValue(const Color& color, float alpha) {
  Color result = color;
  result.alpha = std::clamp(alpha, 0.0f, 1.0f);
  return result;
}

static bool ColorRgbEquals(const Color& a, const Color& b) {
  return a.colorSpace == b.colorSpace && a.red == b.red && a.green == b.green && a.blue == b.blue;
}

static bool SameColorAlphaKeySchedule(const std::vector<Keyframe<Color>>& colorKeys,
                                      const std::vector<Keyframe<float>>& alphaKeys) {
  if (colorKeys.size() != alphaKeys.size() || colorKeys.empty()) {
    return false;
  }
  for (size_t index = 0; index < colorKeys.size(); ++index) {
    const auto& colorKey = colorKeys[index];
    const auto& alphaKey = alphaKeys[index];
    if (colorKey.time != alphaKey.time || colorKey.interpolation != alphaKey.interpolation) {
      return false;
    }
    if (colorKey.interpolation == KeyframeInterpolationType::Bezier &&
        (colorKey.bezierOut.x != alphaKey.bezierOut.x ||
         colorKey.bezierOut.y != alphaKey.bezierOut.y ||
         colorKey.bezierIn.x != alphaKey.bezierIn.x ||
         colorKey.bezierIn.y != alphaKey.bezierIn.y)) {
      return false;
    }
  }
  return true;
}

static bool AlphaTrackIsConstant(const TypedChannel<float>* alpha) {
  if (alpha == nullptr || alpha->keyframes.empty()) {
    return false;
  }
  const float value = alpha->keyframes.front().value;
  for (const auto& key : alpha->keyframes) {
    if (key.value != value) {
      return false;
    }
  }
  return true;
}

static bool ColorTrackHasConstantRgb(const TypedChannel<Color>* color) {
  if (color == nullptr || color->keyframes.empty()) {
    return false;
  }
  const Color& value = color->keyframes.front().value;
  for (const auto& key : color->keyframes) {
    if (!ColorRgbEquals(key.value, value)) {
      return false;
    }
  }
  return true;
}

template <typename T>
static bool KeyframesAreAllLinear(const std::vector<Keyframe<T>>& keys) {
  if (keys.empty()) {
    return false;
  }
  for (size_t index = 0; index + 1 < keys.size(); ++index) {
    if (keys[index].interpolation != KeyframeInterpolationType::Linear) {
      return false;
    }
  }
  return true;
}

template <typename T>
static bool KeyframesAreAllHold(const std::vector<Keyframe<T>>& keys) {
  if (keys.empty()) {
    return false;
  }
  for (size_t index = 0; index + 1 < keys.size(); ++index) {
    if (keys[index].interpolation != KeyframeInterpolationType::Hold &&
        keys[index].interpolation != KeyframeInterpolationType::None) {
      return false;
    }
  }
  return true;
}

static TypedChannel<Color>* ComposeExactColorAlpha(PAGXDocument* doc,
                                                   const TypedChannel<Color>* color,
                                                   const TypedChannel<float>* alpha) {
  auto* out = doc->makeNode<TypedChannel<Color>>();
  if (out == nullptr) {
    return nullptr;
  }
  out->name = "color";
  out->keyframes.reserve(color->keyframes.size());
  for (size_t index = 0; index < color->keyframes.size(); ++index) {
    const auto& colorKey = color->keyframes[index];
    const auto& alphaKey = alpha->keyframes[index];
    Keyframe<Color> key = colorKey;
    key.value = ColorWithAlphaValue(colorKey.value, alphaKey.value);
    out->keyframes.push_back(key);
  }
  return out;
}

static TypedChannel<Color>* ColorChannelFromAlphaTrack(PAGXDocument* doc,
                                                       const TypedChannel<float>* alpha,
                                                       const Color& staticColor) {
  if (alpha == nullptr || alpha->keyframes.empty()) {
    return nullptr;
  }
  auto* out = doc->makeNode<TypedChannel<Color>>();
  if (out == nullptr) {
    return nullptr;
  }
  out->name = "color";
  out->keyframes.reserve(alpha->keyframes.size());
  for (const auto& alphaKey : alpha->keyframes) {
    Keyframe<Color> key = {};
    key.time = alphaKey.time;
    key.value = ColorWithAlphaValue(staticColor, alphaKey.value);
    key.interpolation = alphaKey.interpolation;
    key.bezierOut = alphaKey.bezierOut;
    key.bezierIn = alphaKey.bezierIn;
    out->keyframes.push_back(key);
  }
  return out;
}

static TypedChannel<Color>* ApplyConstantAlphaToColorTrack(PAGXDocument* doc,
                                                           const TypedChannel<Color>* color,
                                                           float alphaValue) {
  if (color == nullptr || color->keyframes.empty()) {
    return nullptr;
  }
  auto* out = doc->makeNode<TypedChannel<Color>>();
  if (out == nullptr) {
    return nullptr;
  }
  out->name = "color";
  out->keyframes.reserve(color->keyframes.size());
  for (const auto& colorKey : color->keyframes) {
    Keyframe<Color> key = colorKey;
    key.value = ColorWithAlphaValue(colorKey.value, alphaValue);
    out->keyframes.push_back(key);
  }
  return out;
}

// PAGX Color interpolation (LerpColor) is straight per-channel linear interpolation in the start
// key's color space plus per-channel clamping, while SVG animates flood-color and flood-opacity as
// separate straight RGB/alpha tracks. Two purely linear tracks or two purely held tracks can be
// merged exactly at the union of their key times; mixed linear/hold timing is not representable by
// one keyframe interpolation and falls back to a diagnosed approximation.
static TypedChannel<Color>* ComposeUnionColorAlpha(PAGXDocument* doc,
                                                   const TypedChannel<Color>* color,
                                                   const TypedChannel<float>* alpha,
                                                   KeyframeInterpolationType interpolation) {
  if (color == nullptr || alpha == nullptr || color->keyframes.empty() ||
      alpha->keyframes.empty()) {
    return nullptr;
  }
  std::vector<Frame> times = {};
  times.reserve(color->keyframes.size() + alpha->keyframes.size());
  for (const auto& key : color->keyframes) {
    times.push_back(key.time);
  }
  for (const auto& key : alpha->keyframes) {
    times.push_back(key.time);
  }
  std::sort(times.begin(), times.end());
  times.erase(std::unique(times.begin(), times.end()), times.end());
  if (times.empty() || times.size() > kMaxTiledKeyframes) {
    return nullptr;
  }
  auto* out = doc->makeNode<TypedChannel<Color>>();
  if (out == nullptr) {
    return nullptr;
  }
  out->name = "color";
  out->keyframes.reserve(times.size());
  for (const Frame time : times) {
    const Color colorValue = std::get<Color>(color->evaluateAt(time));
    const float alphaValue = std::get<float>(alpha->evaluateAt(time));
    Keyframe<Color> key = {};
    key.time = time;
    key.value = ColorWithAlphaValue(colorValue, alphaValue);
    key.interpolation = interpolation;
    out->keyframes.push_back(key);
  }
  return out;
}

static TypedChannel<Color>* SampleColorAlphaTrack(PAGXDocument* doc,
                                                  const TypedChannel<Color>* color,
                                                  const TypedChannel<float>* alpha,
                                                  size_t* outFrameCount) {
  if (color == nullptr || alpha == nullptr || color->keyframes.empty() ||
      alpha->keyframes.empty()) {
    return nullptr;
  }
  Frame minTick = color->keyframes.front().time;
  Frame maxTick = minTick;
  for (const auto& key : color->keyframes) {
    minTick = std::min(minTick, key.time);
    maxTick = std::max(maxTick, key.time);
  }
  for (const auto& key : alpha->keyframes) {
    minTick = std::min(minTick, key.time);
    maxTick = std::max(maxTick, key.time);
  }
  if (maxTick < minTick) {
    return nullptr;
  }
  const double frameCountValue =
      static_cast<double>(maxTick) - static_cast<double>(minTick) + 1.0;
  if (!std::isfinite(frameCountValue) || frameCountValue < 1.0 ||
      frameCountValue > static_cast<double>(kMaxTiledKeyframes)) {
    return nullptr;
  }
  const size_t frameCount = static_cast<size_t>(frameCountValue);
  auto* out = doc->makeNode<TypedChannel<Color>>();
  if (out == nullptr) {
    return nullptr;
  }
  out->name = "color";
  out->keyframes.reserve(frameCount);
  for (size_t index = 0; index < frameCount; ++index) {
    const Frame frame = minTick + static_cast<Frame>(index);
    const Color colorValue = std::get<Color>(color->evaluateAt(frame));
    const float alphaValue = std::get<float>(alpha->evaluateAt(frame));
    Keyframe<Color> key = {};
    key.time = frame;
    key.value = ColorWithAlphaValue(colorValue, alphaValue);
    key.interpolation = KeyframeInterpolationType::Linear;
    out->keyframes.push_back(key);
  }
  if (outFrameCount != nullptr) {
    *outFrameCount = frameCount;
  }
  return out;
}

static TypedChannel<Color>* CombineFilterColorAlpha(PAGXDocument* doc,
                                                    const std::string& targetId,
                                                    const TypedChannel<Color>* color,
                                                    const TypedChannel<float>* alpha,
                                                    const Color& staticColor) {
  if (alpha == nullptr) {
    return nullptr;
  }
  if (color == nullptr || color->keyframes.empty()) {
    return ColorChannelFromAlphaTrack(doc, alpha, staticColor);
  }
  if (AlphaTrackIsConstant(alpha)) {
    return ApplyConstantAlphaToColorTrack(doc, color, alpha->keyframes.front().value);
  }
  if (ColorTrackHasConstantRgb(color)) {
    TypedChannel<Color>* merged =
        ColorChannelFromAlphaTrack(doc, alpha, color->keyframes.front().value);
    return merged;
  }
  if (SameColorAlphaKeySchedule(color->keyframes, alpha->keyframes)) {
    return ComposeExactColorAlpha(doc, color, alpha);
  }
  const bool bothLinear =
      KeyframesAreAllLinear(color->keyframes) && KeyframesAreAllLinear(alpha->keyframes);
  const bool bothHold =
      KeyframesAreAllHold(color->keyframes) && KeyframesAreAllHold(alpha->keyframes);
  if (bothLinear || bothHold) {
    TypedChannel<Color>* exact = ComposeUnionColorAlpha(
        doc, color, alpha,
        bothHold ? KeyframeInterpolationType::Hold : KeyframeInterpolationType::Linear);
    if (exact != nullptr) {
      return exact;
    }
  }
  size_t frameCount = 0;
  TypedChannel<Color>* sampled = SampleColorAlphaTrack(doc, color, alpha, &frameCount);
  if (sampled != nullptr) {
    ReportFilterColorAlphaDiagnostic(
        doc, targetId,
        "flood-color and flood-opacity tracks use different non-linear timing; combined into a "
        "sampled color track (" +
            std::to_string(frameCount) + " frames).");
    return sampled;
  }
  ReportFilterColorAlphaDiagnostic(
      doc, targetId,
      "flood-color and flood-opacity tracks use different non-linear timing and exceed the color "
      "keyframe budget; flood-opacity animation was dropped.");
  return nullptr;
}

Animation* SMILAnimationParser::buildAnimation(
    SVGParserContext& ctx, PAGXDocument* doc,
    const std::unordered_map<const DOMNode*, SMILAnimationGroup>& smilAnimations,
    const std::unordered_map<const DOMNode*, std::vector<AnimatedNodeInfo>>& animatedNodeMap,
    float frameRate) {
  if (animatedNodeMap.empty()) {
    return nullptr;
  }

  auto* animation = doc->makeNode<Animation>();
  animation->frameRate = frameRate;
  animation->loop = LoopMode::Once;
  Frame maxEndFrame = 0;
  bool hasIndefiniteLoop = false;
  // Channels whose contributing SMIL elements all repeat forever. Their keyframes cover one
  // cycle, which is tiled per channel up to the timeline duration once it is known.
  struct TiledChannelEntry {
    Channel* channel = nullptr;
    Frame period = 0;
    Frame cycleStart = 0;
  };
  std::vector<TiledChannelEntry> tiledChannels = {};
  const float parseRate = frameRate * static_cast<float>(kSubFrameTicks);
  const double ticksPerFrame = static_cast<double>(parseRate) / static_cast<double>(frameRate);
  const auto sourceKeyClockIds = CollectSourceKeyClockIds(smilAnimations);

  // Solve begin/end timing for every SMIL element up front (syncbase references like
  // begin="id.end" need cross-element dependency resolution before any parsing).
  auto timings = ResolveAllTimings(ctx, smilAnimations);
  // TextureFilter animations are rejected by parseAnimate, so syncbase cycles made only of those
  // animations must not force the shared timeline to loop.
  std::unordered_set<const DOMNode*> rejectedTextureAnimations = {};
  for (const auto& entry : animatedNodeMap) {
    if (entry.second.empty() ||
        !std::all_of(entry.second.begin(), entry.second.end(), IsTextureFilterAnimationTarget)) {
      continue;
    }
    auto smilIt = smilAnimations.find(entry.first);
    if (smilIt == smilAnimations.end()) {
      continue;
    }
    const auto& group = smilIt->second;
    for (const auto* list :
         {&group.animates, &group.sets, &group.animateTransforms, &group.animateMotions}) {
      for (const auto& animation : *list) {
        if (animation != nullptr) {
          rejectedTextureAnimations.insert(animation.get());
        }
      }
    }
  }
  ResolvedTiming defaultTiming = {};
  // A syncbase cycle repeats by construction (each animation restarts the other), so the whole
  // timeline loops instead of playing a single lap.
  for (const auto& entry : timings) {
    if (entry.second.cyclic && rejectedTextureAnimations.count(entry.first) == 0) {
      hasIndefiniteLoop = true;
      break;
    }
  }

  // The map is unordered, so walk it in target-id order: the AnimationObject list has to be
  // reproducible, and per-target ordering alone does not pin the cross-element order.
  std::vector<const AnimatedEntryLess::Entry*> nodeEntries = {};
  nodeEntries.reserve(animatedNodeMap.size());
  for (const auto& entry : animatedNodeMap) {
    nodeEntries.push_back(&entry);
  }
  std::sort(nodeEntries.begin(), nodeEntries.end(), AnimatedEntryLess{});

  for (const auto* nodeEntry : nodeEntries) {
    const auto& pair = *nodeEntry;
    auto smilIt = smilAnimations.find(pair.first);
    if (smilIt == smilAnimations.end()) {
      continue;
    }
    const auto& group = smilIt->second;
    for (const auto& nodeInfo : pair.second) {
      const bool isTextureFilterTarget = IsTextureFilterAnimationTarget(nodeInfo);

      std::vector<SmilChannelContribution> layerEntries = {};
      Frame layerEndFrame = 0;

      const auto orderedElements = CollectOrderedSmilElements(group, nodeInfo.domElement);
      for (size_t order = 0; order < orderedElements.size(); ++order) {
        const auto& item = orderedElements[order];
        if (item.node == nullptr) {
          continue;
        }
        const ResolvedTiming elementTiming =
            timings.count(item.node.get()) ? timings[item.node.get()] : defaultTiming;
        if (IsSourceKeyClockHostElement(item.node, sourceKeyClockIds)) {
          const Frame period = RepeatPeriodFrames(ctx, item.node, frameRate);
          if (period > maxEndFrame) {
            maxEndFrame = period;
          }
          if (elementTiming.cyclic || IsIndefiniteRepeat(item.node) ||
              ClockRestartsOnSelfEnd(item.node)) {
            hasIndefiniteLoop = true;
          }
          continue;
        }
        if (IsSourceKeyPreludeElement(item.kind, item.node, sourceKeyClockIds)) {
          continue;
        }
        Frame endFrame = 0;
        std::string targetId = nodeInfo.targetId;
        bool additive = false;
        std::vector<Channel*> parsedChannels = {};
        if (item.kind == SmilElementKind::Animate) {
          additive = IsAdditiveDeltaTrack(ctx, item.node);
          parsedChannels = parseAnimate(ctx, doc, item.node, nodeInfo, parseRate, elementTiming,
                                        endFrame, targetId);
        } else if (item.kind == SmilElementKind::Set) {
          additive = IsAdditiveDeltaTrack(ctx, item.node);
          parsedChannels =
              parseSet(ctx, doc, item.node, nodeInfo, parseRate, elementTiming, endFrame, targetId);
        } else {
          if (nodeInfo.targetLayer == nullptr) {
            continue;
          }
          additive = ctx.getAttribute(item.node, "additive") == "sum";
          targetId = nodeInfo.targetId;
          if (item.kind == SmilElementKind::AnimateTransform) {
            parsedChannels = parseAnimateTransform(ctx, doc, item.node, nodeInfo, parseRate,
                                                   elementTiming, endFrame);
          } else {
            parsedChannels = parseAnimateMotion(ctx, doc, item.node, nodeInfo, parseRate,
                                                elementTiming, endFrame);
          }
        }
        if (!parsedChannels.empty()) {
          SmilTimingAttributes attributes = {};
          attributes.dur = ctx.getAttribute(item.node, "dur");
          attributes.repeatCount = ctx.getAttribute(item.node, "repeatCount");
          attributes.repeatDur = ctx.getAttribute(item.node, "repeatDur");
          attributes.fill = ctx.getAttribute(item.node, "fill");
          SmilContributionTiming contributionTiming =
              ComputeContributionTiming(item.node, elementTiming, parseRate, item.kind, attributes);
          contributionTiming.sourceKeyTrack =
              IsSourceKeyTrackElement(item.node, sourceKeyClockIds);
          for (auto* channel : parsedChannels) {
            if (channel == nullptr) {
              continue;
            }
            SmilChannelContribution contribution = {};
            contribution.channel = channel;
            contribution.timing = contributionTiming;
            contribution.documentOrder = static_cast<int>(order);
            contribution.additive = additive;
            contribution.targetId = targetId;
            layerEntries.push_back(std::move(contribution));
          }
          const Frame timelineEndFrame = static_cast<Frame>(std::llround(
              static_cast<double>(contributionTiming.timelineEndTick) / ticksPerFrame));
          if (timelineEndFrame > layerEndFrame) {
            layerEndFrame = timelineEndFrame;
          }
          // parseAnimate rejects TextureFilter animations; they must not change the loop mode of
          // the timeline shared with supported animations. Rejected/empty parses also leave the
          // timeline single-shot even when their raw attributes spell an indefinite repeat.
          if (!isTextureFilterTarget && IsIndefiniteRepeat(item.node)) {
            hasIndefiniteLoop = true;
          }
        }
      }

      struct TargetChannelGroup {
        std::vector<std::string> channelOrder = {};
        std::unordered_map<std::string, std::vector<SmilChannelContribution*>> channels = {};
      };
      std::unordered_map<std::string, TargetChannelGroup> groupedByTarget = {};
      for (auto& contribution : layerEntries) {
        auto& targetGroup = groupedByTarget[contribution.targetId];
        const std::string& channelName = contribution.channel->name;
        if (targetGroup.channels.find(channelName) == targetGroup.channels.end()) {
          targetGroup.channelOrder.push_back(channelName);
        }
        targetGroup.channels[channelName].push_back(&contribution);
      }
      // Emit targets in id order so the AnimationObject list is reproducible; the iteration order of
      // an unordered_map would otherwise leak into the exported document.
      std::vector<std::string> targetIds = {};
      targetIds.reserve(groupedByTarget.size());
      for (const auto& entry : groupedByTarget) {
        targetIds.push_back(entry.first);
      }
      std::sort(targetIds.begin(), targetIds.end());
      for (const auto& targetId : targetIds) {
        auto& targetGroup = groupedByTarget[targetId];
        struct ComposedEntry {
          Channel* channel = nullptr;
          bool additive = false;
        };
        std::vector<ComposedEntry> channels = {};
        for (const auto& channelName : targetGroup.channelOrder) {
          auto& contributions = targetGroup.channels[channelName];
          bool hasReplace = false;
          Channel* composed = ComposeChannelGroup(doc, channelName, contributions, frameRate,
                                                  parseRate, &hasReplace);
          if (composed != nullptr) {
            ComposedEntry entry = {};
            entry.channel = composed;
            entry.additive = !hasReplace;
            channels.push_back(entry);
            Frame periodFrames = 0;
            Frame cycleStartFrames = 0;
            if (ResolveIndefiniteTile(contributions, ticksPerFrame, &periodFrames,
                                      &cycleStartFrames)) {
              tiledChannels.push_back({composed, periodFrames, cycleStartFrames});
            }
          }
        }
        auto* targetNode = doc->findNode(targetId);
        if (targetNode != nullptr &&
            (targetNode->nodeType() == NodeType::DropShadowFilter ||
             targetNode->nodeType() == NodeType::InnerShadowFilter)) {
          int colorIndex = -1;
          int alphaIndex = -1;
          for (size_t index = 0; index < channels.size(); ++index) {
            if (channels[index].channel == nullptr) {
              continue;
            }
            if (channels[index].channel->name == "color" &&
                channels[index].channel->valueType() == ChannelValueType::Color) {
              colorIndex = static_cast<int>(index);
            } else if (channels[index].channel->name == FilterColorAlphaChannelName &&
                       channels[index].channel->valueType() == ChannelValueType::Float) {
              alphaIndex = static_cast<int>(index);
            }
          }
          if (alphaIndex >= 0) {
            auto* colorChannel =
                colorIndex >= 0
                    ? static_cast<TypedChannel<Color>*>(channels[colorIndex].channel)
                    : nullptr;
            auto* alphaChannel =
                static_cast<TypedChannel<float>*>(channels[alphaIndex].channel);
            Channel* oldColor = colorChannel;
            Channel* oldAlpha = alphaChannel;
            const Color staticColor =
                targetNode->nodeType() == NodeType::DropShadowFilter
                    ? static_cast<DropShadowFilter*>(targetNode)->color
                    : static_cast<InnerShadowFilter*>(targetNode)->color;
            auto* combined = CombineFilterColorAlpha(doc, targetId, colorChannel, alphaChannel,
                                                     staticColor);
            if (combined != nullptr) {
              std::vector<ComposedEntry> remaining = {};
              remaining.reserve(channels.size());
              for (const auto& entry : channels) {
                if (entry.channel != oldColor && entry.channel != oldAlpha) {
                  remaining.push_back(entry);
                }
              }
              ComposedEntry merged = {};
              merged.channel = combined;
              merged.additive = false;
              remaining.push_back(merged);
              channels = std::move(remaining);
              bool tileKept = false;
              for (size_t index = 0; index < tiledChannels.size();) {
                if (tiledChannels[index].channel == oldColor ||
                    tiledChannels[index].channel == oldAlpha) {
                  if (!tileKept) {
                    tiledChannels[index].channel = combined;
                    tileKept = true;
                    ++index;
                  } else {
                    tiledChannels.erase(tiledChannels.begin() + static_cast<std::ptrdiff_t>(index));
                  }
                } else {
                  ++index;
                }
              }
            } else {
              std::vector<ComposedEntry> remaining = {};
              remaining.reserve(channels.size());
              for (const auto& entry : channels) {
                if (entry.channel != oldAlpha) {
                  remaining.push_back(entry);
                }
              }
              channels = std::move(remaining);
              for (size_t index = 0; index < tiledChannels.size();) {
                if (tiledChannels[index].channel == oldAlpha) {
                  tiledChannels.erase(tiledChannels.begin() + static_cast<std::ptrdiff_t>(index));
                } else {
                  ++index;
                }
              }
            }
          }
        }
        if (channels.empty()) {
          continue;
        }
        auto* obj = doc->makeNode<AnimationObject>();
        obj->target = targetId;
        for (auto& entry : channels) {
          obj->channels.push_back(entry.channel);
        }
        // A sum chain composes as static * A1 * A2...; the tracks carry deltas only, so the static
        // pose is folded in exactly once here. A replace base track already defines the whole pose
        // and must not receive it — the decision depends on whether a replace segment exists at
        // all, not on the order the segments appear in.
        bool hasMatrixChannel = false;
        // Channel names that carry a replace segment: their merged track already spells the full
        // value, so no static base may be folded into them.
        std::unordered_set<std::string> replaceNames = {};
        for (const auto& entry : channels) {
          if (entry.channel->name == "matrix" &&
              entry.channel->valueType() == ChannelValueType::Matrix) {
            hasMatrixChannel = true;
          }
          if (!entry.additive) {
            replaceNames.insert(entry.channel->name);
          }
        }
        if (hasMatrixChannel && replaceNames.count("matrix") == 0) {
          if (targetNode != nullptr && targetNode->nodeType() == NodeType::Layer) {
            const auto& staticPose = static_cast<Layer*>(targetNode)->matrix;
            for (auto* channel : obj->channels) {
              if (channel->name != "matrix" || channel->valueType() != ChannelValueType::Matrix) {
                continue;
              }
              auto* matrixChannel = static_cast<TypedChannel<Matrix>*>(channel);
              for (auto& keyframe : matrixChannel->keyframes) {
                keyframe.value = staticPose * keyframe.value;
              }
            }
          }
        }
        for (auto* channel : obj->channels) {
          if (replaceNames.count(channel->name) != 0) {
            continue;
          }
          FoldStaticBaseIntoAdditiveChannel(channel, targetNode, targetId);
        }
        if (!obj->channels.empty()) {
          animation->objects.push_back(obj);
        }
      }
      if (layerEndFrame > maxEndFrame) {
        maxEndFrame = layerEndFrame;
      }
    }
  }

  if (animation->objects.empty()) {
    return nullptr;
  }

  // Timeline length is the longest animation; shorter infinite repetitions are tiled up to it so
  // they keep moving instead of freezing on their last pose.
  animation->duration = maxEndFrame;
  for (const auto& entry : tiledChannels) {
    if (entry.channel == nullptr || entry.period <= 0 ||
        entry.cycleStart + entry.period >= maxEndFrame) {
      continue;
    }
    TileChannelKeyframesFrom(entry.channel, entry.period, entry.cycleStart, maxEndFrame);
  }
  if (hasIndefiniteLoop) {
    animation->loop = LoopMode::Loop;
  }
  if (animation->loop == LoopMode::Loop) {
    for (auto* object : animation->objects) {
      for (auto* channel : object->channels) {
        TrimChannelAfterFrame(channel, animation->duration);
      }
    }
  }
  return animation;
}

}  // namespace pagx
