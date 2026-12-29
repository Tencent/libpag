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
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "TypefaceHolder.h"
#include "pagx/FontConfig.h"
#include "pagx/utils/AllocationBudget.h"

namespace tgfx {
class Typeface;
}

namespace pagx {

class LayoutNode;

/**
 * Internal layout context that provides font lookup capabilities during the layout phase.
 * Constructed by applyLayout from the document's FontConfig, passed through all layout methods.
 */
class LayoutContext {
 public:
  explicit LayoutContext(const FontConfig* fontConfig, bool snapLayoutPositions = true);

  // Finds a typeface for the given family/style. Searches user-registered fonts first,
  // then falls back to system font lookup via MakeFromName.
  std::shared_ptr<tgfx::Typeface> findTypeface(const std::string& fontFamily,
                                               const std::string& fontStyle);

  // Finds a fallback typeface that contains the given codepoint. Searches user fallback
  // fonts first, then system fallback fonts. Typefaces are created on demand.
  std::shared_ptr<tgfx::Typeface> fallbackTypeface(int32_t codepoint,
                                                   const tgfx::Typeface* primaryTypeface);

  const FontConfig* getFontConfig() const {
    return fontConfig;
  }

  // Carries the caller's source allocation quota through font lookup and shaping.
  const std::shared_ptr<AllocationBudget>& getAllocationBudget() const {
    return allocationBudget;
  }

  // Guards recursive size passes against a source cycle such as a group that contains itself.
  bool enterLayoutNode() {
    if (layoutDepth >= MaxLayoutDepth) {
      return false;
    }
    ++layoutDepth;
    return true;
  }
  void leaveLayoutNode() {
    if (layoutDepth > 0) {
      --layoutDepth;
    }
  }

  // Per-pass memo for Layer::setLayoutSize: maps each Layer that already received a setLayoutSize
  // call in this pass to the (targetWidth, targetHeight) it was given. Within one pass a
  // subtree's measured sizes are fixed, so an unchanged target reproduces the same layout and the
  // callee can skip re-laying the subtree. The context is constructed fresh by every applyLayout
  // pass, so the memo dies with the pass and no cross-pass invalidation convention is needed.
  std::unordered_map<const LayoutNode*, std::pair<float, float>> layoutTargets = {};

  // How many setLayoutSize calls the memo above short-circuited in this pass. The engine never
  // reads it: it exists so the layout-memo test can assert the memo is actually hit, instead of
  // only asserting that geometry still matches — which it would even with the memo deleted.
  int layoutMemoHits = 0;

  // Whole-pixel snapping for layout-generated positions. Vector exporters disable it so a size
  // that cannot sit on the grid (e.g. 13px centered in 16px) keeps its sub-pixel offset.
  bool snapsLayoutPositions() const {
    return snapLayoutPositions;
  }

 private:
  void ensureSystemFallbacks();

  static constexpr size_t MaxLayoutDepth = 256;
  size_t layoutDepth = 0;
  const FontConfig* fontConfig = nullptr;
  bool snapLayoutPositions = true;
  std::shared_ptr<AllocationBudget> allocationBudget = nullptr;
  std::vector<TypefaceHolder> systemFallbacks = {};
  bool systemFallbacksLoaded = false;
  // System lookups are cached so that every text that asks for the same family and style shares
  // one typeface instance. Glyph collection keys glyphs by typeface identity, so a fresh instance
  // per text node would store the same outline once per text.
  std::unordered_map<std::string, std::shared_ptr<tgfx::Typeface>> systemTypefaceCache = {};
};

}  // namespace pagx
