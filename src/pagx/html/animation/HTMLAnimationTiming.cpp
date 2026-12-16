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

#include "pagx/html/animation/HTMLAnimationTiming.h"
#include <algorithm>
#include <cmath>
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"

namespace pagx {
namespace html_animation {

// The runtime reads `None` and `Hold` the same way: the value jumps at the next key.
bool IsHoldInterpolation(KeyframeInterpolationType type) {
  return type == KeyframeInterpolationType::Hold || type == KeyframeInterpolationType::None;
}

namespace {

template <typename T>
void CollectKeyframeTimesAndEasing(
    const std::vector<Keyframe<T>>& keys, std::set<Frame>& timesOut,
    std::unordered_map<Frame, SegmentEasing>& easingOut, std::set<Frame>& mixedOut,
    std::set<Frame>& holdPinOut, std::unordered_map<Frame, std::set<Frame>>& holdEndsByStart,
    std::unordered_map<Frame, Frame>& segmentEndOut,
    std::unordered_map<Frame, SpringSegmentRange>& springSegmentsOut) {
  for (size_t i = 0; i < keys.size(); ++i) {
    const auto& k = keys[i];
    timesOut.insert(k.time);
    if (i + 1 < keys.size()) {
      SegmentEasing seg = SegmentEasingBetween(k, keys[i + 1]);
      if (seg.type == KeyframeInterpolationType::Spring) {
        // Spring easing has no CSS timing function, so the stop at the segment start must be
        // sampled into linear pieces instead of carrying a curve of its own.
        mixedOut.insert(k.time);
        SpringSegmentRange range = {};
        range.end = keys[i + 1].time;
        range.extendToWindowEnd =
            (i + 1 == keys.size() - 1) && k.spring.model == SpringEasingModel::PhysicalV1;
        auto springIt = springSegmentsOut.find(k.time);
        if (springIt == springSegmentsOut.end()) {
          springSegmentsOut[k.time] = range;
        } else {
          springIt->second.end = std::max(springIt->second.end, range.end);
          springIt->second.extendToWindowEnd =
              springIt->second.extendToWindowEnd || range.extendToWindowEnd;
        }
      }
      if (seg.type == KeyframeInterpolationType::Hold) {
        holdEndsByStart[k.time].insert(keys[i + 1].time);
      }

      // A CSS stop's timing function drives every property in the rule, so two channels with
      // different curves on the same segment cannot share one stop: remember the time and split the
      // segment into linear sub-stops instead (see EmitBundleKeyframeStops). Spring segments also
      // mark their start here so no timing function is attached while their samples are emitted.
      auto it = easingOut.find(k.time);
      if (it == easingOut.end()) {
        easingOut[k.time] = seg;
        segmentEndOut[k.time] = keys[i + 1].time;
      } else {
        bool curveConflict = it->second != seg &&
                             it->second.type != KeyframeInterpolationType::Hold &&
                             seg.type != KeyframeInterpolationType::Hold;
        if (curveConflict) {
          // Two channels disagree on this segment.
          mixedOut.insert(k.time);
        }
        // A hold beside an interpolating channel cannot stay a step: one stop's timing function
        // covers every property in the rule, so `steps(1, end)` would freeze the other channel.
        // Record the conflict so the emitter can pin the held value with an extra stop instead.
        bool holdVsOther = (it->second.type == KeyframeInterpolationType::Hold) !=
                           (seg.type == KeyframeInterpolationType::Hold);
        auto holdEnds = holdEndsByStart.find(k.time);
        bool pinable = holdEnds != holdEndsByStart.end();
        if (holdVsOther && pinable) {
          for (Frame end : holdEnds->second) {
            if (end - 1 > k.time) {
              holdPinOut.insert(end - 1);
            }
          }
          if (seg.type != KeyframeInterpolationType::Hold) {
            easingOut[k.time] = seg;
            segmentEndOut[k.time] = keys[i + 1].time;
          }
        } else if (it->second.type == KeyframeInterpolationType::Linear) {
          // Keep the non-linear curve as the representative of the stop.
          easingOut[k.time] = seg;
          segmentEndOut[k.time] = keys[i + 1].time;
        }
      }
    }
  }
}

}  // namespace

void ExtractChannelTimesAndEasing(
    const Channel* ch, std::set<Frame>& timesOut,
    std::unordered_map<Frame, SegmentEasing>& easingOut, std::set<Frame>& mixedOut,
    std::set<Frame>& holdPinOut, std::unordered_map<Frame, std::set<Frame>>& holdEndsByStart,
    std::unordered_map<Frame, Frame>& segmentEndOut,
    std::unordered_map<Frame, SpringSegmentRange>& springSegmentsOut) {
  if (ch == nullptr) {
    return;
  }
  switch (ch->valueType()) {
    case ChannelValueType::Float:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<float>*>(ch)->keyframes,
                                    timesOut, easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut, springSegmentsOut);
      break;
    case ChannelValueType::Color:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<Color>*>(ch)->keyframes,
                                    timesOut, easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut, springSegmentsOut);
      break;
    case ChannelValueType::Matrix:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<Matrix>*>(ch)->keyframes,
                                    timesOut, easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut, springSegmentsOut);
      break;
    case ChannelValueType::Bool:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<bool>*>(ch)->keyframes, timesOut,
                                    easingOut, mixedOut, holdPinOut, holdEndsByStart, segmentEndOut,
                                    springSegmentsOut);
      break;
    case ChannelValueType::Int:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<int>*>(ch)->keyframes, timesOut,
                                    easingOut, mixedOut, holdPinOut, holdEndsByStart, segmentEndOut,
                                    springSegmentsOut);
      break;
    case ChannelValueType::String:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<std::string>*>(ch)->keyframes,
                                    timesOut, easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut, springSegmentsOut);
      break;
    case ChannelValueType::ImageRef:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<ImageRef>*>(ch)->keyframes,
                                    timesOut, easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut, springSegmentsOut);
      break;
    case ChannelValueType::Matrix3D:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<Matrix3D>*>(ch)->keyframes,
                                    timesOut, easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut, springSegmentsOut);
      break;
    case ChannelValueType::PAGImage:
      // An image reference has no CSS animation channel.
      break;
  }
}

