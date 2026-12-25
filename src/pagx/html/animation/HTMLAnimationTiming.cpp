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
#include <cstdint>
#include "pagx/animation/ChannelInternal.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/utils/FrameRate.h"

namespace pagx {
namespace html_animation {

// The runtime reads `None` and `Hold` the same way: the value jumps at the next key.
bool IsHoldInterpolation(KeyframeInterpolationType type) {
  return type == KeyframeInterpolationType::Hold || type == KeyframeInterpolationType::None;
}

namespace {

// Records one segment's easing at `time` and keeps the representative with the highest priority:
// Bezier > Spring > Linear. A hold beside an interpolating channel keeps the existing pin logic.
void RecordSegmentEasing(ChannelTimingExtraction& out, Frame time, Frame segmentEnd,
                         const SegmentEasing& seg) {
  auto it = out.easings.find(time);
  if (it == out.easings.end()) {
    out.easings[time] = seg;
    out.segmentEnds[time] = segmentEnd;
    return;
  }
  const SegmentEasing& existing = it->second;
  auto endIt = out.segmentEnds.find(time);
  const Frame existingEnd = endIt != out.segmentEnds.end() ? endIt->second : segmentEnd;
  bool curveConflict = existing != seg && existing.type != KeyframeInterpolationType::Hold &&
                       seg.type != KeyframeInterpolationType::Hold;
  if (curveConflict) {
    // Two channels disagree on this segment.
    out.mixed.insert(time);
  }
  // A hold beside an interpolating channel cannot stay a step: one stop's timing function covers
  // every property in the rule, so `steps(1, end)` would freeze the other channel. Record the
  // conflict so the emitter can pin the held value with an extra stop instead.
  bool holdVsOther = (existing.type == KeyframeInterpolationType::Hold) !=
                     (seg.type == KeyframeInterpolationType::Hold);
  auto holdEnds = out.holdEndsByStart.find(time);
  bool pinable = holdEnds != out.holdEndsByStart.end();
  if (holdVsOther && pinable) {
    for (Frame end : holdEnds->second) {
      if (end - 1 > time) {
        out.holdPins.insert(end - 1);
      }
    }
    if (seg.type != KeyframeInterpolationType::Hold) {
      out.easings[time] = seg;
      out.segmentEnds[time] = segmentEnd;
    }
    return;
  }
  if (existing.type == KeyframeInterpolationType::Hold ||
      seg.type == KeyframeInterpolationType::Hold) {
    return;
  }
  const int existingRank = existing.type == KeyframeInterpolationType::Bezier
                               ? 2
                               : (existing.type == KeyframeInterpolationType::Spring ? 1 : 0);
  const int segRank = seg.type == KeyframeInterpolationType::Bezier
                          ? 2
                          : (seg.type == KeyframeInterpolationType::Spring ? 1 : 0);
  if (segRank > existingRank) {
    out.easings[time] = seg;
    out.segmentEnds[time] = segmentEnd;
    return;
  }
  if (segRank == existingRank && segmentEnd > existingEnd) {
    if (seg.type == KeyframeInterpolationType::Bezier) {
      out.easings[time] = seg;
    }
    out.segmentEnds[time] = segmentEnd;
  }
}

template <typename T>
void CollectKeyframeTimesAndEasing(const std::vector<Keyframe<T>>& keys,
                                   ChannelTimingExtraction& out) {
  for (size_t i = 0; i < keys.size(); ++i) {
    const auto& k = keys[i];
    out.times.insert(k.time);
    if (i + 1 < keys.size()) {
      const Frame nextTime = keys[i + 1].time;
      SegmentEasing seg = SegmentEasingBetween(k, keys[i + 1]);
      if (seg.type == KeyframeInterpolationType::Spring) {
        // Spring easing has no CSS timing function, so the stop at the segment start must be
        // sampled into linear pieces instead of carrying a curve of its own.
        out.mixed.insert(k.time);
        SpringSegmentRange range = {};
        range.end = nextTime;
        range.extendToWindowEnd =
            (i + 1 == keys.size() - 1) && k.spring.model == SpringEasingModel::PhysicalV1;
        std::optional<double> settle = EvaluateSpringSettleDurationSeconds(k.spring);
        if (settle.has_value()) {
          range.settleSeconds = *settle;
        }
        MergeSpringSegmentRange(out.springSegments, k.time, range);
      }
      if (seg.type == KeyframeInterpolationType::Hold) {
        out.holdEndsByStart[k.time].insert(nextTime);
      }

      // A CSS stop's timing function drives every property in the rule, so two channels with
      // different curves on the same segment cannot share one stop: remember the time and split the
      // segment into linear sub-stops instead (see EmitBundleKeyframeStops). Spring segments also
      // mark their start here so no timing function is attached while their samples are emitted.
      RecordSegmentEasing(out, k.time, nextTime, seg);
    }
  }
}

}  // namespace

void ExtractChannelTimesAndEasing(const Channel* ch, ChannelTimingExtraction& out) {
  if (ch == nullptr) {
    return;
  }
  switch (ch->valueType()) {
    case ChannelValueType::Float:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<float>*>(ch)->keyframes, out);
      break;
    case ChannelValueType::Color:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<Color>*>(ch)->keyframes, out);
      break;
    case ChannelValueType::Matrix:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<Matrix>*>(ch)->keyframes, out);
      break;
    case ChannelValueType::Bool:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<bool>*>(ch)->keyframes, out);
      break;
    case ChannelValueType::Int:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<int>*>(ch)->keyframes, out);
      break;
    case ChannelValueType::String:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<std::string>*>(ch)->keyframes,
                                    out);
      break;
    case ChannelValueType::ImageRef:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<ImageRef>*>(ch)->keyframes, out);
      break;
    case ChannelValueType::Matrix3D:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<Matrix3D>*>(ch)->keyframes, out);
      break;
    case ChannelValueType::PAGImage:
      // An image reference has no CSS animation channel.
      break;
  }
}

