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
 * Alignment of a paragraph's last line (horizontal mode) or last column (vertical mode). Justify
 * stretches every line except a paragraph's last line; this attribute decides how those last lines
 * are aligned instead. A forced line break starts a new paragraph.
 */
enum class TextAlignLast {
  /**
   * Default. Only the final line of the whole text counts as a last line: it drops justify to the
   * start edge, while lines ended by a forced break are justified like every other line.
   */
  Auto,
  /**
   * Align every paragraph's last line to the start of the inline direction.
   */
  Start,
  /**
   * Center every paragraph's last line.
   */
  Center,
  /**
   * Align every paragraph's last line to the end of the inline direction.
   */
  End,
  /**
   * Stretch every paragraph's last line like the other lines.
   */
  Justify
};

}  // namespace pagx
