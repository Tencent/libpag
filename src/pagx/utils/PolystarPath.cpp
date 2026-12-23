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
#include "geometry_evaluation/PolystarGeometry.h"
#include "pagx/nodes/Polystar.h"

namespace pagx {

namespace {

class TGFXPathPolystarWriter final : public tgfx::evaluation::PolystarPathWriter {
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

tgfx::Path PolystarToTGFXPath(const PolystarSample& sample) {
  tgfx::evaluation::PolystarGeometry geometry = {};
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
  if (!tgfx::evaluation::BuildPolystarOutline(geometry, &writer)) {
    return {};
  }
  return path;
}

}  // namespace pagx