void MergeSpringSegmentRange(std::map<Frame, SpringSegmentRange>& target, Frame start,
                             const SpringSegmentRange& range) {
  // Bounded segments contribute only to `fixedEnd` and never to `settleSeconds`; an already merged
  // range keeps its own `fixedEnd` when it extends.
  const Frame rangeFixedEnd = range.extendToWindowEnd ? range.fixedEnd : range.end;
  const double rangeSettle = range.extendToWindowEnd ? range.settleSeconds : 0.0;
  auto it = target.find(start);
  if (it == target.end()) {
    SpringSegmentRange merged = {};
    merged.end = range.end;
    merged.fixedEnd = rangeFixedEnd;
    merged.extendToWindowEnd = range.extendToWindowEnd;
    merged.settleSeconds = rangeSettle;
    target[start] = merged;
    return;
  }
  SpringSegmentRange& existing = it->second;
  existing.end = std::max(existing.end, range.end);
  existing.fixedEnd = std::max(existing.fixedEnd, rangeFixedEnd);
  if (range.extendToWindowEnd) {
    existing.extendToWindowEnd = true;
    existing.settleSeconds = std::max(existing.settleSeconds, rangeSettle);
  }
}

Frame SpringActiveEndFrame(const SpringSegmentRange& range, Frame startKey, Frame end,
                           float frameRate) {
  if (end <= startKey || !range.extendToWindowEnd) {
    return end;
  }
  if (!std::isfinite(range.settleSeconds) || range.settleSeconds <= 0.0) {
    return end;
  }
  const double rate = static_cast<double>(NormalizeFrameRate(frameRate));
  const double settleFrames = std::ceil(range.settleSeconds * rate);
  const double span = static_cast<double>(end - startKey);
  const Frame settleEnd = std::isfinite(settleFrames) && settleFrames < span
                              ? startKey + static_cast<Frame>(std::max(0.0, settleFrames))
                              : end;
  return std::clamp(std::max(range.fixedEnd, settleEnd), startKey, end);
}

