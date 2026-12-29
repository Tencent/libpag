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

static bool HasWrapFlowDescendant(const Layer* layer) {
  for (const auto* child : layer->children) {
    if (child == nullptr) {
      continue;
    }
    if (child->wrap && child->layout != LayoutMode::None) {
      return true;
    }
    if (HasWrapFlowDescendant(child)) {
      return true;
    }
  }
  return false;
}

struct WrapLine {
  size_t start = 0;
  size_t count = 0;
  float mainSize = 0;
  float crossSize = 0;
};

// Greedy single-scan partition over item main sizes. start/count address the item arrays passed to
// the caller (indices into the participating child list). A non-finite mainLimit means unbounded
// main axis and keeps everything on a single line.
static std::vector<WrapLine> PartitionWrapLines(const std::vector<float>& itemMains, float gap,
                                                float mainLimit) {
  std::vector<WrapLine> lines;
  bool hasLimit = std::isfinite(mainLimit);
  float usedMain = 0.0f;
  for (size_t i = 0; i < itemMains.size(); i++) {
    float itemMain = std::isfinite(itemMains[i]) ? itemMains[i] : 0.0f;
    bool startNewLine = lines.empty();
    if (!startNewLine && hasLimit && usedMain + gap + itemMain > mainLimit) {
      startNewLine = true;
    }
    if (startNewLine) {
      WrapLine line = {};
      line.start = i;
      line.count = 1;
      lines.push_back(line);
      usedMain = itemMain;
    } else {
      lines.back().count += 1;
      usedMain += gap + itemMain;
    }
  }
  return lines;
}

