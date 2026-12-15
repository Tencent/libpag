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
//  either express or implied. see the License for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <cstdint>
#include "pagx/nodes/LayerFilter.h"

namespace pagx {

/**
 * A procedural texture filter that displaces the layer content with a GPU noise field.
 */
class TextureFilter : public LayerFilter {
 public:
  /**
   * Horizontal texture cell size in layer-local units, in [0, 100].
   * Zero makes the filter an identity operation.
   */
  float sizeX = 0.5f;

  /**
   * Vertical texture cell size in layer-local units, in [0, 100].
   * Zero makes the filter an identity operation.
   */
  float sizeY = 0.5f;

  /**
   * Displacement radius in layer-local units, in [0, 100].
   */
  float radius = 4.0f;

  /**
   * Deterministic pattern selector.
   */
  uint32_t seed = 0;

  /**
   * Clip the displaced output to the input shape. Forward output bounds stay inside the input
   * silhouette, and transparent displaced samples smoothly converge to the undisplaced input color.
   */
  bool clipToShape = false;

  NodeType nodeType() const override {
    return NodeType::TextureFilter;
  }

 private:
  TextureFilter() = default;

  friend class PAGXDocument;
};

}  // namespace pagx
