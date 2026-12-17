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

#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
#include "base/utils/MathUtil.h"
#include "pagx/nodes/Keyframe.h"
#include "pagx/runtime/BezierEasing.h"
#include "pagx/runtime/KeyframeEvaluator.h"
#include "pagx/types/Color.h"
#include "pagx/types/Matrix.h"
#include "pagx/types/Matrix3D.h"
#include "pagx/utils/StringParser.h"

namespace pagx {

class Animation;
class Channel;

namespace html_animation {

using pag::FloatNearlyZero;

// Segment easing descriptor extracted from a Channel at a given keyframe time.
struct SegmentEasing {
  KeyframeInterpolationType type = KeyframeInterpolationType::Linear;
  Point p1 = {0.0f, 0.0f};
  Point p2 = {1.0f, 1.0f};

  // CSS accepts a cubic-bezier only while both x handles stay inside [0, 1]; the runtime solves any
  // curve. Such a segment keeps its two keys and puts the curve into a `linear()` timing function
  // instead of being baked into extra stops.
  bool CssExpressible() const {
    if (type != KeyframeInterpolationType::Bezier) {
      return true;
    }
    return p1.x >= 0.0f && p1.x <= 1.0f && p2.x >= 0.0f && p2.x <= 1.0f;
  }

  // Piecewise-linear progress of a curve CSS cannot express as-is. The samples come from the
  // runtime's own solver, so the shape followed is the one the renderer plays; the keys and their
  // times stay untouched, and the approximation lives in the timing function.
  std::string LinearApproximationCss() const {
    constexpr int SAMPLES = 16;
    std::string css = "linear(0";
    for (int i = 1; i <= SAMPLES; ++i) {
      double input = static_cast<double>(i) / SAMPLES;
      double eased = SolveBezierEasing(p1.x, p1.y, p2.x, p2.y, input);
      css += ", " + CssFloatToString(static_cast<float>(eased)) + " " +
             CssFloatToString(static_cast<float>(input * 100.0)) + "%";
    }
    css += ")";
    return css;
  }

  std::string toCss() const {
    if (type == KeyframeInterpolationType::Hold) {
      return "steps(1, end)";
    }
    if (type == KeyframeInterpolationType::Bezier) {
      if (!CssExpressible()) {
        return LinearApproximationCss();
      }
      return "cubic-bezier(" + CssFloatToString(p1.x) + ", " + CssFloatToString(p1.y) + ", " +
             CssFloatToString(p2.x) + ", " + CssFloatToString(p2.y) + ")";
    }
    if (type == KeyframeInterpolationType::Spring) {
      // CSS has no spring timing function; spring segments are sampled into linear stops before a
      // stop asks for its curve.
      return "linear";
    }
    return "linear";
  }

  bool operator==(const SegmentEasing& other) const {
    if (type != other.type) {
      return false;
    }
    if (type == KeyframeInterpolationType::Bezier) {
      return FloatNearlyZero(p1.x - other.p1.x) && FloatNearlyZero(p1.y - other.p1.y) &&
             FloatNearlyZero(p2.x - other.p2.x) && FloatNearlyZero(p2.y - other.p2.y);
    }
    return true;
  }

