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

#include <string>
#include <vector>
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/nodes/Keyframe.h"

namespace pagx {

class Channel;

namespace html_animation {

/**
 * True when every key of a float channel interpolates linearly or holds. Between two keys such a
 * channel is then linear in time, which keeps a RangeSelector factor rational in time.
 */
bool IsLinearOrHoldFloatChannel(const Channel* ch);

struct RangeValues {
  double start = 0.0;
  double end = 0.0;
  double offset = 0.0;
};

/**
 * Value of a linear / hold float channel at a fractional frame. A glyph's factor crosses the
 * selector edges between keys, so its stops do not land on whole frames.
 */
double EvalLinearFloatAt(const Channel* ch, double t, double fallback);

struct CubicBezierCurve {
  double x1 = 0.0;
  double y1 = 0.0;
  double x2 = 1.0;
  double y2 = 1.0;
};

inline constexpr int kRangeGlyphEdgeCount = 7;

// One emitted stop of a glyph's factor track.
struct RangeGlyphStop {
  double time = 0.0;
  double factor = 0.0;
  std::string easing = {};
};

RangeValues RangeValuesAt(const BundleChannelSet& chSet, double t);

// The glyph's combined factor at time t, clamped exactly like the static export.
double RangeGlyphFactorAt(const BundleChannelSet& chSet, double t);

// The selector range edges against the glyph's own edges, as signed distances in text fractions.
void RangeGlyphEdgeDistances(const BundleChannelSet& chSet, double t,
                             double out[kRangeGlyphEdgeCount]);

// Which edge distances change the factor formula for a shape.
bool RangeGlyphEdgeMatters(SelectorShape shape, int edge);

// y of a CSS cubic-bezier(x1, y1, x2, y2) at progress x.
double CubicBezierEase(double x1, double y1, double x2, double y2, double x);

double RationalEaseError(double r, double a, double b);

CubicBezierCurve FitRationalEase(double r);

// Turns a pixel (and opacity) tolerance into a factor tolerance from the largest change any emitted
// value makes per unit of factor.
double RangeGlyphFactorTolerance(const RangeSelectorGlyph& glyph);

std::string FormatCubicBezier(const CubicBezierCurve& curve);

// Fits the four parameters of a cubic-bezier to one glyph factor piece. Returns false when no curve
// gets within `tolerance`.
bool FitGenericEase(const BundleChannelSet& chSet, double t0, double t1, double f0, double f1,
                    double tolerance, CubicBezierCurve& out);

// Appends the stops covering [t0, t1]. A monotonic rational piece is one stop eased by a fitted
// cubic-bezier; a piece the fit cannot reach within the tolerance is split in half.
void AppendRangeGlyphPiece(const BundleChannelSet& chSet, double t0, double t1, double tolerance,
                           int depth, std::vector<RangeGlyphStop>& stops);

}  // namespace html_animation
}  // namespace pagx