bool ChannelHasSpringSegment(const Channel* ch) {
  if (ch == nullptr || ch->valueType() != ChannelValueType::Float) {
    return false;
  }
  for (const auto& key : static_cast<const TypedChannel<float>*>(ch)->keyframes) {
    if (key.interpolation == KeyframeInterpolationType::Spring && key.spring.isValid()) {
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

KeyValue EvaluateChannelAtFrame(const Channel* ch, Frame frame, float frameRate,
                                bool includeTrailingSpringTail) {
  return detail::EvaluateChannelAtFrame(ch, frame, frameRate, includeTrailingSpringTail);
}

bool IncludesSpringTail(const BundleChannelSet& chSet, Frame frame) {
  return !ShouldSuppressTrailingSpringTail(chSet, static_cast<double>(frame));
}

}  // namespace

bool ShouldSuppressTrailingSpringTail(const BundleChannelSet& chSet, double frame) {
  return chSet.suppressTrailingSpringTailAtEnd &&
         frame >= static_cast<double>(chSet.trailingSpringTailWindowEnd);
}

int EvalIntChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame, int fallback) {
  if (ch == nullptr || ch->valueType() != ChannelValueType::Int) {
    return fallback;
  }
  KeyValue value =
      EvaluateChannelAtFrame(ch, frame, chSet.frameRate, IncludesSpringTail(chSet, frame));
  const auto* v = std::get_if<int>(&value);
  return v != nullptr ? *v : fallback;
}

bool EvalBoolChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame, bool fallback) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue value =
      EvaluateChannelAtFrame(ch, frame, chSet.frameRate, IncludesSpringTail(chSet, frame));
  const auto* result = std::get_if<bool>(&value);
  return result != nullptr ? *result : fallback;
}

float EvalFloatChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame,
                       float fallback) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv =
      EvaluateChannelAtFrame(ch, frame, chSet.frameRate, IncludesSpringTail(chSet, frame));
  const auto* v = std::get_if<float>(&kv);
  return v != nullptr ? *v : fallback;
}

std::string EvalStringChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame,
                              const std::string& fallback) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv =
      EvaluateChannelAtFrame(ch, frame, chSet.frameRate, IncludesSpringTail(chSet, frame));
  const auto* v = std::get_if<std::string>(&kv);
  return v != nullptr ? *v : fallback;
}

Color EvalColorChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame,
                       const Color& fallback) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv =
      EvaluateChannelAtFrame(ch, frame, chSet.frameRate, IncludesSpringTail(chSet, frame));
  const auto* v = std::get_if<Color>(&kv);
  return v != nullptr ? *v : fallback;
}

Matrix EvalMatrixChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame,
                         const Matrix& fallback) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv =
      EvaluateChannelAtFrame(ch, frame, chSet.frameRate, IncludesSpringTail(chSet, frame));
  const auto* v = std::get_if<Matrix>(&kv);
  return v != nullptr ? *v : fallback;
}

Matrix3D EvalMatrix3DChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame,
                             const Matrix3D& fallback) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv =
      EvaluateChannelAtFrame(ch, frame, chSet.frameRate, IncludesSpringTail(chSet, frame));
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

struct SpringSamplingSpan {
  Frame start = 0;
  Frame activeEnd = 0;
  Frame end = 0;
};

// Appends `count` frames evenly spaced across [from, to], always keeping both endpoints when
// `count` allows for them. The span is bounded by the bundle budget before calling, so the loop
// below never walks an unbounded range.
void AppendUniformSpringFrames(std::vector<Frame>& frames, Frame from, Frame to, size_t count) {
  if (count == 0 || to < from) {
    return;
  }
  if (count == 1) {
    frames.push_back(to);
    return;
  }
  const Frame span = to - from;
  if (static_cast<uint64_t>(span) <= static_cast<uint64_t>(count - 1)) {
    for (Frame t = from; t <= to; ++t) {
      frames.push_back(t);
    }
    return;
  }
  for (size_t index = 0; index < count; ++index) {
    const double ratio = static_cast<double>(index) / static_cast<double>(count - 1);
    frames.push_back(from + static_cast<Frame>(std::llround(static_cast<double>(span) * ratio)));
  }
}

}  // namespace