  bool operator!=(const SegmentEasing& other) const {
    return !(*this == other);
  }
};

struct SpringSegmentRange {
  // Latest end frame across every segment merged at this start.
  Frame end = 0;
  // Latest end frame among the bounded (non-extending) segments merged at this start. An extending
  // physical spring still samples past this frame when its own settle time reaches further.
  Frame fixedEnd = 0;
  // A physical spring on the last key segment keeps oscillating past the last keyframe until the
  // playable window ends, so its samples run to windowEnd.
  bool extendToWindowEnd = false;
  // Longest settle time in seconds among the extending physical springs merged at this start.
  // Bounded segments contribute only to `fixedEnd`, so their settle time is ignored here. A
  // non-finite or non-positive value keeps the extending spring sampled to the window end.
  double settleSeconds = 0.0;
};

bool IsHoldInterpolation(KeyframeInterpolationType type);

// The curve of the segment that starts at `key`, read the way the runtime reads it: the left key's
// `out` handle and the right key's `in` handle. Shared by the per-stop rule builder and the
// per-channel track builder, so both describe one segment identically.
template <typename T>
SegmentEasing SegmentEasingBetween(const Keyframe<T>& key, const Keyframe<T>& next) {
  SegmentEasing seg = {};
  // Normalize once here, so a `None` segment cannot share a stop with a linear channel as
  // `steps(1, end)` and freeze it.
  seg.type =
      IsHoldInterpolation(key.interpolation) ? KeyframeInterpolationType::Hold : key.interpolation;
  if (seg.type == KeyframeInterpolationType::Spring && !key.spring.isValid()) {
    // A spring declaration that failed validation plays as clamped linear, so no consumer may
    // sample or mark it as a spring.
    seg.type = KeyframeInterpolationType::Linear;
  }
  if (seg.type == KeyframeInterpolationType::Bezier) {
    // The segment's handles are the left key's `out` and the right key's `in`, exactly as the
    // runtime reads them. Borrowing the left key's `in` (which belongs to the previous segment)
    // replaced a legitimately zero handle and bent the second half of a split curve (R15).
    Point outPt = key.bezierOut;
    Point inPt = next.bezierIn;
    if (FloatNearlyZero(outPt.x) && FloatNearlyZero(outPt.y) && FloatNearlyZero(inPt.x) &&
        FloatNearlyZero(inPt.y)) {
      // All-zero handles mean "no curve was authored": tgfx shortcuts that to a straight line
      // between the keys, so the CSS equivalent is the identity bezier, not an ease-in-out.
      outPt = {0.0f, 0.0f};
      inPt = {1.0f, 1.0f};
    }
    seg.p1 = outPt;
    seg.p2 = inPt;
  }
  return seg;
}

struct BundleTimingInfo {
  Frame bundleShiftFrames = 0;
  Frame effectiveDuration = 0;
};

struct BundleChannelSet;

// A stop's timing function drives every property in its rule, so the segment that starts there
// declares its own curve. The shorthand is always linear: a rule that mixes a sampled segment with
// an eased one then neither eases a stop twice nor drops the curve of the segment it did not sample.
// Attached from one place so the opacity-only rule (which returns before the transform/paint half)
// gets it too - it used to return early and lose the hold, so a held value played as a ramp.
void AppendStopTimingFunction(const BundleChannelSet& chSet, Frame t, std::string& decls);

// Timing data extracted from one channel. Kept as one structure so extraction and accumulation
// pass a single value instead of seven parallel outputs.
struct ChannelTimingExtraction {
  std::set<Frame> times = {};
  std::unordered_map<Frame, SegmentEasing> easings = {};
  std::set<Frame> mixed = {};
  std::set<Frame> holdPins = {};
  std::unordered_map<Frame, std::set<Frame>> holdEndsByStart = {};
  std::unordered_map<Frame, Frame> segmentEnds = {};
  std::map<Frame, SpringSegmentRange> springSegments = {};
};

// Merges one spring range into the ordered map at `start`: the latest end wins overall, bounded
// segments extend `fixedEnd`, and extending physical springs set `extendToWindowEnd` with the
// longer settle time. A bounded range's settle time is ignored, and a range that already carries a
// merged `fixedEnd` keeps it.
void MergeSpringSegmentRange(std::map<Frame, SpringSegmentRange>& target, Frame start,
                             const SpringSegmentRange& range);

// Last frame at which a spring segment still responds inside [startKey, end]. An extending
// physical spring stops at its settle time or at the latest bounded segment end, whichever is
// later; a bounded range or a non-finite/non-positive settle time keeps `end`.
Frame SpringActiveEndFrame(const SpringSegmentRange& range, Frame startKey, Frame end,
                           float frameRate);

void ExtractChannelTimesAndEasing(const Channel* ch, ChannelTimingExtraction& out);

// y of the cubic-bezier(x1, y1, x2, y2) timing function at progress x.
double CubicBezierEase(double x1, double y1, double x2, double y2, double x);

/**
 * True when a float channel has a valid spring-interpolated segment.
 */
bool ChannelHasSpringSegment(const Channel* ch);

// True when a channel evaluation at `frame` must suppress a trailing physical spring tail: a Once
// rule freezes on its last key at its window end instead of showing the tail.
bool ShouldSuppressTrailingSpringTail(const BundleChannelSet& chSet, double frame);

int EvalIntChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame, int fallback);

bool EvalBoolChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame, bool fallback);

float EvalFloatChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame,
                       float fallback);

std::string EvalStringChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame,
                              const std::string& fallback);

Color EvalColorChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame,
                       const Color& fallback);

Matrix EvalMatrixChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame,
                         const Matrix& fallback);

Matrix3D EvalMatrix3DChannel(const BundleChannelSet& chSet, const Channel* ch, Frame frame,
                             const Matrix3D& fallback);

void AddBoundedSample(std::set<Frame>& times, Frame t, Frame limit);

// Adds the stop frames that sample every spring segment of `chSet` inside [windowStart, windowEnd].
// The ordered segments share the stop budget deterministically, a trailing physical spring is
// sampled every frame until it settles, and clamping keeps every stop inside the window.
void AddSpringSampleStops(const BundleChannelSet& chSet, Frame windowStart, Frame windowEnd,
                          std::set<Frame>& times, bool* outSampled);

std::vector<Frame> ValueCrossingFrames(const BundleChannelSet& chSet, const Channel* channel,
                                       double v0, double v1, Frame t0, Frame t1, Frame limit);

Frame PausedPoseFrame(const BundleTimingInfo& timing);

Frame EvalFrameFor(const BundleChannelSet& chSet, Frame t);

double EvalFrameForAt(const BundleChannelSet& chSet, double t);

bool AnimationHasKeysPastEnd(const Animation* anim);

BundleTimingInfo ComputeBundleTiming(const Animation* anim, int64_t evalOffsetFrames,
                                     const BundleChannelSet& chSet);

}  // namespace html_animation
}  // namespace pagx
