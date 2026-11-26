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

#include <cmath>
#include <vector>
#include "pagx/types/Padding.h"
#include "pagx/types/Point.h"
#include "pagx/types/Rect.h"
#include "pagx/types/Size.h"

namespace pagx {

class Element;
class LayoutContext;

/**
 * LayoutNode provides constraint-based positioning for elements within a parent container. It
 * stores constraint attributes (left, right, top, bottom, centerX, centerY) along with explicit
 * dimensions (width, height, percentWidth, percentHeight) and manages the two-phase layout
 * process: bottom-up measurement followed by top-down constraint resolution.
 */
class LayoutNode {
 public:
  /**
   * Offset in pixels from the left edge of the parent container. NaN means not set.
   */
  float left = NAN;

  /**
   * Offset in pixels from the right edge of the parent container. NaN means not set.
   */
  float right = NAN;

  /**
   * Offset in pixels from the top edge of the parent container. NaN means not set.
   */
  float top = NAN;

  /**
   * Offset in pixels from the bottom edge of the parent container. NaN means not set.
   */
  float bottom = NAN;

  /**
   * Horizontal offset in pixels from the center of the parent container. Positive values shift
   * right. NaN means not set. Takes priority over left/right when set.
   */
  float centerX = NAN;

  /**
   * Vertical offset in pixels from the center of the parent container. Positive values shift
   * down. NaN means not set. Takes priority over top/bottom when set.
   */
  float centerY = NAN;

  /**
   * Width as a percentage of the parent container layout width (inside padding). Expected range is
   * [0, 100]; values outside this range produce undefined layout. NaN means the percentage is
   * unspecified and the authored width (if any) is used instead. Takes priority over explicit
   * width. Overridden by opposite-edge constraints (left + right) when both are set.
   */
  float percentWidth = NAN;

  /**
   * Height as a percentage of the parent container layout height (inside padding). Expected range
   * is [0, 100]; values outside this range produce undefined layout. NaN means the percentage is
   * unspecified and the authored height (if any) is used instead. Takes priority over explicit
   * height. Overridden by opposite-edge constraints (top + bottom) when both are set.
   */
  float percentHeight = NAN;

  /**
   * Explicit layout width in pixels. NaN means not set. Takes priority over intrinsic content size
   * but lower priority than percentWidth or opposite-edge constraints. For scalable elements
   * (Path, Polystar, Text, TextPath) this defines the target layout width and the element scales
   * uniformly to fit.
   */
  float width = NAN;

  /**
   * Explicit layout height in pixels. NaN means not set. Takes priority over intrinsic content
   * size but lower priority than percentHeight or opposite-edge constraints.
   */
  float height = NAN;

  virtual ~LayoutNode() = default;

  /** Returns true if any constraint attribute is set. */
  bool hasConstraints() const;

  /**
   * Clears the layout-computed outputs (preferred and resolved position/size) so the node is
   * re-measured on the next layout pass. Authored inputs (width/height, constraints, percent sizes)
   * are left unchanged.
   *
   * Called automatically by `PAGXDocument::applyLayout` before re-running layout on an
   * already-laid-out document, so callers normally do not invoke this directly. Calling it without
   * a subsequent layout pass leaves the node without resolved geometry.
   */
  void resetLayout();

  /**
   * Returns the layout-resolved bounds of this node in its parent's coordinate space.
   * Only valid after applyLayout() has been called. Before layout, returns an empty Rect.
   */
  Rect layoutBounds() const;

  /**
   * Returns the raw size written by the layout pass in the parent's coordinate space, keeping an
   * axis the layout never assigned as NaN. Only valid after applyLayout() has been called.
   * Unlike layoutBounds(), this does not substitute the preferred size or turn an unknown axis
   * into 0, so callers can tell a legitimate 0 allocation apart from "not assigned".
   */
  Size resolvedLayoutSize() const;

  /**
   * Returns the position generated by constraint or container layout. An unset axis is NaN, so
   * callers can distinguish generated placement from the authored x/y fallback in layoutBounds().
   */
  Point layoutPosition() const;

  /**
   * Layout products owned by one consumer. A consumer such as the export session installs a block
   * before running layout so the authored node keeps its own values; clearing it restores them.
   */
  struct LayoutOutputs {
    float preferredX = 0;
    float preferredY = 0;
    float preferredWidth = NAN;
    float preferredHeight = NAN;
    float layoutX = NAN;
    float layoutY = NAN;
    float layoutWidth = NAN;
    float layoutHeight = NAN;
  };