// True when every key of a float channel interpolates linearly or holds. Between two keys such a
// channel is then linear in time, so a RangeSelector factor that rides on it stays rational in time.
bool IsLinearOrHoldFloatChannel(const Channel* ch) {
  if (ch == nullptr || ch->valueType() != ChannelValueType::Float) {
    return false;
  }
  for (const auto& key : static_cast<const TypedChannel<float>*>(ch)->keyframes) {
    if (key.interpolation == KeyframeInterpolationType::Bezier ||
        key.interpolation == KeyframeInterpolationType::Spring) {
      return false;
    }
  }
  return true;
}

bool ChannelHasSpringSegment(const Channel* ch) {
  if (ch == nullptr || ch->valueType() != ChannelValueType::Float) {
    return false;
  }
  for (const auto& key : static_cast<const TypedChannel<float>*>(ch)->keyframes) {
    if (key.interpolation == KeyframeInterpolationType::Spring) {
      return true;
    }
  }
  return false;
}

// y of a CSS cubic-bezier(x1, y1, x2, y2) at progress x. x(s) is monotonic for x1, x2 in [0, 1],
// so Newton steps are kept inside a shrinking bisection bracket.
double CubicBezierEase(double x1, double y1, double x2, double y2, double x) {
  double lo = 0.0;
  double hi = 1.0;
  double s = x;
  for (int i = 0; i < 32; ++i) {
    double ms = 1.0 - s;
    double xs = 3.0 * ms * ms * s * x1 + 3.0 * ms * s * s * x2 + s * s * s - x;
    if (std::abs(xs) < 1e-10) {
      break;
    }
    if (xs > 0.0) {
      hi = s;
    } else {
      lo = s;
    }
    double dx = 3.0 * ms * ms * x1 + 6.0 * ms * s * (x2 - x1) + 3.0 * s * s * (1.0 - x2);
    double next = std::abs(dx) > 1e-9 ? s - xs / dx : (lo + hi) * 0.5;
    s = (next <= lo || next >= hi) ? (lo + hi) * 0.5 : next;
  }
  double ms = 1.0 - s;
  return 3.0 * ms * ms * s * y1 + 3.0 * ms * s * s * y2 + s * s * s;
}

