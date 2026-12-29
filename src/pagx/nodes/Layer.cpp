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

#include "pagx/nodes/Layer.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include "pagx/LayoutContext.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/nodes/LayoutResult.h"
#include "pagx/types/Alignment.h"
#include "pagx/types/Arrangement.h"
#include "pagx/types/LayoutMode.h"
#include "pagx/types/Rect.h"

namespace pagx {

// NaN-aware equality for a memoized layout target: a content-measured axis arrives as NaN in every
// pass and must compare equal so an unchanged target is recognized across two-pass layout.
// Infinities never match: a caller passing inf (or -inf) means "unbounded" from an upstream flex /
// PPT measurement, and letting the memo hit for it would freeze a layer at an out-of-range target.
static bool SameLayoutInput(float a, float b) {
  if (std::isinf(a) || std::isinf(b)) {
    return false;
  }
  return (std::isnan(a) && std::isnan(b)) || a == b;
}

static float EffectiveWidth(LayoutContext* context, const Layer* layer) {
  return context != nullptr ? context->effectiveSize(*layer, true) : layer->width;
}

static float EffectiveHeight(LayoutContext* context, const Layer* layer) {
  return context != nullptr ? context->effectiveSize(*layer, false) : layer->height;
}

static float ComputeCrossTarget(LayoutContext* context, Alignment alignment, bool horizontal,
                                const Layer* child, float alignCrossSize) {
  if (alignment != Alignment::Stretch) {
    return NAN;
  }
  // Any explicit cross-axis size (absolute or percentage) opts out of stretch.
  bool hasExplicitCross =
      horizontal
          ? (!std::isnan(EffectiveHeight(context, child)) || !std::isnan(child->percentHeight))
          : (!std::isnan(EffectiveWidth(context, child)) || !std::isnan(child->percentWidth));
  if (hasExplicitCross) {
    return NAN;
  }
  return alignCrossSize;
}

// Returns true if child has an explicit main-axis size (absolute or percentage).
static bool HasExplicitMainSize(LayoutContext* context, bool horizontal, const Layer* child) {
  if (horizontal) {
    return !std::isnan(child->percentWidth) || !std::isnan(EffectiveWidth(context, child));
  }
  return !std::isnan(child->percentHeight) || !std::isnan(EffectiveHeight(context, child));
}

// Returns the target main-axis size computed from explicit dimensions: percentage resolves against
// containerMain; otherwise falls back to the absolute width/height. Returns NAN when neither is set.
static float ComputeExplicitMainSize(LayoutContext* context, bool horizontal, const Layer* child,
                                     float containerMain) {
  if (horizontal) {
    if (!std::isnan(child->percentWidth)) {
      return std::ceil(containerMain * child->percentWidth / 100.0f);
    }
    return EffectiveWidth(context, child);
  }
  if (!std::isnan(child->percentHeight)) {
    return std::ceil(containerMain * child->percentHeight / 100.0f);
  }
  return EffectiveHeight(context, child);
}

// Returns the target cross-axis size computed from explicit dimensions: percentage resolves against
// containerCross; otherwise falls back to the absolute width/height. Returns NAN when neither is set.
static float ComputeExplicitCrossSize(LayoutContext* context, bool horizontal, const Layer* child,
                                      float containerCross) {
  if (horizontal) {
    if (!std::isnan(child->percentHeight)) {
      return std::ceil(containerCross * child->percentHeight / 100.0f);
    }
    return EffectiveHeight(context, child);
  }
  if (!std::isnan(child->percentWidth)) {
    return std::ceil(containerCross * child->percentWidth / 100.0f);
  }
  return EffectiveWidth(context, child);
}

static float EffectiveLineGap(const Layer& layer) {
  if (std::isfinite(layer.lineGap) && layer.lineGap >= 0.0f) {
    return layer.lineGap;
  }
  return std::max(0.0f, layer.gap);
}

static float PreferredMainSize(LayoutContext* context, bool horizontal, const Layer* layer) {
  const auto& result = ReadResult(context, *layer);
  float value = horizontal ? result.preferredWidth : result.preferredHeight;
  return std::isfinite(value) ? value : 0.0f;
}

static float PreferredCrossSize(LayoutContext* context, bool horizontal, const Layer* layer) {
  const auto& result = ReadResult(context, *layer);
  float value = horizontal ? result.preferredHeight : result.preferredWidth;
  return std::isfinite(value) ? value : 0.0f;
}

struct WrapLine {
  size_t start = 0;
  size_t count = 0;
  float mainSize = 0;
  float crossSize = 0;
};

// Narrow tolerance sized for float32 representation error on fractional item sizes: large enough
// to absorb ~2e-6 drift on sums like 18.7 * 3 + 31.9 + 4 * 3, and 10x smaller than a 0.001 overflow.
static constexpr double WRAP_MAIN_EPSILON = 1e-4;

// Greedy single-scan partition over item main sizes. start/count address the item arrays passed to
// the caller (indices into the participating child list). A non-finite mainLimit means unbounded
// main axis and keeps everything on a single line. Items and gaps are summed in double in one fixed
// order so measurement and placement never disagree on an exact fit.
static std::vector<WrapLine> PartitionWrapLines(const std::vector<float>& itemMains, float gap,
                                                float mainLimit) {
  std::vector<WrapLine> lines;
  bool hasLimit = std::isfinite(mainLimit);
  double usedItemsMain = 0.0;
  size_t lineItemCount = 0;
  for (size_t i = 0; i < itemMains.size(); i++) {
    double itemMain = std::isfinite(itemMains[i]) ? static_cast<double>(itemMains[i]) : 0.0;
    double nextMain =
        usedItemsMain + static_cast<double>(gap) * static_cast<double>(lineItemCount) + itemMain;
    bool startNewLine = lines.empty() ||
                        (hasLimit && nextMain > static_cast<double>(mainLimit) + WRAP_MAIN_EPSILON);
    if (startNewLine) {
      WrapLine line = {};
      line.start = i;
      line.count = 1;
      lines.push_back(line);
      usedItemsMain = itemMain;
      lineItemCount = 1;
    } else {
      lines.back().count += 1;
      usedItemsMain += itemMain;
      lineItemCount += 1;
    }
  }
  return lines;
}

static void PrepareWrapMainSizes(LayoutContext* context, bool horizontal, const Layer* container,
                                 const std::vector<size_t>& indices, float innerMain,
                                 std::vector<float>* explicitMains, std::vector<bool>* isFlexChild,
                                 std::vector<float>* childMainSizes,
                                 std::vector<float>* participatingMains) {
  for (size_t p = 0; p < indices.size(); p++) {
    size_t idx = indices[p];
    const auto* child = container->children[idx];
    bool isFlex = child->flex > 0.0f && !HasExplicitMainSize(context, horizontal, child);
    float explicitMain = ComputeExplicitMainSize(context, horizontal, child, innerMain);
    float preferredMain = PreferredMainSize(context, horizontal, child);
    float nonFlexMain = !std::isnan(explicitMain) ? explicitMain : preferredMain;
    (*explicitMains)[idx] = explicitMain;
    (*isFlexChild)[idx] = isFlex;
    (*childMainSizes)[idx] = isFlex ? 0.0f : nonFlexMain;
    (*participatingMains)[p] = isFlex ? 0.0f : nonFlexMain;
  }
}

// Distributes flex main-axis space per line with the same rounding carry as non-wrap flex layout.
// Pure arithmetic over authored flex weights; never touches child layout results.
static void DistributeWrapFlexForLines(const Layer* container, const std::vector<WrapLine>& lines,
                                       const std::vector<size_t>& indices,
                                       const std::vector<bool>& isFlexChild, float innerMain,
                                       bool hasMainConstraint, std::vector<float>* childMainSizes) {
  for (const auto& line : lines) {
    size_t lineEnd = line.start + line.count;
    double lineFlex = 0.0;
    double nonFlexTotal = 0.0;
    for (size_t p = line.start; p < lineEnd; p++) {
      size_t idx = indices[p];
      if (isFlexChild[idx]) {
        lineFlex += static_cast<double>(container->children[idx]->flex);
      } else {
        nonFlexTotal += static_cast<double>((*childMainSizes)[idx]);
      }
    }
    if (lineFlex <= 0.0) {
      continue;
    }
    double lineGapSum = static_cast<double>(container->gap) *
                        static_cast<double>(line.count > 1 ? line.count - 1 : 0);
    double flexSpace =
        hasMainConstraint ? static_cast<double>(innerMain) - nonFlexTotal - lineGapSum : 0.0;
    if (flexSpace <= 0.0) {
      continue;
    }
    float roundOff = 0.0f;
    for (size_t p = line.start; p < lineEnd; p++) {
      size_t idx = indices[p];
      if (!isFlexChild[idx]) {
        continue;
      }
      float rawSize = static_cast<float>(
          flexSpace * static_cast<double>(container->children[idx]->flex) / lineFlex);
      float roundedSize = std::round(rawSize + roundOff);
      roundOff += rawSize - roundedSize;
      (*childMainSizes)[idx] = roundedSize;
    }
  }
}

// Pure read-only estimate of a wrapped container's HUG cross size at a given target main size.
// Never calls setLayoutSize and never writes LayoutResult entries, and caches results per
// (layer, targetMain) separately from the final-geometry layoutTargets memo so probing a nested
// wrap at one main size cannot evict or corrupt the final geometry at another main size.
static float EstimateWrapNaturalCross(LayoutContext* context, const Layer* layer,
                                      float targetMain) {
  if (layer->wrap && layer->layout != LayoutMode::None) {
    if (context != nullptr) {
      const auto& entries = context->wrapNaturalCrossCache[layer];
      for (const auto& entry : entries) {
        if (SameLayoutInput(entry.first, targetMain)) {
          return entry.second;
        }
      }
    }
  }

  bool horizontal = layer->layout == LayoutMode::Horizontal;
  float paddingMain = horizontal ? layer->padding.left + layer->padding.right
                                 : layer->padding.top + layer->padding.bottom;
  float paddingCross = horizontal ? layer->padding.top + layer->padding.bottom
                                  : layer->padding.left + layer->padding.right;
  float contentFloorW = 0.0f;
  float contentFloorH = 0.0f;
  LayoutNode::MeasureChildNodes(context, layer->contents, NAN, NAN, contentFloorW, contentFloorH);
  float floorInnerCross = horizontal ? contentFloorH : contentFloorW;
  float compositionCross = layer->composition != nullptr ? (horizontal ? layer->composition->height
                                                                       : layer->composition->width)
                                                         : 0.0f;

  std::vector<size_t> indices;
  size_t childCount = layer->children.size();
  for (size_t i = 0; i < childCount; i++) {
    if (layer->children[i]->includeInLayout) {
      indices.push_back(i);
    }
  }

  float crossResult = 0.0f;
  if (indices.empty()) {
    crossResult = floorInnerCross + paddingCross;
  } else {
    float layerPreferredMain = PreferredMainSize(context, horizontal, layer);
    bool hasMainConstraint = std::isfinite(targetMain);
    float mainBase = hasMainConstraint ? targetMain : layerPreferredMain;
    float innerMain = std::isfinite(mainBase) ? std::max(0.0f, mainBase - paddingMain) : 0.0f;
    float mainLimit = hasMainConstraint ? innerMain : NAN;

    std::vector<float> explicitMains(childCount, NAN);
    std::vector<bool> isFlexChild(childCount, false);
    std::vector<float> childMainSizes(childCount, 0.0f);
    std::vector<float> participatingMains(indices.size(), 0.0f);
    PrepareWrapMainSizes(context, horizontal, layer, indices, innerMain, &explicitMains,
                         &isFlexChild, &childMainSizes, &participatingMains);
    auto lines = PartitionWrapLines(participatingMains, layer->gap, mainLimit);
    DistributeWrapFlexForLines(layer, lines, indices, isFlexChild, innerMain, hasMainConstraint,
                               &childMainSizes);

    std::vector<float> naturalCross(childCount, 0.0f);
    for (size_t p = 0; p < indices.size(); p++) {
      size_t idx = indices[p];
      const auto* child = layer->children[idx];
      float absCross =
          horizontal ? EffectiveHeight(context, child) : EffectiveWidth(context, child);
      bool hasPercentCross =
          horizontal ? !std::isnan(child->percentHeight) : !std::isnan(child->percentWidth);
      if (!std::isnan(absCross)) {
        naturalCross[idx] = absCross;
      } else if (hasPercentCross) {
        naturalCross[idx] = PreferredCrossSize(context, horizontal, child);
      } else if (child->wrap && child->layout != LayoutMode::None) {
        float childMainForEstimate = isFlexChild[idx] ? childMainSizes[idx] : explicitMains[idx];
        naturalCross[idx] = EstimateWrapNaturalCross(context, child, childMainForEstimate);
      } else {
        naturalCross[idx] = PreferredCrossSize(context, horizontal, child);
      }
    }

    float effectiveLineGapValue = EffectiveLineGap(*layer);
    double baseCrossSum = 0.0;
    double totalLineCross = 0.0;
    for (const auto& line : lines) {
      float lineNaturalCross = 0.0f;
      for (size_t p = line.start; p < line.start + line.count; p++) {
        lineNaturalCross = std::max(lineNaturalCross, naturalCross[indices[p]]);
      }
      baseCrossSum += static_cast<double>(lineNaturalCross);
    }
    if (lines.size() > 1) {
      baseCrossSum +=
          static_cast<double>(lines.size() - 1) * static_cast<double>(effectiveLineGapValue);
    }
    float refInnerCross = std::max(static_cast<float>(baseCrossSum), floorInnerCross);
    for (const auto& line : lines) {
      float lineCross = 0.0f;
      for (size_t p = line.start; p < line.start + line.count; p++) {
        size_t idx = indices[p];
        float explicitCross =
            ComputeExplicitCrossSize(context, horizontal, layer->children[idx], refInnerCross);
        float itemCross = !std::isnan(explicitCross) ? explicitCross : naturalCross[idx];
        lineCross = std::max(lineCross, itemCross);
      }
      totalLineCross += static_cast<double>(lineCross);
    }
    if (lines.size() > 1) {
      totalLineCross +=
          static_cast<double>(lines.size() - 1) * static_cast<double>(effectiveLineGapValue);
    }
    crossResult =
        std::max(static_cast<float>(totalLineCross) + paddingCross, floorInnerCross + paddingCross);
  }
  crossResult = std::max(crossResult, compositionCross);
  if (context != nullptr && layer->wrap && layer->layout != LayoutMode::None) {
    context->wrapNaturalCrossCache[layer].emplace_back(targetMain, crossResult);
  }
  return crossResult;
}

void Layer::updateSize(LayoutContext* context) {
  for (auto* element : contents) {
    auto* node = LayoutNode::AsLayoutNode(element);
    if (node) {
      node->updateSize(context);
    }
  }
  bool flowWrap = wrap && layout != LayoutMode::None;
  for (auto* child : children) {
    child->updateSize(context);
    if (context != nullptr && child != nullptr && child->includeInLayout) {
      auto it = context->subtreeFlowWrap.find(child);
      bool childFlowWrap = it != context->subtreeFlowWrap.end()
                               ? it->second
                               : (child->wrap && child->layout != LayoutMode::None);
      flowWrap = flowWrap || childFlowWrap;
    }
  }
  if (context != nullptr) {
    context->subtreeFlowWrap[this] = flowWrap;
  }
  LayoutNode::updateSize(context);
}

void Layer::onMeasure(LayoutContext* context) {
  auto& result = ResultOf(context, *this);
  result.preferredX = x;
  result.preferredY = y;
  // Preferred size: if both width/height are authored, use them directly (skip content
  // measurement). Otherwise compute per-axis from composition/children/contents, letting an
  // authored axis still override the content-measured value. percentWidth/percentHeight are not
  // consulted here; they are resolved by the parent via PerformConstraintLayout.
  float effectiveW = EffectiveWidth(context, this);
  float effectiveH = EffectiveHeight(context, this);
  if (!std::isnan(effectiveW) && !std::isnan(effectiveH)) {
    result.preferredWidth = effectiveW;
    result.preferredHeight = effectiveH;
    return;
  }

  float measuredW = 0;
  float measuredH = 0;

  // If this Layer references a Composition, use its dimensions as intrinsic size.
  if (composition != nullptr) {
    measuredW = std::max(measuredW, composition->width);
    measuredH = std::max(measuredH, composition->height);
  }

  // Measure from flex container children along the layout axis. The flex path folds padding into
  // mainSize / crossSize directly since flex children live inside the padded box.
  if (layout != LayoutMode::None && !children.empty()) {
    bool horizontal = (layout == LayoutMode::Horizontal);
    float paddingMainStart = horizontal ? padding.left : padding.top;
    float paddingMainEnd = horizontal ? padding.right : padding.bottom;
    float paddingCrossStart = horizontal ? padding.top : padding.left;
    float paddingCrossEnd = horizontal ? padding.bottom : padding.right;

    float totalMain = 0;
    float maxCross = 0;
    size_t visibleChildCount = 0;
    for (auto* child : children) {
      if (!child->includeInLayout) {
        continue;
      }
      visibleChildCount++;
      // preferredWidth/Height already folds in the child's authored width/height.
      // percentWidth/percentHeight cannot participate because the parent's layout size is not
      // known yet.
      const auto& childResult = ReadResult(context, *child);
      float childMain = horizontal ? childResult.preferredWidth : childResult.preferredHeight;
      float childCross = horizontal ? childResult.preferredHeight : childResult.preferredWidth;
      totalMain += childMain;
      maxCross = std::max(maxCross, childCross);
    }

    float totalGap = gap * static_cast<float>(visibleChildCount > 1 ? visibleChildCount - 1 : 0);
    float mainSize = totalMain + totalGap + paddingMainStart + paddingMainEnd;
    float crossSize = maxCross + paddingCrossStart + paddingCrossEnd;
    if (wrap) {
      float effectiveMain = horizontal ? effectiveW : effectiveH;
      float innerMainLimit = std::isfinite(effectiveMain)
                                 ? std::max(0.0f, effectiveMain - paddingMainStart - paddingMainEnd)
                                 : NAN;
      std::vector<float> itemMains;
      std::vector<float> itemCrosses;
      itemMains.reserve(visibleChildCount);
      itemCrosses.reserve(visibleChildCount);
      for (auto* child : children) {
        if (!child->includeInLayout) {
          continue;
        }
        const auto& childResult = ReadResult(context, *child);
        float prefMain = horizontal ? childResult.preferredWidth : childResult.preferredHeight;
        float childCross = horizontal ? childResult.preferredHeight : childResult.preferredWidth;
        float breakMain = prefMain;
        if (child->flex > 0.0f && !HasExplicitMainSize(context, horizontal, child)) {
          breakMain = 0.0f;
        } else if (std::isfinite(innerMainLimit)) {
          float explicitMain = ComputeExplicitMainSize(context, horizontal, child, innerMainLimit);
          if (!std::isnan(explicitMain)) {
            breakMain = explicitMain;
          }
        }
        if (std::isnan(breakMain)) {
          breakMain = 0.0f;
        }
        itemMains.push_back(breakMain);
        itemCrosses.push_back(std::isnan(childCross) ? 0.0f : childCross);
      }
      auto lines = PartitionWrapLines(itemMains, gap, innerMainLimit);
      float crossSum = 0.0f;
      for (const auto& line : lines) {
        float lineCross = 0.0f;
        for (size_t k = 0; k < line.count; k++) {
          lineCross = std::max(lineCross, itemCrosses[line.start + k]);
        }
        crossSum += lineCross;
      }
      if (lines.size() > 1) {
        crossSum += static_cast<float>(lines.size() - 1) * EffectiveLineGap(*this);
      }
      crossSize = crossSum + paddingCrossStart + paddingCrossEnd;
    }
    if (horizontal) {
      measuredW = std::max(measuredW, mainSize);
      measuredH = std::max(measuredH, crossSize);
    } else {
      measuredH = std::max(measuredH, mainSize);
      measuredW = std::max(measuredW, crossSize);
    }
  }

  // Measure from constraint-laid-out descendants: all contents (VectorElements) plus non-flex
  // child Layers. These share the padded content box, so padding is added once to their combined
  // extent.
  float constraintW = 0;
  float constraintH = 0;
  MeasureChildNodes(context, contents, NAN, NAN, constraintW, constraintH);
  if (layout == LayoutMode::None) {
    for (auto* child : children) {
      if (!child->includeInLayout) {
        continue;
      }
      const auto& childResult = ReadResult(context, *child);
      float cx = childResult.preferredWidth + child->constraintExtentX();
      float cy = childResult.preferredHeight + child->constraintExtentY();
      constraintW = std::max(constraintW, cx);
      constraintH = std::max(constraintH, cy);
    }
  }
  constraintW += padding.left + padding.right;
  constraintH += padding.top + padding.bottom;
  measuredW = std::max(measuredW, constraintW);
  measuredH = std::max(measuredH, constraintH);

  result.preferredWidth = !std::isnan(effectiveW) ? effectiveW : measuredW;
  result.preferredHeight = !std::isnan(effectiveH) ? effectiveH : measuredH;
}

void Layer::setLayoutSize(LayoutContext* context, float targetWidth, float targetHeight) {
  auto& result = ResultOf(context, *this);
  // Memoized skip: within one applyLayout pass the subtree's measured (preferred) sizes are fixed,
  // so an unchanged (targetWidth, targetHeight) input necessarily reproduces the same layout. When a
  // content-measured parent re-descends during its two-pass refinement, children whose target is
  // unaffected by the parent's refined size (absolute / content-sized axes stay NaN in both passes)
  // are skipped here, collapsing the otherwise exponential 2^depth re-layout to linear. layoutWidth/
  // layoutHeight retain their previously resolved values, so the parent still positions this layer
  // via setLayoutPosition. The memo lives in the LayoutContext, so it dies with the pass.
  auto memo = context->layoutTargets.find(this);
  if (memo != context->layoutTargets.end() && SameLayoutInput(targetWidth, memo->second.first) &&
      SameLayoutInput(targetHeight, memo->second.second)) {
    // Counted only so a test can tell "the memo was hit" from "the geometry happened to match";
    // nothing in the engine reads it.
    context->layoutMemoHits++;
    return;
  }
  context->layoutTargets[this] = {targetWidth, targetHeight};
  // A content-measured axis is one the parent did not constrain and the layer did not author.
  // For a non-flex Layer without a composition backing, defer such axes to NaN during pass 1 so
  // percent-sized descendants fall back to their preferred size instead of locking onto a
  // provisional value derived from onMeasure. Pass 2 refines the axis from children's actual
  // bounds and runs updateLayout again so size-dependent descendants pick up the final size.
  // Flex Layers and composition-backed Layers keep numeric sizes throughout: flex child
  // allocation requires numeric main-axis dimensions, and a composition dictates size directly.
  bool widthFromContent = std::isnan(targetWidth) && std::isnan(EffectiveWidth(context, this));
  bool heightFromContent = std::isnan(targetHeight) && std::isnan(EffectiveHeight(context, this));
  bool canDefer = layout == LayoutMode::None && composition == nullptr;
  bool deferWidth = widthFromContent && canDefer;
  bool deferHeight = heightFromContent && canDefer;
  result.layoutWidth =
      deferWidth ? NAN : (!std::isnan(targetWidth) ? targetWidth : result.preferredWidth);
  result.layoutHeight =
      deferHeight ? NAN : (!std::isnan(targetHeight) ? targetHeight : result.preferredHeight);
  bool wrapEnabled = wrap && layout != LayoutMode::None;
  bool horizontal = layout == LayoutMode::Horizontal;
  if (context != nullptr && wrapEnabled) {
    WrapSolveInputs solveInputs = {};
    solveInputs.crossFromContent = horizontal ? heightFromContent : widthFromContent;
    solveInputs.hasMainConstraint = horizontal ? !widthFromContent : !heightFromContent;
    context->wrapSolveInputs[this] = solveInputs;
  }
  updateScrollRect(context);
  updateLayout(context);
  bool sizeChanged = (!std::isnan(targetWidth) && targetWidth != result.preferredWidth) ||
                     (!std::isnan(targetHeight) && targetHeight != result.preferredHeight);
  bool wrapInSubtree = false;
  if (context != nullptr && !wrapEnabled && layout != LayoutMode::None &&
      (widthFromContent || heightFromContent)) {
    auto it = context->subtreeFlowWrap.find(this);
    wrapInSubtree = it != context->subtreeFlowWrap.end() && it->second;
  }
  bool wrapCrossFromContent = wrapEnabled && (horizontal ? heightFromContent : widthFromContent);
  bool needRefine = deferWidth || deferHeight || wrapCrossFromContent ||
                    (wrapInSubtree && (widthFromContent || heightFromContent)) ||
                    ((widthFromContent || heightFromContent) && sizeChanged);
  if (!needRefine) {
    return;
  }
  if (wrapEnabled) {
    float wrapMain = horizontal ? padding.left + padding.right : padding.top + padding.bottom;
    float wrapCross = horizontal ? padding.top + padding.bottom : padding.left + padding.right;
    if (context != nullptr) {
      auto it = context->wrapContentSizes.find(this);
      if (it != context->wrapContentSizes.end()) {
        wrapMain = it->second.first;
        wrapCross = it->second.second;
      }
    }
    float floorW = 0;
    float floorH = 0;
    MeasureChildNodes(context, contents, NAN, NAN, floorW, floorH);
    floorW += padding.left + padding.right;
    floorH += padding.top + padding.bottom;
    if (composition != nullptr) {
      floorW = std::max(floorW, composition->width);
      floorH = std::max(floorH, composition->height);
    }
    float maxX = horizontal ? std::max(wrapMain, floorW) : std::max(wrapCross, floorW);
    float maxY = horizontal ? std::max(wrapCross, floorH) : std::max(wrapMain, floorH);
    float prevW = result.layoutWidth;
    float prevH = result.layoutHeight;
    if (widthFromContent) {
      result.layoutWidth = maxX;
    }
    if (heightFromContent) {
      result.layoutHeight = maxY;
    }
    updateScrollRect(context);
    bool wrapAxisChanged =
        (widthFromContent && !std::isnan(result.layoutWidth) && result.layoutWidth != prevW) ||
        (heightFromContent && !std::isnan(result.layoutHeight) && result.layoutHeight != prevH);
    bool needSecondPass =
        (deferWidth && !std::isnan(result.layoutWidth) && result.layoutWidth != prevW) ||
        (deferHeight && !std::isnan(result.layoutHeight) && result.layoutHeight != prevH) ||
        wrapAxisChanged;
    if (needSecondPass) {
      updateLayout(context);
    }
    return;
  }
  if (wrapInSubtree) {
    float maxX = 0;
    float maxY = 0;
    for (auto* element : contents) {
      auto* node = LayoutNode::AsLayoutNode(element);
      if (node == nullptr) {
        continue;
      }
      const auto& nodeResult = ReadResult(context, *node);
      float extX = node->hasConstraints() ? node->constraintExtentX() : nodeResult.preferredX;
      float extY = node->hasConstraints() ? node->constraintExtentY() : nodeResult.preferredY;
      extX += nodeResult.bounds().width;
      extY += nodeResult.bounds().height;
      maxX = std::max(maxX, extX);
      maxY = std::max(maxY, extY);
    }
    if (layout != LayoutMode::None && !children.empty()) {
      float totalMain = 0;
      float maxCross = 0;
      size_t visibleCount = 0;
      for (auto* child : children) {
        if (!child->includeInLayout) {
          continue;
        }
        visibleCount++;
        const auto& childResult = ReadResult(context, *child);
        float childMain = horizontal ? childResult.layoutWidth : childResult.layoutHeight;
        float childCross = horizontal ? childResult.layoutHeight : childResult.layoutWidth;
        totalMain += childMain;
        maxCross = std::max(maxCross, childCross);
      }
      float totalGap = gap * static_cast<float>(visibleCount > 1 ? visibleCount - 1 : 0);
      float mainSize = totalMain + totalGap +
                       (horizontal ? padding.left + padding.right : padding.top + padding.bottom);
      float crossSize =
          maxCross + (horizontal ? padding.top + padding.bottom : padding.left + padding.right);
      if (horizontal) {
        maxX = std::max(maxX, mainSize);
        maxY = std::max(maxY, crossSize);
      } else {
        maxY = std::max(maxY, mainSize);
        maxX = std::max(maxX, crossSize);
      }
    } else {
      for (auto* child : children) {
        if (!child->includeInLayout) {
          continue;
        }
        const auto& childResult = ReadResult(context, *child);
        float extX = child->constraintExtentX() + childResult.layoutWidth;
        float extY = child->constraintExtentY() + childResult.layoutHeight;
        maxX = std::max(maxX, extX);
        maxY = std::max(maxY, extY);
      }
      maxX += padding.left + padding.right;
      maxY += padding.top + padding.bottom;
    }
    // Keep the same contents and composition floors as onMeasure with padding added once per axis.
    float floorW = 0;
    float floorH = 0;
    MeasureChildNodes(context, contents, NAN, NAN, floorW, floorH);
    floorW += padding.left + padding.right;
    floorH += padding.top + padding.bottom;
    maxX = std::max(maxX, floorW);
    maxY = std::max(maxY, floorH);
    if (composition != nullptr) {
      maxX = std::max(maxX, composition->width);
      maxY = std::max(maxY, composition->height);
    }
    float prevW = result.layoutWidth;
    float prevH = result.layoutHeight;
    if (widthFromContent) {
      result.layoutWidth = maxX;
    }
    if (heightFromContent) {
      result.layoutHeight = maxY;
    }
    updateScrollRect(context);
    bool wrapAxisChanged =
        (widthFromContent && !std::isnan(result.layoutWidth) && result.layoutWidth != prevW) ||
        (heightFromContent && !std::isnan(result.layoutHeight) && result.layoutHeight != prevH);
    bool needSecondPass =
        (deferWidth && !std::isnan(result.layoutWidth) && result.layoutWidth != prevW) ||
        (deferHeight && !std::isnan(result.layoutHeight) && result.layoutHeight != prevH) ||
        wrapAxisChanged;
    if (needSecondPass) {
      updateLayout(context);
    }
    return;
  }
  float maxX = 0;
  float maxY = 0;
  for (auto* element : contents) {
    auto* node = LayoutNode::AsLayoutNode(element);
    if (node == nullptr) {
      continue;
    }
    // Match MeasureChildNodes: unconstrained nodes use their preferredX/Y as extent origin (so
    // an element with a negative preferredY such as a centered Path is not over-measured).
    const auto& nodeResult = ReadResult(context, *node);
    float extX = node->hasConstraints() ? node->constraintExtentX() : nodeResult.preferredX;
    float extY = node->hasConstraints() ? node->constraintExtentY() : nodeResult.preferredY;
    extX += nodeResult.bounds().width;
    extY += nodeResult.bounds().height;
    maxX = std::max(maxX, extX);
    maxY = std::max(maxY, extY);
  }
  if (layout != LayoutMode::None && !children.empty()) {
    float totalMain = 0;
    float maxCross = 0;
    size_t visibleCount = 0;
    for (auto* child : children) {
      if (!child->includeInLayout) {
        continue;
      }
      visibleCount++;
      const auto& childResult = ReadResult(context, *child);
      float childMain = horizontal ? childResult.layoutWidth : childResult.layoutHeight;
      float childCross = horizontal ? childResult.layoutHeight : childResult.layoutWidth;
      totalMain += childMain;
      maxCross = std::max(maxCross, childCross);
    }
    float totalGap = gap * static_cast<float>(visibleCount > 1 ? visibleCount - 1 : 0);
    float mainSize = totalMain + totalGap +
                     (horizontal ? padding.left + padding.right : padding.top + padding.bottom);
    float crossSize =
        maxCross + (horizontal ? padding.top + padding.bottom : padding.left + padding.right);
    if (horizontal) {
      maxX = std::max(maxX, mainSize);
      maxY = std::max(maxY, crossSize);
    } else {
      maxY = std::max(maxY, mainSize);
      maxX = std::max(maxX, crossSize);
    }
  } else {
    for (auto* child : children) {
      if (!child->includeInLayout) {
        continue;
      }
      const auto& childResult = ReadResult(context, *child);
      float extX = child->constraintExtentX() + childResult.layoutWidth;
      float extY = child->constraintExtentY() + childResult.layoutHeight;
      maxX = std::max(maxX, extX);
      maxY = std::max(maxY, extY);
    }
    maxX += padding.left + padding.right;
    maxY += padding.top + padding.bottom;
  }
  float prevW = result.layoutWidth;
  float prevH = result.layoutHeight;
  // Content-measured refinement: `maxX` / `maxY` are measurement results derived from children's
  // actual layout bounds (or flex main-axis totals), not sizes allocated by the layout engine.
  // Keep them un-ceiled so the container mirrors the exact extent of its children — rounding here
  // would drift the container away from authored child sizes. Rounding is applied only at
  // layout-allocation sites (PerformConstraintLayout's targetW/H, ComputeExplicitMainSize/CrossSize
  // for percent dimensions, TextBox cross-axis re-typesetting).
  if (widthFromContent) {
    result.layoutWidth = maxX;
  }
  if (heightFromContent) {
    result.layoutHeight = maxY;
  }
  // Pass 2: if an axis was deferred and the refined value differs from the NaN placeholder, run
  // updateLayout again so descendants that depend on the container size (width/height=100%, etc.)
  // pick up the final value.
  bool needSecondPass =
      (deferWidth && !std::isnan(result.layoutWidth) && result.layoutWidth != prevW) ||
      (deferHeight && !std::isnan(result.layoutHeight) && result.layoutHeight != prevH);
  if (needSecondPass) {
    updateScrollRect(context);
    updateLayout(context);
  }
}

LayerClip ResolveLayerClip(const Layer& layer, const LayoutResult& result) {
  LayerClip clip = {};
  if (layer.hasExplicitScrollRect()) {
    clip.source = LayerClipSource::Explicit;
    clip.rect = layer.scrollRect;
    return clip;
  }
  if (!layer.clipToBounds || std::isnan(result.layoutWidth) || std::isnan(result.layoutHeight)) {
    return clip;
  }
  clip.rect = Rect::MakeXYWH(0, 0, result.layoutWidth, result.layoutHeight);
  clip.source = clip.rect.isEmpty() ? LayerClipSource::DerivedEmpty : LayerClipSource::Derived;
  return clip;
}

void Layer::resetLayout() {
  if (scrollRectDerived) {
    scrollRect = {};
    hasScrollRect = false;
    scrollRectDerived = false;
  }
  LayoutNode::resetLayout();
}

void Layer::updateScrollRect() {
  updateScrollRect(nullptr);
}

void Layer::updateScrollRect(LayoutContext* context) {
  if (context != nullptr && context->isRuntime()) {
    return;
  }
  if (scrollRectDerived) {
    scrollRect = {};
    hasScrollRect = false;
    scrollRectDerived = false;
  }
  const auto& result = ReadResult(context, *this);
  auto clip = ResolveLayerClip(*this, result);
  if (clip.source != LayerClipSource::Derived && clip.source != LayerClipSource::DerivedEmpty) {
    return;
  }
  scrollRect = clip.rect;
  hasScrollRect = true;
  scrollRectDerived = true;
}

Point Layer::renderPosition() const {
  return renderPosition(static_cast<const LayoutResult&>(*this));
}

Point Layer::renderPosition(const LayoutResult& result) const {
  auto bounds = result.bounds();
  return {bounds.x, bounds.y};
}

void Layer::updateLayout(LayoutContext* context) {
  auto& result = ResultOf(context, *this);
  // Flex container layout: arrange flex children.
  if (layout != LayoutMode::None && !children.empty()) {
    performContainerLayout(context);
  }

  // VectorElements (contents): use padding-inset bounds.
  auto contentNodes = LayoutNode::CollectLayoutNodes(contents, false);
  LayoutNode::PerformConstraintLayout(contentNodes, result.layoutWidth, result.layoutHeight,
                                      padding, context);

  // Child Layers not in flex flow: use padding-inset bounds.
  std::vector<LayoutNode*> childNodes;
  for (auto* child : children) {
    bool inFlexFlow = (layout != LayoutMode::None && child->includeInLayout);
    if (!inFlexFlow) {
      childNodes.push_back(child);
    }
  }
  if (!childNodes.empty()) {
    LayoutNode::PerformConstraintLayout(childNodes, result.layoutWidth, result.layoutHeight,
                                        padding, context);
  }
}

void Layer::performContainerLayout(LayoutContext* context) {
  if (wrap) {
    performWrapContainerLayout(context);
    return;
  }
  auto& result = ResultOf(context, *this);
  bool horizontal = (layout == LayoutMode::Horizontal);

  float containerMainSize = horizontal ? result.layoutWidth : result.layoutHeight;
  float containerCrossSize = horizontal ? result.layoutHeight : result.layoutWidth;

  float paddingMainStart = horizontal ? padding.left : padding.top;
  float paddingMainEnd = horizontal ? padding.right : padding.bottom;
  float paddingCrossStart = horizontal ? padding.top : padding.left;
  float paddingCrossEnd = horizontal ? padding.bottom : padding.right;

  float availableMain = containerMainSize - paddingMainStart - paddingMainEnd;
  float alignCrossSize = containerCrossSize - paddingCrossStart - paddingCrossEnd;

  size_t childCount = children.size();

  // Collect participating children.
  std::vector<size_t> indices = {};
  for (size_t i = 0; i < childCount; i++) {
    if (children[i]->includeInLayout) {
      indices.push_back(i);
    }
  }
  if (indices.empty()) {
    return;
  }

  size_t visibleCount = indices.size();
  float totalGap = gap * static_cast<float>(visibleCount > 1 ? visibleCount - 1 : 0);

  // ==================== Pass 1: Determine sizes ====================
  std::vector<float> childMainSizes(childCount, 0);
  std::vector<float> childCrossSizes(childCount, 0);
  std::vector<size_t> flexIndices = {};
  float totalFlex = 0;

  for (auto idx : indices) {
    auto* child = children[idx];
    auto& childResult = ResultOf(context, *child);

    // Cross-axis: explicit percentage/absolute size takes priority over stretch alignment.
    float explicitCross = ComputeExplicitCrossSize(context, horizontal, child, alignCrossSize);
    float crossTarget =
        !std::isnan(explicitCross)
            ? explicitCross
            : ComputeCrossTarget(context, alignment, horizontal, child, alignCrossSize);

    // Explicit main-axis size (percentage or absolute) takes priority over flex.
    if (child->flex > 0 && !HasExplicitMainSize(context, horizontal, child)) {
      flexIndices.push_back(idx);
      totalFlex += child->flex;
      childMainSizes[idx] = 0;
    } else {
      // Non-flex: main-axis from explicit size (percentage/absolute) or NaN for child-sizing.
      float explicitMain = ComputeExplicitMainSize(context, horizontal, child, availableMain);
      float targetW = horizontal ? explicitMain : crossTarget;
      float targetH = horizontal ? crossTarget : explicitMain;
      child->setLayoutSize(context, targetW, targetH);
      childMainSizes[idx] = horizontal ? childResult.layoutWidth : childResult.layoutHeight;
    }
    childCrossSizes[idx] = horizontal ? childResult.layoutHeight : childResult.layoutWidth;
  }

  // Distribute flex space. Non-flex children (including explicit-size children with flex > 0)
  // already have their main sizes set; flex children have childMainSizes = 0.
  float nonFlexTotal = 0;
  for (auto idx : indices) {
    nonFlexTotal += childMainSizes[idx];
  }

  float totalFlexSpace = availableMain - nonFlexTotal - totalGap;
  if (!flexIndices.empty() && totalFlexSpace > 0 && totalFlex > 0) {
    float roundOff = 0;
    for (auto idx : flexIndices) {
      float rawSize = totalFlexSpace * children[idx]->flex / totalFlex;
      float roundedSize = std::round(rawSize + roundOff);
      roundOff += rawSize - roundedSize;
      childMainSizes[idx] = roundedSize;
    }
  }

  // setLayoutSize for flex children: main-axis forced, cross-axis from explicit/stretch.
  for (auto idx : flexIndices) {
    auto* child = children[idx];
    auto& childResult = ResultOf(context, *child);
    float explicitCross = ComputeExplicitCrossSize(context, horizontal, child, alignCrossSize);
    float crossTarget =
        !std::isnan(explicitCross)
            ? explicitCross
            : ComputeCrossTarget(context, alignment, horizontal, child, alignCrossSize);
    float targetW = horizontal ? childMainSizes[idx] : crossTarget;
    float targetH = horizontal ? crossTarget : childMainSizes[idx];
    child->setLayoutSize(context, targetW, targetH);
    childCrossSizes[idx] = horizontal ? childResult.layoutHeight : childResult.layoutWidth;
  }

  // ==================== Pass 2: Position ====================
  float totalMain = totalGap;
  for (auto idx : indices) {
    totalMain += childMainSizes[idx];
  }

  float mainOffset = paddingMainStart;
  float extraGap = 0;

  switch (arrangement) {
    case Arrangement::Start:
      break;
    case Arrangement::Center:
      mainOffset += (availableMain - totalMain) * 0.5f;
      break;
    case Arrangement::End:
      mainOffset += (availableMain - totalMain);
      break;
    case Arrangement::SpaceBetween:
      if (visibleCount > 1) {
        float totalChildMain = totalMain - totalGap;
        float spaceToDistribute = availableMain - totalChildMain;
        extraGap = spaceToDistribute / static_cast<float>(visibleCount - 1);
      }
      break;
    case Arrangement::SpaceEvenly: {
      float totalChildMain = totalMain - totalGap;
      float spaceToDistribute = availableMain - totalChildMain;
      extraGap = spaceToDistribute / static_cast<float>(visibleCount + 1);
      mainOffset += extraGap;
      break;
    }
    case Arrangement::SpaceAround: {
      float totalChildMain = totalMain - totalGap;
      float spaceToDistribute = availableMain - totalChildMain;
      extraGap = spaceToDistribute / static_cast<float>(visibleCount);
      mainOffset += extraGap * 0.5f;
      break;
    }
  }

  for (auto idx : indices) {
    auto* child = children[idx];
    float childMain = childMainSizes[idx];
    float childCross = childCrossSizes[idx];

    float crossPos = paddingCrossStart;
    switch (this->alignment) {
      case Alignment::Start:
        break;
      case Alignment::Center:
        crossPos += (alignCrossSize - childCross) * 0.5f;
        break;
      case Alignment::End:
        crossPos += (alignCrossSize - childCross);
        break;
      case Alignment::Stretch:
        break;
    }

    float posX = horizontal ? mainOffset : crossPos;
    float posY = horizontal ? crossPos : mainOffset;
    child->setLayoutPosition(context, std::round(posX), std::round(posY));

    mainOffset += childMain;
    if (arrangement == Arrangement::SpaceBetween || arrangement == Arrangement::SpaceEvenly ||
        arrangement == Arrangement::SpaceAround) {
      mainOffset += extraGap;
    } else {
      mainOffset += gap;
    }
  }
}

void Layer::performWrapContainerLayout(LayoutContext* context) {
  auto& result = ResultOf(context, *this);
  bool horizontal = (layout == LayoutMode::Horizontal);

  float containerMainSize = horizontal ? result.layoutWidth : result.layoutHeight;
  float containerCrossSize = horizontal ? result.layoutHeight : result.layoutWidth;
  float paddingMainStart = horizontal ? padding.left : padding.top;
  float paddingMainEnd = horizontal ? padding.right : padding.bottom;
  float paddingCrossStart = horizontal ? padding.top : padding.left;
  float paddingCrossEnd = horizontal ? padding.bottom : padding.right;

  WrapSolveInputs solveInputs = {};
  bool hasSolveInputs = false;
  if (context != nullptr) {
    auto it = context->wrapSolveInputs.find(this);
    if (it != context->wrapSolveInputs.end()) {
      solveInputs = it->second;
      hasSolveInputs = true;
    }
  }
  if (!hasSolveInputs) {
    solveInputs.crossFromContent = !std::isfinite(containerCrossSize);
    solveInputs.hasMainConstraint = std::isfinite(containerMainSize);
  }

  float innerMain = std::isfinite(containerMainSize)
                        ? std::max(0.0f, containerMainSize - paddingMainStart - paddingMainEnd)
                        : 0.0f;
  float mainLimit = solveInputs.hasMainConstraint ? innerMain : NAN;
  float innerCross = std::isfinite(containerCrossSize)
                         ? std::max(0.0f, containerCrossSize - paddingCrossStart - paddingCrossEnd)
                         : 0.0f;

  std::vector<size_t> indices;
  size_t childCount = children.size();
  for (size_t i = 0; i < childCount; i++) {
    if (children[i]->includeInLayout) {
      indices.push_back(i);
    }
  }
  if (indices.empty()) {
    if (context != nullptr) {
      context->wrapContentSizes[this] = {paddingMainStart + paddingMainEnd,
                                         paddingCrossStart + paddingCrossEnd};
    }
    return;
  }

  std::vector<float> explicitMains(childCount, NAN);
  std::vector<bool> isFlexChild(childCount, false);
  std::vector<float> childMainSizes(childCount, 0.0f);
  std::vector<float> participatingMains(indices.size(), 0.0f);
  PrepareWrapMainSizes(context, horizontal, this, indices, innerMain, &explicitMains, &isFlexChild,
                       &childMainSizes, &participatingMains);
  auto lines = PartitionWrapLines(participatingMains, gap, mainLimit);
  DistributeWrapFlexForLines(this, lines, indices, isFlexChild, innerMain,
                             solveInputs.hasMainConstraint, &childMainSizes);
  float effectiveLineGapValue = EffectiveLineGap(*this);

  // Natural cross estimates come from authored sizes, preferred measurements and the pure nested
  // cross cache rather than speculative setLayoutSize calls, so each child is committed once below.
  std::vector<float> naturalCross(childCount, 0.0f);
  for (size_t p = 0; p < indices.size(); p++) {
    size_t idx = indices[p];
    auto* child = children[idx];
    float absCross = horizontal ? EffectiveHeight(context, child) : EffectiveWidth(context, child);
    bool hasPercentCross =
        horizontal ? !std::isnan(child->percentHeight) : !std::isnan(child->percentWidth);
    if (!std::isnan(absCross)) {
      naturalCross[idx] = absCross;
    } else if (hasPercentCross) {
      naturalCross[idx] = PreferredCrossSize(context, horizontal, child);
    } else if (child->wrap && child->layout != LayoutMode::None) {
      float childMainForEstimate = isFlexChild[idx] ? childMainSizes[idx] : explicitMains[idx];
      naturalCross[idx] = EstimateWrapNaturalCross(context, child, childMainForEstimate);
    } else {
      naturalCross[idx] = PreferredCrossSize(context, horizontal, child);
    }
  }

  // Fixed or parent-allocated cross resolves percentages directly against its inner size. A HUG
  // cross resolves percentages once against the reference inner cross (natural line cross sum plus
  // lineGap, floored by contents extent) to avoid feedback iteration; line heights and positions are
  // re-derived from actual child sizes below.
  float crossReference = innerCross;
  if (solveInputs.crossFromContent) {
    double baseCrossSum = 0.0;
    for (const auto& line : lines) {
      float lineNaturalCross = 0.0f;
      for (size_t p = line.start; p < line.start + line.count; p++) {
        lineNaturalCross = std::max(lineNaturalCross, naturalCross[indices[p]]);
      }
      baseCrossSum += static_cast<double>(lineNaturalCross);
    }
    if (lines.size() > 1) {
      baseCrossSum +=
          static_cast<double>(lines.size() - 1) * static_cast<double>(effectiveLineGapValue);
    }
    float contentFloorW = 0.0f;
    float contentFloorH = 0.0f;
    MeasureChildNodes(context, contents, NAN, NAN, contentFloorW, contentFloorH);
    float floorInnerCross = horizontal ? contentFloorH : contentFloorW;
    crossReference = std::max(static_cast<float>(baseCrossSum), floorInnerCross);
  }

  std::vector<float> resolvedCross(childCount, NAN);
  std::vector<float> crossTargets(childCount, NAN);
  for (size_t p = 0; p < indices.size(); p++) {
    size_t idx = indices[p];
    resolvedCross[idx] =
        ComputeExplicitCrossSize(context, horizontal, children[idx], crossReference);
  }
  for (auto& line : lines) {
    float preLineCross = 0.0f;
    for (size_t p = line.start; p < line.start + line.count; p++) {
      size_t idx = indices[p];
      float itemCross = !std::isnan(resolvedCross[idx]) ? resolvedCross[idx] : naturalCross[idx];
      preLineCross = std::max(preLineCross, itemCross);
    }
    for (size_t p = line.start; p < line.start + line.count; p++) {
      size_t idx = indices[p];
      crossTargets[idx] = !std::isnan(resolvedCross[idx])
                              ? resolvedCross[idx]
                              : (alignment == Alignment::Stretch ? preLineCross : NAN);
    }
  }

  std::vector<float> childCrossSizes(childCount, 0.0f);
  for (size_t p = 0; p < indices.size(); p++) {
    size_t idx = indices[p];
    float mainTarget = isFlexChild[idx] ? childMainSizes[idx] : explicitMains[idx];
    float crossTarget = crossTargets[idx];
    children[idx]->setLayoutSize(context, horizontal ? mainTarget : crossTarget,
                                 horizontal ? crossTarget : mainTarget);
    const auto& childResult = ReadResult(context, *children[idx]);
    float actualMain = horizontal ? childResult.layoutWidth : childResult.layoutHeight;
    float actualCross = horizontal ? childResult.layoutHeight : childResult.layoutWidth;
    if (std::isfinite(actualMain)) {
      childMainSizes[idx] = actualMain;
    }
    childCrossSizes[idx] = std::isfinite(actualCross)
                               ? actualCross
                               : (!std::isnan(crossTarget) ? crossTarget : naturalCross[idx]);
  }

  float maxLineMain = 0.0f;
  double totalLinesCrossD = 0.0;
  for (auto& line : lines) {
    float lineCross = 0.0f;
    double lineMainD = 0.0;
    for (size_t p = line.start; p < line.start + line.count; p++) {
      size_t idx = indices[p];
      lineCross = std::max(lineCross, childCrossSizes[idx]);
      lineMainD += static_cast<double>(childMainSizes[idx]);
    }
    line.crossSize = lineCross;
    lineMainD +=
        static_cast<double>(gap) * static_cast<double>(line.count > 1 ? line.count - 1 : 0);
    line.mainSize = static_cast<float>(lineMainD);
    maxLineMain = std::max(maxLineMain, line.mainSize);
    totalLinesCrossD += static_cast<double>(line.crossSize);
  }
  if (lines.size() > 1) {
    totalLinesCrossD +=
        static_cast<double>(lines.size() - 1) * static_cast<double>(effectiveLineGapValue);
  }

  bool isSpaceArrangement = arrangement == Arrangement::SpaceBetween ||
                            arrangement == Arrangement::SpaceEvenly ||
                            arrangement == Arrangement::SpaceAround;
  float crossOffset = paddingCrossStart;
  for (const auto& line : lines) {
    size_t visibleCount = line.count;
    float mainOffset = paddingMainStart;
    float extraGap = 0.0f;
    if (solveInputs.hasMainConstraint) {
      switch (arrangement) {
        case Arrangement::Start:
          break;
        case Arrangement::Center:
          mainOffset += (innerMain - line.mainSize) * 0.5f;
          break;
        case Arrangement::End:
          mainOffset += (innerMain - line.mainSize);
          break;
        case Arrangement::SpaceBetween:
          if (visibleCount > 1) {
            float totalChildMain = line.mainSize - gap * static_cast<float>(visibleCount - 1);
            float spaceToDistribute = innerMain - totalChildMain;
            extraGap = spaceToDistribute / static_cast<float>(visibleCount - 1);
          }
          break;
        case Arrangement::SpaceEvenly: {
          float totalChildMain = line.mainSize - gap * static_cast<float>(visibleCount - 1);
          float spaceToDistribute = innerMain - totalChildMain;
          extraGap = spaceToDistribute / static_cast<float>(visibleCount + 1);
          mainOffset += extraGap;
          break;
        }
        case Arrangement::SpaceAround: {
          float totalChildMain = line.mainSize - gap * static_cast<float>(visibleCount - 1);
          float spaceToDistribute = innerMain - totalChildMain;
          extraGap = spaceToDistribute / static_cast<float>(visibleCount);
          mainOffset += extraGap * 0.5f;
          break;
        }
      }
    }

    size_t lineEnd = line.start + line.count;
    for (size_t p = line.start; p < lineEnd; p++) {
      size_t idx = indices[p];
      float childMain = childMainSizes[idx];
      float childCross = childCrossSizes[idx];
      float crossPos = crossOffset;
      switch (this->alignment) {
        case Alignment::Start:
          break;
        case Alignment::Center:
          crossPos += (line.crossSize - childCross) * 0.5f;
          break;
        case Alignment::End:
          crossPos += (line.crossSize - childCross);
          break;
        case Alignment::Stretch:
          break;
      }
      float posX = horizontal ? mainOffset : crossPos;
      float posY = horizontal ? crossPos : mainOffset;
      children[idx]->setLayoutPosition(context, std::round(posX), std::round(posY));

      mainOffset += childMain;
      mainOffset += (isSpaceArrangement && solveInputs.hasMainConstraint) ? extraGap : gap;
    }
    crossOffset += line.crossSize + effectiveLineGapValue;
  }

  if (context != nullptr) {
    float contentMain = solveInputs.hasMainConstraint
                            ? maxLineMain + paddingMainStart + paddingMainEnd
                            : (horizontal ? result.preferredWidth : result.preferredHeight);
    float contentCross = static_cast<float>(totalLinesCrossD) + paddingCrossStart + paddingCrossEnd;
    context->wrapContentSizes[this] = {contentMain, contentCross};
  }
}

}  // namespace pagx