void Layer::updateSize(LayoutContext* context) {
  for (auto* element : contents) {
    auto* node = LayoutNode::AsLayoutNode(element);
    if (node) {
      node->updateSize(context);
    }
  }
  for (auto* child : children) {
    child->updateSize(context);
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
  updateScrollRect(context);
  updateLayout(context);
  bool sizeChanged = (!std::isnan(targetWidth) && targetWidth != result.preferredWidth) ||
                     (!std::isnan(targetHeight) && targetHeight != result.preferredHeight);
  bool wrapEnabled = wrap && layout != LayoutMode::None;
  bool wrapInSubtree = layout != LayoutMode::None && HasWrapFlowDescendant(this);
  bool wrapCrossFromContent =
      wrapEnabled && (layout == LayoutMode::Horizontal ? heightFromContent : widthFromContent);
  bool needRefine = deferWidth || deferHeight || wrapCrossFromContent ||
                    (wrapInSubtree && (widthFromContent || heightFromContent)) ||
                    ((widthFromContent || heightFromContent) && sizeChanged);
  if (!needRefine) {
    return;
  }
  float maxX = 0;
  float maxY = 0;
  if (!wrapEnabled) {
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
  }
  if (layout != LayoutMode::None && wrap) {
    float wrapMain = 0;
    float wrapCross = 0;
    performWrapContainerLayout(context, &wrapMain, &wrapCross);
    float floorW = 0;
    float floorH = 0;
    MeasureChildNodes(context, contents, NAN, NAN, floorW, floorH);
    floorW += padding.left + padding.right;
    floorH += padding.top + padding.bottom;
    if (composition != nullptr) {
      floorW = std::max(floorW, composition->width);
      floorH = std::max(floorH, composition->height);
    }
    if (layout == LayoutMode::Horizontal) {
      maxX = std::max(wrapMain, floorW);
      maxY = std::max(wrapCross, floorH);
    } else {
      maxX = std::max(wrapCross, floorW);
      maxY = std::max(wrapMain, floorH);
    }
  } else if (layout != LayoutMode::None && !children.empty()) {
    bool horizontal = (layout == LayoutMode::Horizontal);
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
  } else if (!wrapEnabled) {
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
  // pick up the final value. Wrap containers and containers above a wrapped subtree likewise re-run
  // when actual laid-out row sizes change a HUG size from its provisional estimate.
  bool wrapAxisChanged =
      (wrapEnabled || wrapInSubtree) &&
      ((widthFromContent && !std::isnan(result.layoutWidth) && result.layoutWidth != prevW) ||
       (heightFromContent && !std::isnan(result.layoutHeight) && result.layoutHeight != prevH));
  bool needSecondPass =
      (deferWidth && !std::isnan(result.layoutWidth) && result.layoutWidth != prevW) ||
      (deferHeight && !std::isnan(result.layoutHeight) && result.layoutHeight != prevH) ||
      wrapAxisChanged;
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
    performWrapContainerLayout(context, nullptr, nullptr);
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

void Layer::performWrapContainerLayout(LayoutContext* context, float* contentMainSize,
                                       float* contentCrossSize) {
  auto& result = ResultOf(context, *this);
  bool horizontal = (layout == LayoutMode::Horizontal);

  float containerMainSize = horizontal ? result.layoutWidth : result.layoutHeight;
  float paddingMainStart = horizontal ? padding.left : padding.top;
  float paddingMainEnd = horizontal ? padding.right : padding.bottom;
  float paddingCrossStart = horizontal ? padding.top : padding.left;
  float paddingCrossEnd = horizontal ? padding.bottom : padding.right;

  bool boundedMain = std::isfinite(containerMainSize);
  float innerMain =
      boundedMain ? std::max(0.0f, containerMainSize - paddingMainStart - paddingMainEnd) : 0.0f;
  float mainLimit = boundedMain ? innerMain : NAN;

  std::vector<size_t> indices;
  size_t childCount = children.size();
  for (size_t i = 0; i < childCount; i++) {
    if (children[i]->includeInLayout) {
      indices.push_back(i);
    }
  }
  if (indices.empty()) {
    if (contentMainSize != nullptr) {
      *contentMainSize = paddingMainStart + paddingMainEnd;
    }
    if (contentCrossSize != nullptr) {
      *contentCrossSize = paddingCrossStart + paddingCrossEnd;
    }
    return;
  }

  std::vector<float> participatingMains(indices.size(), 0.0f);
  std::vector<float> childMainSizes(childCount, 0.0f);
  std::vector<float> childCrossSizes(childCount, 0.0f);
  std::vector<float> naturalCrossTargets(childCount, NAN);
  std::vector<bool> isFlexChild(childCount, false);

  // Pass 1: measure natural (unstretched) item sizes and pick line-breaking main sizes. Percentage
  // main sizes resolve against the known inner main size; without a main limit they fall back to
  // preferred size and the flow stays on a single line. Flex items without explicit main size
  // reserve 0 for line breaking and receive their main share per line afterwards.
  for (size_t p = 0; p < indices.size(); p++) {
    size_t idx = indices[p];
    auto* child = children[idx];
    float absCross = horizontal ? EffectiveHeight(context, child) : EffectiveWidth(context, child);
    bool hasPercentCross =
        horizontal ? !std::isnan(child->percentHeight) : !std::isnan(child->percentWidth);
    float naturalCrossTarget = hasPercentCross ? NAN : absCross;
    naturalCrossTargets[idx] = naturalCrossTarget;

    bool isFlex = child->flex > 0.0f && !HasExplicitMainSize(context, horizontal, child);
    isFlexChild[idx] = isFlex;
    if (isFlex) {
      float prefMain = horizontal ? ReadResult(context, *child).preferredWidth
                                  : ReadResult(context, *child).preferredHeight;
      if (!std::isfinite(prefMain)) {
        prefMain = 0.0f;
      }
      child->setLayoutSize(context, horizontal ? prefMain : naturalCrossTarget,
                           horizontal ? naturalCrossTarget : prefMain);
      participatingMains[p] = 0.0f;
      childMainSizes[idx] = 0.0f;
    } else {
      float explicitMain =
          boundedMain ? ComputeExplicitMainSize(context, horizontal, child, innerMain) : NAN;
      float targetW = horizontal ? explicitMain : naturalCrossTarget;
      float targetH = horizontal ? naturalCrossTarget : explicitMain;
      child->setLayoutSize(context, targetW, targetH);
      const auto& childResult = ReadResult(context, *child);
      float resolvedMain = horizontal ? childResult.layoutWidth : childResult.layoutHeight;
      if (!std::isfinite(resolvedMain)) {
        resolvedMain = std::isfinite(explicitMain) ? explicitMain : 0.0f;
      }
      childMainSizes[idx] = resolvedMain;
      participatingMains[p] = resolvedMain;
    }
    const auto& childResult = ReadResult(context, *child);
    childCrossSizes[idx] = horizontal ? childResult.layoutHeight : childResult.layoutWidth;
    if (!std::isfinite(childCrossSizes[idx])) {
      childCrossSizes[idx] = 0.0f;
    }
  }

  auto lines = PartitionWrapLines(participatingMains, gap, mainLimit);
  float effectiveLineGapValue = EffectiveLineGap(*this);

  // Pass 2: distribute flex space per line, then measure each line's natural cross size at the
  // allocated main sizes before stretching anything.
  for (auto& line : lines) {
    size_t lineEnd = line.start + line.count;
    std::vector<size_t> lineFlexIndices;
    float lineFlex = 0.0f;
    float nonFlexTotal = 0.0f;
    for (size_t p = line.start; p < lineEnd; p++) {
      size_t idx = indices[p];
      if (isFlexChild[idx]) {
        lineFlexIndices.push_back(idx);
        lineFlex += children[idx]->flex;
      } else {
        nonFlexTotal += childMainSizes[idx];
      }
    }
    if (!lineFlexIndices.empty()) {
      float lineGapSum = gap * static_cast<float>(line.count > 1 ? line.count - 1 : 0);
      float flexSpace = boundedMain ? (innerMain - nonFlexTotal - lineGapSum) : 0.0f;
      if (flexSpace > 0.0f && lineFlex > 0.0f) {
        float roundOff = 0.0f;
        for (size_t idx : lineFlexIndices) {
          float rawSize = flexSpace * children[idx]->flex / lineFlex;
          float roundedSize = std::round(rawSize + roundOff);
          roundOff += rawSize - roundedSize;
          childMainSizes[idx] = roundedSize;
        }
      }
      for (size_t idx : lineFlexIndices) {
        auto* child = children[idx];
        float mainTarget = childMainSizes[idx];
        child->setLayoutSize(context, horizontal ? mainTarget : naturalCrossTargets[idx],
                             horizontal ? naturalCrossTargets[idx] : mainTarget);
        const auto& childResult = ReadResult(context, *child);
        float resolvedMain = horizontal ? childResult.layoutWidth : childResult.layoutHeight;
        float resolvedCross = horizontal ? childResult.layoutHeight : childResult.layoutWidth;
        childMainSizes[idx] = std::isfinite(resolvedMain) ? resolvedMain : mainTarget;
        childCrossSizes[idx] = std::isfinite(resolvedCross) ? resolvedCross : 0.0f;
      }
    }
    float lineCross = 0.0f;
    for (size_t p = line.start; p < lineEnd; p++) {
      lineCross = std::max(lineCross, childCrossSizes[indices[p]]);
    }
    line.crossSize = lineCross;
  }

  // Resolve percentage cross sizes only after the content inner cross size is known so HUG cross
  // measurement and percentage resolution never feed back into each other.
  float totalLinesCross = 0.0f;
  for (const auto& line : lines) {
    totalLinesCross += line.crossSize;
  }
  if (lines.size() > 1) {
    totalLinesCross += static_cast<float>(lines.size() - 1) * effectiveLineGapValue;
  }

  float maxLineMain = 0.0f;
  for (auto& line : lines) {
    size_t lineEnd = line.start + line.count;
    float lineTotalGap = gap * static_cast<float>(line.count > 1 ? line.count - 1 : 0);
    float lineTotalMain = lineTotalGap;
    for (size_t p = line.start; p < lineEnd; p++) {
      size_t idx = indices[p];
      auto* child = children[idx];
      float explicitCross = ComputeExplicitCrossSize(context, horizontal, child, totalLinesCross);
      float crossTarget =
          !std::isnan(explicitCross)
              ? explicitCross
              : ComputeCrossTarget(context, alignment, horizontal, child, line.crossSize);
      float mainTarget = childMainSizes[idx];
      child->setLayoutSize(context, horizontal ? mainTarget : crossTarget,
                           horizontal ? crossTarget : mainTarget);
      const auto& childResult = ReadResult(context, *child);
      float actualMain = horizontal ? childResult.layoutWidth : childResult.layoutHeight;
      float actualCross = horizontal ? childResult.layoutHeight : childResult.layoutWidth;
      childMainSizes[idx] = std::isfinite(actualMain) ? actualMain : mainTarget;
      childCrossSizes[idx] = std::isfinite(actualCross) ? actualCross : line.crossSize;
      lineTotalMain += childMainSizes[idx];
    }
    line.mainSize = lineTotalMain;
    maxLineMain = std::max(maxLineMain, line.mainSize);
  }

  // Pass 3: arrange and align each line independently and stack line groups from cross start.
  bool isSpaceArrangement = arrangement == Arrangement::SpaceBetween ||
                            arrangement == Arrangement::SpaceEvenly ||
                            arrangement == Arrangement::SpaceAround;
  float crossOffset = paddingCrossStart;
  for (const auto& line : lines) {
    size_t visibleCount = line.count;
    float mainOffset = paddingMainStart;
    float extraGap = 0.0f;
    if (boundedMain) {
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
      mainOffset += isSpaceArrangement ? extraGap : gap;
    }
    crossOffset += line.crossSize + effectiveLineGapValue;
  }

  if (contentMainSize != nullptr) {
    *contentMainSize = maxLineMain + paddingMainStart + paddingMainEnd;
  }
  if (contentCrossSize != nullptr) {
    *contentCrossSize = totalLinesCross + paddingCrossStart + paddingCrossEnd;
  }
}

}  // namespace pagx