namespace {

KeyValue EvaluateChannelAtFrame(const Channel* ch, Frame frame, float frameRate) {
  return ch->evaluateAtFrame(frame, frameRate > 0.0f ? frameRate : 60.0f);
}

}  // namespace

int EvalIntChannel(const Channel* ch, Frame frame, int fallback, float frameRate) {
  if (ch == nullptr || ch->valueType() != ChannelValueType::Int) {
    return fallback;
  }
  KeyValue value = EvaluateChannelAtFrame(ch, frame, frameRate);
  const auto* v = std::get_if<int>(&value);
  return v != nullptr ? *v : fallback;
}

bool EvalBoolChannel(const Channel* ch, Frame frame, bool fallback, float frameRate) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue value = EvaluateChannelAtFrame(ch, frame, frameRate);
  const auto* result = std::get_if<bool>(&value);
  return result != nullptr ? *result : fallback;
}

float EvalFloatChannel(const Channel* ch, Frame frame, float fallback, float frameRate) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv = EvaluateChannelAtFrame(ch, frame, frameRate);
  const auto* v = std::get_if<float>(&kv);
  return v != nullptr ? *v : fallback;
}

std::string EvalStringChannel(const Channel* ch, Frame frame, const std::string& fallback,
                              float frameRate) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv = EvaluateChannelAtFrame(ch, frame, frameRate);
  const auto* v = std::get_if<std::string>(&kv);
  return v != nullptr ? *v : fallback;
}

Color EvalColorChannel(const Channel* ch, Frame frame, const Color& fallback, float frameRate) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv = EvaluateChannelAtFrame(ch, frame, frameRate);
  const auto* v = std::get_if<Color>(&kv);
  return v != nullptr ? *v : fallback;
}

Matrix EvalMatrixChannel(const Channel* ch, Frame frame, const Matrix& fallback, float frameRate) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv = EvaluateChannelAtFrame(ch, frame, frameRate);
  const auto* v = std::get_if<Matrix>(&kv);
  return v != nullptr ? *v : fallback;
}

Matrix3D EvalMatrix3DChannel(const Channel* ch, Frame frame, const Matrix3D& fallback,
                             float frameRate) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv = EvaluateChannelAtFrame(ch, frame, frameRate);
  const auto* v = std::get_if<Matrix3D>(&kv);
  return v != nullptr ? *v : fallback;
}

// A bundle's stop count and the key times it is sampled from are bounded by the playable window: a
// legal but unreachable tail key (frame 1e9) used to walk every sampling loop across the whole
// authored range, which allocated hundreds of millions of times before the window was ever applied.
constexpr Frame MAX_BUNDLE_STOPS = 4096;

// Inserts a sampled frame when it is inside the window and the bundle still has budget.
void AddBoundedSample(std::set<Frame>& times, Frame t, Frame limit) {
  if (t < 0 || t > limit || times.size() >= MAX_BUNDLE_STOPS) {
    return;
  }
  times.insert(t);
}

namespace {

constexpr Frame MAX_SPRING_SEGMENT_SAMPLES = 256;

}  // namespace

void AddSpringSampleStops(const BundleChannelSet& chSet, Frame windowStart, Frame windowEnd,
                          std::set<Frame>& times, bool* outSampled) {
  if (chSet.springSegments.empty() || windowEnd <= windowStart) {
    return;
  }
  for (const auto& entry : chSet.springSegments) {
    if (times.size() >= MAX_BUNDLE_STOPS) {
      return;
    }
    const Frame rangeEnd = entry.second.extendToWindowEnd ? windowEnd : entry.second.end;
    const Frame start = std::max(entry.first, windowStart);
    const Frame end = std::min(rangeEnd, windowEnd);
    if (end <= start) {
      continue;
    }
    AddBoundedSample(times, start, windowEnd);
    AddBoundedSample(times, end, windowEnd);
    const Frame span = end - start;
    if (span <= 1) {
      continue;
    }
    if (outSampled != nullptr) {
      *outSampled = true;
    }
    if (span <= MAX_SPRING_SEGMENT_SAMPLES) {
      for (Frame t = start + 1; t < end; ++t) {
        AddBoundedSample(times, t, windowEnd);
      }
      continue;
    }
    // A long spring segment is downsampled uniformly so one segment cannot exhaust the bundle's
    // stop budget.
    for (Frame k = 1; k < MAX_SPRING_SEGMENT_SAMPLES; ++k) {
      const Frame t = start + static_cast<Frame>(
                                  std::llround(static_cast<double>(span) * static_cast<double>(k) /
                                               static_cast<double>(MAX_SPRING_SEGMENT_SAMPLES)));
      AddBoundedSample(times, t, windowEnd);
    }
  }
}

