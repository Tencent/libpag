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
//  Unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include "pagx/types/Rect.h"

namespace pagx {

/**
 * Status of the output view declared by the paired `targetLayer` / `outputBounds`
 * root attributes. PAGScene::getOutputViewInfo() reports the status of a built scene; an invalid
 * declaration makes PAGScene::Make() return nullptr instead of rendering the whole canvas.
 */
enum class OutputViewStatus : uint8_t {
  /**
   * The document does not declare an output view; it renders the whole canvas.
   */
  None,

  /**
   * The document declares a valid output view.
   */
  Valid,

  /**
   * The document declares invalid output view fields. PAGScene::Make() rejects the document.
   */
  Invalid,
};

/**
 * Snapshot of a scene's output view state, returned by PAGScene::getOutputViewInfo().
 */
struct OutputViewInfo {
  /**
   * None when the document renders the whole canvas, Valid when draw() renders only the target
   * layer into bounds, Invalid when the declaration cannot be honored.
   */
  OutputViewStatus status = OutputViewStatus::None;

  /**
   * The output view bounds in document-root coordinates. Always present when status is Valid
   * and std::nullopt otherwise.
   */
  std::optional<Rect> bounds = std::nullopt;

  /**
   * Diagnostic for an invalid declaration; empty when status is None or Valid.
   */
  std::string error = {};
};

}  // namespace pagx
