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

namespace pagx {

/**
 * Text overflow behavior when text exceeds the box boundaries.
 */
enum class Overflow {
  /**
   * Text that exceeds the box boundaries is still rendered (default).
   */
  Visible,
  /**
   * Text that exceeds the box boundaries is discarded and not rendered.
   */
  Hidden,
  /**
   * In horizontal mode, text that does not wrap or fits on a single line has every line that is
   * wider than the box cut at a grapheme cluster boundary and ended with an ellipsis ("…"). When
   * the box height is definite, lines exceeding the height are discarded as with Hidden, and if
   * any line was discarded, the last visible line is cut and ended with an ellipsis, whether the
   * text wraps or not. Has no effect when the box width is NaN. In vertical mode it behaves as
   * Hidden.
   */
  Ellipsis
};

}  // namespace pagx