namespace {

bool PassesValueBoundary(const Channel* channel, Frame frame, double boundary, bool ascending,
                         float fallback, float frameRate) {
  const double value = EvalFloatChannel(channel, frame, fallback, frameRate);
  return ascending ? value >= boundary : value <= boundary;
}

}  // namespace

// Frames where a linear segment passes an integer value, clipped to the playable window.
// The enumeration runs over value boundaries, and those crossings are NOT ordered in time when the
// value descends: iterating 4,5,…,9 on a 10->3 segment yields 102,85,68,51,34,17, so treating the
// first out-of-window crossing as "every later one is out too" dropped all the reachable switches
//. The band is clipped to the values the segment actually reaches inside the window, and a
// probe budget keeps an absurd range from guessing.
std::vector<Frame> ValueCrossingFrames(const Channel* channel, double v0, double v1, Frame t0,
                                       Frame t1, Frame limit, float frameRate) {
  std::vector<Frame> frames = {};
  if (v0 == v1) {
    return frames;
  }
  const Frame span = t1 - t0;
  double reachable = 1.0;
  if (span > 0) {
    reachable = static_cast<double>(limit - t0) / static_cast<double>(span);
  }
  reachable = std::clamp(reachable, 0.0, 1.0);
  // The window can end inside the segment, and an eased segment is not linear there: the linear
  // reading said 6 where the channel has already reached 8.25, so the integers in between were never
  // enumerated and no amount of bisection could find them. Ask the channel for its value at the last
  // frame of the window instead.
  const Frame windowEnd = std::min(limit, t1);
  double reachableValue = v0 + (v1 - v0) * reachable;
  if (channel != nullptr && windowEnd >= t0) {
    reachableValue = EvalFloatChannel(channel, windowEnd, static_cast<float>(v0), frameRate);
  }
  const double lo = std::min(v0, reachableValue);
  const double hi = std::max(v0, reachableValue);
  const bool ascending = reachableValue >= v0;
  constexpr int MAX_CROSSING_PROBES = 512;
  int probes = 0;
  for (double boundary = std::floor(lo) + 1.0; boundary < hi && probes < MAX_CROSSING_PROBES;
       boundary += 1.0, ++probes) {
    // Solve on the channel's own evaluator instead of assuming the value is linear in time: an eased
    // segment reaches the same integer at a different frame, and pinning the step at the linear
    // estimate switched the outline early or late. Bisection over whole frames costs log2(span)
    // evaluations per boundary and adds no stop of its own.
    if (channel == nullptr) {
      // No bound channel to ask (the caller only has the key values): keep the linear estimate.
      const double ratio = (boundary - v0) / (v1 - v0);
      const Frame crossing = t0 + static_cast<Frame>(ratio * span);
      if (crossing >= 0 && crossing <= limit) {
        frames.push_back(crossing);
      }
      continue;
    }
    Frame low = t0;
    Frame high = windowEnd;
    if (high < low || !PassesValueBoundary(channel, high, boundary, ascending,
                                           static_cast<float>(v0), frameRate)) {
      continue;
    }
    while (low < high) {
      const Frame mid = low + (high - low) / 2;
      if (PassesValueBoundary(channel, mid, boundary, ascending, static_cast<float>(v0),
                              frameRate)) {
        high = mid;
      } else {
        low = mid + 1;
      }
    }
    if (low >= 0 && low <= limit) {
      frames.push_back(low);
    }
  }
  return frames;
}

