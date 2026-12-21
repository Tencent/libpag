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

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pagx {
namespace html_animation {

// Declarations collected per target element while weaving. They are applied to the body in one pass
// at the end instead of rewriting the body once per target.
struct ElementEdits {
  std::vector<std::string> idOrder = {};
  std::unordered_map<std::string, std::vector<std::string>> animDecls = {};
  std::unordered_map<std::string, bool> needsZeroOrigin = {};
  std::unordered_map<std::string, bool> liftsSvgClip = {};
  // Elements whose text stroke width is animated, and which of the two semantics drives it: a real
  // Stroke, or the faux-bold emulation that strokes the glyph with the current colour. Their
  // `-webkit-text-stroke-width` has to read the registered custom property the keyframes animate,
  // because Chromium does not interpolate the width itself.
  enum TextStrokeWidthDriver : unsigned {
    RealStrokeWidth = 1,
    FauxBoldWidth = 2,
  };
  std::unordered_map<std::string, unsigned> textStrokeWidthVars = {};
  // Declarations the element needs for a per-channel track model — the `transform` that composes
  // its registered variables. Applied before `animation:` so the shorthand stays the last word.
  std::unordered_map<std::string, std::string> baseDecls = {};
  // Registered custom properties the track keyframes animate: name -> syntax, emitted in order.
  std::map<std::string, std::string> registeredVars = {};
  // Initial value per registered property, when the syntax default (0px / 1) is not the authored
  // one - an offset or a rotation starts at its own value, not at the identity.
  std::map<std::string, std::string> registeredVarInitials = {};
  // Set once any distributing layer publishes its alpha through the registered `--pagx-fade`
  // property, so the rule is emitted only when something reads it.
  bool fadeVariable = false;
  // One custom property per fading layer, so a nested fade multiplies with its parent (R16).
  std::set<std::string> fadeVariableNames = {};
  // Elements whose animated `filter` would otherwise carry a residual SVG reference (a blend, an
  // inner shadow). Value is the ready-made `url(#id)` reference that goes on the wrapper. Chromium
  // treats a filter list containing a `url()` as non-interpolable and steps the whole list, so the
  // reference is emitted on one extra wrapper div around the element instead.
  std::unordered_map<std::string, std::string> residualFilterWrappers = {};
  // Same reference, but the residual stage comes *first* in the authored chain. An outer wrapper
  // can only apply a stage after the host's own filter, so this group rides on an inner wrapper
  // around the element's content instead.
  std::unordered_map<std::string, std::string> residualInnerWrappers = {};
};

/**
 * Applies every recorded declaration to `bodyHtml` and rebuilds it once: each target's opening tag
 * gets its `animation:` shorthand, the animated text stroke width and the track base declarations,
 * the hosting `<svg>` whose painted extent moves gets its clipping lifted, and a residual filter stage
 * gets a wrapper div. `tagRanges` maps an element id to the byte range of its opening tag. Returns
 * false and sets `errorMsg` when a wrapper cannot be built.
 */
bool ApplyElementEdits(std::string& bodyHtml,
                       const std::unordered_map<std::string, std::pair<size_t, size_t>>& tagRanges,
                       const ElementEdits& edits, std::string* errorMsg);

}  // namespace html_animation
}  // namespace pagx
