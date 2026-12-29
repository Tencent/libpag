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

#pragma once

#include <cstddef>
#include "pagx/types/Point.h"
#include "tgfx/core/Path.h"

namespace pagx {

class Polystar;

/**
 * Field snapshot of a Polystar resolved into the parent coordinate space. The static bake in
 * ModifierResolver and the exporter's per-frame `d` sampling share this struct so both produce
 * identical geometry for the same authored values.
 */
struct PolystarSample {
  bool polygon = false;
  float pointCount = 0;
  float outerRadius = 0;
  float innerRadius = 0;
  float rotation = 0;
  float outerRoundness = 0;
  float innerRoundness = 0;
  bool reversed = false;
  Point center = {};
  // Uniform scale applied to the radii once by the shared outline builder.
  float scale = 1.0f;
  // When true, every segment is emitted as a cubic even at zero roundness. A `d` track needs one
  // stable verb list across frames, and a zero-roundness cubic collapses onto the straight line.
  bool forceCurves = false;
};

/**
 * Captures the node's fields together with its layout-resolved position and scale.
 */
PolystarSample SamplePolystar(const Polystar* star);

/**
 * Star or polygon parameters in output coordinates. center is the shape center; radii are scaled
 * once by scale and clamped to the minimum extent; rotation is in degrees. All fields must be
 * finite.
 */
struct PolystarGeometry {
  bool polygon = false;
  float pointCount = 0;
  float rotation = 0;
  float outerRadius = 0;
  float outerRoundness = 0;
  float innerRadius = 0;
  float innerRoundness = 0;
  bool reversed = false;
  Point center = {};
  float scale = 1;
  // Emits cubic segments for every edge even when roundness is zero.
  bool forceCurves = false;
};

/**
 * Receives the outline commands emitted by BuildPolystarOutline.
 */
class PolystarPathWriter {
 public:
  virtual ~PolystarPathWriter() = default;

  virtual void moveTo(float x, float y) = 0;
  virtual void lineTo(float x, float y) = 0;
  virtual void cubicTo(float controlX1, float controlY1, float controlX2, float controlY2, float x,
                       float y) = 0;
  virtual void close() = 0;
};

/**
 * Returns radius * scale clamped to the minimum extent used by BuildPolystarOutline.
 */
float ResolvePolystarRadius(float radius, float scale);

/**
 * Returns true when every numeric field of geometry is finite.
 */
bool ValidatePolystarGeometry(const PolystarGeometry& geometry);

/**
 * Returns true when every input field is finite and every derived radius, vertex count, angle and
 * coordinate envelope evaluated by BuildPolystarOutline stays finite. It validates parameters
 * without generating or storing outline commands; empty point counts are valid.
 */
bool ValidatePolystarDerivedGeometry(const PolystarGeometry& geometry);

/**
 * Returns false when parameters are non-finite, pointCount cannot be converted to safe vertex
 * counts, or derived radius/point arithmetic overflows. On success writes the conservative
 * outline point upper bound (0 when nothing is emitted) to outPointCount.
 */
bool ComputePolystarPointUpperBound(const PolystarGeometry& geometry, size_t* outPointCount);

/**
 * Emits a closed star or polygon outline to outPath. Fractional star point counts shorten the
 * partial arm and polygon point counts use floor(pointCount). pointCount <= 0, and polygon point
 * counts whose floor is below 3, emit nothing and succeed. Returns false when outPath is null, an
 * input or derived coordinate is non-finite, or pointCount cannot be converted to a safe vertex
 * count; callers must discard any commands already written on failure.
 */
bool BuildPolystarOutline(const PolystarGeometry& geometry, PolystarPathWriter* outPath);

/**
 * Builds the star/polygon outline in parent space through BuildPolystarOutline, so the exporter,
 * the resolver and the renderer agree on fractional point counts, roundness, minimum radii and
 * reversed direction.
 */
tgfx::Path PolystarToTGFXPath(const PolystarSample& sample);

}  // namespace pagx
