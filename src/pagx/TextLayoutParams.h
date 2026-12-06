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
#include <string>
#include "pagx/types/Color.h"
#include "pagx/types/Overflow.h"
#include "pagx/types/ParagraphAlign.h"
#include "pagx/types/TextAlign.h"
#include "pagx/types/TextAlignLast.h"
#include "pagx/types/TextBaseline.h"
#include "pagx/types/Typesetting.h"
#include "pagx/types/WritingMode.h"

namespace pagx {

// Per-Text shaping attributes consumed by the shaper. Produced from a Text node's document fields,
// or supplied by a runtime holder with ViewModel-driven overrides applied. The shaper reads only
// this struct, never the Text node, so text content can be reshaped without mutating the document.
// Container-level layout parameters (box size, alignment, writing mode, baseline, textScale) stay
// in TextLayoutParams; this struct holds only the fields that vary per Text element.
struct TextGlyphParams {
  std::string text;
  std::string fontFamily;
  std::string fontStyle;
  float fontSize = 12.0f;
  float letterSpacing = 0.0f;
  // Tracking in 1/1000 em (spec 6.5): independent of letterSpacing, effective spacing =
  // letterSpacing + tracking * fontSize / 1000. Ensures tracking and fontSize animate precisely
  // together (the legacy AE semantics) instead of pre-baking tracking into letterSpacing.
  float tracking = 0.0f;
  bool fauxBold = false;
  bool fauxItalic = false;
};

/**
 * Parameters controlling text measurement and layout. Extracted from TextBox attributes so that
 * both standalone Text and TextBox can share the same layout code path. For standalone Text, use
 * default values (boxWidth/boxHeight = NaN disables word wrapping). For TextBox, populate from
 * TextBox attributes.
 */
struct TextLayoutParams {
  float boxWidth = NAN;
  float boxHeight = NAN;
  TextAlign textAlign = TextAlign::Start;
  TextAlignLast textAlignLast = TextAlignLast::Auto;
  ParagraphAlign paragraphAlign = ParagraphAlign::Near;
  WritingMode writingMode = WritingMode::Horizontal;
  float lineHeight = 0.0f;
  bool wordWrap = true;
  Overflow overflow = Overflow::Visible;
  Typesetting typesetting = Typesetting::Standard;
  // The box sits on a TextPath element. The legacy path layout re-maps the typeset glyph
  // positions onto the curve, so it inherits the hinted advances of the legacy text layout even
  // for box text; without this the HarfBuzz advances drift by ~0.15px per glyph along the path.
  bool legacyPathText = false;
  TextBaseline baseline = TextBaseline::LineBox;
  float textScale = 1.0f;
  // Box text only: the distance from the box top to the first line's baseline. NaN keeps the
  // default linebox positioning (the linebox baseline replaces it when authored).
  float firstBaseLine = NAN;
  // Shifts every line's baseline up by this many pixels (legacy baselineShift).
  float baselineShift = 0.0f;
  // Text background: painted below the glyphs as merged per-line rounded rectangles.
  Color backgroundColor = {};
  float backgroundAlpha = 0.0f;
};

}  // namespace pagx
