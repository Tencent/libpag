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
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/nodes/Keyframe.h"

namespace pagx {
namespace html_animation {

struct BundleChannelSet;
struct BundleTimingInfo;

// Stop timing emission still lives in the writer: a glyph stop and a per-stop rule share the same
// one-stop-one-curve rule, and that helper moves with the keyframe stop assembly.
void AppendStopTimingFunction(const BundleChannelSet& chSet, Frame t, std::string& decls);

/**
 * The glyph's style for one factor value. The function list depends only on which modifier
 * properties are set, never on the factor, and every argument is linear in the factor, so CSS
 * interpolates exactly what the runtime does and the easing is the only curve to reproduce.
 */
std::string RangeGlyphDecls(const RangeSelectorGlyph& glyph, double factor);

/**
 * Rebuilds one glyph's pose from the modifier's channel values at `t`. The static exporter bakes
 * `modifier value * factor` per glyph, so the frame does the same with the value taken at `t`.
 */
std::string ModifierGlyphDecls(const RangeSelectorGlyph& glyph, const BundleChannelSet& chSet,
                               Frame t);

/**
 * Stops for one glyph whose TextModifier channel animates. The pose is linear in every modifier
 * channel, so the keys alone describe it; a bundle whose channels disagree on easing falls back to
 * evenly spaced linear stops.
 */
std::string EmitModifierGlyphStops(const BundleChannelSet& chSet, const BundleTimingInfo& timing,
                                   bool* outSampled = nullptr);

/**
 * Stops for one glyph of an animated RangeSelector. The timeline is cut at every key and wherever a
 * range edge crosses a glyph edge; inside each cut the factor is one rational function of time, so
 * it is a stop pair eased by a fitted cubic-bezier rather than a per-frame sample.
 */
std::string EmitRangeSelectorGlyphStops(const BundleChannelSet& chSet,
                                        const BundleTimingInfo& timing);

}  // namespace html_animation
}  // namespace pagx
