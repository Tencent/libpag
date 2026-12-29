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
#include <unordered_set>
#include <utility>
#include <vector>
#include "TypefaceHolder.h"
#include "pagx/FontConfig.h"
#include "pagx/TextLayout.h"

namespace tgfx {
class Typeface;
}

namespace pagx {

class Layer;
class LayoutContext;
class LayoutNode;
struct LayoutResult;
struct RuntimeBinding;
class Text;

struct LayoutInput {
  float width = NAN;
  float height = NAN;
  // Effective values (override when present, else authored) recorded by the last solve.
  float solvedWidth = NAN;
  float solvedHeight = NAN;
  // Writers currently owning each axis. A null writer marks a direct untracked write.
  std::unordered_set<const void*> widthSources = {};
  std::unordered_set<const void*> heightSources = {};
};

// Text-specific derived state for one solve. In static mode these fields live on the source Text
// node; in runtime mode they live here so playback never mutates the shared document.
struct TextResult {
  bool valid = false;
  Rect textBounds = {};
  float textScale = 1.0f;
  tgfx::Matrix inverseMatrix = {};
  std::vector<TextLayoutGlyphRun> layoutRuns = {};
};

struct TextOutput {
  Rect& bounds;
  float& scale;
  std::vector<TextLayoutGlyphRun>& layoutRuns;
  TextResult* runtimeResult = nullptr;
};

struct WrapSolveInputs {
  bool crossFromContent = false;
  bool hasMainConstraint = false;
};

LayoutResult& ResultOf(LayoutContext* context, LayoutNode& node);
const LayoutResult& ReadResult(LayoutContext* context, const LayoutNode& node);

/**
 * Internal layout context that provides font lookup capabilities during the layout phase.
 * Constructed by applyLayout from the document's FontConfig, passed through all layout methods.
 */
class LayoutContext {
 public:
  explicit LayoutContext(FontConfig* fontConfig);

  // Switches this context to runtime mode, reading sparse effective axis inputs and writing every
  // derived layout result into the caller-owned workspace instead of the source document nodes.
  void beginRuntime(const std::unordered_map<const Layer*, LayoutInput>* inputs,
                    std::unordered_map<const LayoutNode*, LayoutResult>* results,
                    std::unordered_map<const Text*, TextResult>* textResults,
                    const RuntimeBinding* binding);

  void endRuntime();

  bool isRuntime() const {
    return results != nullptr;
  }

  // Returns the effective authored or overridden dimension of a Layer on the requested axis.
  float effectiveSize(const Layer& layer, bool widthAxis) const;

  // Returns the writable result for the current solve. In static mode this is the node's own
  // embedded result; in runtime mode it is the workspace entry for the source node.
  LayoutResult& result(LayoutNode& node);

  const LayoutResult& read(const LayoutNode& node) const;

  TextOutput textOutput(Text& node);
  const Rect& readTextBounds(const Text& node) const;
  float readTextScale(const Text& node) const;
  const TextResult* readTextResult(const Text* node) const;

  // Builds TextElement inputs from the active text holders (for runtime glyph overrides) or the
  // source document fields.
  std::vector<TextElement> makeTextElements(const std::vector<Text*>& nodes) const;

  // Runs the shared two-phase layout solver for the given root layers.
  void layoutLayers(const std::vector<Layer*>& layers, float containerW, float containerH);

  // Finds a typeface for the given family/style. Searches user-registered fonts first,
  // then falls back to system font lookup via MakeFromName.
  std::shared_ptr<tgfx::Typeface> findTypeface(const std::string& fontFamily,
                                               const std::string& fontStyle);

  // Finds a fallback typeface that contains the given codepoint. Searches user fallback
  // fonts first, then system fallback fonts. Typefaces are created on demand.
  std::shared_ptr<tgfx::Typeface> fallbackTypeface(int32_t codepoint,
                                                   const tgfx::Typeface* primaryTypeface);

  FontConfig* getFontConfig() const {
    return fontConfig;
  }

  // Per-pass memo for Layer::setLayoutSize: maps each Layer that already received a setLayoutSize
  // call in this pass to the (targetWidth, targetHeight) it was given. Within one pass a
  // subtree's measured sizes are fixed, so an unchanged target reproduces the same layout and the
  // callee can skip re-laying the subtree. The context is constructed fresh by every applyLayout
  // pass, so the memo dies with the pass and no cross-pass invalidation convention is needed.
  std::unordered_map<const LayoutNode*, std::pair<float, float>> layoutTargets = {};

  // Per-pass wrap layout bookkeeping, cleared at the start of layoutLayers(). subtreeFlowWrap is
  // aggregated bottom-up over in-flow children only. wrapSolveInputs carries the caller's axis
  // constraint state into performWrapContainerLayout, wrapContentSizes returns the measured wrap
  // content extents (including this layer's padding) without re-laying out children, and
  // wrapNaturalCrossCache memoizes pure read-only natural cross estimates by (child, targetMain)
  // separately from the final-geometry layoutTargets memo.
  std::unordered_map<const LayoutNode*, bool> subtreeFlowWrap = {};
  std::unordered_map<const LayoutNode*, WrapSolveInputs> wrapSolveInputs = {};
  std::unordered_map<const LayoutNode*, std::pair<float, float>> wrapContentSizes = {};
  std::unordered_map<const LayoutNode*, std::vector<std::pair<float, float>>>
      wrapNaturalCrossCache = {};

  // How many setLayoutSize calls the memo above short-circuited in this pass. The engine never
  // reads it: it exists so the layout-memo test can assert the memo is actually hit, instead of
  // only asserting that geometry still matches — which it would even with the memo deleted.
  int layoutMemoHits = 0;

  // Counts TextLayout::Layout calls made against this context. Bookkeeping for tests.
  int textLayoutCount = 0;

 private:
  void ensureSystemFallbacks();

  FontConfig* fontConfig = nullptr;
  const std::unordered_map<const Layer*, LayoutInput>* inputs = nullptr;
  std::unordered_map<const LayoutNode*, LayoutResult>* results = nullptr;
  std::unordered_map<const Text*, TextResult>* textResults = nullptr;
  const RuntimeBinding* binding = nullptr;
  std::vector<TypefaceHolder> systemFallbacks = {};
  bool systemFallbacksLoaded = false;
  // System lookups are cached so that every text that asks for the same family and style shares
  // one typeface instance. Glyph collection keys glyphs by typeface identity, so a fresh instance
  // per text node would store the same outline once per text.
  std::unordered_map<std::string, std::shared_ptr<tgfx::Typeface>> systemTypefaceCache = {};
};

}  // namespace pagx
