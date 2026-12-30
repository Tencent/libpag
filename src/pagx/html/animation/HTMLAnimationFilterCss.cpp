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

#include "pagx/html/animation/HTMLAnimationFilterCss.h"
#include <string>
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Layer.h"
#include "pagx/utils/StringParser.h"

namespace pagx {
namespace html_animation {

// A DropShadowStyle on a box shape is painted by its own blurred div, so its channels are ordinary
// CSS: the offset moves the div, the spread grows it on every side, the colour tints it.
void EmitShadowStyleCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                               Frame t, std::string& decls) {
  if (!bundle.hasShadowBox || chSet.shadowStyleTarget == nullptr) {
    return;
  }
  auto* style = static_cast<const DropShadowStyle*>(chSet.shadowStyleTarget);
  const auto& box = bundle.shadowBox;
  float spread = EvalFloatChannel(chSet, chSet.shadowSpreadCh, t, style->spread);
  float dx = EvalFloatChannel(chSet, chSet.shadowOffsetXCh, t, style->offsetX);
  float dy = EvalFloatChannel(chSet, chSet.shadowOffsetYCh, t, style->offsetY);
  AppendCssDecl(decls, "left", CssFloatToString(box.left + dx - spread) + "px");
  AppendCssDecl(decls, "top", CssFloatToString(box.top + dy - spread) + "px");
  AppendCssDecl(decls, "width", CssFloatToString(box.width + 2.0f * spread) + "px");
  AppendCssDecl(decls, "height", CssFloatToString(box.height + 2.0f * spread) + "px");
  if (box.hasRadius && !box.radiusPercent) {
    // The shadow div's radius follows the shape's own rounding plus the spread.
    std::array<float, 4> radii = {};
    for (size_t index = 0; index < radii.size(); index++) {
      radii[index] = box.radii[index] + spread;
    }
    AppendCssDecl(decls, "border-radius", RectangleRadiiToCss(radii));
  }
  if (chSet.shadowColorCh != nullptr) {
    AppendCssDecl(decls, "background-color",
                  ColorToRGBA(EvalColorChannel(chSet, chSet.shadowColorCh, t, style->color)));
  }
}

void EmitFilterCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet, Frame t,
                          std::string& decls) {
  if (!chSet.hasFilterAnim || bundle.primaryHost == nullptr ||
      bundle.primaryHost->nodeType() != NodeType::Layer) {
    return;
  }
  auto* hostLayer = static_cast<const Layer*>(bundle.primaryHost);
  std::string filterVal;
  for (auto* f : hostLayer->filters) {
    if (f == nullptr) {
      continue;
    }
    if (!IsCssAnimatableFilter(f)) {
      // This stage rides on the residual def (or on the untouched static chain when the whole list
      // is residual), so rewriting it per frame would paint it twice.
      continue;
    }
    auto fIt = chSet.filterChMap.find(f);
    const FilterChannelSlot* fc = (fIt != chSet.filterChMap.end()) ? &fIt->second : nullptr;
    if (f->nodeType() == NodeType::BlurFilter) {
      auto* bf = static_cast<const BlurFilter*>(f);
      float bx = fc ? EvalFloatChannel(chSet, fc->blurX, t, bf->blurX) : bf->blurX;
      float by = fc ? EvalFloatChannel(chSet, fc->blurY, t, bf->blurY) : bf->blurY;
      // CSS blur() takes a single radius applied to both axes, so differing blurX and blurY can only
      // be approximated. Averaging them is what the static shadow-box path does, so the same authored
      // value renders the same way whether or not the layer is animated. A per-axis blur needs an SVG
      // feGaussianBlur, whose stdDeviation is an attribute CSS keyframes cannot animate.
      float r = (bx + by) * 0.5f;
      if (!filterVal.empty()) filterVal += ' ';
      filterVal += "blur(" + CssFloatToString(r) + "px)";
    } else if (f->nodeType() == NodeType::DropShadowFilter) {
      auto* ds = static_cast<const DropShadowFilter*>(f);
      float ox = fc ? EvalFloatChannel(chSet, fc->offsetX, t, ds->offsetX) : ds->offsetX;
      float oy = fc ? EvalFloatChannel(chSet, fc->offsetY, t, ds->offsetY) : ds->offsetY;
      float bx = fc ? EvalFloatChannel(chSet, fc->blurX, t, ds->blurX) : ds->blurX;
      float by = fc ? EvalFloatChannel(chSet, fc->blurY, t, ds->blurY) : ds->blurY;
      Color col = fc ? EvalColorChannel(chSet, fc->color, t, ds->color) : ds->color;
      // `ColorToRGBA(color, extra)` already multiplies by `color.alpha`, and this filter has no
      // separate alpha field (the runtime uses the colour as-is), so handing it `col.alpha` again
      // squared a 0.5 shadow down to 0.25 whenever any channel of the chain was animated.
      if (!filterVal.empty()) filterVal += ' ';
      // Same axis averaging as the raw blur above: CSS drop-shadow() has one radius too.
      float shadowBlur = (bx + by) * 0.5f;
      filterVal += "drop-shadow(" + CssFloatToString(ox) + "px " + CssFloatToString(oy) + "px " +
                   CssFloatToString(shadowBlur) + "px " + ColorToRGBA(col) + ")";
    }
  }
  // The stages CSS cannot rewrite per frame (a blend, an inner shadow) are NOT appended here. A
  // `filter` list containing a `url()` is non-interpolable in Chromium: it steps the whole list at
  // each segment's midpoint, freezing the blur and drop-shadow that do change per frame. The
  // reference therefore rides on a wrapper div around this element instead (see
  // residualFilterWrappers and ApplyElementEdits), which keeps the authored chain order because the
  // wrapper's own filter runs on the already-filtered subtree.
  if (!filterVal.empty() && !bundle.residualFilterId.empty() && chSet.residualInline) {
    // Only an absolutely positioned div host can take the wrapper that carries the residual stage
    // (see ApplyElementEdits again). An SVG shape, and an in-flow / flex div, cannot: both would gain
    // a new parent box or lose the stage entirely, so it goes back inside the frame's own list and
    // the interpolation degrades to steps for this host, which is better than losing the effect.
    // `residualInline` is the one answer to that question - deciding it again here (with a slightly
    // different condition) is how the two sides drifted apart.
    filterVal += " " + bundle.residualFilterId;
  }
  if (!filterVal.empty()) {
    AppendCssDecl(decls, "filter", filterVal);
  }
}

}  // namespace html_animation
}  // namespace pagx
