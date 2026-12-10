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

#include "pagx/svg/SVGPathParser.h"
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include "base/utils/MathUtil.h"
#include "pagx/utils/StringParser.h"

namespace pagx {

using pag::PI;

std::string PathDataToSVGString(const PathData& pathData) {
  std::string result;
  size_t pointIndex = 0;
  const auto& verbs = pathData.verbs();
  const auto& points = pathData.points();
  result.reserve(verbs.size() * 32);

  for (auto verb : verbs) {
    const Point* pts = points.data() + pointIndex;
    switch (verb) {
      case PathVerb::Move:
        result += "M" + FloatToString(pts[0].x) + " " + FloatToString(pts[0].y);
        break;
      case PathVerb::Line:
        result += "L" + FloatToString(pts[0].x) + " " + FloatToString(pts[0].y);
        break;
      case PathVerb::Quad:
        result += "Q" + FloatToString(pts[0].x) + " " + FloatToString(pts[0].y) + " " +
                  FloatToString(pts[1].x) + " " + FloatToString(pts[1].y);
        break;
      case PathVerb::Cubic:
        result += "C" + FloatToString(pts[0].x) + " " + FloatToString(pts[0].y) + " " +
                  FloatToString(pts[1].x) + " " + FloatToString(pts[1].y) + " " +
                  FloatToString(pts[2].x) + " " + FloatToString(pts[2].y);
        break;
      case PathVerb::Close:
        result += "Z";
        break;
    }
    pointIndex += PathData::PointsPerVerb(verb);
  }

  return result;
}

static bool IsFinitePoint(const tgfx::Point& point) {
  return std::isfinite(point.x) && std::isfinite(point.y);
}

// Certification may exceed the estimate's 2^5 cap: at a 1e-4 tolerance a 150x60 ellipse conic
// needs 2^6 quads, and 2^8 covers the 16384-pixel canvas bound.
constexpr int MAX_CERTIFIED_CONIC_POWER = 8;

static int ConicQuadPower(const tgfx::Path::Segment& segment, float tolerance) {
  if (!std::isfinite(segment.conicWeight) || segment.conicWeight <= 0) {
    return -1;
  }
  constexpr int MAX_POWER = 5;
  double weight = segment.conicWeight;
  double factor = (weight - 1) / (4 * (weight + 1));
  double x = factor * (static_cast<double>(segment.points[0].x) - 2.0 * segment.points[1].x +
                       segment.points[2].x);
  double y = factor * (static_cast<double>(segment.points[0].y) - 2.0 * segment.points[1].y +
                       segment.points[2].y);
  double error = std::hypot(x, y);
  int power = 0;
  while (error > tolerance && power < MAX_POWER) {
    error *= 0.25;
    ++power;
  }
  return power;
}

struct ConicPoint {
  double x = 0;
  double y = 0;
};

struct CertifiedConic {
  std::array<ConicPoint, 3> points = {};
  double weight = 1;
};

static void ChopConic(const CertifiedConic& source, CertifiedConic* left, CertifiedConic* right) {
  double factor = 1 / (1 + source.weight);
  ConicPoint first = {(source.points[0].x + source.weight * source.points[1].x) * factor,
                      (source.points[0].y + source.weight * source.points[1].y) * factor};
  ConicPoint last = {(source.weight * source.points[1].x + source.points[2].x) * factor,
                     (source.weight * source.points[1].y + source.points[2].y) * factor};
  ConicPoint middle = {(first.x + last.x) * 0.5, (first.y + last.y) * 0.5};
  double weight = std::sqrt((1 + source.weight) * 0.5);
  left->points = {source.points[0], first, middle};
  left->weight = weight;
  right->points = {middle, last, source.points[2]};
  right->weight = weight;
}

// The Bernstein hull of N-D*Q bounds the complete rational-to-quadratic deviation.
// A positive denominator lower bound and rounding margins make this a continuous certificate.
static double ConicQuadErrorBound(const CertifiedConic& conic, const tgfx::Point* quad) {
  constexpr double QUAD_BINOMIAL[] = {1, 2, 1};
  constexpr double QUARTIC_BINOMIAL[] = {1, 4, 6, 4, 1};
  const double weights[] = {1, conic.weight, 1};
  double maximum = 0;
  double magnitude = 0;
  for (int k = 0; k <= 4; ++k) {
    double x = 0;
    double y = 0;
    for (int i = std::max(0, k - 2); i <= std::min(2, k); ++i) {
      int j = k - i;
      double factor = QUAD_BINOMIAL[i] * QUAD_BINOMIAL[j] / QUARTIC_BINOMIAL[k] * weights[i];
      double sourceX = conic.points[i].x - conic.points[0].x;
      double sourceY = conic.points[i].y - conic.points[0].y;
      double targetX = static_cast<double>(quad[j].x) - conic.points[0].x;
      double targetY = static_cast<double>(quad[j].y) - conic.points[0].y;
      x += factor * (sourceX - targetX);
      y += factor * (sourceY - targetY);
      magnitude = std::max(magnitude, std::abs(factor) * (std::hypot(sourceX, sourceY) +
                                                          std::hypot(targetX, targetY)));
    }
    maximum = std::max(maximum, std::hypot(x, y));
  }
  double roundoff = 128 * std::numeric_limits<double>::epsilon() * magnitude;
  return (maximum + roundoff) / std::min(1.0, conic.weight);
}

static bool CertifyConicQuads(const tgfx::Path::Segment& segment,
                              const std::vector<tgfx::Point>& quads, int power, float tolerance) {
  size_t count = size_t{1} << power;
  if (quads.size() != count * 2 + 1) {
    return false;
  }
  std::array<CertifiedConic, size_t{1} << MAX_CERTIFIED_CONIC_POWER> conics = {};
  double magnitude = 0;
  for (size_t i = 0; i < 3; ++i) {
    conics[0].points[i] = {segment.points[i].x, segment.points[i].y};
    magnitude = std::max(magnitude, std::hypot(static_cast<double>(segment.points[i].x),
                                               static_cast<double>(segment.points[i].y)));
  }
  conics[0].weight = segment.conicWeight;
  size_t conicCount = 1;
  for (int level = 0; level < power; ++level) {
    for (size_t i = conicCount; i > 0; --i) {
      auto source = conics[i - 1];
      ChopConic(source, &conics[(i - 1) * 2], &conics[(i - 1) * 2 + 1]);
    }
    conicCount *= 2;
  }
  double weight = segment.conicWeight;
  double roundoff = 4096 * std::numeric_limits<double>::epsilon() * magnitude *
                    std::max(1.0, weight) / std::min(1.0, weight);
  for (size_t i = 0; i < count; ++i) {
    if (ConicQuadErrorBound(conics[i], quads.data() + i * 2) + roundoff > tolerance) {
      return false;
    }
  }
  return true;
}

static bool ConvertCertifiedConic(const tgfx::Path::Segment& segment, size_t maxQuads,
                                  float tolerance, std::vector<tgfx::Point>* result) {
  int power = ConicQuadPower(segment, tolerance);
  if (power < 0) {
    return false;
  }
  for (; power <= MAX_CERTIFIED_CONIC_POWER; ++power) {
    if ((size_t{1} << power) > maxQuads) {
      return false;
    }
    auto quads = tgfx::Path::ConvertConicToQuads(segment.points[0], segment.points[1],
                                                 segment.points[2], segment.conicWeight, power);
    for (const auto& point : quads) {
      if (!IsFinitePoint(point)) {
        return false;
      }
    }
    if (CertifyConicQuads(segment, quads, power, tolerance)) {
      *result = std::move(quads);
      return true;
    }
  }
  return false;
}

bool TGFXPathToPathData(const tgfx::Path& path, PathData* result, size_t maxSegments,
                        float tolerance) {
  if (result == nullptr || path.isInverseFillType() || !std::isfinite(tolerance) ||
      tolerance <= 0) {
    return false;
  }
  auto converted = PathDataFromSVGString("");
  size_t segmentCount = 0;
  for (const auto& segment : path) {
    size_t pointCount = 0;
    switch (segment.verb) {
      case tgfx::PathVerb::Move:
        pointCount = 1;
        break;
      case tgfx::PathVerb::Line:
        pointCount = 2;
        break;
      case tgfx::PathVerb::Quad:
      case tgfx::PathVerb::Conic:
        pointCount = 3;
        break;
      case tgfx::PathVerb::Cubic:
        pointCount = 4;
        break;
      case tgfx::PathVerb::Close:
      case tgfx::PathVerb::Done:
        break;
    }
    for (size_t i = 0; i < pointCount; ++i) {
      if (!IsFinitePoint(segment.points[i])) {
        return false;
      }
    }
    std::vector<tgfx::Point> quads;
    size_t required = segment.verb == tgfx::PathVerb::Done ? 0 : 1;
    if (segment.verb == tgfx::PathVerb::Conic) {
      if (!ConvertCertifiedConic(segment, maxSegments - segmentCount, tolerance, &quads)) {
        return false;
      }
      required = (quads.size() - 1) / 2;
    }
    if (required > maxSegments - segmentCount) {
      return false;
    }
    segmentCount += required;
    switch (segment.verb) {
      case tgfx::PathVerb::Move:
        converted.moveTo(segment.points[0].x, segment.points[0].y);
        break;
      case tgfx::PathVerb::Line:
        converted.lineTo(segment.points[1].x, segment.points[1].y);
        break;
      case tgfx::PathVerb::Quad:
        converted.quadTo(segment.points[1].x, segment.points[1].y, segment.points[2].x,
                         segment.points[2].y);
        break;
      case tgfx::PathVerb::Conic: {
        for (size_t i = 1; i + 1 < quads.size(); i += 2) {
          converted.quadTo(quads[i].x, quads[i].y, quads[i + 1].x, quads[i + 1].y);
        }
        break;
      }
      case tgfx::PathVerb::Cubic:
        converted.cubicTo(segment.points[1].x, segment.points[1].y, segment.points[2].x,
                          segment.points[2].y, segment.points[3].x, segment.points[3].y);
        break;
      case tgfx::PathVerb::Close:
        converted.close();
        break;
      case tgfx::PathVerb::Done:
        break;
    }
  }
  *result = converted;
  return true;
}

bool TGFXPathToSVGString(const tgfx::Path& path, std::string* result, size_t maxSegments,
                         float tolerance) {
  if (result == nullptr) {
    return false;
  }
  auto converted = PathDataFromSVGString("");
  if (!TGFXPathToPathData(path, &converted, maxSegments, tolerance)) {
    return false;
  }
  *result = PathDataToSVGString(converted);
  return true;
}

static void SkipWhitespaceAndCommas(const char*& ptr, const char* end) {
  while (ptr < end && (std::isspace(*ptr) || *ptr == ',')) {
    ++ptr;
  }
}

static bool ParseNumber(const char*& ptr, const char* end, float& result) {
  SkipWhitespaceAndCommas(ptr, end);
  if (ptr >= end) {
    return false;
  }

  const char* start = ptr;
  if (*ptr == '-' || *ptr == '+') {
    ++ptr;
  }
  bool hasDigits = false;
  while (ptr < end && std::isdigit(*ptr)) {
    ++ptr;
    hasDigits = true;
  }
  if (ptr < end && *ptr == '.') {
    ++ptr;
    while (ptr < end && std::isdigit(*ptr)) {
      ++ptr;
      hasDigits = true;
    }
  }
  if (ptr < end && (*ptr == 'e' || *ptr == 'E')) {
    ++ptr;
    if (ptr < end && (*ptr == '-' || *ptr == '+')) {
      ++ptr;
    }
    while (ptr < end && std::isdigit(*ptr)) {
      ++ptr;
    }
  }

  if (!hasDigits) {
    ptr = start;
    return false;
  }

  char* endPtr = nullptr;
  result = strtof(start, &endPtr);
  return true;
}

static bool ParseFlag(const char*& ptr, const char* end, bool& result) {
  SkipWhitespaceAndCommas(ptr, end);
  if (ptr >= end) {
    return false;
  }
  if (*ptr == '0') {
    result = false;
    ++ptr;
    return true;
  }
  if (*ptr == '1') {
    result = true;
    ++ptr;
    return true;
  }
  return false;
}

static float VectorAngle(float ux, float uy, float vx, float vy) {
  float n = std::sqrt(ux * ux + uy * uy) * std::sqrt(vx * vx + vy * vy);
  if (n < 1e-6f) {
    return 0;
  }
  float c = (ux * vx + uy * vy) / n;
  c = std::max(-1.0f, std::min(1.0f, c));
  float angle = std::acos(c);
  if (ux * vy - uy * vx < 0) {
    angle = -angle;
  }
  return angle;
}

static void ArcToCubics(PathData& path, float x1, float y1, float rx, float ry, float angle,
                        bool largeArc, bool sweep, float x2, float y2) {
  if (rx == 0 || ry == 0) {
    path.lineTo(x2, y2);
    return;
  }

  rx = std::abs(rx);
  ry = std::abs(ry);

  float radians = angle * PI / 180.0f;
  float cosAngle = std::cos(radians);
  float sinAngle = std::sin(radians);

  float dx2 = (x1 - x2) / 2.0f;
  float dy2 = (y1 - y2) / 2.0f;

  float x1p = cosAngle * dx2 + sinAngle * dy2;
  float y1p = -sinAngle * dx2 + cosAngle * dy2;

  float lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
  if (lambda > 1.0f) {
    float sqrtLambda = std::sqrt(lambda);
    rx *= sqrtLambda;
    ry *= sqrtLambda;
  }

  float rx2 = rx * rx;
  float ry2 = ry * ry;
  float x1p2 = x1p * x1p;
  float y1p2 = y1p * y1p;

  float num = rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2;
  float den = rx2 * y1p2 + ry2 * x1p2;
  float sq = (num < 0 || den == 0) ? 0.0f : std::sqrt(num / den);

  if (largeArc == sweep) {
    sq = -sq;
  }

  float cxp = sq * rx * y1p / ry;
  float cyp = -sq * ry * x1p / rx;

  float cx = cosAngle * cxp - sinAngle * cyp + (x1 + x2) / 2.0f;
  float cy = sinAngle * cxp + cosAngle * cyp + (y1 + y2) / 2.0f;

  float theta1 = VectorAngle(1.0f, 0.0f, (x1p - cxp) / rx, (y1p - cyp) / ry);
  float dtheta =
      VectorAngle((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry);

  if (!sweep && dtheta > 0) {
    dtheta -= 2.0f * PI;
  } else if (sweep && dtheta < 0) {
    dtheta += 2.0f * PI;
  }
  // For near-full-circle arcs where start and end nearly coincide, VectorAngle
  // can return ~0 instead of ~±2π. When largeArc is set and dtheta is tiny,
  // force it to a full sweep.
  if (largeArc && std::abs(dtheta) < 1e-3f) {
    dtheta = sweep ? 2.0f * PI : -2.0f * PI;
  }

  int segments = static_cast<int>(std::ceil(std::abs(dtheta) / (PI / 2.0f)));
  if (segments == 0) {
    return;
  }
  float segmentAngle = dtheta / segments;

  float t = std::tan(segmentAngle / 2.0f);
  float alpha = std::sin(segmentAngle) * (std::sqrt(4.0f + 3.0f * t * t) - 1.0f) / 3.0f;

  float currentAngle = theta1;
  float currentX = x1;
  float currentY = y1;

  for (int i = 0; i < segments; ++i) {
    float nextAngle = currentAngle + segmentAngle;

    float cosStart = std::cos(currentAngle);
    float sinStart = std::sin(currentAngle);
    float cosEnd = std::cos(nextAngle);
    float sinEnd = std::sin(nextAngle);

    float ex = cx + rx * cosAngle * cosEnd - ry * sinAngle * sinEnd;
    float ey = cy + rx * sinAngle * cosEnd + ry * cosAngle * sinEnd;

    float dx1 = -(rx * cosAngle * sinStart + ry * sinAngle * cosStart);
    float dy1 = -(rx * sinAngle * sinStart - ry * cosAngle * cosStart);
    float dx2m = -(rx * cosAngle * sinEnd + ry * sinAngle * cosEnd);
    float dy2m = -(rx * sinAngle * sinEnd - ry * cosAngle * cosEnd);

    float c1x = currentX + alpha * dx1;
    float c1y = currentY + alpha * dy1;
    float c2x = ex - alpha * dx2m;
    float c2y = ey - alpha * dy2m;

    path.cubicTo(c1x, c1y, c2x, c2y, ex, ey);

    currentAngle = nextAngle;
    currentX = ex;
    currentY = ey;
  }
}

PathData PathDataFromSVGString(const std::string& d) {
  PathData path;
  if (d.empty()) {
    return path;
  }

  const char* ptr = d.c_str();
  const char* end = ptr + d.length();

  float currentX = 0;
  float currentY = 0;
  float startX = 0;
  float startY = 0;
  float lastControlX = 0;
  float lastControlY = 0;
  char lastCommand = 0;

  while (ptr < end) {
    SkipWhitespaceAndCommas(ptr, end);
    if (ptr >= end) {
      break;
    }

    const char* prevPtr = ptr;

    char command = *ptr;
    if (std::isalpha(command)) {
      ++ptr;
    } else {
      command = lastCommand;
    }

    bool isRelative = std::islower(command);
    char upperCommand = std::toupper(command);

    switch (upperCommand) {
      case 'M': {
        float x, y;
        if (!ParseNumber(ptr, end, x) || !ParseNumber(ptr, end, y)) {
          break;
        }
        if (isRelative) {
          x += currentX;
          y += currentY;
        }
        path.moveTo(x, y);
        currentX = startX = x;
        currentY = startY = y;
        lastCommand = isRelative ? 'l' : 'L';
        break;
      }
      case 'L': {
        float x, y;
        if (!ParseNumber(ptr, end, x) || !ParseNumber(ptr, end, y)) {
          break;
        }
        if (isRelative) {
          x += currentX;
          y += currentY;
        }
        path.lineTo(x, y);
        currentX = x;
        currentY = y;
        lastCommand = command;
        break;
      }
      case 'H': {
        float x;
        if (!ParseNumber(ptr, end, x)) {
          break;
        }
        if (isRelative) {
          x += currentX;
        }
        path.lineTo(x, currentY);
        currentX = x;
        lastCommand = command;
        break;
      }
      case 'V': {
        float y;
        if (!ParseNumber(ptr, end, y)) {
          break;
        }
        if (isRelative) {
          y += currentY;
        }
        path.lineTo(currentX, y);
        currentY = y;
        lastCommand = command;
        break;
      }
      case 'C': {
        float x1, y1, x2, y2, x, y;
        if (!ParseNumber(ptr, end, x1) || !ParseNumber(ptr, end, y1) ||
            !ParseNumber(ptr, end, x2) || !ParseNumber(ptr, end, y2) || !ParseNumber(ptr, end, x) ||
            !ParseNumber(ptr, end, y)) {
          break;
        }
        if (isRelative) {
          x1 += currentX;
          y1 += currentY;
          x2 += currentX;
          y2 += currentY;
          x += currentX;
          y += currentY;
        }
        path.cubicTo(x1, y1, x2, y2, x, y);
        lastControlX = x2;
        lastControlY = y2;
        currentX = x;
        currentY = y;
        lastCommand = command;
        break;
      }
      case 'S': {
        float x2, y2, x, y;
        if (!ParseNumber(ptr, end, x2) || !ParseNumber(ptr, end, y2) || !ParseNumber(ptr, end, x) ||
            !ParseNumber(ptr, end, y)) {
          break;
        }
        if (isRelative) {
          x2 += currentX;
          y2 += currentY;
          x += currentX;
          y += currentY;
        }
        float x1 = currentX;
        float y1 = currentY;
        char lastUpper = std::toupper(lastCommand);
        if (lastUpper == 'C' || lastUpper == 'S') {
          x1 = 2 * currentX - lastControlX;
          y1 = 2 * currentY - lastControlY;
        }
        path.cubicTo(x1, y1, x2, y2, x, y);
        lastControlX = x2;
        lastControlY = y2;
        currentX = x;
        currentY = y;
        lastCommand = command;
        break;
      }
      case 'Q': {
        float x1, y1, x, y;
        if (!ParseNumber(ptr, end, x1) || !ParseNumber(ptr, end, y1) || !ParseNumber(ptr, end, x) ||
            !ParseNumber(ptr, end, y)) {
          break;
        }
        if (isRelative) {
          x1 += currentX;
          y1 += currentY;
          x += currentX;
          y += currentY;
        }
        path.quadTo(x1, y1, x, y);
        lastControlX = x1;
        lastControlY = y1;
        currentX = x;
        currentY = y;
        lastCommand = command;
        break;
      }
      case 'T': {
        float x, y;
        if (!ParseNumber(ptr, end, x) || !ParseNumber(ptr, end, y)) {
          break;
        }
        if (isRelative) {
          x += currentX;
          y += currentY;
        }
        float x1 = currentX;
        float y1 = currentY;
        char lastUpper = std::toupper(lastCommand);
        if (lastUpper == 'Q' || lastUpper == 'T') {
          x1 = 2 * currentX - lastControlX;
          y1 = 2 * currentY - lastControlY;
        }
        path.quadTo(x1, y1, x, y);
        lastControlX = x1;
        lastControlY = y1;
        currentX = x;
        currentY = y;
        lastCommand = command;
        break;
      }
      case 'A': {
        float rx, ry, arcAngle, x, y;
        bool largeArc, sweep;
        if (!ParseNumber(ptr, end, rx) || !ParseNumber(ptr, end, ry) ||
            !ParseNumber(ptr, end, arcAngle) || !ParseFlag(ptr, end, largeArc) ||
            !ParseFlag(ptr, end, sweep) || !ParseNumber(ptr, end, x) || !ParseNumber(ptr, end, y)) {
          break;
        }
        if (isRelative) {
          x += currentX;
          y += currentY;
        }
        ArcToCubics(path, currentX, currentY, rx, ry, arcAngle, largeArc, sweep, x, y);
        currentX = x;
        currentY = y;
        lastCommand = command;
        break;
      }
      case 'Z': {
        path.close();
        currentX = startX;
        currentY = startY;
        lastCommand = command;
        break;
      }
      default:
        ++ptr;
        break;
    }
    if (ptr == prevPtr) {
      // ParseNumber or ParseFlag failed — skip to the next command letter or end of string.
      while (ptr < end && !std::isalpha(*ptr)) {
        ++ptr;
      }
      lastCommand = 0;
    }
  }

  return path;
}

}  // namespace pagx