  /** Installs or clears the per-consumer layout output block. The block is borrowed. */
  void setLayoutOutputs(LayoutOutputs* outputs) {
    if (outputs != nullptr && _layoutOutputs == nullptr) {
      outputs->preferredX = _preferredX;
      outputs->preferredY = _preferredY;
      outputs->preferredWidth = _preferredWidth;
      outputs->preferredHeight = _preferredHeight;
      outputs->layoutX = _layoutX;
      outputs->layoutY = _layoutY;
      outputs->layoutWidth = _layoutWidth;
      outputs->layoutHeight = _layoutHeight;
    }
    _layoutOutputs = outputs;
  }

  /** Returns the horizontal extent contributed by constraints for parent measurement. */
  float constraintExtentX() const;

  /** Returns the vertical extent contributed by constraints for parent measurement. */
  float constraintExtentY() const;

  /**
   * Phase 1 (bottom-up): measures this node. Container nodes override to recurse children first,
   * then call LayoutNode::updateSize. Leaf nodes use the base implementation directly.
   */
  virtual void updateSize(LayoutContext* context);

  /**
   * Writes self rendering attributes and layoutWidth/layoutHeight. Does not touch children.
   *
   * Rounding policy: the measure phase (`onMeasure` / `preferredWidth` / `preferredHeight`) must
   * preserve authored values exactly, so it does not round. Only sizes allocated by the layout
   * phase — constraint-resolved `targetWidth`/`targetHeight` — are ceiled (in
   * `PerformConstraintLayout`) to keep each allocation on whole-pixel boundaries. When
   * `setLayoutSize` falls back to `preferredWidth`/`preferredHeight` (NaN target), it passes that
   * value through without rounding so the authored or content-measured size stays exact.
   *
   * @param context the current layout context
   * @param targetWidth target width from parent constraints, NaN means use preferred size
   * @param targetHeight target height from parent constraints, NaN means use preferred size
   */
  virtual void setLayoutSize(LayoutContext* context, float targetWidth, float targetHeight);

  /** Writes layoutX/layoutY from constraint-resolved position. */
  virtual void setLayoutPosition(LayoutContext* context, float x, float y);

  /**
   * Lays out children using layoutWidth/layoutHeight as container size.
   * Only container nodes (Group/TextBox/Layer) override this.
   */
  virtual void updateLayout(LayoutContext* /*context*/) {
  }

  /**
   * Constraint layout algorithm: for each node computes target size from constraints,
   * calls setLayoutSize + setLayoutPosition + updateLayout.
   * @param nodes the list of layout nodes to lay out
   * @param containerW the available container width
   * @param containerH the available container height
   * @param padding padding to inset the constraint reference frame
   * @param context the current layout context
   */
  static void PerformConstraintLayout(const std::vector<LayoutNode*>& nodes, float containerW,
                                      float containerH, const Padding& padding,
                                      LayoutContext* context);

  /** Casts an Element to LayoutNode if the element participates in layout. Returns nullptr
   * otherwise. */
  static LayoutNode* AsLayoutNode(Element* element);

  /** Computes position from container size, actual size, and constraints. */
  static Rect CalculateConstrainedPosition(float containerW, float containerH, float layoutW,
                                           float layoutH, const LayoutNode& node);

  /**
   * Computes a uniform scale factor to fit content into target size. Only non-NAN axes contribute.
   * When both axes have targets, returns the smaller scale.
   * @param contentW intrinsic content width
   * @param contentH intrinsic content height
   * @param targetW target width, NaN to ignore this axis
   * @param targetH target height, NaN to ignore this axis
   */
  static float ComputeUniformScale(float contentW, float contentH, float targetW, float targetH);

  /**
   * Collects LayoutNode pointers from a list of elements. Skips elements that don't participate
   * in layout. When skipTextLayout is true, Text elements and container TextBox elements are
   * excluded — an enclosing TextBox typesets their text itself. An empty (modifier-only) TextBox
   * has no typesetting of its own and is still collected so its constraint size is resolved.
   */
  static std::vector<LayoutNode*> CollectLayoutNodes(const std::vector<Element*>& elements,
                                                     bool skipTextLayout);