// The frame a paused mount shows: the start of its rule window. The evaluation offset is not folded
// in - a paused instance holds currentTime at zero, so it shows its first frame even when the
// timeline declares an offset (measured on a probe: offset 30 of a 0.2->1 ramp still shows 0.2).
Frame PausedPoseFrame(const BundleTimingInfo& timing) {
  return timing.bundleShiftFrames;
}

// The frame a stop evaluates. A paused mount shows one pose, so every stop reads that frame while
// the stops themselves keep the rule's own span - a rule collapsed onto {held, held + 1} only holds
// the pose for one frame and lets the last stop evaluate a frame later.
Frame EvalFrameFor(const BundleChannelSet& chSet, Frame t) {
  return chSet.pausedFrame >= 0 ? chSet.pausedFrame : t;
}

// Same rule at sub-frame precision: glyph pieces are cut at fractional times, and rounding them to a
// whole frame would move the stop.
double EvalFrameForAt(const BundleChannelSet& chSet, double t) {
  return chSet.pausedFrame >= 0 ? static_cast<double>(chSet.pausedFrame) : t;
}

// True when a channel of the animation keeps keys beyond the animation's own duration. Such a
// timeline cannot share a rule with a longer one: the merged window would evaluate those keys
// instead of freezing at the timeline's end, which is what the runtime does.
bool AnimationHasKeysPastEnd(const Animation* anim) {
  for (auto* obj : anim->objects) {
    if (obj == nullptr) {
      continue;
    }
    for (auto* ch : obj->channels) {
      if (ch == nullptr) {
        continue;
      }
      std::set<Frame> times = {};
      std::unordered_map<Frame, SegmentEasing> easings = {};
      std::set<Frame> mixed = {};
      std::set<Frame> pins = {};
      std::unordered_map<Frame, std::set<Frame>> holdEnds = {};
      std::unordered_map<Frame, Frame> segmentEnds = {};
      std::unordered_map<Frame, SpringSegmentRange> springSegments = {};
      ExtractChannelTimesAndEasing(ch, times, easings, mixed, pins, holdEnds, segmentEnds,
                                   springSegments);
      if (!times.empty() && *times.rbegin() > anim->duration) {
        return true;
      }
    }
  }
  return false;
}

BundleTimingInfo ComputeBundleTiming(const Animation* anim, int64_t evalOffsetFrames,
                                     const BundleChannelSet& chSet) {
  BundleTimingInfo timing = {};
  Frame minKeyTime = *chSet.keyTimes.begin();
  Frame maxKeyTime = *chSet.keyTimes.rbegin();

  // Detect per-bundle keyframe shift when multiple delayed animations were coalesced
  // into a single Animation with duration D, leaving this bundle's keyframes on [D0, D0 + D]
  // where maxKeyTime > anim->duration, OR when LoopMode::Once has no explicit evaluationOffset
  // and keyframes start at minKeyTime > 0 (HTMLAnimationBuilder bakes delayFrames into duration
  // and keyframe times for LoopMode::Once).
  if (minKeyTime > 0 &&
      (maxKeyTime > anim->duration || (anim->loop == LoopMode::Once && evalOffsetFrames == 0))) {
    timing.bundleShiftFrames = minKeyTime;
  }

  timing.effectiveDuration = anim->duration;
  if (timing.bundleShiftFrames > 0 && anim->duration > timing.bundleShiftFrames) {
    timing.effectiveDuration = anim->duration - timing.bundleShiftFrames;
  }
  // A key past the duration is only an interpolation target: the runtime never advances beyond
  // anim->duration, so entering the window at that boundary already yields the interpolated value.
  // Extending the CSS duration to reach such a key would both slow the animation down and change
  // the loop period, so the window stays anim->duration long and the key itself is dropped.

  return timing;
}

void AppendStopTimingFunction(const BundleChannelSet& chSet, Frame t, std::string& decls) {
  auto easeIt = chSet.stopEasings.find(t);
  if (easeIt == chSet.stopEasings.end() ||
      easeIt->second.type == KeyframeInterpolationType::Linear ||
      chSet.mixedEasingTimes.count(t) > 0) {
    return;
  }
  // A hold is a discontinuity, and it is never sampled: `steps(1, end)` stays on the stop itself.
  AppendCssDecl(decls, "animation-timing-function", easeIt->second.toCss());
}

}  // namespace html_animation
}  // namespace pagx
