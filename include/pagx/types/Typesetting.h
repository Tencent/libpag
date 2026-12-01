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
//  either express or implied. see the license for the specific language governing permissions and
//  limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

namespace pagx {

/**
 * Typesetting mode of a TextBox. Only effective when the box has both a width and a height.
 */
enum class Typesetting {
  /**
   * Standard layout: the line-box model reported by this specification. The default.
   */
  Standard,
  /**
   * Legacy PAG layout: a fixed line pitch, shrink-to-fit when the text overflows the box, vertical
   * centering by line slots, and greedy per-glyph line breaking that ignores word boundaries.
   */
  Legacy
};

}  // namespace pagx