  /**
   * Shared measurement: computes preferred size from child LayoutNodes.
   * When explicitWidth/explicitHeight is not NAN, that axis uses the explicit value directly.
   * @param elements the child elements to measure
   * @param explicitWidth explicit width override, NaN to compute from children
   * @param explicitHeight explicit height override, NaN to compute from children
   * @param outWidth receives the computed preferred width
   * @param outHeight receives the computed preferred height
   */
  static void MeasureChildNodes(const std::vector<Element*>& elements, float explicitWidth,
                                float explicitHeight, float& outWidth, float& outHeight);

 protected:
  LayoutNode() = default;

  /**
   * Writes preferredX/Y/Width/Height. Called by updateSize when not yet measured. Implementations
   * compute preferred size from intrinsic content and, when the node authored an explicit
   * width/height, use that value in place of the intrinsic axis. percentWidth/percentHeight are
   * not consulted here — they are resolved by the parent via PerformConstraintLayout.
   */
  virtual void onMeasure(LayoutContext*) {
  }

  /**
   * Computes the render position by centering contentBounds within layoutBounds after uniform
   * scaling. Uses the supplied intrinsic size (not preferredSize) so that the node's original
   * content dimensions — which may differ from preferredSize when an explicit width/height is set
   * — drive the uniform scale computation.
   */
  Point computeRenderPosition(const Rect& contentBounds, float intrinsicWidth,
                              float intrinsicHeight) const;

  /** Computes the uniform scale factor from intrinsic size to layout size. */
  float computeRenderScale(float intrinsicWidth, float intrinsicHeight) const;

 private:
  // Preferred position and size: the node's own preferred layout output, written by onMeasure
  // during updateSize(). Preferred size already folds in the authored width/height when present.
  // Read-only after updateSize().
  float _preferredX = 0;
  float _preferredY = 0;
  float _preferredWidth = NAN;
  float _preferredHeight = NAN;

  // Layout-resolved position and size (written during layout phase, readable via layoutBounds()).
  float _layoutX = NAN;
  float _layoutY = NAN;
  float _layoutWidth = NAN;
  float _layoutHeight = NAN;

  LayoutOutputs* _layoutOutputs = nullptr;

  float& preferredX() {
    return _layoutOutputs != nullptr ? _layoutOutputs->preferredX : _preferredX;
  }
  float& preferredY() {
    return _layoutOutputs != nullptr ? _layoutOutputs->preferredY : _preferredY;
  }
  float& preferredWidth() {
    return _layoutOutputs != nullptr ? _layoutOutputs->preferredWidth : _preferredWidth;
  }
  float& preferredHeight() {
    return _layoutOutputs != nullptr ? _layoutOutputs->preferredHeight : _preferredHeight;
  }
  float& layoutX() {
    return _layoutOutputs != nullptr ? _layoutOutputs->layoutX : _layoutX;
  }
  float& layoutY() {
    return _layoutOutputs != nullptr ? _layoutOutputs->layoutY : _layoutY;
  }
  float& layoutWidth() {
    return _layoutOutputs != nullptr ? _layoutOutputs->layoutWidth : _layoutWidth;
  }
  float& layoutHeight() {
    return _layoutOutputs != nullptr ? _layoutOutputs->layoutHeight : _layoutHeight;
  }

  float preferredX() const {
    return _layoutOutputs != nullptr ? _layoutOutputs->preferredX : _preferredX;
  }
  float preferredY() const {
    return _layoutOutputs != nullptr ? _layoutOutputs->preferredY : _preferredY;
  }
  float preferredWidth() const {
    return _layoutOutputs != nullptr ? _layoutOutputs->preferredWidth : _preferredWidth;
  }
  float preferredHeight() const {
    return _layoutOutputs != nullptr ? _layoutOutputs->preferredHeight : _preferredHeight;
  }
  float layoutX() const {
    return _layoutOutputs != nullptr ? _layoutOutputs->layoutX : _layoutX;
  }
  float layoutY() const {
    return _layoutOutputs != nullptr ? _layoutOutputs->layoutY : _layoutY;
  }
  float layoutWidth() const {
    return _layoutOutputs != nullptr ? _layoutOutputs->layoutWidth : _layoutWidth;
  }
  float layoutHeight() const {
    return _layoutOutputs != nullptr ? _layoutOutputs->layoutHeight : _layoutHeight;
  }

  friend class Rectangle;
  friend class Ellipse;
  friend class Path;
  friend class Polystar;
  friend class Text;
  friend class TextPath;
  friend class TextBox;
  friend class Group;
  friend class Layer;
};

}  // namespace pagx
