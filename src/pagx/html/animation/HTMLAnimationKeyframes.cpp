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

#include "pagx/html/animation/HTMLAnimationKeyframes.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <set>
#include <sstream>
#include <string>
#include "base/utils/MathUtil.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/html/animation/HTMLAnimationFilterCss.h"
#include "pagx/html/animation/HTMLAnimationGeometryCss.h"
#include "pagx/html/animation/HTMLAnimationGlyphCss.h"
#include "pagx/html/animation/HTMLAnimationPaintCss.h"
#include "pagx/html/animation/HTMLAnimationScalarTracks.h"
#include "pagx/html/animation/HTMLAnimationTextCss.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/html/animation/HTMLAnimationTransformCss.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Layer.h"

namespace pagx {
namespace html_animation {

namespace {

void AppendDiscreteCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet, Frame t,
                              const float* alphaOverride, bool wantsOpacity, bool wantsStepped,
                              std::string& decls) {
  if (wantsOpacity && chSet.alphaCh != nullptr) {
    // `alphaOverride` carries a value from the original timeline (the left limit of a duplicate
    // key); a paused mount holds its frame, so that override must not outrank it.
    float a = (alphaOverride != nullptr && chSet.pausedFrame < 0)
                  ? *alphaOverride
                  : EvalFloatChannel(chSet.alphaCh, t, 1.0f);
    if (!chSet.fadeVarName.empty()) {
      // The paints read only the fading layers' variables, so the stop publishes this frame's
      // absolute alpha. A ratio against the authored value would divide by zero on a layer that
      // starts fully transparent.
      AppendCssDecl(decls, chSet.fadeVarName, CssFloatToString(a));
    } else {
      AppendCssDecl(decls, "opacity", CssFloatToString(a));
    }
  }
  if (chSet.blendModeCh != nullptr && bundle.primaryHost != nullptr &&
      bundle.primaryHost->nodeType() == NodeType::Layer) {
    auto* host = static_cast<const Layer*>(bundle.primaryHost);
    auto mode = static_cast<BlendMode>(
        EvalIntChannel(chSet.blendModeCh, t, static_cast<int>(host->blendMode)));
    auto css = BlendModeToMixBlendMode(mode);
    AppendCssDecl(decls, "mix-blend-mode", css != nullptr ? css : "normal");
  }
  if (wantsStepped && chSet.visibleCh != nullptr && bundle.primaryHost != nullptr &&
      bundle.primaryHost->nodeType() == NodeType::Layer) {
    bool visible =
        EvalBoolChannel(chSet.visibleCh, t, static_cast<const Layer*>(bundle.primaryHost)->visible);
    AppendCssDecl(decls, "visibility", visible ? "visible" : "hidden");
  }
}

void AppendTrimCssAtFrame(const BundleChannelSet& chSet, Frame t, std::string& decls) {
  if ((chSet.trimEndCh == nullptr && chSet.trimStartCh == nullptr &&
       chSet.trimOffsetCh == nullptr) ||
      chSet.trimTarget == nullptr) {
    return;
  }
  // The visible run is [start, end]; pathLength="1" keeps both in path fractions.
  float start = EvalFloatChannel(chSet.trimStartCh, t, chSet.trimTarget->start);
  float end = EvalFloatChannel(chSet.trimEndCh, t, chSet.trimTarget->end);
  float visibleLength = std::clamp(end - start, 0.0f, 1.0f);
  AppendCssDecl(decls, "stroke-dasharray",
                CssFloatToString(visibleLength) + " " + CssFloatToString(1.0f - visibleLength));
  // The dash pattern starts at the path origin, so the shift places the visible run at `start`.
  // `offset` slides the whole run along the path and is authored in degrees (360 = one lap).
  float offsetFrac = EvalFloatChannel(chSet.trimOffsetCh, t, chSet.trimTarget->offset) / 360.0f;
  if (chSet.trimStartCh != nullptr || chSet.trimOffsetCh != nullptr || !FloatNearlyZero(start) ||
      !FloatNearlyZero(offsetFrac)) {
    AppendCssDecl(decls, "stroke-dashoffset", CssFloatToString(-(start + offsetFrac)));
  }
  // A zero-length dash still paints a dot with round caps. CSS visibility stays visible until
  // the end of a visible-to-hidden transition, so only the empty end frame is suppressed.
  AppendCssDecl(decls, "visibility", visibleLength == 0.0f ? "hidden" : "visible");
}

void AppendPointPathCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                               Frame t, std::string& decls, bool& movesExtent) {
  if (chSet.pointPath == nullptr) {
    return;
  }
  std::string dStr = RebuildAnimatedPathSVGString(chSet.pointPath, chSet.pointX, chSet.pointY, t,
                                                  PathRebuildMatrix(chSet));
  // A contour mask is an outline the host clips to, so its moving geometry becomes a clip path.
  // Any other Path is painted geometry: the runtime moves the shape itself, so the frame rewrites
  // `d` and leaves the element's own clip alone.
  if (bundle.maskPathAsClip) {
    AppendCssDecl(decls, "clip-path", "path(\"" + dStr + "\")");
  } else {
    AppendCssDecl(decls, "d", "path(\"" + dStr + "\")");
    movesExtent = true;
  }
}

std::string EvaluateKeyframeCssDecls(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                                     const std::string& tagName, Frame t, bool& needsZeroOrigin,
                                     bool& movesExtent, const float* alphaOverride,
                                     MatrixAngleState* matrixAngle) {
  std::string decls;
  // A paused mount holds its first frame; every stop evaluates it, so a capture that drives
  // `currentTime` cannot advance the pose either.
  t = EvalFrameFor(chSet, t);
  // `propertyGroups` says which halves of this rule are active. A bundle normally drives both; when
  // opacity and the transform/paint group need different timing functions it is emitted as two rules
  // with disjoint properties, because one stop's timing function covers every property in its rule.
  const bool wantsOpacity = (chSet.propertyGroups & 1) != 0;
  const bool wantsRest = (chSet.propertyGroups & 2) != 0;
  const bool wantsStepped = (chSet.propertyGroups & 4) != 0;
  AppendDiscreteCssAtFrame(bundle, chSet, t, alphaOverride, wantsOpacity, wantsStepped, decls);
  EmitShadowStyleCssAtFrame(bundle, chSet, t, decls);
  EmitTextShapeCssAtFrame(bundle, chSet, t, wantsStepped, decls);
  if (!wantsRest) {
    AppendStopTimingFunction(chSet, t, decls);
    // A stepped rule carries only its discrete property; pose and paint belong to the continuous one.
    return decls;
  }
  EmitTransformCssAtFrame(bundle, chSet, t, decls, needsZeroOrigin, matrixAngle);
  EmitGeometryCssAtFrame(bundle, chSet, tagName, t, decls, needsZeroOrigin, movesExtent);
  AppendTrimCssAtFrame(chSet, t, decls);
  EmitPaintCssAtFrame(chSet, tagName, t, decls);
  EmitTextCssAtFrame(bundle, chSet, t, decls);
  EmitFilterCssAtFrame(bundle, chSet, t, decls);
  EmitFloodColorCssAtFrame(chSet, tagName, t, decls);
  EmitGradientCssAtFrame(chSet, tagName, t, decls);
  AppendPointPathCssAtFrame(bundle, chSet, t, decls, movesExtent);
  // A stop's timing function drives every property in its rule. When the channels behind this rule
  // disagree on the curve the stop is split into linear pieces instead (see the mixedEasingTimes
  // handling in EmitBundleKeyframeStops), so no easing goes here.
  AppendStopTimingFunction(chSet, t, decls);
  return decls;
}

// Index of the first key at `t`, or the key count when the channel has none: a repeated key time is
// read from its first entry, exactly as the runtime approaches the value from the left.
size_t FindFirstKeyAtTime(const TypedChannel<float>& channel, Frame t) {
  const auto& keys = channel.keyframes;
  for (size_t index = 0; index < keys.size(); ++index) {
    if (keys[index].time == t) {
      return index;
    }
  }
  return keys.size();
}

// True when `t` is a repeated alpha key whose first and last values differ: PAGX approaches the
// value from the left, while CSS merges equal-offset stops.
bool PlanDuplicateAlphaBoundary(const BundleChannelSet& chSet, Frame t, Frame windowStart,
                                Frame windowEnd, float& outLeftAlpha) {
  // A paused mount holds one pose: the boundary a future duplicate key would introduce is a jump on
  // the original timeline, and emitting it would let a seek to that instant change the alpha.
  if (chSet.pausedFrame >= 0 || chSet.alphaCh == nullptr ||
      chSet.alphaCh->valueType() != ChannelValueType::Float || t <= windowStart ||
      windowEnd <= windowStart) {
    return false;
  }
  const auto& channel = *static_cast<const TypedChannel<float>*>(chSet.alphaCh);
  const auto& keys = channel.keyframes;
  size_t first = FindFirstKeyAtTime(channel, t);
  if (first >= keys.size()) {
    return false;
  }
  size_t last = first;
  while (last < keys.size() && keys[last].time == t) {
    ++last;
  }
  if (last - first <= 1 || FloatNearlyZero(keys[first].value - keys[last - 1].value)) {
    return false;
  }
  outLeftAlpha = keys[first].value;
  return true;
}

// PAGX uses the first duplicate as the value approached from the left and the last duplicate at t.
// CSS merges equal-offset stops, so one stop just before t preserves the preceding ramp and makes
// the tiny final interval a discrete jump.
void AppendDuplicateAlphaLeftStop(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                                  const std::string& tagName, Frame t,
                                  const std::set<Frame>& stopTimes, const BundleTimingInfo& timing,
                                  float leftAlpha, const MatrixAngleState& matrixAngle,
                                  bool& outNeedsZeroOrigin, bool& outMovesExtent,
                                  std::string& stops) {
  auto previousTime = *std::prev(stopTimes.find(t));
  double delta = std::min(0.01, static_cast<double>(t - previousTime) * 0.25);
  double percent = (static_cast<double>(t - timing.bundleShiftFrames) - delta) * 100.0 /
                   static_cast<double>(timing.effectiveDuration);
  std::ostringstream offset;
  offset << std::fixed << std::setprecision(8) << percent << '%';
  // The helper stop evaluates from a copy of the angle state: only the real stop at `t` continues
  // the main one, so the boundary cannot bend the pose it is splitting.
  MatrixAngleState helperAngle = matrixAngle;
  auto beforeDecls = EvaluateKeyframeCssDecls(bundle, chSet, tagName, t, outNeedsZeroOrigin,
                                              outMovesExtent, &leftAlpha, &helperAngle);
  AppendCssDecl(beforeDecls, "animation-timing-function", "steps(1, end)");
  stops += "  " + offset.str() + " { " + beforeDecls + "; }\n";
}

void AppendEvaluatedStop(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                         const std::string& tagName, Frame t, const BundleTimingInfo& timing,
                         bool& outNeedsZeroOrigin, bool& outMovesExtent,
                         MatrixAngleState& matrixAngle, std::string& stops) {
  std::string decls = EvaluateKeyframeCssDecls(bundle, chSet, tagName, t, outNeedsZeroOrigin,
                                               outMovesExtent, nullptr, &matrixAngle);
  Frame relTime = (t >= timing.bundleShiftFrames) ? (t - timing.bundleShiftFrames) : 0;
  stops += "  " + FormatPercent(relTime, timing.effectiveDuration) + " { " + decls + "; }\n";
}

// Doubles the piece count until the piecewise-linear approximation stays within 0.004 of the curve.
// The easing channel is sampled, so this count decides how far the sampling drifts from the runtime.
int SelectEasingSampleCount(const SegmentEasing& easing) {
  int count = 2;
  for (int candidate = 2; candidate <= 32; candidate *= 2) {
    count = candidate;
    double worst = 0.0;
    for (int i = 1; i < 32; ++i) {
      double u = static_cast<double>(i) / 32.0;
      double x = u * candidate;
      int cell = static_cast<int>(x);
      double frac = x - cell;
      double low = CubicBezierEase(easing.p1.x, easing.p1.y, easing.p2.x, easing.p2.y,
                                   static_cast<double>(cell) / candidate);
      double high = CubicBezierEase(easing.p1.x, easing.p1.y, easing.p2.x, easing.p2.y,
                                    static_cast<double>(cell + 1) / candidate);
      double actual = CubicBezierEase(easing.p1.x, easing.p1.y, easing.p2.x, easing.p2.y, u);
      worst = std::max(worst, std::abs(actual - (low + (high - low) * frac)));
    }
    if (worst <= 0.004) {
      break;
    }
  }
  return count;
}

std::set<Frame> CollectWindowStops(const BundleChannelSet& chSet, const BundleTimingInfo& timing,
                                   bool* outSampled) {
  // PAGX holds the first/last key value outside the key range, whereas CSS synthesizes missing
  // 0%/100% stops from the element's static style. Always emit both boundary stops so the browser
  // holds the key values instead of interpolating from the static style.
  // Keys outside the playback window cannot become CSS stops: a percentage past 100% is invalid,
  // and a key before the window start is unreachable. The boundary stops below already carry the
  // value the runtime shows there, interpolated toward those keys.
  const Frame windowStart = timing.bundleShiftFrames;
  const Frame windowEnd = timing.bundleShiftFrames + timing.effectiveDuration;
  std::set<Frame> stopTimes = {};
  for (Frame t : chSet.keyTimes) {
    if (t >= windowStart && t <= windowEnd) {
      stopTimes.insert(t);
    }
  }
  // A hold that shares its rule with an interpolating channel is pinned at its last held frame, so
  // the rule can keep the other channel's curve and the jump happens inside the final frame.
  for (Frame pin : chSet.holdPinTimes) {
    if (pin > windowStart && pin <= windowEnd) {
      stopTimes.insert(pin);
    }
  }
  stopTimes.insert(windowStart);
  stopTimes.insert(windowEnd);
  if (!chSet.mixedEasingTimes.empty() && windowEnd > windowStart) {
    // Two channels in this rule want different curves (say opacity eased and a translation linear).
    // A CSS stop carries one timing function for every property in the rule, so the whole window is
    // rewritten as evenly spaced linear pieces: the eased channel is sampled, the linear ones stay
    // exact. Key times inside the window remain stops, they just carry no easing of their own.
    // Each conflicting segment is subdivided on its own span. Dividing the whole window instead
    // gave a 10-frame eased move inside a 6000-frame timeline no interior stop at all, so that
    // segment played linearly while the rest of the rule was sampled evenly.
    for (Frame mixed : chSet.mixedEasingTimes) {
      auto easeIt = chSet.stopEasings.find(mixed);
      if (easeIt == chSet.stopEasings.end() ||
          easeIt->second.type != KeyframeInterpolationType::Bezier) {
        continue;
      }
      const SegmentEasing& easing = easeIt->second;
      if (outSampled != nullptr) {
        *outSampled = true;
      }
      const int count = SelectEasingSampleCount(easing);
      // Sample the curve across its own segment. Another channel's key inside that segment only
      // adds a stop; it does not end the curve (a linear `y` key at frame 10 used to cut the `x`
      // Bezier that runs to frame 60, leaving the rest of the move linear).
      auto endIt = chSet.easingSegmentEnds.find(mixed);
      Frame ownerEnd = endIt != chSet.easingSegmentEnds.end() ? endIt->second : windowEnd;
      Frame segmentEnd = std::min(ownerEnd, windowEnd);
      if (segmentEnd <= mixed) {
        continue;
      }
      Frame span = segmentEnd - mixed;
      for (int k = 1; k < count; ++k) {
        stopTimes.insert(mixed +
                         static_cast<Frame>(std::llround(static_cast<double>(span) * k / count)));
      }
    }
  }
  return stopTimes;
}

}  // namespace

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

