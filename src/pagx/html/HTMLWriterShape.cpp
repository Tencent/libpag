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

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>
#include "base/utils/MathUtil.h"
#include "pagx/html/HTMLStaticImageRenderer.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/types/TrimType.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/StringParser.h"

namespace pagx {

using pag::FloatNearlyZero;

static const char* TileModeToRepeatCss(TileMode m) {
  return m == TileMode::Repeat ? "repeat" : "no-repeat";
}

std::string RectangleRadiiToCss(const std::array<float, 4>& radii) {
  auto clamped = NormalizedRectangleRadii(radii);
  if (IsUniformRoundness(clamped)) {
    return CssFloatToString(clamped[0]) + "px";
  }
  return CssFloatToString(clamped[0]) + "px " + CssFloatToString(clamped[1]) + "px " +
         CssFloatToString(clamped[2]) + "px " + CssFloatToString(clamped[3]) + "px";
}

float HTMLWriter::StrokeExtentPad(const Stroke* stroke) {
  if (stroke == nullptr || !(stroke->width > 0.0f)) {
    return 0.0f;
  }
  // The static viewport keeps the paddings it always had: a non-centred stroke gets twice the
  // width, a centred one its full width.
  switch (stroke->align) {
    case StrokeAlign::Inside:
    case StrokeAlign::Outside:
      return stroke->width * 2.0f;
    case StrokeAlign::Center:
    default:
      return stroke->width;
  }
}

bool HTMLWriter::ComputeGeosBoundingBox(const std::vector<GeoInfo>& geos, float pad,
                                        bool useModifiedPathData, float& outX, float& outY,
                                        float& outW, float& outH) {
  float x0 = 1e9f;
  float y0 = 1e9f;
  float x1 = -1e9f;
  float y1 = -1e9f;
  for (const auto& g : geos) {
    float gx = 0, gy = 0, gw = 0, gh = 0;
    bool handled = false;
    if (useModifiedPathData && !g.modifiedPathData.empty()) {
      PathData pd = PathDataFromSVGString(g.modifiedPathData);
      if (!pd.isEmpty()) {
        Rect b = pd.getBounds();
        gx = b.x;
        gy = b.y;
        gw = b.width;
        gh = b.height;
        handled = true;
      }
    }
    if (!handled) {
      switch (g.type) {
        case NodeType::Rectangle: {
          auto r = static_cast<const Rectangle*>(g.element);
          auto pos = r->renderPosition();
          auto size = r->renderSize();
          gx = pos.x - size.width / 2;
          gy = pos.y - size.height / 2;
          gw = size.width;
          gh = size.height;
          break;
        }
        case NodeType::Ellipse: {
          auto e = static_cast<const Ellipse*>(g.element);
          auto pos = e->renderPosition();
          auto size = e->renderSize();
          gx = pos.x - size.width / 2;
          gy = pos.y - size.height / 2;
          gw = size.width;
          gh = size.height;
          break;
        }
        case NodeType::Path: {
          auto p = static_cast<const Path*>(g.element);
          if (p->data && !p->data->isEmpty()) {
            Rect b = p->data->getBounds();
            float scale = p->renderScale();
            auto ppos = p->renderPosition();
            gx = ppos.x + b.x * scale;
            gy = ppos.y + b.y * scale;
            gw = b.width * scale;
            gh = b.height * scale;
          }
          break;
        }
        case NodeType::Polystar: {
          auto ps = static_cast<const Polystar*>(g.element);
          auto ppos = ps->renderPosition();
          float r = std::max(ps->renderOuterRadius(), ps->renderInnerRadius());
          gx = ppos.x - r;
          gy = ppos.y - r;
          gw = r * 2;
          gh = r * 2;
          break;
        }
        default:
          break;
      }
    }
    x0 = std::min(x0, gx - pad);
    y0 = std::min(y0, gy - pad);
    x1 = std::max(x1, gx + gw + pad);
    y1 = std::max(y1, gy + gh + pad);
  }
  float w = x1 - x0;
  float h = y1 - y0;
  if (w <= 0 || h <= 0) {
    return false;
  }
  outX = x0;
  outY = y0;
  outW = w;
  outH = h;
  return true;
}

//==============================================================================
// Static path helpers
//==============================================================================

// Returns true when this ImagePattern's tile semantics and matrix form can be faithfully
// expressed by CSS background-{image,repeat,size,position} without rasterization. Mirror has no
// CSS equivalent and Clamp's edge-pixel extension is not expressible either, so both must continue
// through the PNG path. Rotated or skewed matrices also fall back to PNG. Pure scale, pure
// translation, and identity all map cleanly onto CSS.
static bool ImagePatternCSSable(const ImagePattern* p) {
  bool xOk = (p->tileModeX == TileMode::Repeat || p->tileModeX == TileMode::Decal);
  bool yOk = (p->tileModeY == TileMode::Repeat || p->tileModeY == TileMode::Decal);
  if (!xOk || !yOk) {
    return false;
  }
  if (!FloatNearlyZero(p->matrix.b) || !FloatNearlyZero(p->matrix.c)) {
    return false;
  }
  return true;
}

// Emit a cubic Bezier segment with control points perpendicular to the radial direction,
// matching the native renderer's AddCurveToPath algorithm.
static void AppendPolystarCurve(std::string& d, float centerX, float centerY, float angleDelta,
                                float dx1, float dy1, float roundness1, float dx2, float dy2,
                                float roundness2) {
  float cp1x = dx1 - dy1 * roundness1 * angleDelta + centerX;
  float cp1y = dy1 + dx1 * roundness1 * angleDelta + centerY;
  float cp2x = dx2 + dy2 * roundness2 * angleDelta + centerX;
  float cp2y = dy2 - dx2 * roundness2 * angleDelta + centerY;
  d += "C" + CssFloatToString(cp1x) + "," + CssFloatToString(cp1y) + " " + CssFloatToString(cp2x) +
       "," + CssFloatToString(cp2y) + " " + CssFloatToString(dx2 + centerX) + "," +
       CssFloatToString(dy2 + centerY);
}

PolystarValues PolystarValuesFrom(const Polystar* ps) {
  PolystarValues values = {};
  auto center = ps->renderPosition();
  values.centerX = center.x;
  values.centerY = center.y;
  values.pointCount = ps->pointCount;
  values.outerRadius = ps->renderOuterRadius();
  values.innerRadius = ps->renderInnerRadius();
  values.outerRoundness = ps->outerRoundness;
  values.innerRoundness = ps->innerRoundness;
  values.rotation = ps->rotation;
  return values;
}

std::string BuildPolystarPath(const Polystar* ps) {
  return BuildPolystarPath(ps, PolystarValuesFrom(ps));
}

std::string BuildPolystarPath(const Polystar* ps, const PolystarValues& values) {
  return BuildPolystarPath(ps, values, false);
}

std::string BuildPolystarPath(const Polystar* ps, const PolystarValues& values, bool forceCurves) {
  if (!(values.pointCount > 0.0f) || !std::isfinite(values.pointCount)) {
    return {};
  }
  float centerX = values.centerX;
  float centerY = values.centerY;
  float outerR = values.outerRadius;
  float innerR = values.innerRadius;
  bool isStar = ps->type == PolystarType::Star;

  if (isStar) {
    float direction = ps->reversed ? -1.0f : 1.0f;
    float angleStep = static_cast<float>(M_PI) / values.pointCount;
    float currentAngle = (values.rotation - 90.0f) * static_cast<float>(M_PI) / 180.0f;
    int numPoints = static_cast<int>(std::ceil(values.pointCount)) * 2;
    float decimalPart = values.pointCount - std::floor(values.pointCount);
    int decimalIndex = -2;
    if (decimalPart != 0.0f) {
      decimalIndex = direction > 0 ? 1 : numPoints - 3;
      currentAngle -= angleStep * decimalPart * 2.0f;
    }

    float firstDx = outerR * std::cos(currentAngle);
    float firstDy = outerR * std::sin(currentAngle);
    float lastDx = firstDx;
    float lastDy = firstDy;

    std::string d;
    d.reserve(static_cast<size_t>(numPoints) * 50);
    d += "M" + CssFloatToString(lastDx + centerX) + "," + CssFloatToString(lastDy + centerY);

    bool outerFlag = false;
    for (int i = 0; i < numPoints; i++) {
      float angleDelta = angleStep * direction;
      float dx = 0;
      float dy = 0;
      if (i == numPoints - 1) {
        dx = firstDx;
        dy = firstDy;
      } else {
        float radius = outerFlag ? outerR : innerR;
        if (i == decimalIndex || i == decimalIndex + 1) {
          radius = innerR + decimalPart * (radius - innerR);
          angleDelta *= decimalPart;
        }
        currentAngle += angleDelta;
        dx = radius * std::cos(currentAngle);
        dy = radius * std::sin(currentAngle);
      }
      if (forceCurves || values.innerRoundness != 0.0f || values.outerRoundness != 0.0f) {
        float lastRoundness = outerFlag ? values.innerRoundness : values.outerRoundness;
        float roundness = outerFlag ? values.outerRoundness : values.innerRoundness;
        AppendPolystarCurve(d, centerX, centerY, angleDelta * 0.5f, lastDx, lastDy, lastRoundness,
                            dx, dy, roundness);
        lastDx = dx;
        lastDy = dy;
      } else {
        d += "L" + CssFloatToString(dx + centerX) + "," + CssFloatToString(dy + centerY);
      }
      outerFlag = !outerFlag;
    }
    d += "Z";
    return d;
  }

  // Polygon
  int numPoints = static_cast<int>(std::floor(values.pointCount));
  if (numPoints < 1) {
    return {};
  }
  float direction = ps->reversed ? -1.0f : 1.0f;
  float angleStep = static_cast<float>(M_PI) * 2.0f / static_cast<float>(numPoints);
  float currentAngle = (values.rotation - 90.0f) * static_cast<float>(M_PI) / 180.0f;

  float firstDx = outerR * std::cos(currentAngle);
  float firstDy = outerR * std::sin(currentAngle);
  float lastDx = firstDx;
  float lastDy = firstDy;

  std::string d;
  d.reserve(static_cast<size_t>(numPoints) * 50);
  d += "M" + CssFloatToString(lastDx + centerX) + "," + CssFloatToString(lastDy + centerY);

  float angleDelta = angleStep * direction;
  for (int i = 1; i < numPoints; i++) {
    currentAngle += angleDelta;
    float dx = outerR * std::cos(currentAngle);
    float dy = outerR * std::sin(currentAngle);
    if (values.outerRoundness != 0.0f) {
      AppendPolystarCurve(d, centerX, centerY, angleDelta * 0.25f, lastDx, lastDy,
                          values.outerRoundness, dx, dy, values.outerRoundness);
    } else {
      d += "L" + CssFloatToString(dx + centerX) + "," + CssFloatToString(dy + centerY);
    }
    lastDx = dx;
    lastDy = dy;
  }
  if (values.outerRoundness != 0.0f) {
    AppendPolystarCurve(d, centerX, centerY, angleDelta * 0.25f, lastDx, lastDy,
                        values.outerRoundness, firstDx, firstDy, values.outerRoundness);
  }
  d += "Z";
  return d;
}

// Compute signed area of a path to determine winding direction.
// Positive = clockwise, negative = counter-clockwise.
namespace {
// The shoelace sum stores twice the signed area in squared SVG coordinate units. Keep this
// threshold tiny so only degenerate contour noise is ignored, not real thin geometry.
static constexpr float CONTOUR_AREA_EPSILON = 1.0f / (1 << 12);

struct SignedAreaVisitor {
  float area = 0.0f;
  Point startPoint = {};
  Point currentPoint = {};
  void operator()(PathVerb verb, const Point* pts) {
    switch (verb) {
      case PathVerb::Move:
        startPoint = pts[0];
        currentPoint = pts[0];
        break;
      case PathVerb::Line:
        area += (currentPoint.x * pts[0].y - pts[0].x * currentPoint.y);
        currentPoint = pts[0];
        break;
      case PathVerb::Quad:
        area += (currentPoint.x * pts[1].y - pts[1].x * currentPoint.y);
        currentPoint = pts[1];
        break;
      case PathVerb::Cubic:
        area += (currentPoint.x * pts[2].y - pts[2].x * currentPoint.y);
        currentPoint = pts[2];
        break;
      case PathVerb::Close:
        area += (currentPoint.x * startPoint.y - startPoint.x * currentPoint.y);
        currentPoint = startPoint;
        break;
    }
  }
};
}  // namespace

float ComputePathSignedArea(const PathData& pathData) {
  SignedAreaVisitor visitor;
  pathData.forEach(std::ref(visitor));
  return visitor.area / 2.0f;
}

bool IsPathClockwise(const PathData& pathData) {
  return ComputePathSignedArea(pathData) > 0;
}

// Ensures every contour in the path has the specified winding direction. For multi-contour paths
// (e.g. stroke outlines with outer CW ring + inner CCW ring), reversing the entire path as a unit
// destroys the relative winding relationship. This function reverses only those individual contours
// whose direction does not match `clockwise`, preserving the intended fill semantics.
static std::string EnsureContoursDirection(const PathData& pathData, bool clockwise) {
  struct Segment {
    PathVerb verb = PathVerb::Move;
    std::vector<Point> points = {};
  };
  struct Contour {
    Point startPoint = {};
    std::vector<Segment> segments = {};
    bool closed = false;
  };
  std::vector<Contour> contours = {};
  Contour currentContour = {};
  bool hasContour = false;

  struct ContourVisitor {
    std::vector<Contour>& contours;
    Contour& currentContour;
    bool& hasContour;
    void operator()(PathVerb verb, const Point* pts) {
      switch (verb) {
        case PathVerb::Move:
          if (hasContour) {
            contours.push_back(std::move(currentContour));
            currentContour = {};
          }
          currentContour.startPoint = pts[0];
          hasContour = true;
          break;
        case PathVerb::Line: {
          Segment seg = {PathVerb::Line, {pts[0]}};
          currentContour.segments.push_back(std::move(seg));
          break;
        }
        case PathVerb::Quad: {
          Segment seg = {PathVerb::Quad, {pts[0], pts[1]}};
          currentContour.segments.push_back(std::move(seg));
          break;
        }
        case PathVerb::Cubic: {
          Segment seg = {PathVerb::Cubic, {pts[0], pts[1], pts[2]}};
          currentContour.segments.push_back(std::move(seg));
          break;
        }
        case PathVerb::Close:
          currentContour.closed = true;
          break;
      }
    }
  };
  ContourVisitor visitor{contours, currentContour, hasContour};
  pathData.forEach(std::ref(visitor));
  if (hasContour) {
    contours.push_back(std::move(currentContour));
  }

  std::string result;
  for (auto& contour : contours) {
    // Compute signed area for this contour.
    float area = 0;
    Point cur = contour.startPoint;
    for (auto& seg : contour.segments) {
      Point end = seg.points.back();
      area += (cur.x * end.y - end.x * cur.y);
      cur = end;
    }
    if (contour.closed) {
      area += (cur.x * contour.startPoint.y - contour.startPoint.x * cur.y);
    }
    bool keepOriginalDirection = std::abs(area) <= CONTOUR_AREA_EPSILON || (area > 0) == clockwise;

    if (keepOriginalDirection) {
      // Emit contour as-is.
      result += "M" + CssFloatToString(contour.startPoint.x) + " " +
                CssFloatToString(contour.startPoint.y);
      for (auto& seg : contour.segments) {
        switch (seg.verb) {
          case PathVerb::Line:
            result +=
                "L" + CssFloatToString(seg.points[0].x) + " " + CssFloatToString(seg.points[0].y);
            break;
          case PathVerb::Quad:
            result += "Q" + CssFloatToString(seg.points[0].x) + " " +
                      CssFloatToString(seg.points[0].y) + " " + CssFloatToString(seg.points[1].x) +
                      " " + CssFloatToString(seg.points[1].y);
            break;
          case PathVerb::Cubic:
            result += "C" + CssFloatToString(seg.points[0].x) + " " +
                      CssFloatToString(seg.points[0].y) + " " + CssFloatToString(seg.points[1].x) +
                      " " + CssFloatToString(seg.points[1].y) + " " +
                      CssFloatToString(seg.points[2].x) + " " + CssFloatToString(seg.points[2].y);
            break;
          default:
            break;
        }
      }
      if (contour.closed) {
        result += "Z";
      }
    } else {
      // Emit contour reversed.
      if (contour.segments.empty()) {
        result += "M" + CssFloatToString(contour.startPoint.x) + " " +
                  CssFloatToString(contour.startPoint.y);
        if (contour.closed) {
          result += "Z";
        }
        continue;
      }
      Point newStart = contour.segments.back().points.back();
      result += "M" + CssFloatToString(newStart.x) + " " + CssFloatToString(newStart.y);
      for (int i = static_cast<int>(contour.segments.size()) - 1; i >= 0; i--) {
        auto& seg = contour.segments[static_cast<size_t>(i)];
        Point segStart = (i == 0) ? contour.startPoint
                                  : contour.segments[static_cast<size_t>(i - 1)].points.back();
        switch (seg.verb) {
          case PathVerb::Line:
            result += "L" + CssFloatToString(segStart.x) + " " + CssFloatToString(segStart.y);
            break;
          case PathVerb::Quad:
            result += "Q" + CssFloatToString(seg.points[0].x) + " " +
                      CssFloatToString(seg.points[0].y) + " " + CssFloatToString(segStart.x) + " " +
                      CssFloatToString(segStart.y);
            break;
          case PathVerb::Cubic:
            result += "C" + CssFloatToString(seg.points[1].x) + " " +
                      CssFloatToString(seg.points[1].y) + " " + CssFloatToString(seg.points[0].x) +
                      " " + CssFloatToString(seg.points[0].y) + " " + CssFloatToString(segStart.x) +
                      " " + CssFloatToString(segStart.y);
            break;
          default:
            break;
        }
      }
      if (contour.closed) {
        result += "Z";
      }
    }
  }
  return result;
}

float ComputeCubicBezierLength(Point p0, Point p1, Point p2, Point p3, int depth) {
  if (depth > 8) {
    float dx = p3.x - p0.x;
    float dy = p3.y - p0.y;
    return std::sqrt(dx * dx + dy * dy);
  }
  float chordDx = p3.x - p0.x;
  float chordDy = p3.y - p0.y;
  float chordLen = std::sqrt(chordDx * chordDx + chordDy * chordDy);
  float d01x = p1.x - p0.x, d01y = p1.y - p0.y;
  float d12x = p2.x - p1.x, d12y = p2.y - p1.y;
  float d23x = p3.x - p2.x, d23y = p3.y - p2.y;
  float polyLen = std::sqrt(d01x * d01x + d01y * d01y) + std::sqrt(d12x * d12x + d12y * d12y) +
                  std::sqrt(d23x * d23x + d23y * d23y);
  if (polyLen - chordLen < 0.01f) {
    return (polyLen + chordLen) / 2.0f;
  }
  Point m01 = {(p0.x + p1.x) / 2, (p0.y + p1.y) / 2};
  Point m12 = {(p1.x + p2.x) / 2, (p1.y + p2.y) / 2};
  Point m23 = {(p2.x + p3.x) / 2, (p2.y + p3.y) / 2};
  Point m012 = {(m01.x + m12.x) / 2, (m01.y + m12.y) / 2};
  Point m123 = {(m12.x + m23.x) / 2, (m12.y + m23.y) / 2};
  Point mid = {(m012.x + m123.x) / 2, (m012.y + m123.y) / 2};
  return ComputeCubicBezierLength(p0, m01, m012, mid, depth + 1) +
         ComputeCubicBezierLength(mid, m123, m23, p3, depth + 1);
}

float ComputeQuadBezierLength(Point p0, Point p1, Point p2) {
  Point c1 = {p0.x + 2.0f / 3.0f * (p1.x - p0.x), p0.y + 2.0f / 3.0f * (p1.y - p0.y)};
  Point c2 = {p2.x + 2.0f / 3.0f * (p1.x - p2.x), p2.y + 2.0f / 3.0f * (p1.y - p2.y)};
  return ComputeCubicBezierLength(p0, c1, c2, p2);
}

namespace {
struct PathLengthVisitor {
  float length = 0.0f;
  Point startPoint = {};
  Point currentPoint = {};
  void operator()(PathVerb verb, const Point* pts) {
    switch (verb) {
      case PathVerb::Move:
        startPoint = pts[0];
        currentPoint = pts[0];
        break;
      case PathVerb::Line: {
        float dx = pts[0].x - currentPoint.x;
        float dy = pts[0].y - currentPoint.y;
        length += std::sqrt(dx * dx + dy * dy);
        currentPoint = pts[0];
        break;
      }
      case PathVerb::Quad:
        length += ComputeQuadBezierLength(currentPoint, pts[0], pts[1]);
        currentPoint = pts[1];
        break;
      case PathVerb::Cubic:
        length += ComputeCubicBezierLength(currentPoint, pts[0], pts[1], pts[2]);
        currentPoint = pts[2];
        break;
      case PathVerb::Close: {
        float dx = startPoint.x - currentPoint.x;
        float dy = startPoint.y - currentPoint.y;
        length += std::sqrt(dx * dx + dy * dy);
        currentPoint = startPoint;
        break;
      }
    }
  }
};
}  // namespace

float ComputePathLength(const PathData& pathData) {
  PathLengthVisitor visitor;
  pathData.forEach(std::ref(visitor));
  return visitor.length;
}

void ApplyRoundCorner(const PathData& pathData, float radius, PathData& output) {
  if (radius <= 0 || pathData.isEmpty()) {
    output = pathData;
    return;
  }
  struct Segment {
    PathVerb verb = PathVerb::Line;
    Point endPoint = {};
    Point ctrl1 = {};
    Point ctrl2 = {};
  };
  struct Contour {
    Point startPoint = {};
    std::vector<Segment> segments = {};
    bool closed = false;
  };
  std::vector<Contour> contours = {};
  Contour currentContour = {};
  bool hasContour = false;

  struct Visitor {
    std::vector<Contour>& contours;
    Contour& currentContour;
    bool& hasContour;
    void operator()(PathVerb verb, const Point* pts) {
      switch (verb) {
        case PathVerb::Move:
          if (hasContour) {
            contours.push_back(std::move(currentContour));
            currentContour = {};
          }
          currentContour.startPoint = pts[0];
          hasContour = true;
          break;
        case PathVerb::Line: {
          Segment seg = {};
          seg.verb = PathVerb::Line;
          seg.endPoint = pts[0];
          currentContour.segments.push_back(seg);
          break;
        }
        case PathVerb::Quad: {
          Segment seg = {};
          seg.verb = PathVerb::Quad;
          seg.ctrl1 = pts[0];
          seg.endPoint = pts[1];
          currentContour.segments.push_back(seg);
          break;
        }
        case PathVerb::Cubic: {
          Segment seg = {};
          seg.verb = PathVerb::Cubic;
          seg.ctrl1 = pts[0];
          seg.ctrl2 = pts[1];
          seg.endPoint = pts[2];
          currentContour.segments.push_back(seg);
          break;
        }
        case PathVerb::Close:
          currentContour.closed = true;
          break;
      }
    }
  };
  Visitor visitor{contours, currentContour, hasContour};
  pathData.forEach(std::ref(visitor));
  if (hasContour) {
    contours.push_back(std::move(currentContour));
  }

  output = PathDataFromSVGString("");
  for (auto& contour : contours) {
    if (contour.segments.empty()) {
      output.moveTo(contour.startPoint.x, contour.startPoint.y);
      if (contour.closed) {
        output.close();
      }
      continue;
    }
    size_t n = contour.segments.size();

    // Some generators (e.g. Polystar) close a path by appending an explicit "L startPoint"
    // segment followed by a Close verb, so the last segment's endPoint is identical to
    // startPoint.  When ApplyRoundCorner processes vi=0 it looks up prevVertex as
    // segments[n-1].endPoint — which then equals vertex (startPoint) and produces a
    // zero-length incoming edge, causing the rounding code to fall into the degenerate
    // branch and skip the corner entirely.  Strip the redundant segment so the caller
    // sees a clean n-sided polygon.
    if (contour.closed && n >= 2) {
      const auto& lastPt = contour.segments[n - 1].endPoint;
      const auto& sp = contour.startPoint;
      if (contour.segments[n - 1].verb == PathVerb::Line && std::abs(lastPt.x - sp.x) < 0.001f &&
          std::abs(lastPt.y - sp.y) < 0.001f) {
        n -= 1;  // drop the degenerate closing segment
      }
    }

    std::vector<Point> vertices = {};
    vertices.reserve(n + 1);
    vertices.push_back(contour.startPoint);
    for (size_t i = 0; i < n; i++) {
      vertices.push_back(contour.segments[i].endPoint);
    }
    size_t vertexCount = vertices.size();

    size_t loopCount = contour.closed ? vertexCount : n;
    bool firstOutput = true;

    for (size_t vi = 0; vi < loopCount; vi++) {
      Point vertex = vertices[vi];

      bool incomingIsLine = (vi == 0) ? true : (contour.segments[vi - 1].verb == PathVerb::Line);
      bool outgoingIsLine = (vi < n) ? (contour.segments[vi].verb == PathVerb::Line) : true;

      bool hasPrev = (vi > 0) || contour.closed;

      if (!hasPrev || !incomingIsLine || !outgoingIsLine) {
        if (firstOutput) {
          output.moveTo(vertex.x, vertex.y);
          firstOutput = false;
        }
        if (vi < n) {
          auto& seg = contour.segments[vi];
          if (seg.verb == PathVerb::Line) {
            output.lineTo(seg.endPoint.x, seg.endPoint.y);
          } else if (seg.verb == PathVerb::Quad) {
            output.quadTo(seg.ctrl1.x, seg.ctrl1.y, seg.endPoint.x, seg.endPoint.y);
          } else if (seg.verb == PathVerb::Cubic) {
            output.cubicTo(seg.ctrl1.x, seg.ctrl1.y, seg.ctrl2.x, seg.ctrl2.y, seg.endPoint.x,
                           seg.endPoint.y);
          }
        }
        continue;
      }

      Point prevVertex = {};
      if (vi == 0) {
        prevVertex = contour.segments[n - 1].endPoint;
      } else if (vi == 1) {
        prevVertex = contour.startPoint;
      } else {
        prevVertex = contour.segments[vi - 2].endPoint;
      }
      Point nextVertex = (vi < n) ? contour.segments[vi].endPoint : contour.startPoint;

      float dx1 = vertex.x - prevVertex.x;
      float dy1 = vertex.y - prevVertex.y;
      float dx2 = nextVertex.x - vertex.x;
      float dy2 = nextVertex.y - vertex.y;
      float len1 = std::sqrt(dx1 * dx1 + dy1 * dy1);
      float len2 = std::sqrt(dx2 * dx2 + dy2 * dy2);

      if (len1 < 0.001f || len2 < 0.001f) {
        if (firstOutput) {
          output.moveTo(vertex.x, vertex.y);
          firstOutput = false;
        }
        if (vi < n) {
          output.lineTo(contour.segments[vi].endPoint.x, contour.segments[vi].endPoint.y);
        }
        continue;
      }

      // Compute the angle between the two edge directions emanating from the vertex.
      // Skia reverses the incoming tangent so both vectors point away from the vertex:
      // dir1 = normalized direction from vertex toward prevVertex (reversed incoming edge).
      // dir2 = normalized direction from vertex toward nextVertex (outgoing edge).
      float ndx1 = -dx1 / len1, ndy1 = -dy1 / len1;
      float ndx2 = dx2 / len2, ndy2 = dy2 / len2;
      float dot = ndx1 * ndx2 + ndy1 * ndy2;
      dot = std::max(-1.0f, std::min(1.0f, dot));
      float halfAngle = std::acos(dot) / 2.0f;
      float sinHalf = std::sin(halfAngle);
      float cosHalf = std::cos(halfAngle);
      float tanHalf = (sinHalf > 1e-6f) ? (sinHalf / cosHalf) : 1e9f;

      // tangentDistance = radius / tan(halfAngle): distance from vertex along each edge to the
      // arc tangent point. Clamp so it doesn't exceed half the edge length.
      float tangentDist = radius / tanHalf;
      tangentDist = std::min({tangentDist, len1 / 2.0f, len2 / 2.0f});
      float t1 = tangentDist / len1;
      float t2 = tangentDist / len2;
      Point p1 = {vertex.x - dx1 * t1, vertex.y - dy1 * t1};
      Point p2 = {vertex.x + dx2 * t2, vertex.y + dy2 * t2};

      // Angle-adaptive bezier handle length matching Skia's ArcCubicBezierHandleLength:
      // 1. Compute the chord between the two tangent points.
      // 2. Derive the circle radius from chord and the angle between the tangent vectors.
      // 3. handleLength = (4*(1-cos(α/2)))/(3*sin(α/2)) * circleRadius
      // The tangent vectors at p1 (toward vertex) and p2 (away from vertex) subtend angle
      // = π - interiorAngle = arcAngle, which is also the arc's sweep angle.
      float arcAngle = static_cast<float>(M_PI) - 2.0f * halfAngle;
      float sinHalfArc = std::sin(arcAngle / 2.0f);
      float cosHalfArc = std::cos(arcAngle / 2.0f);
      float handleFraction = 0;
      if (std::abs(sinHalfArc) > 1e-6f) {
        float chordX = p2.x - p1.x;
        float chordY = p2.y - p1.y;
        float chord = std::sqrt(chordX * chordX + chordY * chordY);
        float circleRadius = (chord / 2.0f) / sinHalfArc;
        handleFraction = (4.0f * (1.0f - cosHalfArc)) / (3.0f * sinHalfArc) * circleRadius;
      }
      Point cp1 = {p1.x - ndx1 * handleFraction, p1.y - ndy1 * handleFraction};
      Point cp2 = {p2.x - ndx2 * handleFraction, p2.y - ndy2 * handleFraction};

      if (firstOutput) {
        output.moveTo(p1.x, p1.y);
        firstOutput = false;
      } else {
        output.lineTo(p1.x, p1.y);
      }
      output.cubicTo(cp1.x, cp1.y, cp2.x, cp2.y, p2.x, p2.y);
      if (vi == n - 1 && !contour.closed) {
        output.lineTo(contour.segments[vi].endPoint.x, contour.segments[vi].endPoint.y);
      }
    }
    if (contour.closed) {
      output.close();
    }
  }
}

void ReversePathData(const PathData& pathData, PathData& output) {
  if (pathData.isEmpty()) {
    output = pathData;
    return;
  }
  struct Segment {
    PathVerb verb = PathVerb::Move;
    std::vector<Point> points = {};
  };
  struct Contour {
    Point startPoint = {};
    std::vector<Segment> segments = {};
    bool closed = false;
  };
  std::vector<Contour> contours = {};
  Contour currentContour = {};
  bool hasContour = false;

  struct Visitor {
    std::vector<Contour>& contours;
    Contour& currentContour;
    bool& hasContour;
    void operator()(PathVerb verb, const Point* pts) {
      switch (verb) {
        case PathVerb::Move:
          if (hasContour) {
            contours.push_back(std::move(currentContour));
            currentContour = {};
          }
          currentContour.startPoint = pts[0];
          hasContour = true;
          break;
        case PathVerb::Line: {
          Segment seg = {PathVerb::Line, {pts[0]}};
          currentContour.segments.push_back(std::move(seg));
          break;
        }
        case PathVerb::Quad: {
          Segment seg = {PathVerb::Quad, {pts[0], pts[1]}};
          currentContour.segments.push_back(std::move(seg));
          break;
        }
        case PathVerb::Cubic: {
          Segment seg = {PathVerb::Cubic, {pts[0], pts[1], pts[2]}};
          currentContour.segments.push_back(std::move(seg));
          break;
        }
        case PathVerb::Close:
          currentContour.closed = true;
          break;
      }
    }
  };
  Visitor visitor{contours, currentContour, hasContour};
  pathData.forEach(std::ref(visitor));
  if (hasContour) {
    contours.push_back(std::move(currentContour));
  }

  output = PathDataFromSVGString("");
  for (auto& contour : contours) {
    if (contour.segments.empty()) {
      output.moveTo(contour.startPoint.x, contour.startPoint.y);
      if (contour.closed) {
        output.close();
      }
      continue;
    }
    auto& lastSeg = contour.segments.back();
    Point newStart = lastSeg.points.back();
    output.moveTo(newStart.x, newStart.y);

    for (int i = static_cast<int>(contour.segments.size()) - 1; i >= 0; i--) {
      auto& seg = contour.segments[static_cast<size_t>(i)];
      Point segStart = (i == 0) ? contour.startPoint
                                : contour.segments[static_cast<size_t>(i - 1)].points.back();
      switch (seg.verb) {
        case PathVerb::Line:
          output.lineTo(segStart.x, segStart.y);
          break;
        case PathVerb::Quad:
          output.quadTo(seg.points[0].x, seg.points[0].y, segStart.x, segStart.y);
          break;
        case PathVerb::Cubic:
          output.cubicTo(seg.points[1].x, seg.points[1].y, seg.points[0].x, seg.points[0].y,
                         segStart.x, segStart.y);
          break;
        default:
          break;
      }
    }
    if (contour.closed) {
      output.close();
    }
  }
}

namespace {
struct TransformPathVisitor {
  const Matrix& matrix;
  PathData& result;
  void operator()(PathVerb verb, const Point* pts) {
    switch (verb) {
      case PathVerb::Move: {
        Point p = matrix.mapPoint(pts[0]);
        result.moveTo(p.x, p.y);
        break;
      }
      case PathVerb::Line: {
        Point p = matrix.mapPoint(pts[0]);
        result.lineTo(p.x, p.y);
        break;
      }
      case PathVerb::Quad: {
        Point c = matrix.mapPoint(pts[0]);
        Point p = matrix.mapPoint(pts[1]);
        result.quadTo(c.x, c.y, p.x, p.y);
        break;
      }
      case PathVerb::Cubic: {
        Point c1 = matrix.mapPoint(pts[0]);
        Point c2 = matrix.mapPoint(pts[1]);
        Point p = matrix.mapPoint(pts[2]);
        result.cubicTo(c1.x, c1.y, c2.x, c2.y, p.x, p.y);
        break;
      }
      case PathVerb::Close:
        result.close();
        break;
    }
  }
};
}  // namespace

std::string TransformPathDataToSVG(const PathData& pathData, const Matrix& m) {
  PathData result = PathDataFromSVGString("");
  TransformPathVisitor visitor{m, result};
  pathData.forEach(std::ref(visitor));
  return PathDataToSVGString(result);
}

RepeaterValues RepeaterValuesFrom(const Repeater* rep) {
  RepeaterValues values = {};
  values.anchorX = rep->anchor.x;
  values.anchorY = rep->anchor.y;
  values.positionX = rep->position.x;
  values.positionY = rep->position.y;
  values.scaleX = rep->scale.x;
  values.scaleY = rep->scale.y;
  values.rotation = rep->rotation;
  values.offset = rep->offset;
  values.startAlpha = rep->startAlpha;
  values.endAlpha = rep->endAlpha;
  return values;
}

Matrix BuildRepeaterCopyMatrixAtProg(const Repeater* rep, float prog, float rotation) {
  RepeaterValues values = RepeaterValuesFrom(rep);
  values.rotation = rotation;
  return BuildRepeaterCopyMatrixAtProg(rep, prog, values);
}

Matrix BuildRepeaterCopyMatrixAtProg(const Repeater* /*rep*/, float prog,
                                     const RepeaterValues& values) {
  // Mirror the per-copy transform formula writeRepeater applies in HTMLWriterText.cpp. The
  // factoring is deliberate: anchor-out → scale → rotate → translate → anchor-in, composed
  // right-to-left so the anchor (0,0) by default) stays fixed while each copy moves by a
  // progressive delta. Using a shared helper keeps path-level geometry expansion (used when
  // a Repeater lives inside a Group) in lockstep with DOM-level copy emission (outer path).
  Matrix m = {};
  if (!FloatNearlyZero(values.anchorX) || !FloatNearlyZero(values.anchorY)) {
    m = Matrix::Translate(-values.anchorX, -values.anchorY);
  }
  float sx = std::pow(values.scaleX, prog);
  float sy = std::pow(values.scaleY, prog);
  if (!FloatNearlyZero(sx - 1.0f) || !FloatNearlyZero(sy - 1.0f)) {
    m = Matrix::Scale(sx, sy) * m;
  }
  float rot = values.rotation * prog;
  if (!FloatNearlyZero(rot)) {
    m = Matrix::Rotate(rot) * m;
  }
  float px = values.positionX * prog;
  float py = values.positionY * prog;
  if (!FloatNearlyZero(px) || !FloatNearlyZero(py)) {
    m = Matrix::Translate(px, py) * m;
  }
  if (!FloatNearlyZero(values.anchorX) || !FloatNearlyZero(values.anchorY)) {
    m = Matrix::Translate(values.anchorX, values.anchorY) * m;
  }
  return m;
}

Matrix BuildRepeaterCopyMatrix(const Repeater* rep, int i, float rotation) {
  int n = static_cast<int>(std::ceil(rep->copies));
  int idx = (rep->order == RepeaterOrder::AboveOriginal) ? i : (n - 1 - i);
  return BuildRepeaterCopyMatrixAtProg(rep, static_cast<float>(idx) + rep->offset, rotation);
}

Matrix BuildRepeaterCopyMatrix(const Repeater* rep, int i) {
  return BuildRepeaterCopyMatrix(rep, i, rep->rotation);
}

static bool StrokeHasDashes(const Stroke* stroke) {
  return stroke != nullptr && !stroke->dashes.empty();
}

// Emits the contour with the native start point and direction: Ellipse at 12 o'clock, Rectangle at
// its top-right corner, `reversed` flipping the direction. A dash phase and a trim window measure
// from there. Corners are cubics, an approximation of the native conic. When a contour rule
// changes here, check RectToPathData() and EllipseToPathData() below, which emit exact arcs.
void GeoToPathData(const Element* element, NodeType type, PathData& pathData) {
  GeoToPathData(element, type, pathData, nullptr);
}

void GeoToPathData(const Element* element, NodeType type, PathData& pathData,
                   const GeometryOverrides* overrides, bool forceCurves) {
  pathData = PathDataFromSVGString("");
  switch (type) {
    case NodeType::Rectangle: {
      auto r = static_cast<const Rectangle*>(element);
      auto pos = overrides != nullptr && overrides->hasPosition ? overrides->position
                                                                : r->renderPosition();
      auto staticSize = r->renderSize();
      float w = overrides != nullptr && overrides->hasSize ? overrides->width : staticSize.width;
      float h = overrides != nullptr && overrides->hasSize ? overrides->height : staticSize.height;
      std::array<float, 4> radii = r->resolvedRoundness();
      if (overrides != nullptr && overrides->hasRoundness) {
        radii = overrides->roundness;
      }
      float x = pos.x - w / 2;
      float y = pos.y - h / 2;
      RoundedRectPath outline = {};
      outline.bounds = Rect::MakeXYWH(x, y, w, h);
      outline.radii = radii;
      outline.smoothness = r->resolvedSmoothness();
      outline.reversed = r->reversed;
      outline.forceCurves = forceCurves;
      AppendRoundedRectPath(&pathData, outline);
      break;
    }
    case NodeType::Ellipse: {
      auto e = static_cast<const Ellipse*>(element);
      auto pos = e->renderPosition();
      auto size = e->renderSize();
      float cx = pos.x;
      float cy = pos.y;
      float rx = size.width / 2;
      float ry = size.height / 2;
      float kx = rx * BEZIER_KAPPA;
      float ky = ry * BEZIER_KAPPA;
      // Match native (tgfx/Skia) start point: top center (12 o'clock), CW direction.
      pathData.moveTo(cx, cy - ry);
      if (e->reversed) {
        pathData.cubicTo(cx - kx, cy - ry, cx - rx, cy - ky, cx - rx, cy);
        pathData.cubicTo(cx - rx, cy + ky, cx - kx, cy + ry, cx, cy + ry);
        pathData.cubicTo(cx + kx, cy + ry, cx + rx, cy + ky, cx + rx, cy);
        pathData.cubicTo(cx + rx, cy - ky, cx + kx, cy - ry, cx, cy - ry);
      } else {
        pathData.cubicTo(cx + kx, cy - ry, cx + rx, cy - ky, cx + rx, cy);
        pathData.cubicTo(cx + rx, cy + ky, cx + kx, cy + ry, cx, cy + ry);
        pathData.cubicTo(cx - kx, cy + ry, cx - rx, cy + ky, cx - rx, cy);
        pathData.cubicTo(cx - rx, cy - ky, cx - kx, cy - ry, cx, cy - ry);
      }
      pathData.close();
      break;
    }
    case NodeType::Path: {
      auto p = static_cast<const Path*>(element);
      if (p->data) {
        if (p->reversed) {
          ReversePathData(*p->data, pathData);
        } else {
          pathData = *p->data;
        }
        float scale = p->renderScale();
        auto pos = p->renderPosition();
        if (scale != 1.0f || pos.x != 0.0f || pos.y != 0.0f) {
          Matrix m = Matrix::Scale(scale, scale);
          m.tx = pos.x;
          m.ty = pos.y;
          pathData.transform(m);
        }
      }
      break;
    }
    case NodeType::Polystar: {
      auto ps = static_cast<const Polystar*>(element);
      std::string d = BuildPolystarPath(ps);
      if (!d.empty()) {
        pathData = PathDataFromSVGString(d);
      }
      break;
    }
    default:
      break;
  }
}

// The clip uses box-local coordinates so it follows the CSS box during position animation.
std::string RectangleClipPath(const Rectangle* rect, float width, float height,
                              const std::array<float, 4>& radii) {
  RoundedRectPath outline = {};
  outline.bounds = Rect::MakeXYWH(0, 0, width, height);
  outline.radii = radii;
  outline.smoothness = rect->resolvedSmoothness();
  outline.reversed = rect->reversed;
  outline.forceCurves = true;
  PathData path = PathDataFromSVGString("");
  AppendRoundedRectPath(&path, outline);
  return "path('" + PathDataToSVGString(path) + "')";
}

static std::string RoundedRectanglePathData(const Rectangle* rect, bool forceCurves = false) {
  PathData pathData = PathDataFromSVGString("");
  GeoToPathData(rect, NodeType::Rectangle, pathData, nullptr, forceCurves);
  return PathDataToSVGString(pathData);
}

// Emits exact `A` arcs, unlike the cubics in GeoToPathData(), while following the native traversal
// order: top-right start, `reversed` walking the other way, corners rounded in that same order.
std::string RectToPathData(const Rectangle* r) {
  auto pos = r->renderPosition();
  auto size = r->renderSize();
  float x = pos.x - size.width / 2;
  float y = pos.y - size.height / 2;
  float w = size.width;
  float h = size.height;
  // tgfx starts its rectangle path at the top-right corner (SkRRect startIndex=2 degrades to
  // SkPath::addRect with startIndex=1 for zero-roundness) and walks clockwise in screen space
  // (y-axis down): top-right -> bottom-right -> bottom-left -> top-left -> close. For non-dashed
  // fills/strokes this is invisible, but `stroke-dasharray` relies on absolute path length from
  // the starting point, so we must match tgfx's start corner *and* traversal direction verbatim
  // or dashes land at different phases on each edge (breaks stroke_dash_offset_cycle).
  auto radii = ScaledRectangleRadii(r, w, h);
  if (r->resolvedSmoothness() > 0.0f && HasVisibleRoundness(radii)) {
    // CSS border-radius and SVG arcs cannot express a smooth corner, even when all four radii are
    // equal, so route smooth corners through the shared tgfx contour instead.
    return RoundedRectanglePathData(r);
  }
  if (!HasVisibleRoundness(radii)) {
    if (r->reversed) {
      // Counter-clockwise in screen space from top-right:
      // (x+w,y) -> (x,y) -> (x,y+h) -> (x+w,y+h) -> close.
      return "M" + CssFloatToString(x + w) + "," + CssFloatToString(y) + "H" + CssFloatToString(x) +
             "V" + CssFloatToString(y + h) + "H" + CssFloatToString(x + w) + "Z";
    }
    // Clockwise in screen space from top-right:
    // (x+w,y) -> (x+w,y+h) -> (x,y+h) -> (x,y) -> close.
    return "M" + CssFloatToString(x + w) + "," + CssFloatToString(y) + "V" +
           CssFloatToString(y + h) + "H" + CssFloatToString(x) + "V" + CssFloatToString(y) + "Z";
  }
  const float tl = radii[0];
  const float tr = radii[1];
  const float br = radii[2];
  const float bl = radii[3];
  std::string d;
  if (r->reversed) {
    // Counter-clockwise from the right edge's upper tangent: round the top-right corner first and
    // then walk the top edge leftwards, which is the order the native contour uses. Keeping the
    // sweep flag at 0 while walking the edges in the clockwise order instead would turn every
    // corner inwards, so the whole traversal order has to follow the direction.
    d += "M" + CssFloatToString(x + w) + "," + CssFloatToString(y + tr);
    if (tr > 0.0f) {
      d += "A" + CssFloatToString(tr) + "," + CssFloatToString(tr) + " 0 0 0 " +
           CssFloatToString(x + w - tr) + "," + CssFloatToString(y);
    }
    d += "H" + CssFloatToString(x + tl);
    if (tl > 0.0f) {
      d += "A" + CssFloatToString(tl) + "," + CssFloatToString(tl) + " 0 0 0 " +
           CssFloatToString(x) + "," + CssFloatToString(y + tl);
    }
    d += "V" + CssFloatToString(y + h - bl);
    if (bl > 0.0f) {
      d += "A" + CssFloatToString(bl) + "," + CssFloatToString(bl) + " 0 0 0 " +
           CssFloatToString(x + bl) + "," + CssFloatToString(y + h);
    }
    d += "H" + CssFloatToString(x + w - br);
    if (br > 0.0f) {
      d += "A" + CssFloatToString(br) + "," + CssFloatToString(br) + " 0 0 0 " +
           CssFloatToString(x + w) + "," + CssFloatToString(y + h - br);
    }
    d += "Z";
  } else {
    // Clockwise from top-right, starting just past the top-right round corner (SkRRect
    // startIndex=2 puts the move-to at the corner's bottom tangent and walks along the right
    // edge downward first).
    d += "M" + CssFloatToString(x + w) + "," + CssFloatToString(y + tr);
    d += "V" + CssFloatToString(y + h - br);
    if (br > 0.0f) {
      d += "A" + CssFloatToString(br) + "," + CssFloatToString(br) + " 0 0 1 " +
           CssFloatToString(x + w - br) + "," + CssFloatToString(y + h);
    }
    d += "H" + CssFloatToString(x + bl);
    if (bl > 0.0f) {
      d += "A" + CssFloatToString(bl) + "," + CssFloatToString(bl) + " 0 0 1 " +
           CssFloatToString(x) + "," + CssFloatToString(y + h - bl);
    }
    d += "V" + CssFloatToString(y + tl);
    if (tl > 0.0f) {
      d += "A" + CssFloatToString(tl) + "," + CssFloatToString(tl) + " 0 0 1 " +
           CssFloatToString(x + tl) + "," + CssFloatToString(y);
    }
    d += "H" + CssFloatToString(x + w - tr);
    if (tr > 0.0f) {
      d += "A" + CssFloatToString(tr) + "," + CssFloatToString(tr) + " 0 0 1 " +
           CssFloatToString(x + w) + "," + CssFloatToString(y + tr);
    }
    d += "Z";
  }
  return d;
}

// Emits exact half-turn `A` arcs but starts at 9 o'clock, not at the native 12 o'clock, so it is
// only safe where the contour start is not observed. That start point is a known defect rather
// than a precision choice: the Intersect base path built from it is stroked and stays misaligned
// with the native boolean result.
std::string EllipseToPathData(const Ellipse* e) {
  auto pos = e->renderPosition();
  auto size = e->renderSize();
  float cx = pos.x;
  float cy = pos.y;
  float rx = size.width / 2;
  float ry = size.height / 2;
  const char* sweep = e->reversed ? "0" : "1";
  return "M" + CssFloatToString(cx - rx) + "," + CssFloatToString(cy) + "A" + CssFloatToString(rx) +
         "," + CssFloatToString(ry) + " 0 1 " + sweep + " " + CssFloatToString(cx + rx) + "," +
         CssFloatToString(cy) + "A" + CssFloatToString(rx) + "," + CssFloatToString(ry) + " 0 1 " +
         sweep + " " + CssFloatToString(cx - rx) + "," + CssFloatToString(cy) + "Z";
}

std::string ReversePathDataToSVGString(const PathData& pathData) {
  struct Segment {
    PathVerb verb = PathVerb::Move;
    std::vector<Point> points = {};
  };
  struct Contour {
    Point startPoint = {};
    std::vector<Segment> segments = {};
    bool closed = false;
  };

  std::vector<Contour> contours = {};
  Contour currentContour = {};
  bool hasContour = false;

  const auto& verbs = pathData.verbs();
  const auto& points = pathData.points();
  size_t pointIndex = 0;
  for (auto verb : verbs) {
    const Point* pts = points.data() + pointIndex;
    switch (verb) {
      case PathVerb::Move:
        if (hasContour) {
          contours.push_back(std::move(currentContour));
          currentContour = {};
        }
        currentContour.startPoint = pts[0];
        hasContour = true;
        break;
      case PathVerb::Line: {
        Segment seg = {};
        seg.verb = PathVerb::Line;
        seg.points = {pts[0]};
        currentContour.segments.push_back(std::move(seg));
        break;
      }
      case PathVerb::Quad: {
        Segment seg = {};
        seg.verb = PathVerb::Quad;
        seg.points = {pts[0], pts[1]};
        currentContour.segments.push_back(std::move(seg));
        break;
      }
      case PathVerb::Cubic: {
        Segment seg = {};
        seg.verb = PathVerb::Cubic;
        seg.points = {pts[0], pts[1], pts[2]};
        currentContour.segments.push_back(std::move(seg));
        break;
      }
      case PathVerb::Close:
        currentContour.closed = true;
        break;
    }
    pointIndex += PathData::PointsPerVerb(verb);
  }
  if (hasContour) {
    contours.push_back(std::move(currentContour));
  }

  std::string result;
  result.reserve(pathData.verbs().size() * 24);
  for (auto& contour : contours) {
    if (contour.segments.empty()) {
      result += "M" + CssFloatToString(contour.startPoint.x) + " " +
                CssFloatToString(contour.startPoint.y);
      if (contour.closed) {
        result += "Z";
      }
      continue;
    }
    auto& lastSeg = contour.segments.back();
    Point newStart = lastSeg.points.back();
    result += "M" + CssFloatToString(newStart.x) + " " + CssFloatToString(newStart.y);

    for (int i = static_cast<int>(contour.segments.size()) - 1; i >= 0; i--) {
      auto& seg = contour.segments[static_cast<size_t>(i)];
      Point segStart = (i == 0) ? contour.startPoint
                                : contour.segments[static_cast<size_t>(i - 1)].points.back();
      switch (seg.verb) {
        case PathVerb::Line:
          result += "L" + CssFloatToString(segStart.x) + " " + CssFloatToString(segStart.y);
          break;
        case PathVerb::Quad:
          result += "Q" + CssFloatToString(seg.points[0].x) + " " +
                    CssFloatToString(seg.points[0].y) + " " + CssFloatToString(segStart.x) + " " +
                    CssFloatToString(segStart.y);
          break;
        case PathVerb::Cubic:
          result += "C" + CssFloatToString(seg.points[1].x) + " " +
                    CssFloatToString(seg.points[1].y) + " " + CssFloatToString(seg.points[0].x) +
                    " " + CssFloatToString(seg.points[0].y) + " " + CssFloatToString(segStart.x) +
                    " " + CssFloatToString(segStart.y);
          break;
        default:
          break;
      }
    }
    if (contour.closed) {
      result += "Z";
    }
  }
  return result;
}

std::string GetPathSVGString(const Path* path) {
  if (!path->data || path->data->isEmpty()) {
    return {};
  }
  float scale = path->renderScale();
  auto pos = path->renderPosition();
  bool needsTransform = scale != 1.0f || pos.x != 0.0f || pos.y != 0.0f;
  if (!needsTransform) {
    if (path->reversed) {
      return ReversePathDataToSVGString(*path->data);
    }
    return PathDataToSVGString(*path->data);
  }
  PathData transformed = PathDataFromSVGString("");
  transformed = *path->data;
  Matrix m = Matrix::Scale(scale, scale);
  m.tx = pos.x;
  m.ty = pos.y;
  transformed.transform(m);
  if (path->reversed) {
    return ReversePathDataToSVGString(transformed);
  }
  return PathDataToSVGString(transformed);
}

//==============================================================================
// HTMLWriter – SVG fill/stroke helpers
//==============================================================================

std::string HTMLWriter::getOrCreatePathDef(const std::string& d) {
  auto it = _ctx->pathDefIds.find(d);
  if (it != _ctx->pathDefIds.end()) {
    return it->second;
  }
  std::string id = _ctx->nextId("p");
  _defs->openTag("path");
  _defs->addAttr("id", id);
  _defs->addAttr("d", d);
  _defs->closeTagSelfClosing();
  _ctx->pathDefIds[d] = id;
  return id;
}

void HTMLWriter::applySVGFill(HTMLBuilder& out, const Fill* fill, float bboxX, float bboxY,
                              float bboxW, float bboxH, bool emitFillRule) {
  if (!fill) {
    out.addAttr("fill", "none");
    return;
  }
  float alpha = 1.0f;
  std::string f =
      fill->color ? colorToSVGFill(fill->color, &alpha, bboxX, bboxY, bboxW, bboxH) : "#000000";
  out.addAttr("fill", f);
  float ea = alpha * fill->alpha;
  if (ea < 1.0f) {
    out.addAttr("fill-opacity", CssFloatToString(ea));
  }
  if (emitFillRule && fill->fillRule == FillRule::EvenOdd) {
    out.addAttr("fill-rule", "evenodd");
  }
}

void HTMLWriter::applySVGStroke(HTMLBuilder& out, const Stroke* stroke, float pathLength) {
  if (!stroke) {
    return;
  }
  float alpha = 1.0f;
  std::string s = stroke->color ? colorToSVGFill(stroke->color, &alpha) : "#000000";
  out.addAttr("stroke", s);
  float ea = alpha * stroke->alpha;
  if (ea < 1.0f) {
    out.addAttr("stroke-opacity", CssFloatToString(ea));
  }
  float effectiveWidth = stroke->width;
  if (stroke->align != StrokeAlign::Center) {
    effectiveWidth *= 2.0f;
  }
  if (effectiveWidth != 1.0f) {
    out.addAttr("stroke-width", CssFloatToString(effectiveWidth));
  }
  if (stroke->cap == LineCap::Round) {
    out.addAttr("stroke-linecap", "round");
  } else if (stroke->cap == LineCap::Square) {
    out.addAttr("stroke-linecap", "square");
  }
  if (stroke->join == LineJoin::Round) {
    out.addAttr("stroke-linejoin", "round");
  } else if (stroke->join == LineJoin::Bevel) {
    out.addAttr("stroke-linejoin", "bevel");
  }
  if (stroke->join == LineJoin::Miter && stroke->miterLimit != 4.0f) {
    out.addAttr("stroke-miterlimit", CssFloatToString(stroke->miterLimit));
  }
  if (!stroke->dashes.empty()) {
    std::vector<float> dashValues = stroke->dashes;
    if (stroke->dashAdaptive && pathLength > 0) {
      float patternLength = 0.0f;
      for (float dv : stroke->dashes) {
        patternLength += dv;
      }
      if (patternLength > 0) {
        int n = static_cast<int>(std::round(pathLength / patternLength));
        if (n > 0) {
          float scaleFactor = pathLength / (static_cast<float>(n) * patternLength);
          for (size_t j = 0; j < dashValues.size(); j++) {
            dashValues[j] = stroke->dashes[j] * scaleFactor;
          }
        }
      }
    }
    std::string d;
    for (size_t i = 0; i < dashValues.size(); i++) {
      if (i > 0) {
        d += ',';
      }
      d += CssFloatToString(dashValues[i]);
    }
    out.addAttr("stroke-dasharray", d);
  }
  if (StrokeHasDashes(stroke) && stroke->dashOffset != 0.0f) {
    // Both SVG `stroke-dashoffset` (SVG 1.1 §11.4) and tgfx's Skia `SkDashPathEffect` phase
    // use the same sign convention: a positive value advances the dash pattern forward so
    // the path start lies `offset` units into the pattern. Pass the value through verbatim.
    out.addAttr("stroke-dashoffset", CssFloatToString(stroke->dashOffset));
  }
}

//==============================================================================
// HTMLWriter – geometry rendering
//==============================================================================

bool HTMLWriter::canCSS(const std::vector<GeoInfo>& geos, const Fill* fill, const Stroke* stroke,
                        bool hasTrim, bool hasMerge) {
  if (hasTrim || hasMerge || geos.size() != 1 || stroke) {
    return false;
  }
  // A gradient the animation pass drives needs its SVG definition: the CSS `background` shorthand is
  // one opaque string, so an animated centre / radius / stop colour has nowhere to land (a radial
  // gradient silently lost both its position and its colour animation that way).
  if (fill != nullptr && fill->color != nullptr) {
    if (_ctx->animation.gradientIds.count(fill->color) > 0) {
      return false;
    }
    if (fill->color->nodeType() == NodeType::LinearGradient ||
        fill->color->nodeType() == NodeType::RadialGradient) {
      for (auto* stop : static_cast<const Gradient*>(fill->color)->colorStops) {
        if (stop != nullptr && _ctx->animation.colorStopIds.count(stop) > 0) {
          return false;
        }
      }
    }
  }
  if (!geos[0].modifiedPathData.empty()) {
    return false;
  }
  auto t = geos[0].type;
  if (t != NodeType::Rectangle && t != NodeType::Ellipse) {
    return false;
  }
  if (t == NodeType::Rectangle) {
    auto* r = static_cast<const Rectangle*>(geos[0].element);
    if (r->resolvedSmoothness() > 0.0f) {
      auto size = r->renderSize();
      if (HasVisibleRoundness(ScaledRectangleRadii(r, size.width, size.height)) ||
          _ctx->animation.radiusAnimatedShapes.count(r) > 0) {
        // Keep animated image fitting on the CSS box and animate its clip separately.
        // A collapsed initial box also needs this route since it has no SVG viewport.
        const bool imageFill =
            fill && fill->color && fill->color->nodeType() == NodeType::ImagePattern;
        if (!_ctx->animation.elementIds.count(r) ||
            (!imageFill && size.width > 0 && size.height > 0)) {
          return false;
        }
      }
    }
  }
  if (fill) {
    if (fill->fillRule == FillRule::EvenOdd) {
      return false;
    }
    // Extract the geometry's paint-box size up front so gradient branches below can test
    // whether the bounding box is square. tgfx's `fitsToGeometry=true` path (the default
    // since PR#3404) renders gradients in normalized [0, 1]² shader space and then applies
    // `scale(W, H)` to reach pixel space — equivalent to SVG `gradientUnits="objectBoundingBox"`.
    // CSS `linear-gradient`/`radial-gradient`/`conic-gradient` have no equivalent of this
    // non-uniform shader scale, so they diverge from tgfx whenever W != H. Fall back to the
    // SVG emit path in those cases; when W == H the two formulations are geometrically
    // identical and the CSS optimisation is still safe.
    float boxW = 0, boxH = 0;
    if (geos[0].type == NodeType::Rectangle) {
      auto* r = static_cast<const Rectangle*>(geos[0].element);
      auto size = r->renderSize();
      boxW = size.width;
      boxH = size.height;
    } else if (geos[0].type == NodeType::Ellipse) {
      auto* e = static_cast<const Ellipse*>(geos[0].element);
      auto size = e->renderSize();
      boxW = size.width;
      boxH = size.height;
    }
    bool bboxNonSquare = boxW > 0 && boxH > 0 && !FloatNearlyZero(boxW - boxH);
    if (fill->color && fill->color->nodeType() == NodeType::LinearGradient) {
      auto g = static_cast<const LinearGradient*>(fill->color);
      if (!FloatNearlyZero(g->matrix.tx) || !FloatNearlyZero(g->matrix.ty)) {
        return false;
      }
      float sx = std::sqrt(g->matrix.a * g->matrix.a + g->matrix.b * g->matrix.b);
      float sy = std::sqrt(g->matrix.c * g->matrix.c + g->matrix.d * g->matrix.d);
      if (!FloatNearlyZero(sx - 1.0f) || !FloatNearlyZero(sy - 1.0f)) {
        return false;
      }
      if (g->fitsToGeometry && bboxNonSquare) {
        return false;
      }
    }
    if (fill->color && fill->color->nodeType() == NodeType::RadialGradient) {
      auto g = static_cast<const RadialGradient*>(fill->color);
      float sx = std::sqrt(g->matrix.a * g->matrix.a + g->matrix.b * g->matrix.b);
      float sy = std::sqrt(g->matrix.c * g->matrix.c + g->matrix.d * g->matrix.d);
      bool hasRotation = !FloatNearlyZero(g->matrix.b) || !FloatNearlyZero(g->matrix.c);
      bool nonUniformScale = !FloatNearlyZero(sx - sy);
      if (hasRotation && nonUniformScale) {
        return false;
      }
      if (g->fitsToGeometry && bboxNonSquare) {
        return false;
      }
    }
    if (fill->color && fill->color->nodeType() == NodeType::DiamondGradient) {
      return false;
    }
    if (fill->color && fill->color->nodeType() == NodeType::ConicGradient) {
      auto g = static_cast<const ConicGradient*>(fill->color);
      float sx = std::sqrt(g->matrix.a * g->matrix.a + g->matrix.b * g->matrix.b);
      float sy = std::sqrt(g->matrix.c * g->matrix.c + g->matrix.d * g->matrix.d);
      if (!FloatNearlyZero(sx - 1.0f) || !FloatNearlyZero(sy - 1.0f)) {
        return false;
      }
      if (g->fitsToGeometry && bboxNonSquare) {
        return false;
      }
    }
  }
  return true;
}

void HTMLWriter::renderCSSDiv(HTMLBuilder& out, const GeoInfo& geo, const Fill* fill, float alpha,
                              BlendMode painterBlend) {
  bool isRect = geo.type == NodeType::Rectangle;
  float left = 0, top = 0, w = 0, h = 0;
  std::array<float, 4> radii = {0.0f, 0.0f, 0.0f, 0.0f};
  bool isEllipse = false;

  if (isRect) {
    auto rect = static_cast<const Rectangle*>(geo.element);
    auto pos = rect->renderPosition();
    auto size = rect->renderSize();
    left = pos.x - size.width / 2;
    top = pos.y - size.height / 2;
    w = size.width;
    h = size.height;
    // CSS constrains the radii against the current box, including after a size animation.
    radii = rect->resolvedRoundness();
  } else {
    auto el = static_cast<const Ellipse*>(geo.element);
    auto pos = el->renderPosition();
    auto size = el->renderSize();
    left = pos.x - size.width / 2;
    top = pos.y - size.height / 2;
    w = size.width;
    h = size.height;
    isEllipse = true;
  }

  // Use CSS inset:0 when the element fills its parent via constraints (left=0 right=0 top=0
  // bottom=0), so it adapts to dynamic flex sizing instead of using fixed pixel values. The
  // shortcut is only safe when the parent container has no padding: CSS inset is measured from
  // the parent's border box, not its padding box, so `inset:0` would paint into the full box
  // whereas PAGX expects the stretched rectangle to shrink inside the padded content box. When
  // the container is padded we fall through to the absolute-pixel branch where
  // renderPosition/renderSize already reflect the layout-resolved inset geometry.
  bool parentHasPadding = (geo.parentPadding != nullptr && !geo.parentPadding->isZero());
  bool fillsParent = false;
  if (isRect) {
    auto* r = static_cast<const Rectangle*>(geo.element);
    fillsParent = !std::isnan(r->left) && FloatNearlyZero(r->left) && !std::isnan(r->right) &&
                  FloatNearlyZero(r->right) && !std::isnan(r->top) && FloatNearlyZero(r->top) &&
                  !std::isnan(r->bottom) && FloatNearlyZero(r->bottom);
  } else {
    auto* e = static_cast<const Ellipse*>(geo.element);
    fillsParent = !std::isnan(e->left) && FloatNearlyZero(e->left) && !std::isnan(e->right) &&
                  FloatNearlyZero(e->right) && !std::isnan(e->top) && FloatNearlyZero(e->top) &&
                  !std::isnan(e->bottom) && FloatNearlyZero(e->bottom);
  }
  if (fillsParent && parentHasPadding) {
    fillsParent = false;
  }

  std::string style;
  if (fillsParent) {
    style = "position:absolute;inset:0";
  } else {
    style = "position:absolute;left:" + CssFloatToString(left + _ctx->savedChildLayerOffsetX) +
            "px;top:" + CssFloatToString(top + _ctx->savedChildLayerOffsetY) +
            "px;width:" + CssFloatToString(w) + "px;height:" + CssFloatToString(h) + "px";
  }

  if (isEllipse) {
    style += ";border-radius:50%";
  } else if (HasVisibleRoundness(radii)) {
    auto* rect = static_cast<const Rectangle*>(geo.element);
    if (rect->resolvedSmoothness() > 0.0f) {
      style += ";clip-path:" + RectangleClipPath(rect, w, h, radii);
    } else {
      style += ";border-radius:" + RectangleRadiiToCss(radii);
    }
  }

  if (fill) {
    if (fill->color) {
      float ca = 1.0f;
      std::string css = colorToCSS(fill->color, &ca, left, top, w, h);
      auto ct = fill->color->nodeType();
      if (ct == NodeType::LinearGradient || ct == NodeType::RadialGradient ||
          ct == NodeType::ConicGradient) {
        style += ";background:" + css;
        float fillOpacity = ca * fill->alpha;
        if (fillOpacity < 1.0f) {
          alpha *= fillOpacity;
        }
      } else if (ct == NodeType::ImagePattern) {
        auto p = static_cast<const ImagePattern*>(fill->color);
        style += ";background-image:" + css;
        // Honour PAGX's scaleMode when emitting CSS. The legacy code below handled only the
        // `none` (manual tiling via matrix) case and silently ignored letterbox/zoom/stretch,
        // producing four identical-looking cards in image_pattern. Map each mode to the CSS
        // shorthand that matches tgfx's per-geometry fitting: letterbox → contain (ASR fit),
        // zoom → cover (ASR crop), stretch → 100% 100% (squash), none → absolute px from the
        // pattern matrix. The fitted modes implicitly centre the image and disable tiling, so
        // override background-repeat/position accordingly and skip the native-size path.
        if (p->scaleMode == ScaleMode::LetterBox || p->scaleMode == ScaleMode::Zoom ||
            p->scaleMode == ScaleMode::Stretch) {
          const char* sizeValue = "contain";
          if (p->scaleMode == ScaleMode::Zoom) {
            sizeValue = "cover";
          } else if (p->scaleMode == ScaleMode::Stretch) {
            sizeValue = "100% 100%";
          }
          style += ";background-size:";
          style += sizeValue;
          style += ";background-repeat:no-repeat;background-position:center";
        } else {
          auto repeatX = std::string(TileModeToRepeatCss(p->tileModeX));
          auto repeatY = std::string(TileModeToRepeatCss(p->tileModeY));
          if (repeatX == repeatY) {
            style += ";background-repeat:" + repeatX;
          } else {
            style += ";background-repeat:" + repeatX + " " + repeatY;
          }
          // When any axis tiles, the tile unit on screen must equal (sx*imgW, sy*imgH) CSS
          // pixels to mirror tgfx's pattern->setMatrix() inverse texture-coordinate transform.
          bool anyRepeat = (p->tileModeX == TileMode::Repeat) || (p->tileModeY == TileMode::Repeat);
          if (anyRepeat) {
            auto size = GetImageNativeSize(p->image);
            if (size.first > 0 && size.second > 0) {
              float sx = std::sqrt(p->matrix.a * p->matrix.a + p->matrix.b * p->matrix.b);
              float sy = std::sqrt(p->matrix.c * p->matrix.c + p->matrix.d * p->matrix.d);
              float tileW = sx * static_cast<float>(size.first);
              float tileH = sy * static_cast<float>(size.second);
              style += ";background-size:" + CssFloatToString(tileW) + "px " +
                       CssFloatToString(tileH) + "px";
            }
          }
          // For scaleMode=none the pattern is anchored to the parent Layer's origin (0,0),
          // not to the geometry's own top-left corner. CSS background-position is relative
          // to the element, so compensate by subtracting the element's left/top offset so
          // the tile grid aligns with the Layer coordinate system rather than the rectangle.
          // matrix.tx/ty carry any additional translation authored on the ImagePattern.
          float posX = p->matrix.tx - (left + _ctx->savedChildLayerOffsetX);
          float posY = p->matrix.ty - (top + _ctx->savedChildLayerOffsetY);
          if (!FloatNearlyZero(posX) || !FloatNearlyZero(posY)) {
            style += ";background-position:" + CssFloatToString(posX) + "px " +
                     CssFloatToString(posY) + "px";
          }
        }
        // ImagePattern.mipmapMode has no CSS equivalent; browsers pick internal mipmap policy.
        if (p->filterMode == FilterMode::Nearest) {
          style += ";image-rendering:pixelated";
        }
        if (fill->alpha < 1.0f) {
          alpha *= fill->alpha;
        }
      } else if (ct == NodeType::SolidColor) {
        float ea = ca * fill->alpha;
        if (ea < 1.0f) {
          auto sc = static_cast<const SolidColor*>(fill->color);
          style += ";background-color:" + ColorToRGBA(sc->color, fill->alpha);
        } else {
          style += ";background-color:" + css;
        }
      } else {
        style += ";background-color:" + css;
      }
    } else {
      style += ";background-color:" + ColorToRGBA({0, 0, 0, 255}, fill->alpha);
    }
  }
  if (painterBlend != BlendMode::Normal) {
    auto blendStr = BlendModeToMixBlendMode(painterBlend);
    if (blendStr) {
      style += ";mix-blend-mode:";
      style += blendStr;
    }
  }
  if (!_ctx->fadeVars.empty() || (alpha < 1.0f)) {
    style += PaintOpacityCss(_ctx->fadeVars, alpha);
  }

  out.openTag("div");
  // A RoundCorner paints through the shape it rounds, and in a Composition mount the weaving pass
  // resolves targets by node and scope: without a record for the modifier itself its radius
  // animation has no host (R27).
  std::vector<const Node*> idCandidates = {fill, geo.element};
  for (const auto& entry : _ctx->animation.roundCornerShapes) {
    if (entry.second == geo.element) {
      idCandidates.push_back(entry.first);
    }
  }
  auto animId = _ctx->claimAnimatedDomId(idCandidates);
  if (!animId.empty()) {
    out.addAttr("id", animId);
  }
  out.addAttr("style", style);
  out.closeTagSelfClosing();
}

// Returns the `d` string used for clip paths and for the Intersect base path, which is filled and
// stroked. It dispatches to the string emitters, so for ellipses its start point differs from
// GeoToPathData() and it is not expected to match the native boolean result.
std::string HTMLWriter::GeoToSVGPathData(const GeoInfo& geo) {
  if (!geo.modifiedPathData.empty()) {
    return geo.modifiedPathData;
  }
  switch (geo.type) {
    case NodeType::Rectangle:
      return RectToPathData(static_cast<const Rectangle*>(geo.element));
    case NodeType::Ellipse:
      return EllipseToPathData(static_cast<const Ellipse*>(geo.element));
    case NodeType::Path:
      return GetPathSVGString(static_cast<const Path*>(geo.element));
    case NodeType::Polystar:
      return BuildPolystarPath(static_cast<const Polystar*>(geo.element));
    default:
      return "";
  }
}

void HTMLWriter::renderSVGConicStroke(HTMLBuilder& out, const std::vector<GeoInfo>& geos,
                                      const Fill* fill, const Stroke* stroke, float alpha,
                                      BlendMode painterBlend, const TrimPath* trim) {
  // When stroke uses ConicGradient, browsers cannot render it via SVG pattern+foreignObject.
  // Instead, render fill normally (without stroke), then append a separate SVG that uses
  // an inline <mask> (white stroke shapes) + <foreignObject> (CSS conic-gradient background).
  // foreignObject as a direct SVG child with mask= works in browsers, unlike foreignObject
  // inside <pattern> which is not supported for stroke/fill rendering.

  // Render fill-only pass first (reuse standard SVG path with no stroke).
  if (fill) {
    renderSVG(out, geos, fill, nullptr, alpha, painterBlend, trim, MergePathMode::Append);
  }
  // Compute bounding box of all geometries including stroke padding.
  float pad = StrokeExtentPad(stroke);
  float x0 = 0, y0 = 0, bw = 0, bh = 0;
  if (!ComputeGeosBoundingBox(geos, pad, true, x0, y0, bw, bh)) {
    return;
  }
  // Build a new SVG containing: <defs><mask>(stroke shapes)</mask></defs>
  //   + <foreignObject mask="url(#maskId)">(CSS conic-gradient div)</foreignObject>
  std::string svgStyle =
      "position:absolute;left:" + CssFloatToString(x0 + _ctx->savedChildLayerOffsetX) +
      "px;top:" + CssFloatToString(y0 + _ctx->savedChildLayerOffsetY) + "px";
  if (painterBlend != BlendMode::Normal) {
    auto blendStr = BlendModeToMixBlendMode(painterBlend);
    if (blendStr) {
      svgStyle += ";mix-blend-mode:";
      svgStyle += blendStr;
    }
  }
  if (!_ctx->fadeVars.empty() || (alpha < 1.0f)) {
    svgStyle += PaintOpacityCss(_ctx->fadeVars, alpha);
  }
  out.openTag("svg");
  out.addAttr("width", CssFloatToString(bw));
  out.addAttr("height", CssFloatToString(bh));
  out.addAttr("viewBox", CssFloatToString(x0) + " " + CssFloatToString(y0) + " " +
                             CssFloatToString(bw) + " " + CssFloatToString(bh));
  out.addAttr("style", svgStyle);
  out.closeTagStart();
  // Inline <mask> with stroke shapes rendered in white.
  std::string maskId = _ctx->nextId("cmask");
  out.openTag("defs");
  out.closeTagStart();
  out.openTag("mask");
  out.addAttr("id", maskId);
  out.addAttr("maskUnits", "userSpaceOnUse");
  out.addAttr("x", CssFloatToString(x0));
  out.addAttr("y", CssFloatToString(y0));
  out.addAttr("width", CssFloatToString(bw));
  out.addAttr("height", CssFloatToString(bh));
  out.closeTagStart();
  for (auto& g : geos) {
    if (!g.modifiedPathData.empty()) {
      out.openTag("path");
      out.addAttr("d", g.modifiedPathData);
      out.addAttr("fill", "none");
      out.addAttr("stroke", "white");
      out.addAttr("stroke-width", CssFloatToString(stroke->width));
      if (stroke->cap == LineCap::Round) {
        out.addAttr("stroke-linecap", "round");
      }
      out.closeTagSelfClosing();
      continue;
    }
    switch (g.type) {
      case NodeType::Ellipse: {
        auto e = static_cast<const Ellipse*>(g.element);
        auto pos = e->renderPosition();
        auto size = e->renderSize();
        out.openTag("ellipse");
        out.addAttr("cx", CssFloatToString(pos.x));
        out.addAttr("cy", CssFloatToString(pos.y));
        out.addAttr("rx", CssFloatToString(size.width / 2));
        out.addAttr("ry", CssFloatToString(size.height / 2));
        out.addAttr("fill", "none");
        out.addAttr("stroke", "white");
        out.addAttr("stroke-width", CssFloatToString(stroke->width));
        if (stroke->cap == LineCap::Round) {
          out.addAttr("stroke-linecap", "round");
        }
        out.closeTagSelfClosing();
        break;
      }
      case NodeType::Rectangle: {
        auto r = static_cast<const Rectangle*>(g.element);
        auto pos = r->renderPosition();
        auto size = r->renderSize();
        float rx = pos.x - size.width / 2;
        float ry = pos.y - size.height / 2;
        auto radii = ScaledRectangleRadii(r, size.width, size.height);
        if (!IsUniformRoundness(radii) ||
            (r->resolvedSmoothness() > 0.0f && HasVisibleRoundness(radii))) {
          out.openTag("path");
          out.addAttr("d", RoundedRectanglePathData(r));
          out.addAttr("fill", "none");
          out.addAttr("stroke", "white");
          out.addAttr("stroke-width", CssFloatToString(stroke->width));
          if (stroke->cap == LineCap::Round) {
            out.addAttr("stroke-linecap", "round");
          }
          out.closeTagSelfClosing();
          break;
        }
        out.openTag("rect");
        out.addAttr("x", CssFloatToString(rx));
        out.addAttr("y", CssFloatToString(ry));
        out.addAttr("width", CssFloatToString(size.width));
        out.addAttr("height", CssFloatToString(size.height));
        if (radii[0] > 0) {
          out.addAttr("rx", CssFloatToString(radii[0]));
        }
        out.addAttr("fill", "none");
        out.addAttr("stroke", "white");
        out.addAttr("stroke-width", CssFloatToString(stroke->width));
        if (stroke->cap == LineCap::Round) {
          out.addAttr("stroke-linecap", "round");
        }
        out.closeTagSelfClosing();
        break;
      }
      case NodeType::Path: {
        auto p = static_cast<const Path*>(g.element);
        std::string d = GetPathSVGString(p);
        if (!d.empty()) {
          out.openTag("path");
          out.addAttr("d", d);
          out.addAttr("fill", "none");
          out.addAttr("stroke", "white");
          out.addAttr("stroke-width", CssFloatToString(stroke->width));
          if (stroke->cap == LineCap::Round) {
            out.addAttr("stroke-linecap", "round");
          }
          out.closeTagSelfClosing();
        }
        break;
      }
      case NodeType::Polystar: {
        auto ps = static_cast<const Polystar*>(g.element);
        std::string d = BuildPolystarPath(ps);
        if (!d.empty()) {
          out.openTag("path");
          out.addAttr("d", d);
          out.addAttr("fill", "none");
          out.addAttr("stroke", "white");
          out.addAttr("stroke-width", CssFloatToString(stroke->width));
          if (stroke->cap == LineCap::Round) {
            out.addAttr("stroke-linecap", "round");
          }
          out.closeTagSelfClosing();
        }
        break;
      }
      default:
        break;
    }
  }
  out.closeTag();  // </mask>
  out.closeTag();  // </defs>
  // foreignObject covering the viewBox, masked to stroke shape, with CSS conic-gradient.
  auto css = colorToCSS(stroke->color, nullptr);
  if (!css.empty()) {
    out.openTag("foreignObject");
    out.addAttr("x", CssFloatToString(x0));
    out.addAttr("y", CssFloatToString(y0));
    out.addAttr("width", CssFloatToString(bw));
    out.addAttr("height", CssFloatToString(bh));
    out.addAttr("mask", "url(#" + maskId + ")");
    out.closeTagStart();
    out.openTag("div");
    out.addAttr("xmlns", "http://www.w3.org/1999/xhtml");
    out.addAttr("style", "width:100%;height:100%;background:" + css);
    out.closeTagSelfClosing();
    out.closeTag();  // </foreignObject>
  }
  out.closeTag();  // </svg>
}

// The ids that must claim a stroke clip outline: the shape itself and the RoundCorners that round
// it. A RoundCorner renders no tag of its own, so its animation is resolved through the shape's
// tags; the clip outline has to carry the modifier too or the rule never reaches it.
static std::vector<const Node*> StrokeClipIdCandidates(const HTMLWriterContext& ctx,
                                                       const Element* shape) {
  std::vector<const Node*> candidates = {shape};
  for (const auto& entry : ctx.animation.roundCornerShapes) {
    if (entry.second == shape) {
      candidates.push_back(entry.first);
    }
  }
  return candidates;
}

void HTMLWriter::emitStrokeClipDefs(HTMLBuilder& out, const std::vector<GeoInfo>& geos,
                                    const Stroke* stroke, const std::string& clipId, float x0,
                                    float y0, float sw, float sh) {
  out.openTag("defs");
  out.closeTagStart();
  out.openTag("clipPath");
  out.addAttr("id", clipId);
  out.closeTagStart();
  if (stroke->align == StrokeAlign::Outside) {
    // For outside stroke, build a single <path> with the outer rect and inner shape combined,
    // using fill-rule="evenodd" to clip to only the exterior region. Using separate <rect>
    // elements with clip-rule does not work because clip-rule only applies to <path> elements.
    // When the single rectangle is animated, its clip outline is rewritten per frame from the same
    // geometry channels as the painted path, so the inner contour and the padded outer bounds both
    // follow the animation.
    const Rectangle* animatedRect = nullptr;
    std::vector<const Node*> clipCandidates = {};
    bool forceCurves = false;
    if (geos.size() == 1 && geos[0].type == NodeType::Rectangle &&
        geos[0].modifiedPathData.empty()) {
      auto* r = static_cast<const Rectangle*>(geos[0].element);
      clipCandidates = StrokeClipIdCandidates(*_ctx, r);
      bool animatedCorner = clipCandidates.size() > 1;
      bool cornerAnimated = _ctx->animation.perCornerAnimatedShapes.count(r) > 0;
      bool smoothnessAnimated =
          r->resolvedSmoothness() > 0.0f && _ctx->animation.radiusAnimatedShapes.count(r) > 0;
      if ((_ctx->animation.elementIds.count(r) > 0 || animatedCorner) &&
          _ctx->animation.bakedShapeMatrices.count(r) == 0) {
        animatedRect = r;
        forceCurves = cornerAnimated || (r->resolvedSmoothness() > 0.0f && smoothnessAnimated);
      }
    }
    std::string combinedD;
    // Outer rectangle path
    combinedD += "M" + CssFloatToString(x0) + "," + CssFloatToString(y0);
    combinedD += "H" + CssFloatToString(x0 + sw);
    combinedD += "V" + CssFloatToString(y0 + sh);
    combinedD += "H" + CssFloatToString(x0);
    combinedD += "Z";
    // Inner shape path(s)
    for (auto& g : geos) {
      if (animatedRect != nullptr) {
        combinedD += RoundedRectanglePathData(animatedRect, forceCurves);
      } else {
        combinedD += GeoToSVGPathData(g);
      }
    }
    out.openTag("path");
    std::string clipAnimId = {};
    if (animatedRect != nullptr) {
      clipAnimId = _ctx->claimAnimatedDomId(clipCandidates);
    }
    if (!clipAnimId.empty()) {
      out.addAttr("id", clipAnimId);
      auto& facts = _ctx->animation.tagFacts[clipAnimId];
      facts.strokeClipOutside = true;
      facts.strokeClipPad = StrokeExtentPad(stroke);
    }
    out.addAttr("d", combinedD);
    out.addAttr("fill-rule", "evenodd");
    out.addAttr("clip-rule", "evenodd");
    out.closeTagSelfClosing();
  } else {
    // Inside stroke: clip to shape interior
    for (auto& g : geos) {
      switch (g.type) {
        case NodeType::Rectangle: {
          auto r = static_cast<const Rectangle*>(g.element);
          auto pos = r->renderPosition();
          auto size = r->renderSize();
          float cx = pos.x - size.width / 2;
          float cy = pos.y - size.height / 2;
          auto radii = ScaledRectangleRadii(r, size.width, size.height);
          auto clipCandidates = StrokeClipIdCandidates(*_ctx, r);
          bool animatedCorner = clipCandidates.size() > 1;
          bool cornerAnimated = _ctx->animation.perCornerAnimatedShapes.count(r) > 0;
          bool smoothnessAnimated =
              r->resolvedSmoothness() > 0.0f && _ctx->animation.radiusAnimatedShapes.count(r) > 0;
          bool smoothnessNeedsPath =
              r->resolvedSmoothness() > 0.0f && (HasVisibleRoundness(radii) || smoothnessAnimated);
          bool forceCurves =
              cornerAnimated || (r->resolvedSmoothness() > 0.0f && smoothnessAnimated);
          std::string clipAnimId = {};
          if (g.modifiedPathData.empty() && _ctx->animation.bakedShapeMatrices.count(r) == 0) {
            clipAnimId = _ctx->claimAnimatedDomId(clipCandidates);
          }
          if (!IsUniformRoundness(radii) || cornerAnimated || animatedCorner ||
              smoothnessNeedsPath) {
            out.openTag("path");
            if (!clipAnimId.empty()) {
              out.addAttr("id", clipAnimId);
            }
            out.addAttr("d", RoundedRectanglePathData(r, forceCurves));
            out.closeTagSelfClosing();
            break;
          }
          out.openTag("rect");
          if (!clipAnimId.empty()) {
            out.addAttr("id", clipAnimId);
          }
          if (!FloatNearlyZero(cx)) {
            out.addAttr("x", CssFloatToString(cx));
          }
          if (!FloatNearlyZero(cy)) {
            out.addAttr("y", CssFloatToString(cy));
          }
          out.addAttr("width", CssFloatToString(size.width));
          out.addAttr("height", CssFloatToString(size.height));
          if (radii[0] > 0) {
            out.addAttr("rx", CssFloatToString(radii[0]));
          }
          out.closeTagSelfClosing();
          break;
        }
        case NodeType::Ellipse: {
          auto e = static_cast<const Ellipse*>(g.element);
          auto pos = e->renderPosition();
          auto size = e->renderSize();
          out.openTag("ellipse");
          out.addAttr("cx", CssFloatToString(pos.x));
          out.addAttr("cy", CssFloatToString(pos.y));
          out.addAttr("rx", CssFloatToString(size.width / 2));
          out.addAttr("ry", CssFloatToString(size.height / 2));
          out.closeTagSelfClosing();
          break;
        }
        case NodeType::Path: {
          auto p = static_cast<const Path*>(g.element);
          std::string clipD = GetPathSVGString(p);
          if (!clipD.empty()) {
            out.openTag("path");
            out.addAttr("d", clipD);
            out.closeTagSelfClosing();
          }
          break;
        }
        case NodeType::Polystar: {
          auto ps = static_cast<const Polystar*>(g.element);
          std::string clipD = BuildPolystarPath(ps);
          if (!clipD.empty()) {
            out.openTag("path");
            out.addAttr("d", clipD);
            out.closeTagSelfClosing();
          }
          break;
        }
        default:
          break;
      }
    }
  }
  out.closeTag();  // </clipPath>
  out.closeTag();  // </defs>
}

// Opens the viewport that hosts one painted draw. The single-draw path and the coalesced path emit
// the same geometry attributes, so both go through here.
static void OpenSvgViewport(HTMLBuilder& out, const std::string& style, float x0, float y0,
                            float sw, float sh) {
  out.openTag("svg");
  out.addAttr("width", CssFloatToString(sw));
  out.addAttr("height", CssFloatToString(sh));
  out.addAttr("viewBox", CssFloatToString(x0) + " " + CssFloatToString(y0) + " " +
                             CssFloatToString(sw) + " " + CssFloatToString(sh));
  out.addAttr("style", style);
  out.closeTagStart();
}

void HTMLWriter::renderSVG(HTMLBuilder& out, const std::vector<GeoInfo>& geos, const Fill* fill,
                           const Stroke* stroke, float alpha, BlendMode painterBlend,
                           const TrimPath* trim, MergePathMode) {
  bool conicStroke =
      stroke && stroke->color && stroke->color->nodeType() == NodeType::ConicGradient;
  if (conicStroke) {
    flushPendingSVGDraws(out);
    renderSVGConicStroke(out, geos, fill, stroke, alpha, painterBlend, trim);
    return;
  }
  if (_coalesceSVGDraws && painterBlend == BlendMode::Normal) {
    float pad = StrokeExtentPad(stroke);
    float x0 = 0, y0 = 0, sw = 0, sh = 0;
    if (ComputeGeosBoundingBox(geos, pad, true, x0, y0, sw, sh)) {
      _pendingSVGDraws.push_back({geos, fill, stroke, alpha, trim});
    }
    return;
  }
  flushPendingSVGDraws(out);
  float pad = StrokeExtentPad(stroke);
  float x0 = 0, y0 = 0, sw = 0, sh = 0;
  if (!ComputeGeosBoundingBox(geos, pad, true, x0, y0, sw, sh)) {
    return;
  }

  // When the enclosing layer div was shifted by Repeater union-bounds expansion, SVG elements
  // inside writeElements (e.g. dashed-ellipse Groups in game_hud ReticleComplex) are positioned
  // relative to the div origin, not the layer's logical origin. Add the saved child-layer offset
  // so the SVG left/top compensates for the div shift, keeping the geometry at its correct
  // layer-local position.
  std::string svgStyle =
      "position:absolute;left:" + CssFloatToString(x0 + _ctx->savedChildLayerOffsetX) +
      "px;top:" + CssFloatToString(y0 + _ctx->savedChildLayerOffsetY) + "px";
  if (painterBlend != BlendMode::Normal) {
    auto blendStr = BlendModeToMixBlendMode(painterBlend);
    if (blendStr) {
      svgStyle += ";mix-blend-mode:";
      svgStyle += blendStr;
    }
  }
  if (!_ctx->fadeVars.empty() || (alpha < 1.0f)) {
    svgStyle += PaintOpacityCss(_ctx->fadeVars, alpha);
  }

  OpenSvgViewport(out, svgStyle, x0, y0, sw, sh);

  emitSVGContent(out, geos, fill, stroke, 1.0f, trim, x0, y0, sw, sh, false);

  out.closeTag();  // </svg>
}

void HTMLWriter::flushPendingSVGDraws(HTMLBuilder& out) {
  if (_pendingSVGDraws.empty()) {
    return;
  }
  auto draws = std::move(_pendingSVGDraws);
  _pendingSVGDraws.clear();
  if (draws.size() == 1) {
    bool savedCoalesce = _coalesceSVGDraws;
    _coalesceSVGDraws = false;
    renderSVG(out, draws[0].geos, draws[0].fill, draws[0].stroke, draws[0].alpha, BlendMode::Normal,
              draws[0].trim);
    _coalesceSVGDraws = savedCoalesce;
    return;
  }
  float minX = std::numeric_limits<float>::max();
  float minY = std::numeric_limits<float>::max();
  float maxX = std::numeric_limits<float>::lowest();
  float maxY = std::numeric_limits<float>::lowest();
  bool hasAny = false;
  for (const auto& draw : draws) {
    float pad = StrokeExtentPad(draw.stroke);
    float x0 = 0, y0 = 0, sw = 0, sh = 0;
    if (ComputeGeosBoundingBox(draw.geos, pad, true, x0, y0, sw, sh)) {
      minX = std::min(minX, x0);
      minY = std::min(minY, y0);
      maxX = std::max(maxX, x0 + sw);
      maxY = std::max(maxY, y0 + sh);
      hasAny = true;
    }
  }
  if (!hasAny || maxX <= minX || maxY <= minY) {
    return;
  }
  float x0 = std::floor(minX);
  float y0 = std::floor(minY);
  float sw = std::ceil(maxX) - x0;
  float sh = std::ceil(maxY) - y0;
  std::string svgStyle =
      "position:absolute;left:" + CssFloatToString(x0 + _ctx->savedChildLayerOffsetX) +
      "px;top:" + CssFloatToString(y0 + _ctx->savedChildLayerOffsetY) + "px";
  OpenSvgViewport(out, svgStyle, x0, y0, sw, sh);
  for (const auto& draw : draws) {
    float dx0 = x0, dy0 = y0, dsw = sw, dsh = sh;
    // The clip def for an outside stroke compares the padded extent against the shape itself, so
    // this box has to carry the same stroke padding the single-draw path uses.
    ComputeGeosBoundingBox(draw.geos, StrokeExtentPad(draw.stroke), true, dx0, dy0, dsw, dsh);
    emitSVGContent(out, draw.geos, draw.fill, draw.stroke, draw.alpha, draw.trim, dx0, dy0, dsw,
                   dsh, true);
  }
  out.closeTag();  // </svg>
}

static const TrimPath* ResolveDashTrimFallback(HTMLWriterContext& context, const Stroke* stroke,
                                               const TrimPath* trim) {
  if (!StrokeHasDashes(stroke) || trim == nullptr) {
    return trim;
  }
  // Static SVG writes the stroke's dash attributes first. Keep that priority explicitly instead of
  // emitting duplicate attributes and a trim pathLength that would rescale the surviving dashes.
  const bool hasWindow = trim->start != 0.0f || trim->end != 1.0f ||
                         !FloatNearlyZero(trim->offset) ||
                         context.animation.elementIds.count(trim) > 0;
  if (hasWindow && context.ignoredDashTrims[stroke].insert(trim).second) {
    context.addWarning("HTMLExporter: warning: trim was ignored on dashed stroke '" + stroke->id +
                       "'; the stroke dash pattern and dashOffset were retained.");
  }
  return nullptr;
}

void HTMLWriter::emitSVGContent(HTMLBuilder& out, const std::vector<GeoInfo>& geos,
                                const Fill* fill, const Stroke* stroke, float alpha,
                                const TrimPath* trim, float x0, float y0, float sw, float sh,
                                bool fadePerDraw) {
  const TrimPath* authoredTrim = trim;
  trim = ResolveDashTrimFallback(*_ctx, stroke, trim);
  // A draw of a shared viewport fades on its own: `groupOpacity=false` multiplies the alpha into
  // every paint, so fading the viewport instead would first composite the draws and an overlap
  // would lose the extra opacity the second one adds.
  const bool fadeOnDraw = fadePerDraw && !_ctx->fadeVars.empty();
  const bool needOpacityGroup = fadeOnDraw || (alpha < 1.0f);
  if (needOpacityGroup) {
    out.openTag("g");
    if (fadeOnDraw) {
      // An `opacity` attribute cannot hold the calc(), hence the style declaration.
      out.addAttr("style", PaintOpacityDeclaration(_ctx->fadeVars, alpha));
    } else {
      out.addAttr("opacity", CssFloatToString(alpha));
    }
    out.closeTagStart();
  }
  bool needStrokeClip = stroke && stroke->align != StrokeAlign::Center;
  std::string strokeClipId;
  if (needStrokeClip) {
    strokeClipId = _ctx->nextId("sclip");
    emitStrokeClipDefs(out, geos, stroke, strokeClipId, x0, y0, sw, sh);
  }

  if (needStrokeClip) {
    out.openTag("g");
    out.addAttr("clip-path", "url(#" + strokeClipId + ")");
    out.closeTagStart();
  }

  bool isContinuousTrim = trim && trim->type == TrimType::Continuous;
  std::vector<float> pathLengths = {};
  float totalPathLength = 0.0f;
  if (isContinuousTrim) {
    for (auto& g : geos) {
      float len = computeGeoPathLength(g);
      pathLengths.push_back(len);
      totalPathLength += len;
    }
  }

  for (size_t geoIdx = 0; geoIdx < geos.size(); geoIdx++) {
    auto& g = geos[geoIdx];
    if (isContinuousTrim && !isContinuousTrimVisible(trim, pathLengths, totalPathLength, geoIdx)) {
      continue;
    }
    // A RoundCorner paints through this shape too: its radius animation resolves by node and scope,
    // so the modifier needs a record on the same tag (R27).
    std::vector<const Node*> geoIdCandidates = {stroke, fill, authoredTrim, g.element};
    bool animatedCorner = false;
    for (const auto& entry : _ctx->animation.roundCornerShapes) {
      if (entry.second == g.element) {
        geoIdCandidates.push_back(entry.first);
        animatedCorner = true;
      }
    }
    std::string geoAnimId = _ctx->claimAnimatedDomId(geoIdCandidates);
    if (!geoAnimId.empty()) {
      auto& facts = _ctx->animation.tagFacts[geoAnimId];
      facts.hasDashes = StrokeHasDashes(stroke);
      facts.hasTrimWindow =
          authoredTrim != nullptr && (authoredTrim->start != 0.0f || authoredTrim->end != 1.0f ||
                                      !FloatNearlyZero(authoredTrim->offset) ||
                                      _ctx->animation.elementIds.count(authoredTrim) > 0);
    }
    if (!g.modifiedPathData.empty()) {
      out.openTag("path");
      if (!geoAnimId.empty()) {
        out.addAttr("id", geoAnimId);
      }
      out.addAttr("d", g.modifiedPathData);
      applySVGFill(out, trim ? nullptr : fill, x0, y0, sw, sh);
      if (isContinuousTrim) {
        applySVGStroke(out, stroke, computeGeoPathLength(g));
        applyTrimAttrsContinuous(out, trim, pathLengths, totalPathLength, geoIdx);
      } else {
        applySVGStroke(out, stroke);
        applyTrimAttrs(out, trim);
      }
      out.closeTagSelfClosing();
      continue;
    }
    switch (g.type) {
      case NodeType::Rectangle: {
        auto r = static_cast<const Rectangle*>(g.element);
        // `<rect>` doesn't let us control the path-start corner, but `stroke-dasharray`
        // phase depends on where the path begins. tgfx uses top-right as the start corner
        // (via SkRRect startIndex=2), so emit a `<path>` whenever a dashed stroke exists
        // and let RectToPathData produce the matching start.
        bool needsPathForDash = StrokeHasDashes(stroke);
        auto radii = r->resolvedRoundness();
        bool nonUniformRoundness = !IsUniformRoundness(radii);
        bool cornerAnimated = _ctx->animation.perCornerAnimatedShapes.count(r) > 0;
        bool smoothnessAnimated = _ctx->animation.radiusAnimatedShapes.count(r) > 0;
        auto staticSize = r->renderSize();
        bool smoothnessNeedsPath =
            r->resolvedSmoothness() > 0.0f &&
            (HasVisibleRoundness(ScaledRectangleRadii(r, staticSize.width, staticSize.height)) ||
             smoothnessAnimated);
        // A RoundCorner animation, per-corner animation, smooth corner or non-uniform radii rewrites
        // the outline, so they need the same path outlet as a trim or dash.
        if (trim || animatedCorner || cornerAnimated || nonUniformRoundness || needsPathForDash ||
            smoothnessNeedsPath) {
          std::string d;
          if (needsPathForDash && !trim && !animatedCorner && !cornerAnimated &&
              !smoothnessNeedsPath) {
            d = RectToPathData(r);
          } else {
            bool forceCurves =
                cornerAnimated || (r->resolvedSmoothness() > 0.0f && smoothnessAnimated);
            d = RoundedRectanglePathData(r, forceCurves);
          }
          out.openTag("path");
          if (!geoAnimId.empty()) {
            out.addAttr("id", geoAnimId);
          }
          out.addAttr("d", d);
        } else {
          auto pos = r->renderPosition();
          auto size = staticSize;
          float x = pos.x - size.width / 2;
          float y = pos.y - size.height / 2;
          out.openTag("rect");
          if (!geoAnimId.empty()) {
            out.addAttr("id", geoAnimId);
          }
          if (!FloatNearlyZero(x)) {
            out.addAttr("x", CssFloatToString(x));
          }
          if (!FloatNearlyZero(y)) {
            out.addAttr("y", CssFloatToString(y));
          }
          out.addAttr("width", CssFloatToString(size.width));
          out.addAttr("height", CssFloatToString(size.height));
          auto scaledRadii = ScaledRectangleRadii(r, size.width, size.height);
          if (scaledRadii[0] > 0) {
            out.addAttr("rx", CssFloatToString(scaledRadii[0]));
            out.addAttr("ry", CssFloatToString(scaledRadii[0]));
          }
        }
        applySVGFill(out, trim ? nullptr : fill, x0, y0, sw, sh);
        if (isContinuousTrim) {
          applySVGStroke(out, stroke, computeGeoPathLength(g));
          applyTrimAttrsContinuous(out, trim, pathLengths, totalPathLength, geoIdx);
        } else {
          applySVGStroke(out, stroke);
          applyTrimAttrs(out, trim);
        }
        out.closeTagSelfClosing();
        break;
      }
      case NodeType::Ellipse: {
        // In this plain-stroke branch a dashed oval is emitted as `<path>`: `<ellipse>` starts at
        // 3 o'clock, draws only the default direction and cannot move its closing seam, so the
        // native start point, direction and seam are unreachable. The cubics approximate the
        // native curve. Conic-gradient strokes are handled in renderSVGConicStroke instead.
        if (trim || animatedCorner || StrokeHasDashes(stroke)) {
          PathData pathData = PathDataFromSVGString("");
          GeoToPathData(g.element, g.type, pathData);
          std::string d = PathDataToSVGString(pathData);
          out.openTag("path");
          if (!geoAnimId.empty()) {
            out.addAttr("id", geoAnimId);
          }
          out.addAttr("d", d);
        } else {
          auto e = static_cast<const Ellipse*>(g.element);
          auto pos = e->renderPosition();
          auto size = e->renderSize();
          out.openTag("ellipse");
          if (!geoAnimId.empty()) {
            out.addAttr("id", geoAnimId);
          }
          out.addAttr("cx", CssFloatToString(pos.x));
          out.addAttr("cy", CssFloatToString(pos.y));
          out.addAttr("rx", CssFloatToString(size.width / 2));
          out.addAttr("ry", CssFloatToString(size.height / 2));
        }
        applySVGFill(out, trim ? nullptr : fill, x0, y0, sw, sh);
        if (isContinuousTrim) {
          applySVGStroke(out, stroke, computeGeoPathLength(g));
          applyTrimAttrsContinuous(out, trim, pathLengths, totalPathLength, geoIdx);
        } else {
          applySVGStroke(out, stroke);
          applyTrimAttrs(out, trim);
        }
        out.closeTagSelfClosing();
        break;
      }
      case NodeType::Path: {
        auto p = static_cast<const Path*>(g.element);
        std::string d = GetPathSVGString(p);
        if (!d.empty()) {
          if (!trim && g.modifiedPathData.empty() && geoAnimId.empty()) {
            auto defId = getOrCreatePathDef(d);
            out.openTag("use");
            out.addAttr("href", "#" + defId);
          } else {
            out.openTag("path");
            if (!geoAnimId.empty()) {
              out.addAttr("id", geoAnimId);
            }
            out.addAttr("d", d);
          }
          applySVGFill(out, trim ? nullptr : fill, x0, y0, sw, sh);
          if (isContinuousTrim) {
            applySVGStroke(out, stroke, computeGeoPathLength(g));
            applyTrimAttrsContinuous(out, trim, pathLengths, totalPathLength, geoIdx);
          } else {
            applySVGStroke(out, stroke);
            applyTrimAttrs(out, trim);
          }
          out.closeTagSelfClosing();
        }
        break;
      }
      case NodeType::Polystar: {
        auto ps = static_cast<const Polystar*>(g.element);
        std::string d = BuildPolystarPath(ps);
        if (!d.empty()) {
          if (!trim && g.modifiedPathData.empty() && geoAnimId.empty()) {
            auto defId = getOrCreatePathDef(d);
            out.openTag("use");
            out.addAttr("href", "#" + defId);
          } else {
            out.openTag("path");
            if (!geoAnimId.empty()) {
              out.addAttr("id", geoAnimId);
            }
            out.addAttr("d", d);
          }
          applySVGFill(out, trim ? nullptr : fill, x0, y0, sw, sh);
          if (isContinuousTrim) {
            applySVGStroke(out, stroke, computeGeoPathLength(g));
            applyTrimAttrsContinuous(out, trim, pathLengths, totalPathLength, geoIdx);
          } else {
            applySVGStroke(out, stroke);
            applyTrimAttrs(out, trim);
          }
          out.closeTagSelfClosing();
        }
        break;
      }
      default:
        break;
    }
  }
  if (needStrokeClip) {
    out.closeTag();  // </g> stroke clip group
  }
  if (needOpacityGroup) {
    out.closeTag();  // </g> opacity group
  }
}

void HTMLWriter::renderGeo(HTMLBuilder& out, const std::vector<GeoInfo>& geos, const Fill* fill,
                           const Stroke* stroke, float alpha, bool hasTrim, const TrimPath* trim,
                           bool hasMerge, MergePathMode mergeMode) {
  if (geos.empty()) {
    return;
  }
  BlendMode painterBlend = BlendMode::Normal;
  if (fill && fill->blendMode != BlendMode::Normal) {
    painterBlend = fill->blendMode;
  } else if (stroke && stroke->blendMode != BlendMode::Normal) {
    painterBlend = stroke->blendMode;
  }
  if (hasMerge) {
    flushPendingSVGDraws(out);
    std::string mergedPath;
    std::string fillRule = "nonzero";
    bool needClipPath = (mergeMode == MergePathMode::Intersect);

    if (needClipPath) {
      float pad = StrokeExtentPad(stroke);
      float x0 = 0, y0 = 0, sw = 0, sh = 0;
      if (!ComputeGeosBoundingBox(geos, pad, false, x0, y0, sw, sh)) {
        return;
      }
      std::string svgStyle =
          "position:absolute;left:" + CssFloatToString(x0 + _ctx->savedChildLayerOffsetX) +
          "px;top:" + CssFloatToString(y0 + _ctx->savedChildLayerOffsetY) + "px";
      if (painterBlend != BlendMode::Normal) {
        auto blendStr = BlendModeToMixBlendMode(painterBlend);
        if (blendStr) {
          svgStyle += ";mix-blend-mode:";
          svgStyle += blendStr;
        }
      }
      if (!_ctx->fadeVars.empty() || (alpha < 1.0f)) {
        svgStyle += PaintOpacityCss(_ctx->fadeVars, alpha);
      }
      out.openTag("svg");
      out.addAttr("width", CssFloatToString(sw));
      out.addAttr("height", CssFloatToString(sh));
      out.addAttr("viewBox", CssFloatToString(x0) + " " + CssFloatToString(y0) + " " +
                                 CssFloatToString(sw) + " " + CssFloatToString(sh));
      out.addAttr("style", svgStyle);
      out.closeTagStart();

      std::vector<std::string> clipIds = {};
      if (geos.size() > 1) {
        out.openTag("defs");
        out.closeTagStart();
        for (size_t i = 1; i < geos.size(); i++) {
          std::string clipId = _ctx->nextId("mpclip");
          clipIds.push_back(clipId);
          out.openTag("clipPath");
          out.addAttr("id", clipId);
          out.closeTagStart();
          auto& g = geos[i];
          std::string pathD = GeoToSVGPathData(g);
          if (!pathD.empty()) {
            out.openTag("path");
            out.addAttr("d", pathD);
            out.closeTagSelfClosing();
          }
          out.closeTag();  // </clipPath>
        }
        out.closeTag();  // </defs>
      }

      auto& firstGeo = geos[0];
      std::string firstPathD = GeoToSVGPathData(firstGeo);
      if (!firstPathD.empty()) {
        for (size_t i = clipIds.size(); i >= 1; i--) {
          out.openTag("g");
          out.addAttr("clip-path", "url(#" + clipIds[i - 1] + ")");
          out.closeTagStart();
        }
        out.openTag("path");
        // The merged path is the only tag that can carry the painter's animation; without an id the
        // weaver has nothing to attach the keyframes to and the animation is dropped.
        auto mergeAnimId = _ctx->claimAnimatedDomId({fill, stroke});
        if (!mergeAnimId.empty()) {
          out.addAttr("id", mergeAnimId);
        }
        out.addAttr("d", firstPathD);
        applySVGFill(out, fill, x0, y0, sw, sh);
        applySVGStroke(out, stroke);
        out.closeTagSelfClosing();
        for (size_t i = 1; i < geos.size(); i++) {
          out.closeTag();
        }
      }
      out.closeTag();  // </svg>
      return;
    }

    for (size_t i = 0; i < geos.size(); i++) {
      auto& g = geos[i];
      PathData pathData = PathDataFromSVGString("");
      if (!g.modifiedPathData.empty()) {
        pathData = PathDataFromSVGString(g.modifiedPathData);
      } else {
        GeoToPathData(g.element, g.type, pathData);
      }
      switch (mergeMode) {
        case MergePathMode::Union:
          // For Union with nonzero fill-rule, all contours must be clockwise so overlapping
          // regions are filled. Use per-contour direction enforcement to correctly handle
          // multi-contour paths (e.g. stroke outlines with outer CW + inner CCW rings).
          mergedPath += EnsureContoursDirection(pathData, true);
          fillRule = "nonzero";
          break;
        case MergePathMode::Xor:
          mergedPath += PathDataToSVGString(pathData);
          fillRule = "evenodd";
          break;
        case MergePathMode::Difference:
          // For Difference: first shape clockwise (additive), subsequent shapes
          // counter-clockwise (subtractive). Per-contour enforcement handles multi-contour.
          mergedPath += EnsureContoursDirection(pathData, i == 0);
          fillRule = "nonzero";
          break;
        case MergePathMode::Append:
        default:
          mergedPath += PathDataToSVGString(pathData);
          break;
      }
    }
    if (mergedPath.empty()) {
      return;
    }
    float pad = StrokeExtentPad(stroke);
    float x0 = 0, y0 = 0, sw = 0, sh = 0;
    // Include modified path data in the bounding box so Repeater-expanded geometry (which stores
    // the transformed per-copy path in modifiedPathData) drives the SVG viewBox. Using the
    // original element bounds would snap the viewBox to one copy (complete_example Modifiers
    // cyan 5-ellipse symptom: viewBox `16 -6 12 12` only covers the first copy).
    if (!ComputeGeosBoundingBox(geos, pad, true, x0, y0, sw, sh)) {
      return;
    }
    std::string svgStyle =
        "position:absolute;left:" + CssFloatToString(x0 + _ctx->savedChildLayerOffsetX) +
        "px;top:" + CssFloatToString(y0 + _ctx->savedChildLayerOffsetY) + "px";
    if (painterBlend != BlendMode::Normal) {
      auto blendStr = BlendModeToMixBlendMode(painterBlend);
      if (blendStr) {
        svgStyle += ";mix-blend-mode:";
        svgStyle += blendStr;
      }
    }
    if (!_ctx->fadeVars.empty() || (alpha < 1.0f)) {
      svgStyle += PaintOpacityCss(_ctx->fadeVars, alpha);
    }
    out.openTag("svg");
    out.addAttr("width", CssFloatToString(sw));
    out.addAttr("height", CssFloatToString(sh));
    out.addAttr("viewBox", CssFloatToString(x0) + " " + CssFloatToString(y0) + " " +
                               CssFloatToString(sw) + " " + CssFloatToString(sh));
    out.addAttr("style", svgStyle);
    out.closeTagStart();
    out.openTag("path");
    auto mergedAnimId = _ctx->claimAnimatedDomId({fill, stroke});
    if (!mergedAnimId.empty()) {
      out.addAttr("id", mergedAnimId);
    }
    out.addAttr("d", mergedPath);
    bool hasMergeFillRule = fillRule != "nonzero";
    if (hasMergeFillRule) {
      out.addAttr("fill-rule", fillRule);
    }
    applySVGFill(out, fill, x0, y0, sw, sh,
                 !hasMergeFillRule && mergeMode == MergePathMode::Append);
    applySVGStroke(out, stroke);
    out.closeTagSelfClosing();
    out.closeTag();
    return;
  }
  // Rendering strategy dispatch (highest priority first):
  // 1. DiamondGradient fill → renderDiamondCanvas (always PNG, no CSS equivalent)
  // 2. ImagePattern fill (non-CSSable) → renderImagePatternCanvas (mirror/clamp modes)
  // 3. ConicGradient fill + resource output → renderConicCanvas (fallback when CSS conic fails)
  // 4. CSS-feasible geometry → renderCSSDiv (preferred: smaller output, standard CSS)
  // 5. Fallback → renderSVG (complex geometries, stroke modes, trims)
  if (fill && fill->color && fill->color->nodeType() == NodeType::DiamondGradient &&
      geos.size() == 1 && !stroke) {
    flushPendingSVGDraws(out);
    renderDiamondCanvas(out, geos[0], fill, alpha, painterBlend);
    return;
  }
  if (fill && fill->color && fill->color->nodeType() == NodeType::ImagePattern &&
      geos.size() == 1 && !stroke) {
    auto p = static_cast<const ImagePattern*>(fill->color);
    bool smoothnessNeedsCanvas = false;
    if (geos[0].type == NodeType::Rectangle) {
      auto* r = static_cast<const Rectangle*>(geos[0].element);
      auto size = r->renderSize();
      smoothnessNeedsCanvas =
          r->resolvedSmoothness() > 0.0f &&
          HasVisibleRoundness(ScaledRectangleRadii(r, size.width, size.height)) &&
          _ctx->animation.elementIds.count(r) == 0;
    }
    // Only patterns whose tile semantics have no CSS equivalent (Mirror, Clamp) or whose matrix
    // carries rotation/skew need the PNG rasterization path. Pure-scale repeat and all decal
    // variants fall through to the CSS branch below, which keeps the HTML DOM-inspectable and
    // avoids writing PNGs for simple tiled fills. Static smooth rectangles also take the PNG path
    // so the rasterized tile keeps the smooth outline instead of falling back to CSS border-radius.
    if (p->image && (!ImagePatternCSSable(p) || smoothnessNeedsCanvas)) {
      flushPendingSVGDraws(out);
      renderImagePatternCanvas(out, geos[0], fill, alpha, painterBlend);
      return;
    }
  }
  if (fill && fill->color && fill->color->nodeType() == NodeType::ConicGradient &&
      _ctx->hasResourceOutput() && !stroke && !hasTrim) {
    // CSS conic-gradient via SVG pattern+foreignObject is unreliable in headless Chromium (the
    // foreignObject content is not painted inside <defs>). Fall back to tgfx rasterization when
    // a resource output (static image directory or in-memory resource writer) is available, so
    // the gradient is always visible.
    flushPendingSVGDraws(out);
    renderConicCanvas(out, geos, fill, alpha, painterBlend);
    return;
  }
  if (canCSS(geos, fill, stroke, hasTrim, false)) {
    flushPendingSVGDraws(out);
    renderCSSDiv(out, geos[0], fill, alpha, painterBlend);
  } else {
    renderSVG(out, geos, fill, stroke, alpha, painterBlend, trim, mergeMode);
  }
}

void HTMLWriter::renderDiamondCanvas(HTMLBuilder& out, const GeoInfo& geo, const Fill* fill,
                                     float alpha, BlendMode painterBlend) {
  if (!_ctx->hasResourceOutput()) {
    // Rasterization disabled; silently skip. Caller can enable it by setting resourceDir in
    // HTMLExportOptions (or by providing a resource writer in ToData mode).
    return;
  }
  auto dg = static_cast<const DiamondGradient*>(fill->color);
  float left = 0, top = 0, w = 0, h = 0;
  std::array<float, 4> radii = {0.0f, 0.0f, 0.0f, 0.0f};
  if (geo.type == NodeType::Rectangle) {
    auto r = static_cast<const Rectangle*>(geo.element);
    auto pos = r->renderPosition();
    auto size = r->renderSize();
    left = pos.x - size.width / 2;
    top = pos.y - size.height / 2;
    w = size.width;
    h = size.height;
    radii = r->resolvedRoundness();
  } else if (geo.type == NodeType::Ellipse) {
    auto e = static_cast<const Ellipse*>(geo.element);
    auto pos = e->renderPosition();
    auto size = e->renderSize();
    left = pos.x - size.width / 2;
    top = pos.y - size.height / 2;
    w = size.width;
    h = size.height;
  }
  if (w <= 0 || h <= 0) {
    return;
  }

  std::string imgId = _ctx->nextId("dgc");
  std::string fileName = imgId + ".png";

  std::shared_ptr<tgfx::Data> png;
  if (geo.type == NodeType::Ellipse) {
    png =
        HTMLStaticImageRenderer::RenderDiamondEllipseToPng(left, top, w, h, dg, _ctx->rasterScale);
  } else {
    auto* rect = static_cast<const Rectangle*>(geo.element);
    png = HTMLStaticImageRenderer::RenderDiamondToPng(
        left, top, w, h, radii, rect->resolvedSmoothness(), dg, _ctx->rasterScale);
  }
  if (!png || png->size() == 0) {
    return;
  }
  std::string error;
  if (!_ctx->writeResource(fileName, png->data(), png->size(), &error)) {
    return;
  }

  // The rasterized PNG carries only the gradient; the Fill's alpha is a paint property and has to
  // stay on the <img> so it composites the same way the CSS background path does.
  alpha *= fill->alpha;
  std::string style = "position:absolute;left:" + CssFloatToString(left) +
                      "px;top:" + CssFloatToString(top) + "px;width:" + CssFloatToString(w) +
                      "px;height:" + CssFloatToString(h) + "px";
  if (!_ctx->fadeVars.empty() || (alpha < 1.0f)) {
    style += PaintOpacityCss(_ctx->fadeVars, alpha);
  }
  if (painterBlend != BlendMode::Normal) {
    auto blendStr = BlendModeToMixBlendMode(painterBlend);
    if (blendStr) {
      style += ";mix-blend-mode:";
      style += blendStr;
    }
  }

  out.openTag("img");
  out.addAttr("src", _ctx->staticImgUrlPrefix + fileName);
  out.addAttr("style", style);
  out.closeTagSelfClosing();
}

void HTMLWriter::renderConicCanvas(HTMLBuilder& out, const std::vector<GeoInfo>& geos,
                                   const Fill* fill, float alpha, BlendMode painterBlend) {
  if (!_ctx->hasResourceOutput()) {
    return;
  }
  auto* cg = static_cast<const ConicGradient*>(fill->color);
  // Compute the bounding box of all geos so the PNG tile covers the full shape.
  float x0 = 0, y0 = 0, sw = 0, sh = 0;
  if (!ComputeGeosBoundingBox(geos, 0.0f, true, x0, y0, sw, sh) || sw <= 0 || sh <= 0) {
    return;
  }

  std::string imgId = _ctx->nextId("cgc");
  std::string fileName = imgId + ".png";

  auto png =
      HTMLStaticImageRenderer::RenderConicGradientToPng(x0, y0, sw, sh, cg, _ctx->rasterScale);
  if (!png || png->size() == 0) {
    return;
  }
  std::string error;
  if (!_ctx->writeResource(fileName, png->data(), png->size(), &error)) {
    return;
  }

  // Build a clip path from all geo shapes so the image is clipped to the actual geometry.
  std::string clipId = _ctx->nextId("cgclip");
  _defs->openTag("clipPath");
  _defs->addAttr("id", clipId);
  _defs->closeTagStart();
  for (const auto& g : geos) {
    std::string d;
    if (!g.modifiedPathData.empty()) {
      d = g.modifiedPathData;
    } else {
      PathData pd = PathDataFromSVGString("");
      GeoToPathData(g.element, g.type, pd);
      if (!pd.isEmpty()) {
        d = PathDataToSVGString(pd);
      }
    }
    if (!d.empty()) {
      _defs->openTag("path");
      _defs->addAttr("d", d);
      _defs->closeTagSelfClosing();
    }
  }
  _defs->closeTag();  // </clipPath>

  // Emit the SVG wrapping the rasterized PNG: an <svg> at (x0,y0) containing an <image>
  // with the clip-path applied.
  // The rasterized PNG carries only the gradient; the Fill's alpha stays on the wrapping <svg>.
  alpha *= fill->alpha;
  std::string svgStyle =
      "position:absolute;left:" + CssFloatToString(x0 + _ctx->savedChildLayerOffsetX) +
      "px;top:" + CssFloatToString(y0 + _ctx->savedChildLayerOffsetY) + "px";
  if (painterBlend != BlendMode::Normal) {
    auto blendStr = BlendModeToMixBlendMode(painterBlend);
    if (blendStr) {
      svgStyle += ";mix-blend-mode:";
      svgStyle += blendStr;
    }
  }
  if (!_ctx->fadeVars.empty() || (alpha < 1.0f)) {
    svgStyle += PaintOpacityCss(_ctx->fadeVars, alpha);
  }
  out.openTag("svg");
  out.addAttr("width", CssFloatToString(sw));
  out.addAttr("height", CssFloatToString(sh));
  out.addAttr("viewBox", CssFloatToString(x0) + " " + CssFloatToString(y0) + " " +
                             CssFloatToString(sw) + " " + CssFloatToString(sh));
  out.addAttr("style", svgStyle);
  out.closeTagStart();
  out.openTag("image");
  out.addAttr("href", _ctx->staticImgUrlPrefix + fileName);
  out.addAttr("x", CssFloatToString(x0));
  out.addAttr("y", CssFloatToString(y0));
  out.addAttr("width", CssFloatToString(sw));
  out.addAttr("height", CssFloatToString(sh));
  out.addAttr("clip-path", "url(#" + clipId + ")");
  out.closeTagSelfClosing();
  out.closeTag();  // </svg>
}

void HTMLWriter::renderImagePatternCanvas(HTMLBuilder& out, const GeoInfo& geo, const Fill* fill,
                                          float alpha, BlendMode painterBlend) {
  if (!_ctx->hasResourceOutput()) {
    return;
  }
  auto p = static_cast<const ImagePattern*>(fill->color);
  float smoothness = 0.0f;
  if (geo.type == NodeType::Rectangle) {
    auto* rect = static_cast<const Rectangle*>(geo.element);
    smoothness = rect->resolvedSmoothness();
  }
  if (!p->image) {
    return;
  }
  float left = 0, top = 0, w = 0, h = 0;
  std::array<float, 4> radii = {0.0f, 0.0f, 0.0f, 0.0f};
  if (geo.type == NodeType::Rectangle) {
    auto r = static_cast<const Rectangle*>(geo.element);
    auto pos = r->renderPosition();
    auto size = r->renderSize();
    left = pos.x - size.width / 2;
    top = pos.y - size.height / 2;
    w = size.width;
    h = size.height;
    radii = r->resolvedRoundness();
  } else if (geo.type == NodeType::Ellipse) {
    auto e = static_cast<const Ellipse*>(geo.element);
    auto pos = e->renderPosition();
    auto size = e->renderSize();
    left = pos.x - size.width / 2;
    top = pos.y - size.height / 2;
    w = size.width;
    h = size.height;
  }
  if (w <= 0 || h <= 0) {
    return;
  }

  std::string imgId = _ctx->nextId("ipc");
  std::string fileName = imgId + ".png";

  std::shared_ptr<tgfx::Data> png;
  if (geo.type == NodeType::Ellipse) {
    png = HTMLStaticImageRenderer::RenderImagePatternEllipseToPng(left, top, w, h, p,
                                                                  _ctx->rasterScale);
  } else {
    png = HTMLStaticImageRenderer::RenderImagePatternToPng(left, top, w, h, radii, smoothness, p,
                                                           _ctx->rasterScale);
  }
  if (!png || png->size() == 0) {
    return;
  }
  std::string error;
  if (!_ctx->writeResource(fileName, png->data(), png->size(), &error)) {
    return;
  }

  // The rasterized PNG carries only the pattern; the Fill's alpha is a paint property and has to
  // stay on the <img> so it composites the same way the CSS background path does.
  alpha *= fill->alpha;
  std::string style = "position:absolute;left:" + CssFloatToString(left) +
                      "px;top:" + CssFloatToString(top) + "px;width:" + CssFloatToString(w) +
                      "px;height:" + CssFloatToString(h) + "px";
  if (!_ctx->fadeVars.empty() || (alpha < 1.0f)) {
    style += PaintOpacityCss(_ctx->fadeVars, alpha);
  }
  if (painterBlend != BlendMode::Normal) {
    auto blendStr = BlendModeToMixBlendMode(painterBlend);
    if (blendStr) {
      style += ";mix-blend-mode:";
      style += blendStr;
    }
  }
  if (p->filterMode == FilterMode::Nearest) {
    style += ";image-rendering:pixelated";
  }

  out.openTag("img");
  out.addAttr("src", _ctx->staticImgUrlPrefix + fileName);
  out.addAttr("style", style);
  out.closeTagSelfClosing();
}

}  // namespace pagx