void AddSpringSampleStops(const BundleChannelSet& chSet, Frame windowStart, Frame windowEnd,
                          std::set<Frame>& times, bool* outSampled) {
  // A paused mount evaluates every stop at the same frame, so its boundary stops already hold the
  // pose and per-frame spring samples would only repeat the same value.
  if (chSet.pausedFrame >= 0 || chSet.springSegments.empty() || windowEnd <= windowStart) {
    return;
  }
  std::vector<SpringSamplingSpan> spans = {};
  for (const auto& entry : chSet.springSegments) {
    const SpringSegmentRange& range = entry.second;
    const Frame rangeEnd = range.extendToWindowEnd ? windowEnd : range.end;
    const Frame start = std::max(entry.first, windowStart);
    const Frame end = std::min(rangeEnd, windowEnd);
    if (end <= start) {
      continue;
    }
    Frame activeEnd = SpringActiveEndFrame(range, entry.first, end, chSet.frameRate);
    activeEnd = std::clamp(activeEnd, start, end);
    SpringSamplingSpan span = {};
    span.start = start;
    span.activeEnd = activeEnd;
    span.end = end;
    spans.push_back(span);
  }
  if (spans.empty() || times.size() >= MAX_BUNDLE_STOPS) {
    return;
  }
  const size_t count = spans.size();
  const size_t available = MAX_BUNDLE_STOPS - times.size();
  std::vector<size_t> desired(count, 0);
  for (size_t i = 0; i < count; ++i) {
    const Frame activeFrames = spans[i].activeEnd - spans[i].start + 1;
    const Frame tailFrame = spans[i].end > spans[i].activeEnd ? 1 : 0;
    desired[i] = static_cast<size_t>(std::min<Frame>(activeFrames + tailFrame, MAX_BUNDLE_STOPS));
  }
  // Every span gets an equal base share first, then the leftover water-fills the longer spans, so
  // an early long segment can never starve the segments after it.
  std::vector<size_t> allocation(count, 0);
  size_t remaining = available;
  for (size_t i = 0; i < count; ++i) {
    const size_t base = available / count + (i < available % count ? 1 : 0);
    const size_t take = std::min(base, desired[i]);
    allocation[i] = take;
    remaining -= take;
  }
  while (remaining > 0) {
    size_t open = 0;
    for (size_t i = 0; i < count; ++i) {
      if (allocation[i] < desired[i]) {
        ++open;
      }
    }
    if (open == 0) {
      break;
    }
    const size_t share = std::max<size_t>(1, remaining / open);
    bool progressed = false;
    for (size_t i = 0; i < count && remaining > 0; ++i) {
      if (allocation[i] >= desired[i]) {
        continue;
      }
      const size_t take = std::min(share, std::min(desired[i] - allocation[i], remaining));
      allocation[i] += take;
      remaining -= take;
      progressed = true;
    }
    if (!progressed) {
      break;
    }
  }
  for (size_t i = 0; i < count; ++i) {
    if (allocation[i] == 0) {
      continue;
    }
    std::vector<Frame> frames = {};
    const SpringSamplingSpan& span = spans[i];
    if (outSampled != nullptr && span.end - span.start > 1) {
      *outSampled = true;
    }
    if (span.activeEnd < span.end) {
      // Once the spring settles the value is constant, so only the settle endpoint and the window
      // end survive the converged tail.
      if (allocation[i] == 1) {
        frames.push_back(span.activeEnd);
      } else {
        frames.push_back(span.end);
        AppendUniformSpringFrames(frames, span.start, span.activeEnd, allocation[i] - 1);
      }
    } else {
      AppendUniformSpringFrames(frames, span.start, span.end, allocation[i]);
    }
    for (Frame frame : frames) {
      AddBoundedSample(times, frame, windowEnd);
    }
  }
}

namespace {

bool PassesValueBoundary(const BundleChannelSet& chSet, const Channel* channel, Frame frame,
                         double boundary, bool ascending, float fallback) {
  const double value = EvalFloatChannel(chSet, channel, frame, fallback);
  return ascending ? value >= boundary : value <= boundary;
}

}  // namespace

// Frames where a linear segment passes an integer value, clipped to the playable window.
// The enumeration runs over value boundaries, and those crossings are NOT ordered in time when the
// value descends: iterating 4,5,…,9 on a 10->3 segment yields 102,85,68,51,34,17, so treating the
// first out-of-window crossing as "every later one is out too" dropped all the reachable switches
//. The band is clipped to the values the segment actually reaches inside the window, and a
// probe budget keeps an absurd range from guessing.
std::vector<Frame> ValueCrossingFrames(const BundleChannelSet& chSet, const Channel* channel,
                                       double v0, double v1, Frame t0, Frame t1, Frame limit) {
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
    reachableValue = EvalFloatChannel(chSet, channel, windowEnd, static_cast<float>(v0));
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
    if (high < low ||
        !PassesValueBoundary(chSet, channel, high, boundary, ascending, static_cast<float>(v0))) {
      continue;
    }
    while (low < high) {
      const Frame mid = low + (high - low) / 2;
      if (PassesValueBoundary(chSet, channel, mid, boundary, ascending, static_cast<float>(v0))) {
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
      ChannelTimingExtraction extracted = {};
      ExtractChannelTimesAndEasing(ch, extracted);
      if (!extracted.times.empty() && *extracted.times.rbegin() > anim->duration) {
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
