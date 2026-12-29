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

#include <memory>
#include <vector>
#include "pagx/SVGExporter.h"
#include "pagx/nodes/Element.h"
#include "pagx/nodes/Layer.h"

namespace pagx {

class PAGXDocument;
class SVGExportBudget;

/** Validates reachable references and bounded source geometry before recursive layout or rendering. */
bool ValidateReachableInput(PAGXDocument* document, const SVGExportOptions& options,
                            const std::shared_ptr<SVGExportBudget>& budget);

/**
 * Result of probing a Layer (or sub-tree of Elements) for features that the SVG emitter cannot
 * losslessly represent. The SVG exporter consults this struct to decide whether a layer needs
 * to be baked to an embedded PNG instead of being walked element-by-element.
 *
 * SVG already has native analogues for most PPT-unsupported features: every blend mode maps to
 * `mix-blend-mode`, `feColorMatrix` handles ColorMatrixFilter, display-p3 colors travel in CSS
 * `color()`, and arbitrary affine (including shear) rides on `matrix()`. So this probe is much
 * narrower than PPTFeatureProbe: it only flags features for which SVG has no faithful primitive.
 */
struct SVGFeatureFlags {
  bool hasTextPath = false;         // TextPath element (PAGX's path-following text).
  bool hasTextModifier = false;     // TextModifier / RangeSelector (per-glyph animation styling).
  bool hasConicGradient = false;    // No SVG conic/sweep gradient primitive.
  bool hasDiamondGradient = false;  // No SVG diamond gradient primitive.
  // Texture with a layer style, InnerShadowFilter, or NoiseFilter cannot currently be emitted as
  // one losslessly round-trippable SVG filter graph.
  bool hasTextureFilterUnsupportedChain = false;
  // Perspective and shared 3D depth compositing require rasterization of the entire layer subtree.
  bool hasPerspectiveTransform = false;
  bool hasPreserve3D = false;
  // Mirror/Clamp ImagePattern tiling has no faithful SVG pattern equivalent without a rendered tile.
  bool hasBakedImagePattern = false;

  /**
   * Returns true when at least one feature is present.
   */
  bool needsRasterization() const {
    return hasTextPath || hasTextModifier || hasConicGradient || hasDiamondGradient ||
           hasTextureFilterUnsupportedChain || hasPerspectiveTransform || hasPreserve3D ||
           hasBakedImagePattern;
  }
};

/**
 * Examines a single layer in isolation: its own elements (recursing through nested Group /
 * TextBox), filters, styles, and local transform. Composition layers and child layers are NOT
 * traversed — they are visited independently by the writer. Bound masks pass
 * `ignoreRootVisibility` because the runtime forces their authored hidden root visible.
 */
SVGFeatureFlags ProbeLayerFeaturesForSVG(const Layer* layer, bool ignoreRootVisibility = false);

/**
 * Walks an element list (and any nested Group / TextBox elements) and returns the union of
 * feature flags found within.
 */
SVGFeatureFlags ProbeElementsFeaturesForSVG(const std::vector<Element*>& elements);

}  // namespace pagx
