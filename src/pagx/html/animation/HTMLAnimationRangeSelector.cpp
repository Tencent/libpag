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

#include "pagx/html/animation/HTMLAnimationRangeSelector.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/runtime/FrameRate.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "pagx/utils/StringParser.h"

namespace pagx {
namespace html_animation {

// Value of a float channel at a fractional frame position. A glyph's factor crosses the selector
// edges between keys, so its stops do not land on whole frames.
double EvalChannelFloatAt(const BundleChannelSet& chSet, const Channel* ch, double t,
                          double fallback) {
  if (ch == nullptr || ch->valueType() != ChannelValueType::Float) {
    return fallback;
  }
  const auto& keys = static_cast<const TypedChannel<float>*>(ch)->keyframes;
  if (keys.empty()) {
    return fallback;
  }
  const bool includeTrailingSpringTail = !ShouldSuppressTrailingSpringTail(chSet, t);
  return EvaluateKeyframeSequence<float>(keys, t, false, NormalizeFrameRate(chSet.frameRate),
                                         includeTrailingSpringTail);
}

RangeValues RangeValuesAt(const BundleChannelSet& chSet, double t) {
  const RangeSelector* selector = chSet.rangeGlyph->selector;
  t = EvalFrameForAt(chSet, t);
  return {EvalChannelFloatAt(chSet, chSet.rangeStartCh, t, selector->start),
          EvalChannelFloatAt(chSet, chSet.rangeEndCh, t, selector->end),
          EvalChannelFloatAt(chSet, chSet.rangeOffsetCh, t, selector->offset)};
}

// The glyph's combined factor at time t, clamped exactly like the static export.
double RangeGlyphFactorAt(const BundleChannelSet& chSet, double t) {
  const RangeSelectorGlyph* glyph = chSet.rangeGlyph;
  t = EvalFrameForAt(chSet, t);
  RangeValues values = RangeValuesAt(chSet, t);
  const RangeSelector* selector = glyph->selector;
  float factor = ComputeRangeSelectorFactor(
      selector, glyph->glyphIndex, glyph->totalGlyphs, static_cast<float>(values.start),
      static_cast<float>(values.end), static_cast<float>(values.offset),
      EvalChannelFloatAt(chSet, chSet.rangeEaseInCh, t, selector->easeIn),
      EvalChannelFloatAt(chSet, chSet.rangeEaseOutCh, t, selector->easeOut),
      EvalChannelFloatAt(chSet, chSet.rangeWeightCh, t, selector->weight));
  return std::clamp(static_cast<double>(factor), -1.0, 1.0);
}

// The selector range edges against the glyph's own edges, as signed distances in text fractions.
// The factor only changes formula where one of them changes sign, and between keys each of them is
// linear in time, so their zeros are the only interior breakpoints.
void RangeGlyphEdgeDistances(const BundleChannelSet& chSet, double t,
                             double out[RANGE_GLYPH_EDGE_COUNT]) {
  const RangeSelectorGlyph* glyph = chSet.rangeGlyph;
  RangeValues values = RangeValuesAt(chSet, t);
  double count = static_cast<double>(glyph->totalGlyphs);
  double scale = glyph->selector->unit == SelectorUnit::Index ? 1.0 / count : 1.0;
  double rangeStart = (values.start + values.offset) * scale;
  double rangeEnd = (values.end + values.offset) * scale;
  double glyphStart = static_cast<double>(glyph->glyphIndex) / count;
  double glyphEnd = static_cast<double>(glyph->glyphIndex + 1) / count;
  double glyphCenter = (glyphStart + glyphEnd) * 0.5;
  out[0] = rangeStart - glyphStart;
  out[1] = rangeStart - glyphCenter;
  out[2] = rangeStart - glyphEnd;
  out[3] = rangeEnd - glyphStart;
  out[4] = rangeEnd - glyphCenter;
  out[5] = rangeEnd - glyphEnd;
  out[6] = rangeStart - rangeEnd;
}

// Which edge distances change the factor formula for a shape. A ramp is (center - start) /
// (end - start) clamped to [0, 1], so it only switches where a range edge passes the glyph center;
// Square measures the overlap of the glyph span, so it switches at the glyph's start and end.
bool RangeGlyphEdgeMatters(SelectorShape shape, int edge) {
  if (edge == 6) {
    return true;
  }
  if (shape == SelectorShape::Square) {
    return edge == 0 || edge == 2 || edge == 3 || edge == 5;
  }
  return edge == 1 || edge == 4;
}

// Turns a pixel (and opacity) tolerance into a factor tolerance from the largest change any emitted
// value makes per unit of factor.
double RangeGlyphFactorTolerance(const RangeSelectorGlyph& glyph) {
  constexpr double PIXEL_TOLERANCE = 0.03;
  constexpr double ALPHA_TOLERANCE = 0.004;
  constexpr double DEGREES_TO_RADIANS = 3.14159265358979323846 / 180.0;
  const TextModifier* modifier = glyph.modifier;
  double pixels = std::max({std::abs(modifier->position.x), std::abs(modifier->position.y),
                            std::abs(modifier->anchor.x), std::abs(modifier->anchor.y)});
  pixels += std::abs(modifier->rotation) * DEGREES_TO_RADIANS * glyph.fontSize;
  pixels += std::max(std::abs(modifier->scale.x - 1.0f), std::abs(modifier->scale.y - 1.0f)) *
            glyph.fontSize;
  pixels += std::abs(modifier->skew) * DEGREES_TO_RADIANS * glyph.fontSize;
  double tolerance = pixels > 0.0 ? PIXEL_TOLERANCE / pixels : 1.0;
  if (modifier->alpha < 1.0f) {
    tolerance = std::min(tolerance, ALPHA_TOLERANCE / (1.0 - modifier->alpha));
  }
  return tolerance;
}

namespace {

struct CubicBezierCurve {
  double x1 = 0.0;
  double y1 = 0.0;
  double x2 = 1.0;
  double y2 = 1.0;
};

constexpr int EASE_SAMPLES = 31;

// A monotonic rational piece normalized to [0, 1] on both axes is u / (u + r * (1 - u)): its slope
// is 1 / r at the start and r at the end. The easing keeps those two slopes and only searches the
// two handle lengths, a small deterministic 2D search.
double RationalEaseError(double r, double a, double b) {
  double worst = 0.0;
  for (int i = 1; i <= EASE_SAMPLES; ++i) {
    double u = static_cast<double>(i) / (EASE_SAMPLES + 1);
    double target = u / (u + r * (1.0 - u));
    worst = std::max(worst, std::abs(CubicBezierEase(a, a / r, 1.0 - b, 1.0 - b * r, u) - target));
  }
  return worst;
}

CubicBezierCurve FitRationalEase(double r) {
  double bestA = 1.0 / 3.0;
  double bestB = 1.0 / 3.0;
  double bestError = RationalEaseError(r, bestA, bestB);
  for (int i = 1; i <= 20; ++i) {
    for (int j = 1; j <= 20; ++j) {
      double a = i / 20.0;
      double b = j / 20.0;
      double error = RationalEaseError(r, a, b);
      if (error < bestError) {
        bestError = error;
        bestA = a;
        bestB = b;
      }
    }
  }
  const double moves[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  for (double step = 0.025; step > 1e-4; step *= 0.5) {
    bool improved = true;
    while (improved) {
      improved = false;
      for (const auto& move : moves) {
        double a = bestA + move[0] * step;
        double b = bestB + move[1] * step;
        if (a <= 0.0 || a > 1.0 || b <= 0.0 || b > 1.0) {
          continue;
        }
        double error = RationalEaseError(r, a, b);
        if (error < bestError) {
          bestError = error;
          bestA = a;
          bestB = b;
          improved = true;
        }
      }
    }
  }
  return {bestA, bestA / r, 1.0 - bestB, 1.0 - bestB * r};
}

std::string FormatCubicBezier(const CubicBezierCurve& curve) {
  return "cubic-bezier(" + CssFloatToString(static_cast<float>(curve.x1)) + ", " +
         CssFloatToString(static_cast<float>(curve.y1)) + ", " +
         CssFloatToString(static_cast<float>(curve.x2)) + ", " +
         CssFloatToString(static_cast<float>(curve.y2)) + ")";
}

// Sample count for the generic-ease fit.
constexpr int EASE_FIT_SAMPLES = 20;
constexpr double EASE_GRID_DIVISIONS = 3.0;
constexpr double EASE_GRID_VALUES[] = {0.0, 1.0 / EASE_GRID_DIVISIONS, 2.0 / EASE_GRID_DIVISIONS,
                                       1.0};
// CSS accepts any finite y handle; the bounded range keeps the coordinate walk finite while still
// allowing a monotonic piece to bend near an endpoint.
constexpr double EASE_HANDLE_Y_MIN = -0.5;
constexpr double EASE_HANDLE_Y_MAX = 1.5;
constexpr double REFINE_INITIAL_STEP = 1.0 / (2.0 * EASE_GRID_DIVISIONS);
constexpr double REFINE_MIN_STEP = 0.002;
constexpr int REFINE_MAX_PASSES_PER_STEP = 16;
constexpr int MAX_RANGE_GLYPH_DEPTH = 6;
constexpr int FALLBACK_SAMPLE_COUNT = 16;

// Samples the normalized factor of one piece. Returns false when the piece is not monotone, which no
// easing can express. Targets stay unclamped so an overshoot past an endpoint remains visible to the
// monotonicity check and forces a split at the peak instead of being clipped flat.
bool BuildEaseTargets(const BundleChannelSet& chSet, double t0, double t1, double f0, double f1,
                      double targets[EASE_FIT_SAMPLES + 1]) {
  double span = t1 - t0;
  double factorSpan = f1 - f0;
  for (int i = 0; i <= EASE_FIT_SAMPLES; ++i) {
    double u = static_cast<double>(i) / EASE_FIT_SAMPLES;
    double factor = RangeGlyphFactorAt(chSet, t0 + span * u);
    double target = (factor - f0) / factorSpan;
    if (!std::isfinite(target)) {
      return false;
    }
    targets[i] = target;
  }
  // A non-monotone piece cannot be an easing at all.
  for (int i = 1; i <= EASE_FIT_SAMPLES; ++i) {
    if (targets[i] + 1e-6 < targets[i - 1]) {
      return false;
    }
  }
  return true;
}

// Largest deviation of `curve` from the sampled targets. The two endpoints are excluded: the piece
// is normalized so that they match by construction.
double GenericBezierError(const double targets[EASE_FIT_SAMPLES + 1],
                          const CubicBezierCurve& curve) {
  double worst = 0.0;
  for (int i = 1; i < EASE_FIT_SAMPLES; ++i) {
    double u = static_cast<double>(i) / EASE_FIT_SAMPLES;
    worst = std::max(
        worst, std::abs(CubicBezierEase(curve.x1, curve.y1, curve.x2, curve.y2, u) - targets[i]));
  }
  return worst;
}

bool EvaluateGenericCandidate(const double targets[EASE_FIT_SAMPLES + 1],
                              const CubicBezierCurve& curve, RangeGlyphFitBudget& budget,
                              double& error) {
  if (budget.remainingCandidateEvaluations <= 0) {
    return false;
  }
  --budget.remainingCandidateEvaluations;
  error = GenericBezierError(targets, curve);
  return true;
}

bool IsGenericEaseCandidateValid(const CubicBezierCurve& curve) {
  if (curve.x1 < 0.0 || curve.x1 > 1.0 || curve.x2 < 0.0 || curve.x2 > 1.0) {
    return false;
  }
  return curve.y1 >= EASE_HANDLE_Y_MIN && curve.y1 <= EASE_HANDLE_Y_MAX &&
         curve.y2 >= EASE_HANDLE_Y_MIN && curve.y2 <= EASE_HANDLE_Y_MAX;
}

// Small deterministic grid over the four parameters. The shared budget bounds the whole search and
// stops as soon as a candidate matches the normalized tolerance.
void SearchGenericEaseCandidates(const double targets[EASE_FIT_SAMPLES + 1],
                                 double normalizedTolerance, RangeGlyphFitBudget& budget,
                                 CubicBezierCurve& best, double& bestError) {
  for (double x1 : EASE_GRID_VALUES) {
    for (double y1 : EASE_GRID_VALUES) {
      for (double x2 : EASE_GRID_VALUES) {
        for (double y2 : EASE_GRID_VALUES) {
          if (bestError <= normalizedTolerance) {
            return;
          }
          CubicBezierCurve candidate = {x1, y1, x2, y2};
          double error = 0.0;
          if (!EvaluateGenericCandidate(targets, candidate, budget, error)) {
            return;
          }
          if (error < bestError) {
            bestError = error;
            best = candidate;
          }
        }
      }
    }
  }
}

// Shrinking coordinate walk from the best grid candidate, capped per step and by the shared budget.
void RefineGenericEase(const double targets[EASE_FIT_SAMPLES + 1], double normalizedTolerance,
                       RangeGlyphFitBudget& budget, CubicBezierCurve& best, double& bestError) {
  for (double step = REFINE_INITIAL_STEP; step > REFINE_MIN_STEP; step *= 0.5) {
    bool improved = true;
    int passes = 0;
    while (improved && passes < REFINE_MAX_PASSES_PER_STEP) {
      improved = false;
      ++passes;
      for (int k = 0; k < 4; ++k) {
        for (double delta : {step, -step}) {
          if (bestError <= normalizedTolerance) {
            return;
          }
          CubicBezierCurve candidate = best;
          double* fields[4] = {&candidate.x1, &candidate.y1, &candidate.x2, &candidate.y2};
          *fields[k] += delta;
          if (!IsGenericEaseCandidateValid(candidate)) {
            continue;
          }
          double error = 0.0;
          if (!EvaluateGenericCandidate(targets, candidate, budget, error)) {
            return;
          }
          if (error < bestError) {
            bestError = error;
            best = candidate;
            improved = true;
          }
        }
      }
    }
  }
}

bool GenericEaseMatchesActual(const BundleChannelSet& chSet, double t0, double t1, double f0,
                              double f1, const CubicBezierCurve& curve, double tolerance) {
  constexpr int CHECK_SAMPLES = 16;
  double span = t1 - t0;
  for (int i = 1; i <= CHECK_SAMPLES; ++i) {
    double u = static_cast<double>(i) / (CHECK_SAMPLES + 1);
    double actual = RangeGlyphFactorAt(chSet, t0 + span * u);
    double eased = CubicBezierEase(curve.x1, curve.y1, curve.x2, curve.y2, u);
    double predicted = f0 + (f1 - f0) * eased;
    if (!std::isfinite(actual) || std::abs(predicted - actual) > tolerance) {
      return false;
    }
  }
  return true;
}

bool FitGenericEase(const BundleChannelSet& chSet, double t0, double t1, double f0, double f1,
                    double tolerance, RangeGlyphFitBudget& budget, CubicBezierCurve& out) {
  const double factorSpan = f1 - f0;
  if (!std::isfinite(factorSpan) || std::abs(factorSpan) < 1e-9) {
    return false;
  }
  double targets[EASE_FIT_SAMPLES + 1];
  if (!BuildEaseTargets(chSet, t0, t1, f0, f1, targets)) {
    return false;
  }
  const double normalizedTolerance = tolerance / std::abs(factorSpan);
  CubicBezierCurve best = {0.33, 0.33, 0.67, 0.67};
  double bestError = 0.0;
  if (!EvaluateGenericCandidate(targets, best, budget, bestError)) {
    return false;
  }
  if (bestError > normalizedTolerance) {
    SearchGenericEaseCandidates(targets, normalizedTolerance, budget, best, bestError);
  }
  if (bestError > normalizedTolerance) {
    RefineGenericEase(targets, normalizedTolerance, budget, best, bestError);
  }
  if (!(bestError <= normalizedTolerance)) {
    return false;
  }
  if (!GenericEaseMatchesActual(chSet, t0, t1, f0, f1, best, tolerance)) {
    return false;
  }
  out = best;
  return true;
}

// Exact factor samples as linear stops. The endpoint t1 belongs to the next piece or terminal stop,
// and an existing stop at the same time is kept so adjacent pieces never duplicate a boundary.
void AppendSampledRangeStops(const BundleChannelSet& chSet, double t0, double t1,
                             std::vector<RangeGlyphStop>& stops) {
  double span = t1 - t0;
  for (int k = 0; k < FALLBACK_SAMPLE_COUNT; ++k) {
    double t = t0 + span * static_cast<double>(k) / FALLBACK_SAMPLE_COUNT;
    if (!stops.empty() && std::abs(stops.back().time - t) < 1e-12) {
      continue;
    }
    stops.push_back({t, RangeGlyphFactorAt(chSet, t), "linear"});
  }
}

}  // namespace

void AppendRangeGlyphPiece(const BundleChannelSet& chSet, double t0, double t1, double tolerance,
                           bool useLeftLimitAtEnd, int depth, RangeGlyphFitBudget& budget,
                           std::vector<RangeGlyphStop>& stops) {
  double span = t1 - t0;
  double f0 = RangeGlyphFactorAt(chSet, t0);
  // A hold key jumps at t1: the value just before it is what this piece shows. A continuous tail
  // piece ends on the value at t1 so its fitted endpoint matches the following stop.
  double f1 = useLeftLimitAtEnd ? RangeGlyphFactorAt(chSet, t1 - span * 1e-6)
                                : RangeGlyphFactorAt(chSet, t1);
  if (std::abs(f1 - f0) < 1e-9) {
    // Equal endpoints do not make a flat piece: a triangle falloff whose handles move can hump in
    // between, and collapsing it would emit a constant rule for a glyph the reference lifts.
    bool flat = true;
    for (double probe : {0.25, 0.5, 0.75}) {
      if (std::abs(RangeGlyphFactorAt(chSet, t0 + span * probe) - f0) > 1e-9) {
        flat = false;
        break;
      }
    }
    if (flat) {
      double after = RangeGlyphFactorAt(chSet, t1);
      stops.push_back({t0, f0, std::abs(after - f1) > 1e-9 ? "steps(1, end)" : "linear"});
      return;
    }
  }
  if (std::abs(f1 - f0) >= 1e-9) {
    double h = (RangeGlyphFactorAt(chSet, t0 + span * 0.5) - f0) / (f1 - f0);
    if (h > 1e-6 && h < 1.0 - 1e-6) {
      double r = 1.0 / h - 1.0;
      bool linear = std::abs(r - 1.0) < 1e-6;
      CubicBezierCurve curve = {1.0 / 3.0, 1.0 / 3.0, 2.0 / 3.0, 2.0 / 3.0};
      if (!linear) {
        curve = FitRationalEase(r);
      }
      double worst = 0.0;
      for (int i = 1; i <= 16; ++i) {
        double u = i / 17.0;
        double eased = CubicBezierEase(curve.x1, curve.y1, curve.x2, curve.y2, u);
        double actual = RangeGlyphFactorAt(chSet, t0 + span * u);
        worst = std::max(worst, std::abs(f0 + (f1 - f0) * eased - actual));
      }
      if (worst <= tolerance) {
        stops.push_back({t0, f0, linear ? "linear" : FormatCubicBezier(curve)});
        return;
      }
      // Ramp/square pieces are rational; anything else (a triangle falloff whose handles move) is
      // not, and its bend has to come from a free bezier fit before falling back to splitting.
      CubicBezierCurve generic = {};
      if (FitGenericEase(chSet, t0, t1, f0, f1, tolerance, budget, generic)) {
        stops.push_back({t0, f0, FormatCubicBezier(generic)});
        return;
      }
    }
  }
  if (depth >= MAX_RANGE_GLYPH_DEPTH) {
    AppendSampledRangeStops(chSet, t0, t1, stops);
    return;
  }
  double split = t0 + span * 0.5;
  AppendRangeGlyphPiece(chSet, t0, split, tolerance, useLeftLimitAtEnd, depth + 1, budget, stops);
  AppendRangeGlyphPiece(chSet, split, t1, tolerance, useLeftLimitAtEnd, depth + 1, budget, stops);
}

}  // namespace html_animation
}  // namespace pagx