std::string EmitBundleKeyframeStops(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                                    const BundleTimingInfo& timing, const std::string& tagName,
                                    bool& outNeedsZeroOrigin, bool& outMovesExtent,
                                    bool* outSampled) {
  if (chSet.rangeGlyph != nullptr) {
    if (chSet.rangeGlyph->fromModifier) {
      return EmitModifierGlyphStops(chSet, timing, outSampled);
    }
    return EmitRangeSelectorGlyphStops(chSet, timing);
  }
  std::string stops = {};
  const std::set<Frame> stopTimes = CollectWindowStops(chSet, timing, outSampled);
  // The stops are written in time order, so one state keeps a matrix channel's angle continuous
  // across them (see FormatDecomposedMatrixCss).
  MatrixAngleState matrixAngle = {};
  for (Frame t : stopTimes) {
    float leftAlpha = 0.0f;
    if (PlanDuplicateAlphaBoundary(chSet, t, timing.bundleShiftFrames,
                                   timing.bundleShiftFrames + timing.effectiveDuration,
                                   leftAlpha)) {
      AppendDuplicateAlphaLeftStop(bundle, chSet, tagName, t, stopTimes, timing, leftAlpha,
                                   matrixAngle, outNeedsZeroOrigin, outMovesExtent, stops);
    }
    AppendEvaluatedStop(bundle, chSet, tagName, t, timing, outNeedsZeroOrigin, outMovesExtent,
                        matrixAngle, stops);
  }
  return stops;
}

bool StopsDeclareSomething(const std::string& stops) {
  size_t pos = 0;
  while ((pos = stops.find("{ ", pos)) != std::string::npos) {
    pos += 2;
    if (pos < stops.size() && stops[pos] != ';') {
      return true;
    }
  }
  return false;
}

}  // namespace html_animation
}  // namespace pagx
