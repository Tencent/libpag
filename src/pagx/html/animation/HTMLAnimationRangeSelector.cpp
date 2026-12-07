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
#include "pagx/utils/StringParser.h"

namespace pagx {
namespace html_animation {

// Value of a linear / hold float channel at a fractional frame. A glyph's factor crosses the
// selector edges between keys, so its stops do not land on whole frames.
double EvalLinearFloatAt(const Channel* ch, double t, double fallback) {
  if (ch == nullptr || ch->valueType() != ChannelValueType::Float) {
    return fallback;
  }
  const auto& keys = static_cast<const TypedChannel<float>*>(ch)->keyframes;
  if (keys.empty()) {
    return fallback;
  }
  if (t <= static_cast<double>(keys.front().time)) {
    return keys.front().value;
  }
  for (size_t k = 0; k + 1 < keys.size(); ++k) {
    double t1 = static_cast<double>(keys[k + 1].time);
    if (t >= t1) {
      continue;
    }
    if (keys[k].interpolation != KeyframeInterpolationType::Linear) {
      return keys[k].value;
    }
    double t0 = static_cast<double>(keys[k].time);
    double u = t1 > t0 ? (t - t0) / (t1 - t0) : 1.0;
    return keys[k].value + (keys[k + 1].value - keys[k].value) * u;
  }
  return keys.back().value;
}

// True when every key of a float channel interpolates linearly or holds. Between two keys such a
// channel is then linear in time, which keeps a RangeSelector factor rational in time.
bool IsLinearOrHoldFloatChannel(const Channel* ch) {
  if (ch == nullptr || ch->valueType() != ChannelValueType::Float) {
    return false;
  }
  for (const auto& key : static_cast<const TypedChannel<float>*>(ch)->keyframes) {
    if (key.interpolation == KeyframeInterpolationType::Bezier) {
      return false;
    }
  }
  return true;
}

RangeValues RangeValuesAt(const BundleChannelSet& chSet, double t) {
  const RangeSelector* selector = chSet.rangeGlyph->selector;
  t = EvalFrameForAt(chSet, t);
  return {EvalLinearFloatAt(chSet.rangeStartCh, t, selector->start),
          EvalLinearFloatAt(chSet.rangeEndCh, t, selector->end),
          EvalLinearFloatAt(chSet.rangeOffsetCh, t, selector->offset)};
}

// The glyph's combined factor at time t, clamped exactly like the static export.
double RangeGlyphFactorAt(const BundleChannelSet& chSet, double t) {
  const RangeSelectorGlyph* glyph = chSet.rangeGlyph;
  RangeValues values = RangeValuesAt(chSet, t);
  const RangeSelector* selector = glyph->selector;
  float factor = ComputeRangeSelectorFactor(
      selector, glyph->glyphIndex, glyph->totalGlyphs, static_cast<float>(values.start),
      static_cast<float>(values.end), static_cast<float>(values.offset),
      EvalLinearFloatAt(chSet.rangeEaseInCh, t, selector->easeIn),
      EvalLinearFloatAt(chSet.rangeEaseOutCh, t, selector->easeOut),
      EvalLinearFloatAt(chSet.rangeWeightCh, t, selector->weight));
  return std::clamp(static_cast<double>(factor), -1.0, 1.0);
}

// The selector range edges against the glyph's own edges, as signed distances in text fractions.
// The factor only changes formula where one of them changes sign, and between keys each of them is
// linear in time, so their zeros are the only interior breakpoints.
void RangeGlyphEdgeDistances(const BundleChannelSet& chSet, double t,
                             double out[kRangeGlyphEdgeCount]) {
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

constexpr int kEaseSamples = 31;

// A monotonic rational piece normalized to [0, 1] on both axes is u / (u + r * (1 - u)): its slope
// is 1 / r at the start and r at the end. The easing keeps those two slopes and only searches the
// two handle lengths, a small deterministic 2D search.
double RationalEaseError(double r, double a, double b) {
  double worst = 0.0;
  for (int i = 1; i <= kEaseSamples; ++i) {
    double u = static_cast<double>(i) / (kEaseSamples + 1);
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

// Turns a pixel (and opacity) tolerance into a factor tolerance from the largest change any emitted
// value makes per unit of factor.
double RangeGlyphFactorTolerance(const RangeSelectorGlyph& glyph) {
  constexpr double kPixelTolerance = 0.03;
  constexpr double kAlphaTolerance = 0.004;
  constexpr double kDegreesToRadians = 3.14159265358979323846 / 180.0;
  const TextModifier* modifier = glyph.modifier;
  double pixels = std::max({std::abs(modifier->position.x), std::abs(modifier->position.y),
                            std::abs(modifier->anchor.x), std::abs(modifier->anchor.y)});
  pixels += std::abs(modifier->rotation) * kDegreesToRadians * glyph.fontSize;
  pixels += std::max(std::abs(modifier->scale.x - 1.0f), std::abs(modifier->scale.y - 1.0f)) *
            glyph.fontSize;
  pixels += std::abs(modifier->skew) * kDegreesToRadians * glyph.fontSize;
  double tolerance = pixels > 0.0 ? kPixelTolerance / pixels : 1.0;
  if (modifier->alpha < 1.0f) {
    tolerance = std::min(tolerance, kAlphaTolerance / (1.0 - modifier->alpha));
  }
  return tolerance;
}

std::string FormatCubicBezier(const CubicBezierCurve& curve) {
  return "cubic-bezier(" + CssFloatToString(static_cast<float>(curve.x1)) + ", " +
         CssFloatToString(static_cast<float>(curve.y1)) + ", " +
         CssFloatToString(static_cast<float>(curve.x2)) + ", " +
         CssFloatToString(static_cast<float>(curve.y2)) + ")";
}

namespace {

// Sample count for the generic-ease fit.
constexpr int kEaseFitSamples = 20;

// Samples the normalized factor of one piece. Returns false when the piece is not monotone, which no
// easing can express.
bool BuildEaseTargets(const BundleChannelSet& chSet, double t0, double t1, double f0, double f1,
                      double targets[kEaseFitSamples + 1]) {
  double span = t1 - t0;
  for (int i = 0; i <= kEaseFitSamples; ++i) {
    double u = static_cast<double>(i) / kEaseFitSamples;
    double factor = RangeGlyphFactorAt(chSet, t0 + span * u);
    targets[i] = std::clamp((factor - f0) / (f1 - f0), 0.0, 1.0);
  }
  // A non-monotone piece cannot be an easing at all.
  for (int i = 1; i <= kEaseFitSamples; ++i) {
    if (targets[i] + 1e-6 < targets[i - 1]) {
      return false;
    }
  }
  return true;
}

// Largest deviation of `curve` from the sampled targets. The two endpoints are excluded: the piece
// is normalized so that they match by construction.
double GenericBezierError(const double targets[kEaseFitSamples + 1],
                          const CubicBezierCurve& curve) {
  double worst = 0.0;
  for (int i = 1; i < kEaseFitSamples; ++i) {
    double u = static_cast<double>(i) / kEaseFitSamples;
    worst = std::max(
        worst, std::abs(CubicBezierEase(curve.x1, curve.y1, curve.x2, curve.y2, u) - targets[i]));
  }
  return worst;
}

// Coarse grid over the four parameters, then a shrinking 1D walk from the best cell.
void SearchGenericEaseCandidates(const double targets[kEaseFitSamples + 1], CubicBezierCurve& best,
                                 double& bestError) {
  for (double x1 = 0.0; x1 <= 1.0001; x1 += 0.1) {
    for (double y1 = 0.0; y1 <= 1.0001; y1 += 0.1) {
      for (double x2 = 0.0; x2 <= 1.0001; x2 += 0.1) {
        for (double y2 = 0.0; y2 <= 1.0001; y2 += 0.1) {
          CubicBezierCurve candidate = {x1, y1, x2, y2};
          double e = GenericBezierError(targets, candidate);
          if (e < bestError) {
            bestError = e;
            best = candidate;
          }
        }
      }
    }
  }
}

void RefineGenericEase(const double targets[kEaseFitSamples + 1], CubicBezierCurve& best,
                       double& bestError) {
  for (double step = 0.02; step > 0.002; step *= 0.5) {
    bool improved = true;
    while (improved) {
      improved = false;
      const double moves[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
      (void)moves;
      for (int k = 0; k < 4; ++k) {
        for (double delta : {step, -step}) {
          CubicBezierCurve candidate = best;
          double* fields[4] = {&candidate.x1, &candidate.y1, &candidate.x2, &candidate.y2};
          *fields[k] += delta;
          if (candidate.x1 < 0.0 || candidate.x1 > 1.0 || candidate.x2 < 0.0 ||
              candidate.x2 > 1.0) {
            continue;
          }
          double e = GenericBezierError(targets, candidate);
          if (e < bestError) {
            bestError = e;
            best = candidate;
            improved = true;
          }
        }
      }
    }
  }
}

}  // namespace

bool FitGenericEase(const BundleChannelSet& chSet, double t0, double t1, double f0, double f1,
                    double tolerance, CubicBezierCurve& out) {
  double targets[kEaseFitSamples + 1];
  if (!BuildEaseTargets(chSet, t0, t1, f0, f1, targets)) {
    return false;
  }
  CubicBezierCurve best = {0.33, 0.33, 0.67, 0.67};
  double bestError = GenericBezierError(targets, best);
  SearchGenericEaseCandidates(targets, best, bestError);
  RefineGenericEase(targets, best, bestError);
  if (bestError > tolerance) {
    return false;
  }
  out = best;
  return true;
}

void AppendRangeGlyphPiece(const BundleChannelSet& chSet, double t0, double t1, double tolerance,
                           int depth, std::vector<RangeGlyphStop>& stops) {
  constexpr int kMaxDepth = 6;
  double span = t1 - t0;
  double f0 = RangeGlyphFactorAt(chSet, t0);
  // A hold key jumps at t1: the value just before it is what this piece shows.
  double f1 = RangeGlyphFactorAt(chSet, t1 - span * 1e-6);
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
    // Ramp/square pieces are rational; anything else (a triangle falloff whose handles move) is not,
    // and its bend has to come from a free bezier fit before falling back to splitting.
    CubicBezierCurve generic = {};
    if (FitGenericEase(chSet, t0, t1, f0, f1, tolerance, generic)) {
      stops.push_back({t0, f0, FormatCubicBezier(generic)});
      return;
    }
    if (depth >= kMaxDepth) {
      stops.push_back({t0, f0, linear ? "linear" : FormatCubicBezier(curve)});
      return;
    }
  }
  if (depth >= kMaxDepth) {
    stops.push_back({t0, f0, "linear"});
    return;
  }
  double split = t0 + span * 0.5;
  AppendRangeGlyphPiece(chSet, t0, split, tolerance, depth + 1, stops);
  AppendRangeGlyphPiece(chSet, split, t1, tolerance, depth + 1, stops);
}

}  // namespace html_animation
}  // namespace pagx
