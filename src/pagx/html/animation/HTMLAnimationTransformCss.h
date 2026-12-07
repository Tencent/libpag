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
#include "pagx/nodes/Keyframe.h"
#include "pagx/types/Point.h"

namespace pagx {

class Layer;

namespace html_animation {

struct BundleChannelSet;
struct DomTargetBundle;

// Per-rule bookkeeping for a matrix channel. `DecomposeAffine` reports every angle inside
// (-180, 180], so consecutive stops have to accumulate: the direction of each step is taken from the
// raw pair, exactly like MixDecomposed wraps its rotDiff, and only then added to the running total.
// Comparing the total against the raw angle instead flips an exact half turn.
struct MatrixAngleState {
  bool hasPrevious = false;
  float previousRawDegrees = 0.0f;
  float previousDegrees = 0.0f;
};

/**
 * The slot an animated translation is measured from: the layer's resolved position, or the authored
 * x/y when the layer owns a layout slot (with layout constraints left/top is the slot while the
 * static transform already carries the authored x/y, so subtracting the resolved position would
 * subtract that slot twice). The per-stop rule and the per-axis tracks share this one definition, or
 * the same animation would land in two different places.
 */
Point TranslationBase(const Layer* hostLayer);

/**
 * Emits the `transform` declaration (and, for a Repeater copy, the copy's `opacity`) of one bundle
 * at frame `t`. The branches are tried in one fixed order: a Text anchor translates the layout slot,
 * a Repeater copy recomposes its own pose, a layer carrying a matrix3D is placed by that matrix, a
 * 3D channel builds a function list that carries the projection, and everything else falls back to
 * the 2D pose chain.
 */
void EmitTransformCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet, Frame t,
                             std::string& decls, bool& needsZeroOrigin,
                             MatrixAngleState* matrixAngle);

// 3D half of the assembly, implemented in HTMLAnimationTransform3DCss.cpp.

// A layer whose own matrix3D is not the identity is placed by that matrix alone.
void EmitStaticMatrix3DCssAtFrame(const Layer& hostLayer, std::string& decls);

// The function list of a layer driven by rotation.x/y, z, perspective or anchor.z.
void EmitTransform3DCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                               const Layer* hostLayer, Frame t, std::string& decls,
                               bool& needsZeroOrigin);

// A Repeater copy recomposes its own pose; that body still lives in the writer module, next to the
// rest of the Repeater domain, and only its entry point is declared here.
void EmitRepeaterTransformCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                                     Frame t, std::string& decls, bool& needsZeroOrigin);

}  // namespace html_animation
}  // namespace pagx
