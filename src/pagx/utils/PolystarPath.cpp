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
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/utils/PolystarPath.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include "pagx/nodes/Polystar.h"

namespace pagx {

namespace {

class TGFXPathPolystarWriter final : public PolystarPathWriter {
 public:
  explicit TGFXPathPolystarWriter(tgfx::Path* path) : _path(path) {
  }

  void moveTo(float x, float y) override {
    _path->moveTo(x, y);
  }

  void lineTo(float x, float y) override {
    _path->lineTo(x, y);
  }

  void cubicTo(float controlX1, float controlY1, float controlX2, float controlY2, float x,
               float y) override {
    _path->cubicTo(controlX1, controlY1, controlX2, controlY2, x, y);
  }

  void close() override {
    _path->close();
  }

 private:
  tgfx::Path* _path;
};

constexpr float Pi = 3.14159265358979323846f;
constexpr float PiOver180 = Pi / 180.0f;
constexpr float PolystarMinExtent = 5e-3f;

struct PolystarShape {
  bool polygon = false;
  bool empty = false;
  float outerRadius = 0;
  float innerRadius = 0;
  int numPoints = 0;
  float angleStep = 0;
  float startAngle = 0;
  float decimalPart = 0;
  int decimalIndex = -2;
  bool useCurves = false;
};

struct PolystarVertexSample {
  float radius = 0;
  float roundness = 0;
  float angleDelta = 0;
};

bool ResolvePolystarShape(const PolystarGeometry& geometry, PolystarShape* outShape) {
  *outShape = {};
  if (!ValidatePolystarGeometry(geometry)) {
    return false;
  }
  if (!(geometry.pointCount > 0.0f)) {
    outShape->empty = true;
    return true;
  }
  const float outerRadius = ResolvePolystarRadius(geometry.outerRadius, geometry.scale);
  if (!std::isfinite(outerRadius)) {
    return false;
  }
  outShape->outerRadius = outerRadius;
  if (geometry.polygon) {
    outShape->polygon = true;
    const float pointFloor = std::floor(geometry.pointCount);
    if (static_cast<double>(pointFloor) > static_cast<double>(std::numeric_limits<int>::max())) {
      return false;
    }
    const int numPoints = static_cast<int>(pointFloor);
    if (numPoints < 3) {
      outShape->empty = true;
      return true;
    }
    outShape->numPoints = numPoints;
    outShape->angleStep = Pi * 2.0f / static_cast<float>(numPoints);
    outShape->startAngle = (geometry.rotation - 90.0f) * PiOver180;
    outShape->innerRadius = outerRadius;
    outShape->useCurves = geometry.outerRoundness != 0.0f || geometry.forceCurves;
    return std::isfinite(outShape->angleStep) && std::isfinite(outShape->startAngle);
  }
  const float innerRadius = ResolvePolystarRadius(geometry.innerRadius, geometry.scale);
  if (!std::isfinite(innerRadius)) {
    return false;
  }
  outShape->innerRadius = innerRadius;
  const float pointCeil = std::ceil(geometry.pointCount);
  if (static_cast<double>(pointCeil) > static_cast<double>(std::numeric_limits<int>::max() / 2)) {
    return false;
  }
  outShape->numPoints = static_cast<int>(pointCeil) * 2;
  outShape->angleStep = Pi / geometry.pointCount;
  if (!std::isfinite(outShape->angleStep)) {
    return false;
  }
  const float direction = geometry.reversed ? -1.0f : 1.0f;
  outShape->startAngle = (geometry.rotation - 90.0f) * PiOver180;
  outShape->decimalPart = geometry.pointCount - std::floor(geometry.pointCount);
  if (outShape->decimalPart != 0.0f) {
    outShape->decimalIndex = direction > 0.0f ? 1 : outShape->numPoints - 3;
    outShape->startAngle -= outShape->angleStep * outShape->decimalPart * 2.0f;
  }
  outShape->useCurves =
      geometry.innerRoundness != 0.0f || geometry.outerRoundness != 0.0f || geometry.forceCurves;
  return std::isfinite(outShape->startAngle);
}

size_t CollectPolystarSamples(const PolystarGeometry& geometry, const PolystarShape& shape,
                              PolystarVertexSample* samples) {
  size_t count = 0;
  if (shape.polygon) {
    samples[count++] = {shape.outerRadius, geometry.outerRoundness, shape.angleStep * 0.25f};
    return count;
  }
  const float maxDelta = shape.angleStep * 0.5f;
  samples[count++] = {shape.outerRadius, geometry.outerRoundness, maxDelta};
  samples[count++] = {shape.innerRadius, geometry.innerRoundness, maxDelta};
  if (shape.decimalPart != 0.0f) {
    const int decimalIndices[2] = {shape.decimalIndex, shape.decimalIndex + 1};
    const float decimalDelta = maxDelta * shape.decimalPart;
    for (size_t offset = 0; offset < 2; ++offset) {
      const int index = decimalIndices[offset];
      if (index < 0 || index >= shape.numPoints - 1) {
        continue;
      }
      const bool outerFlag = (index % 2) != 0;
      const float baseRadius = outerFlag ? shape.outerRadius : shape.innerRadius;
      const float radius = shape.innerRadius + shape.decimalPart * (baseRadius - shape.innerRadius);
      const float roundness = outerFlag ? geometry.outerRoundness : geometry.innerRoundness;
      samples[count++] = {radius, roundness, decimalDelta};
    }
  }
  return count;
}

bool ComputePolystarVertexExtent(const PolystarVertexSample& sample, bool useCurves,
                                 float* outExtent) {
  float extent = sample.radius;
  if (!std::isfinite(extent)) {
    return false;
  }
  if (useCurves) {
    float term = sample.radius * sample.roundness;
    if (!std::isfinite(term)) {
      return false;
    }
    term *= sample.angleDelta;
    if (!std::isfinite(term)) {
      return false;
    }
    extent += std::fabs(term);
    if (!std::isfinite(extent)) {
      return false;
    }
  }
  *outExtent = extent;
  return true;
}

bool ValidatePolystarSamples(const PolystarGeometry& geometry, const PolystarShape& shape) {
  if (shape.empty) {
    return true;
  }
  PolystarVertexSample samples[4] = {};
  const size_t sampleCount = CollectPolystarSamples(geometry, shape, samples);
  for (size_t index = 0; index < sampleCount; ++index) {
    float extent = 0;
    if (!ComputePolystarVertexExtent(samples[index], shape.useCurves, &extent)) {
      return false;
    }
    if (!std::isfinite(extent + std::fabs(geometry.center.x)) ||
        !std::isfinite(extent + std::fabs(geometry.center.y))) {
      return false;
    }
  }
  return true;
}

bool EmitMove(PolystarPathWriter* outPath, float x, float y) {
  if (!std::isfinite(x) || !std::isfinite(y)) {
    return false;
  }
  outPath->moveTo(x, y);
  return true;
}

bool EmitLine(PolystarPathWriter* outPath, float x, float y) {
  if (!std::isfinite(x) || !std::isfinite(y)) {
    return false;
  }
  outPath->lineTo(x, y);
  return true;
}

bool EmitCurve(PolystarPathWriter* outPath, float centerX, float centerY, float angleDelta,
               float dx1, float dy1, float roundness1, float dx2, float dy2, float roundness2) {
  const float control1X = dx1 - dy1 * roundness1 * angleDelta + centerX;
  const float control1Y = dy1 + dx1 * roundness1 * angleDelta + centerY;
  const float control2X = dx2 + dy2 * roundness2 * angleDelta + centerX;
  const float control2Y = dy2 - dx2 * roundness2 * angleDelta + centerY;
  const float endX = dx2 + centerX;
  const float endY = dy2 + centerY;
  if (!std::isfinite(control1X) || !std::isfinite(control1Y) || !std::isfinite(control2X) ||
      !std::isfinite(control2Y) || !std::isfinite(endX) || !std::isfinite(endY)) {
    return false;
  }
  outPath->cubicTo(control1X, control1Y, control2X, control2Y, endX, endY);
  return true;
}

bool BuildStar(const PolystarGeometry& geometry, const PolystarShape& shape,
               PolystarPathWriter* outPath) {
  const int numPoints = shape.numPoints;
  const float angleStep = shape.angleStep;
  const float direction = geometry.reversed ? -1.0f : 1.0f;
  float currentAngle = shape.startAngle;
  const float decimalPart = shape.decimalPart;
  const int decimalIndex = shape.decimalIndex;
  if (!std::isfinite(currentAngle)) {
    return false;
  }
  const float firstDx = shape.outerRadius * std::cos(currentAngle);
  const float firstDy = shape.outerRadius * std::sin(currentAngle);
  float lastDx = firstDx;
  float lastDy = firstDy;
  const float centerX = geometry.center.x;
  const float centerY = geometry.center.y;
  if (!EmitMove(outPath, lastDx + centerX, lastDy + centerY)) {
    return false;
  }
  const bool useCurves = shape.useCurves;
  bool outerFlag = false;
  for (int i = 0; i < numPoints; ++i) {
    float angleDelta = angleStep * direction;
    float dx = 0.0f;
    float dy = 0.0f;
    if (i == numPoints - 1) {
      dx = firstDx;
      dy = firstDy;
    } else {
      float radius = outerFlag ? shape.outerRadius : shape.innerRadius;
      if (i == decimalIndex || i == decimalIndex + 1) {
        radius = shape.innerRadius + decimalPart * (radius - shape.innerRadius);
        angleDelta *= decimalPart;
      }
      currentAngle += angleDelta;
      dx = radius * std::cos(currentAngle);
      dy = radius * std::sin(currentAngle);
    }
    if (useCurves) {
      float lastRoundness = 0.0f;
      float roundness = 0.0f;
      if (outerFlag) {
        lastRoundness = geometry.innerRoundness;
        roundness = geometry.outerRoundness;
      } else {
        lastRoundness = geometry.outerRoundness;
        roundness = geometry.innerRoundness;
      }
      if (!EmitCurve(outPath, centerX, centerY, angleDelta * 0.5f, lastDx, lastDy, lastRoundness,
                     dx, dy, roundness)) {
        return false;
      }
      lastDx = dx;
      lastDy = dy;
    } else {
      if (!EmitLine(outPath, dx + centerX, dy + centerY)) {
        return false;
      }
    }
    outerFlag = !outerFlag;
  }
  outPath->close();
  return true;
}

bool BuildPolygon(const PolystarGeometry& geometry, const PolystarShape& shape,
                  PolystarPathWriter* outPath) {
  const int numPoints = shape.numPoints;
  const float direction = geometry.reversed ? -1.0f : 1.0f;
  const float angleStep = shape.angleStep;
  float currentAngle = shape.startAngle;
  const float outerRadius = shape.outerRadius;
  const float firstDx = outerRadius * std::cos(currentAngle);
  const float firstDy = outerRadius * std::sin(currentAngle);
  float lastDx = firstDx;
  float lastDy = firstDy;
  const float centerX = geometry.center.x;
  const float centerY = geometry.center.y;
  if (!EmitMove(outPath, lastDx + centerX, lastDy + centerY)) {
    return false;
  }
  const bool useCurves = shape.useCurves;
  for (int i = 0; i < numPoints; ++i) {
    float angleDelta = angleStep * direction;
    float dx = 0.0f;
    float dy = 0.0f;
    if (i == numPoints - 1) {
      dx = firstDx;
      dy = firstDy;
    } else {
      currentAngle += angleDelta;
      dx = outerRadius * std::cos(currentAngle);
      dy = outerRadius * std::sin(currentAngle);
    }
    if (useCurves) {
      if (!EmitCurve(outPath, centerX, centerY, angleDelta * 0.25f, lastDx, lastDy,
                     geometry.outerRoundness, dx, dy, geometry.outerRoundness)) {
        return false;
      }
      lastDx = dx;
      lastDy = dy;
    } else {
      if (!EmitLine(outPath, dx + centerX, dy + centerY)) {
        return false;
      }
    }
  }
  outPath->close();
  return true;
}

}  // namespace

PolystarSample SamplePolystar(const Polystar* star) {
  PolystarSample sample = {};
  if (star == nullptr) {
    return sample;
  }
  sample.polygon = star->type == PolystarType::Polygon;
  sample.pointCount = star->pointCount;
  sample.outerRadius = star->outerRadius;
  sample.innerRadius = star->innerRadius;
  sample.rotation = star->rotation;
  sample.outerRoundness = star->outerRoundness;
  sample.innerRoundness = star->innerRoundness;
  sample.reversed = star->reversed;
  sample.center = star->renderPosition();
  sample.scale = star->renderScale();
  return sample;
}

float ResolvePolystarRadius(float radius, float scale) {
  return std::max(radius * scale, PolystarMinExtent);
}

bool ValidatePolystarGeometry(const PolystarGeometry& geometry) {
  return std::isfinite(geometry.pointCount) && std::isfinite(geometry.rotation) &&
         std::isfinite(geometry.outerRadius) && std::isfinite(geometry.outerRoundness) &&
         std::isfinite(geometry.innerRadius) && std::isfinite(geometry.innerRoundness) &&
         std::isfinite(geometry.center.x) && std::isfinite(geometry.center.y) &&
         std::isfinite(geometry.scale);
}

bool ValidatePolystarDerivedGeometry(const PolystarGeometry& geometry) {
  PolystarShape shape = {};
  if (!ResolvePolystarShape(geometry, &shape)) {
    return false;
  }
  return ValidatePolystarSamples(geometry, shape);
}

bool ComputePolystarPointUpperBound(const PolystarGeometry& geometry, size_t* outPointCount) {
  if (outPointCount == nullptr) {
    return false;
  }
  *outPointCount = 0;
  if (!ValidatePolystarGeometry(geometry)) {
    return false;
  }
  if (!(geometry.pointCount > 0.0f)) {
    return true;
  }
  const float outerRadius = ResolvePolystarRadius(geometry.outerRadius, geometry.scale);
  if (!std::isfinite(outerRadius)) {
    return false;
  }
  if (!geometry.polygon) {
    const float innerRadius = ResolvePolystarRadius(geometry.innerRadius, geometry.scale);
    if (!std::isfinite(innerRadius)) {
      return false;
    }
  }
  uint64_t numPoints = 0;
  bool useCurves = false;
  if (geometry.polygon) {
    const double floorCount = std::floor(static_cast<double>(geometry.pointCount));
    if (!std::isfinite(floorCount)) {
      return false;
    }
    if (floorCount > static_cast<double>(std::numeric_limits<int>::max())) {
      return false;
    }
    const auto pointFloor = static_cast<int>(floorCount);
    if (pointFloor < 3) {
      return true;
    }
    numPoints = static_cast<uint64_t>(pointFloor);
    useCurves = geometry.outerRoundness != 0.0f || geometry.forceCurves;
  } else {
    const double ceilCount = std::ceil(static_cast<double>(geometry.pointCount));
    if (!std::isfinite(ceilCount) ||
        ceilCount > static_cast<double>(std::numeric_limits<int>::max() / 2)) {
      return false;
    }
    numPoints = static_cast<uint64_t>(static_cast<int>(ceilCount)) * 2;
    useCurves =
        geometry.outerRoundness != 0.0f || geometry.innerRoundness != 0.0f || geometry.forceCurves;
  }
  const uint64_t pointsPerSegment = useCurves ? 4 : 2;
  if (numPoints > (std::numeric_limits<uint64_t>::max() - 1) / pointsPerSegment) {
    return false;
  }
  const uint64_t totalPoints = 1 + numPoints * pointsPerSegment;
  if (totalPoints > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
    return false;
  }
  *outPointCount = static_cast<size_t>(totalPoints);
  return true;
}

bool BuildPolystarOutline(const PolystarGeometry& geometry, PolystarPathWriter* outPath) {
  if (outPath == nullptr) {
    return false;
  }
  PolystarShape shape = {};
  if (!ResolvePolystarShape(geometry, &shape)) {
    return false;
  }
  if (shape.empty) {
    return true;
  }
  if (shape.polygon) {
    return BuildPolygon(geometry, shape, outPath);
  }
  return BuildStar(geometry, shape, outPath);
}

tgfx::Path PolystarToTGFXPath(const PolystarSample& sample) {
  PolystarGeometry geometry = {};
  geometry.polygon = sample.polygon;
  geometry.pointCount = sample.pointCount;
  geometry.rotation = sample.rotation;
  geometry.outerRadius = sample.outerRadius;
  geometry.outerRoundness = sample.outerRoundness;
  geometry.innerRadius = sample.innerRadius;
  geometry.innerRoundness = sample.innerRoundness;
  geometry.reversed = sample.reversed;
  geometry.center = {sample.center.x, sample.center.y};
  geometry.scale = sample.scale;
  geometry.forceCurves = sample.forceCurves;
  tgfx::Path path = {};
  TGFXPathPolystarWriter writer(&path);
  if (!BuildPolystarOutline(geometry, &writer)) {
    return {};
  }
  return path;
}

}  // namespace pagx
