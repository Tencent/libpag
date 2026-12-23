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

#include "pagx/html/animation/HTMLAnimationGlyphCss.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>
#include "base/utils/MathUtil.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/html/animation/HTMLAnimationRangeSelector.h"
#include "pagx/html/animation/HTMLAnimationScalarTracks.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/utils/ColorSpaceUtils.h"
#include "pagx/utils/StringParser.h"

namespace pagx {
namespace html_animation {

// The glyph's style for one factor value. The function list depends only on which modifier
// properties are set, never on the factor, and every argument is linear in the factor, so CSS
// interpolates exactly what the runtime does and the easing is the only curve to reproduce.
std::string RangeGlyphDecls(const RangeSelectorGlyph& glyph, double factor) {
  const TextModifier* modifier = glyph.modifier;
  float f = static_cast<float>(factor);
  std::string transform = "translate(" + CssFloatToString(glyph.glyphX) + "px, " +
                          CssFloatToString(glyph.glyphY) + "px)";
  if (!FloatNearlyZero(modifier->position.x) || !FloatNearlyZero(modifier->position.y)) {
    transform += " translate(" + CssFloatToString(modifier->position.x * f) + "px, " +
                 CssFloatToString(modifier->position.y * f) + "px)";
  }
  bool hasRotation = !FloatNearlyZero(modifier->rotation);
  bool hasScale =
      !FloatNearlyZero(modifier->scale.x - 1.0f) || !FloatNearlyZero(modifier->scale.y - 1.0f);
  bool hasSkew = !FloatNearlyZero(modifier->skew);
  if (hasRotation || hasScale || hasSkew) {
    float pivotX = glyph.pivotX + modifier->anchor.x * f;
    float pivotY = modifier->anchor.y * f;
    transform +=
        " translate(" + CssFloatToString(pivotX) + "px, " + CssFloatToString(pivotY) + "px)";
    if (hasRotation) {
      transform += " rotate(" + CssFloatToString(modifier->rotation * f) + "deg)";
    }
    if (hasScale) {
      transform += " scale(" + CssFloatToString(1.0f + (modifier->scale.x - 1.0f) * f) + ", " +
                   CssFloatToString(1.0f + (modifier->scale.y - 1.0f) * f) + ")";
    }
    if (hasSkew) {
      // Both rotations are always emitted, even at axis 0: a keyframe list whose functions differ
      // between stops cannot be interpolated per function, so Chromium decomposes the matrices and
      // blends the axis rotation linearly instead of the authored R(-a)*K*R(a), which drifts mid-ramp. An
      // identity rotation costs nothing when the axis is 0.
      transform += " rotate(" + CssFloatToString(-modifier->skewAxis) + "deg)";
      transform += " skewX(" + CssFloatToString(-modifier->skew * f) + "deg)";
      transform += " rotate(" + CssFloatToString(modifier->skewAxis) + "deg)";
    }
    transform +=
        " translate(" + CssFloatToString(-pivotX) + "px, " + CssFloatToString(-pivotY) + "px)";
  }
  std::string decls = {};
  AppendCssDecl(decls, "transform", transform);
  if (modifier->alpha < 1.0f) {
    // The runtime scales the alpha by |factor| and never past the range it started from.
    float opacity = std::clamp(1.0f + (modifier->alpha - 1.0f) * std::abs(f), 0.0f, 1.0f);
    AppendCssDecl(decls, "opacity", CssFloatToString(opacity));
  }
  return decls;
}

namespace {

// A selector channel moves the range edges every frame, so the glyph factor is not one easing per
// key segment: the frame samples it and writes the timing per stop instead.
bool IsSelectorDriven(const BundleChannelSet& chSet) {
  return chSet.rangeGlyph != nullptr &&
         (chSet.rangeStartCh != nullptr || chSet.rangeEndCh != nullptr ||
          chSet.rangeOffsetCh != nullptr || chSet.rangeEaseInCh != nullptr ||
          chSet.rangeEaseOutCh != nullptr || chSet.rangeWeightCh != nullptr);
}

// One glyph's modifier values at one frame.
struct ModifierValues {
  float factor = 0.0f;
  float absFactor = 0.0f;
  float posX = 0.0f;
  float posY = 0.0f;
  float rotation = 0.0f;
  float scaleX = 1.0f;
  float scaleY = 1.0f;
  float skew = 0.0f;
  float skewAxis = 0.0f;
  float anchorX = 0.0f;
  float anchorY = 0.0f;
  float alpha = 0.0f;
};

// The static writer baked `modifier value * selector factor` per glyph, where the factor is the
// selector's value at the authored state. An animated selector changes that factor every frame, so
// re-derive it here whenever the glyph carries its selector - not only on the composed path. With no
// range channel bound the evaluation falls back to the selector's own attributes and returns the
// same factor the static writer used.
ModifierValues ResolveModifierValues(const RangeSelectorGlyph& glyph, const BundleChannelSet& chSet,
                                     Frame t) {
  const TextModifier* modifier = glyph.modifier;
  ModifierValues values = {};
  values.factor = glyph.factor;
  if (glyph.selector != nullptr) {
    const auto* selector = glyph.selector;
    values.factor = ComputeRangeSelectorFactor(
        selector, glyph.glyphIndex, glyph.totalGlyphs,
        EvalFloatChannel(chSet, chSet.rangeStartCh, t, selector->start),
        EvalFloatChannel(chSet, chSet.rangeEndCh, t, selector->end),
        EvalFloatChannel(chSet, chSet.rangeOffsetCh, t, selector->offset),
        EvalFloatChannel(chSet, chSet.rangeEaseInCh, t, selector->easeIn),
        EvalFloatChannel(chSet, chSet.rangeEaseOutCh, t, selector->easeOut),
        EvalFloatChannel(chSet, chSet.rangeWeightCh, t, selector->weight));
  }
  values.absFactor = std::abs(values.factor);
  values.posX = EvalFloatChannel(chSet, chSet.modPosXCh, t, modifier->position.x);
  values.posY = EvalFloatChannel(chSet, chSet.modPosYCh, t, modifier->position.y);
  values.rotation = EvalFloatChannel(chSet, chSet.modRotationCh, t, modifier->rotation);
  values.scaleX = EvalFloatChannel(chSet, chSet.modScaleXCh, t, modifier->scale.x);
  values.scaleY = EvalFloatChannel(chSet, chSet.modScaleYCh, t, modifier->scale.y);
  values.skew = EvalFloatChannel(chSet, chSet.modSkewCh, t, modifier->skew);
  values.skewAxis = EvalFloatChannel(chSet, chSet.modSkewAxisCh, t, modifier->skewAxis);
  values.anchorX = EvalFloatChannel(chSet, chSet.modAnchorXCh, t, modifier->anchor.x);
  values.anchorY = EvalFloatChannel(chSet, chSet.modAnchorYCh, t, modifier->anchor.y);
  values.alpha = EvalFloatChannel(chSet, chSet.modAlphaCh, t, modifier->alpha);
  return values;
}

// Whether a function appears depends on the channels that drive it and on the authored values, never
// on this frame's value: a list that changes between stops makes the browser decompose the matrices
// instead of interpolating each function, which drifts the pivot (a rotation starting at 0 used to
// lose its rotate() at the 0% stop).
std::string BuildModifierTransform(const RangeSelectorGlyph& glyph, const BundleChannelSet& chSet,
                                   const ModifierValues& values) {
  const TextModifier* modifier = glyph.modifier;
  float f = values.factor;
  float absF = values.absFactor;
  std::string transform = "translate(" + CssFloatToString(glyph.glyphX) + "px, " +
                          CssFloatToString(glyph.glyphY) + "px)";
  bool hasPosition = chSet.modPosXCh != nullptr || chSet.modPosYCh != nullptr ||
                     !FloatNearlyZero(modifier->position.x * f) ||
                     !FloatNearlyZero(modifier->position.y * f);
  if (hasPosition) {
    transform += " translate(" + CssFloatToString(values.posX * f) + "px, " +
                 CssFloatToString(values.posY * f) + "px)";
  }
  bool hasRotation = chSet.modRotationCh != nullptr || !FloatNearlyZero(modifier->rotation);
  bool hasScale = chSet.modScaleXCh != nullptr || chSet.modScaleYCh != nullptr ||
                  !FloatNearlyZero(modifier->scale.x - 1.0f) ||
                  !FloatNearlyZero(modifier->scale.y - 1.0f);
  bool hasSkew = chSet.modSkewCh != nullptr || !FloatNearlyZero(modifier->skew);
  if (hasRotation || hasScale || hasSkew) {
    float pivotX = glyph.pivotX + values.anchorX * absF;
    float pivotY = values.anchorY * absF;
    transform +=
        " translate(" + CssFloatToString(pivotX) + "px, " + CssFloatToString(pivotY) + "px)";
    if (hasRotation) {
      transform += " rotate(" + CssFloatToString(values.rotation * f) + "deg)";
    }
    if (hasScale) {
      transform += " scale(" + CssFloatToString(1.0f + (values.scaleX - 1.0f) * absF) + ", " +
                   CssFloatToString(1.0f + (values.scaleY - 1.0f) * absF) + ")";
    }
    if (hasSkew) {
      // Keep the function list identical at every stop: a keyframe list whose functions differ
      // between stops cannot be interpolated per function, so Chromium decomposes the matrices and
      // blends the axis rotation linearly instead of the authored R(-a)*K*R(a), which drifts
      // mid-ramp. An identity rotation costs nothing when the axis is 0.
      transform += " rotate(" + CssFloatToString(-values.skewAxis) + "deg)";
      transform += " skewX(" + CssFloatToString(-values.skew * absF) + "deg)";
      transform += " rotate(" + CssFloatToString(values.skewAxis) + "deg)";
    }
    transform +=
        " translate(" + CssFloatToString(-pivotX) + "px, " + CssFloatToString(-pivotY) + "px)";
  }
  return transform;
}

// An HTML span paints its text with `color`, an SVG <text> with `fill`.
void AppendGlyphFill(std::string& decls, const RangeSelectorGlyph& glyph,
                     const BundleChannelSet& chSet, Frame t, float absF) {
  const TextModifier* modifier = glyph.modifier;
  if (chSet.modFillColorCh == nullptr &&
      !(modifier->fillColor.has_value() && (glyph.composed || glyph.selector != nullptr))) {
    return;
  }
  Color tint =
      EvalColorChannel(chSet, chSet.modFillColorCh, t, modifier->fillColor.value_or(Color()));
  // The static writer blends the modifier colour into the text's own fill by the glyph factor and
  // paints the untouched base colour at factor 0. Mirror both branches with this frame's factor:
  // painting the modifier colour at factor 0 would tint a glyph the modifier does not reach.
  Color painted = glyph.hasBaseFillColor ? LerpColor(glyph.baseFillColor, tint, absF) : tint;
  if (glyph.htmlSpan) {
    AppendCssDecl(decls, "color", ColorToRGBA(painted));
  } else {
    AppendCssDecl(decls, "fill", ColorToSVGHex(painted));
  }
}

// A modifier only modulates a stroke the text already has: without a Stroke painter the runtime
// draws nothing, so emitting one here would invent an outline. Width and colour are independent
// channels: a modifier that only animates the width still has to reach the span, and one that only
// animates the colour keeps the glyph's own width.
void AppendSpanStroke(std::string& decls, const RangeSelectorGlyph& glyph,
                      const BundleChannelSet& chSet, Frame t, float absF) {
  const TextModifier* modifier = glyph.modifier;
  if (!((chSet.modStrokeColorCh != nullptr || chSet.modStrokeWidthCh != nullptr) &&
        glyph.hasBaseStrokeWidth)) {
    return;
  }
  // Mirror the SVG outlet: the modifier is mixed in by the selector factor, so a glyph the selector
  // no longer reaches keeps its own outline instead of inheriting the modifier's colour or a zero
  // width.
  Color strokeColor = glyph.baseStrokeColor;
  if (chSet.modStrokeColorCh != nullptr) {
    Color tint = EvalColorChannel(chSet, chSet.modStrokeColorCh, t,
                                  modifier->strokeColor.value_or(glyph.baseStrokeColor));
    strokeColor = (glyph.hasBaseStrokeColor && absF > 0.0f)
                      ? LerpColor(glyph.baseStrokeColor, tint, absF)
                      : tint;
  }
  float width = EvalFloatChannel(chSet, chSet.modStrokeWidthCh, t, glyph.baseStrokeWidth);
  width = glyph.baseStrokeWidth + (width - glyph.baseStrokeWidth) * absF;
  // `-webkit-text-stroke` takes a single colour, so the painter's own alpha has to ride in it: the
  // static tag uses `ColorToRGBA(colour, stroke->alpha)` for the same reason.
  if (width > 0.0f) {
    AppendCssDecl(
        decls, "-webkit-text-stroke",
        CssFloatToString(width) + "px " + ColorToRGBA(strokeColor, glyph.baseStrokeAlpha));
  }
}

void AppendSvgStroke(std::string& decls, const RangeSelectorGlyph& glyph,
                     const BundleChannelSet& chSet, Frame t, float absF) {
  const TextModifier* modifier = glyph.modifier;
  if (chSet.modStrokeColorCh != nullptr && glyph.hasBaseStrokeColor) {
    Color tint =
        EvalColorChannel(chSet, chSet.modStrokeColorCh, t, modifier->strokeColor.value_or(Color()));
    // The glyph keeps its own outline and the modifier colour is mixed in by the selector factor:
    // scaling the alpha instead measured 0.917 against 0.971 for the mix.
    Color painted = (glyph.hasBaseStrokeColor && absF > 0.0f)
                        ? LerpColor(glyph.baseStrokeColor, tint, absF)
                        : tint;
    AppendCssDecl(decls, "stroke", ColorToSVGHex(painted));
  }
  if (chSet.modStrokeWidthCh != nullptr && glyph.hasBaseStrokeWidth) {
    float width =
        EvalFloatChannel(chSet, chSet.modStrokeWidthCh, t, modifier->strokeWidth.value_or(0.0f));
    // Same mix, against the text's own stroke width rather than zero.
    width = glyph.baseStrokeWidth + (width - glyph.baseStrokeWidth) * absF;
    // A negative width is not a valid CSS length: the declaration would be dropped and the tag's
    // authored width would paint an outline the runtime does not draw.
    AppendCssDecl(decls, "stroke-width", CssFloatToString(std::max(width, 0.0f)) + "px");
  }
}

// An animated modifier alpha owns the glyph's opacity for the whole rule, so the stop has to say `1`
// as well: omitting it at 1 left the attribute's authored base showing through.
void AppendGlyphOpacity(std::string& decls, const RangeSelectorGlyph& glyph,
                        const BundleChannelSet& chSet, const ModifierValues& values) {
  if (!(glyph.composed || chSet.modAlphaCh != nullptr || values.alpha < 1.0f)) {
    return;
  }
  // The runtime scales the glyph's alpha by |factor|: a mirrored glyph keeps its opacity, and a
  // weight above 1 cannot push the value past the alpha it started from.
  float opacity = std::clamp(1.0f + (values.alpha - 1.0f) * values.absFactor, 0.0f, 1.0f);
  AppendCssDecl(decls, "opacity", CssFloatToString(opacity));
}

// Latest time before windowEnd whose keyframe percentage formats strictly below 100%, so a trailing
// spring's left limit can sit on its own stop ahead of the suppressed endpoint.
double RangeGlyphTailLimitTime(double windowStart, double windowEnd) {
  const double duration = windowEnd - windowStart;
  double offset = std::max(1e-6, duration * 1e-5);
  double limit = windowEnd - offset;
  while (limit > windowStart) {
    const double percent = (limit - windowStart) * 100.0 / duration;
    if (CssFloatToString(static_cast<float>(percent)) != "100") {
      return limit;
    }
    offset *= 2.0;
    limit = windowEnd - offset;
  }
  return windowStart;
}

}  // namespace

std::string ModifierGlyphDecls(const RangeSelectorGlyph& glyph, const BundleChannelSet& chSet,
                               Frame t) {
  t = EvalFrameFor(chSet, t);
  ModifierValues values = ResolveModifierValues(glyph, chSet, t);
  std::string decls = {};
  AppendCssDecl(decls, "transform", BuildModifierTransform(glyph, chSet, values));
  AppendGlyphFill(decls, glyph, chSet, t, values.absFactor);
  if (glyph.htmlSpan) {
    AppendSpanStroke(decls, glyph, chSet, t, values.absFactor);
  } else {
    AppendSvgStroke(decls, glyph, chSet, t, values.absFactor);
  }
  AppendGlyphOpacity(decls, glyph, chSet, values);
  return decls;
}

// Stops for one glyph whose TextModifier channel animates. The pose is linear in every modifier
// channel, so the keys alone describe it; a bundle whose channels disagree on easing falls back to
// evenly spaced linear stops.
std::string EmitModifierGlyphStops(const BundleChannelSet& chSet, const BundleTimingInfo& timing,
                                   bool* outSampled, bool* outSpringSampled) {
  if (timing.effectiveDuration <= 0 || chSet.rangeGlyph == nullptr) {
    return {};
  }
  const RangeSelectorGlyph& glyph = *chSet.rangeGlyph;
  const Frame windowStart = timing.bundleShiftFrames;
  const Frame windowEnd = windowStart + timing.effectiveDuration;
  std::set<Frame> times = {};
  for (Frame t : chSet.keyTimes) {
    if (t >= windowStart && t <= windowEnd) {
      times.insert(t);
    }
  }
  times.insert(windowStart);
  times.insert(windowEnd);
  // A selector-driven factor is not linear in time: it bends where a range edge crosses a glyph
  // edge and is clamped to [0, 1] outside the range, so the keys alone would let the browser
  // interpolate straight across the bend. Cut the window at those crossings - the same edges the
  // composed path uses - and sample inside each cut, so every stop pair stays on one monotonic
  // stretch of the curve.
  const bool selectorDriven = IsSelectorDriven(chSet);
  if (selectorDriven) {
    std::vector<Frame> keyCuts(times.begin(), times.end());
    for (size_t k = 0; k + 1 < keyCuts.size(); ++k) {
      double from[RANGE_GLYPH_EDGE_COUNT];
      double to[RANGE_GLYPH_EDGE_COUNT];
      RangeGlyphEdgeDistances(chSet, keyCuts[k], from);
      RangeGlyphEdgeDistances(chSet, keyCuts[k + 1] - 1e-9, to);
      for (int e = 0; e < RANGE_GLYPH_EDGE_COUNT; ++e) {
        if (!RangeGlyphEdgeMatters(glyph.selector->shape, e)) {
          continue;
        }
        if ((from[e] < 0.0 && to[e] > 0.0) || (from[e] > 0.0 && to[e] < 0.0)) {
          double crossing =
              keyCuts[k] + (keyCuts[k + 1] - keyCuts[k]) * from[e] / (from[e] - to[e]);
          times.insert(static_cast<Frame>(std::llround(crossing)));
        }
      }
    }
  }
  if (!chSet.mixedEasingTimes.empty() || selectorDriven) {
    // A glyph whose channels disagree on easing is spread over a fixed three-frame grid; the caller
    // has to say so in the output.
    if (outSampled != nullptr) {
      *outSampled = true;
    }
    constexpr Frame STEP = 3;
    std::vector<Frame> cuts(times.begin(), times.end());
    for (size_t k = 0; k + 1 < cuts.size(); ++k) {
      for (Frame t = cuts[k] + STEP; t < cuts[k + 1]; t += STEP) {
        times.insert(t);
      }
    }
  }
  AddSpringSampleStops(chSet, windowStart, windowEnd, times, outSpringSampled);
  std::string stops = {};
  for (Frame t : times) {
    std::string decls = ModifierGlyphDecls(glyph, chSet, t);
    AppendStopTimingFunction(chSet, t, decls);
    Frame relTime = (t >= windowStart) ? (t - windowStart) : 0;
    stops += "  " + FormatPercent(relTime, timing.effectiveDuration) + " { " + decls + "; }\n";
  }
  return stops;
}

// Stops for one glyph of an animated RangeSelector. The timeline is cut at every key and wherever a
// range edge crosses a glyph edge; inside each cut the factor is one rational function of time, so
// it is a stop pair eased by a fitted cubic-bezier rather than a per-frame sample.
std::string EmitRangeSelectorGlyphStops(const BundleChannelSet& chSet,
                                        const BundleTimingInfo& timing) {
  if (timing.effectiveDuration <= 0) {
    return {};
  }
  const double windowStart = static_cast<double>(timing.bundleShiftFrames);
  const double windowEnd = windowStart + static_cast<double>(timing.effectiveDuration);
  std::set<double> cuts = {windowStart, windowEnd};
  for (Frame key : chSet.keyTimes) {
    double t = static_cast<double>(key);
    if (t > windowStart && t < windowEnd) {
      cuts.insert(t);
    }
  }
  const std::vector<double> keyCuts(cuts.begin(), cuts.end());
  for (size_t k = 0; k + 1 < keyCuts.size(); ++k) {
    double t0 = keyCuts[k];
    double t1 = keyCuts[k + 1];
    double d0[RANGE_GLYPH_EDGE_COUNT];
    double d1[RANGE_GLYPH_EDGE_COUNT];
    RangeGlyphEdgeDistances(chSet, t0, d0);
    RangeGlyphEdgeDistances(chSet, t1 - (t1 - t0) * 1e-9, d1);
    for (int e = 0; e < RANGE_GLYPH_EDGE_COUNT; ++e) {
      if (!RangeGlyphEdgeMatters(chSet.rangeGlyph->selector->shape, e)) {
        continue;
      }
      if ((d0[e] < 0.0 && d1[e] > 0.0) || (d0[e] > 0.0 && d1[e] < 0.0)) {
        cuts.insert(t0 + (t1 - t0) * d0[e] / (d0[e] - d1[e]));
      }
    }
  }
  const std::vector<double> times(cuts.begin(), cuts.end());

  const double duration = static_cast<double>(timing.effectiveDuration);
  const double endFactor = RangeGlyphFactorAt(chSet, windowEnd);
  const double tolerance = RangeGlyphFactorTolerance(*chSet.rangeGlyph);
  RangeGlyphFitBudget budget = {};
  budget.remainingCandidateEvaluations = RANGE_GLYPH_FIT_BUDGET;
  bool splitTail = false;
  double tailLimitTime = 0.0;
  double tailLeftFactor = 0.0;
  // A Once trailing physical spring freezes on its last key at windowEnd while the factor just
  // before it still follows the spring. Fit the last piece to that left limit and hold it through a
  // steps stop before the suppressed 100% stop so the endpoint jump does not bend the whole piece.
  if (ShouldSuppressTrailingSpringTail(chSet, windowEnd) && windowEnd > windowStart) {
    const double limitTime = RangeGlyphTailLimitTime(windowStart, windowEnd);
    const double lastStart = times[times.size() - 2];
    if (limitTime > lastStart) {
      const double leftFactor = RangeGlyphFactorAt(chSet, limitTime);
      if (std::abs(leftFactor - endFactor) > 1e-9) {
        splitTail = true;
        tailLimitTime = limitTime;
        tailLeftFactor = leftFactor;
      }
    }
  }
  std::vector<RangeGlyphStop> pieces = {};
  for (size_t k = 0; k + 1 < times.size(); ++k) {
    double t0 = times[k];
    double t1 = times[k + 1];
    if (t1 - t0 < 1e-6) {
      continue;
    }
    bool useLeftLimitAtEnd = true;
    if (splitTail && k + 2 == times.size()) {
      t1 = tailLimitTime;
      useLeftLimitAtEnd = false;
      if (t1 - t0 < 1e-6) {
        continue;
      }
    }
    AppendRangeGlyphPiece(chSet, t0, t1, tolerance, useLeftLimitAtEnd, 0, budget, pieces);
  }
  if (splitTail) {
    pieces.push_back({tailLimitTime, tailLeftFactor, "steps(1, end)"});
  }
  pieces.push_back({windowEnd, endFactor, {}});
  // A stop whose value equals both neighbours only repeats a flat stretch.
  std::vector<RangeGlyphStop> kept = {};
  for (size_t k = 0; k < pieces.size(); ++k) {
    bool flatInterior = k > 0 && k + 1 < pieces.size() &&
                        std::abs(pieces[k].factor - kept.back().factor) < 1e-9 &&
                        std::abs(pieces[k].factor - pieces[k + 1].factor) < 1e-9;
    if (flatInterior) {
      kept.back().easing = "linear";
      continue;
    }
    kept.push_back(pieces[k]);
  }
  pieces = std::move(kept);

  std::string stops = {};
  for (const auto& piece : pieces) {
    double percent = std::clamp((piece.time - windowStart) * 100.0 / duration, 0.0, 100.0);
    std::string decls = RangeGlyphDecls(*chSet.rangeGlyph, piece.factor);
    if (!piece.easing.empty()) {
      AppendCssDecl(decls, "animation-timing-function", piece.easing);
    }
    stops += "  " + CssFloatToString(static_cast<float>(percent)) + "% { " + decls + "; }\n";
  }
  return stops;
}

}  // namespace html_animation
}  // namespace pagx
