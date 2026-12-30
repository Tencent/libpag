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

#include "pagx/nodes/Element.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/types/Point.h"
#include "pagx/types/Rect.h"
#include "pagx/types/Size.h"

namespace pagx {

/**
 * Ellipse represents an ellipse shape defined by a center point and size.
 */
class Ellipse : public Element, public LayoutNode {
 public:
  /**
   * The center point of the ellipse. Animatable. May be overridden by constraint attributes
   * during layout. NaN means not explicitly set, defaults to (size.width/2, size.height/2).
   */
  Point position = {NAN, NAN};

  /**
   * The size of the ellipse. The default value is {0, 0}.
   */
  Size size = {0.0f, 0.0f};

  /**
   * Whether the path direction is reversed. The default value is false.
   */
  bool reversed = false;

  NodeType nodeType() const override {
    return NodeType::Ellipse;
  }

  /**
   * Returns the final center position for rendering, computed from layoutBounds.
   */
  Point renderPosition() const;
  Point renderPosition(const LayoutResult& result) const;

  /**
   * Returns the final size for rendering, computed from layoutBounds.
   */
  Size renderSize() const;
  Size renderSize(const LayoutResult& result) const;

 protected:
  void onMeasure(LayoutContext* context) override;
  void setLayoutSize(LayoutContext* context, float targetWidth, float targetHeight) override;

 private:
  Ellipse() = default;

  friend class PAGXDocument;
};

}  // namespace pagx
