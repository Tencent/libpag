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

#include "LayoutContext.h"
#include <cmath>
#include "FontConfigData.h"
#include "SystemFonts.h"
#include "base/utils/Log.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/nodes/LayoutResult.h"
#include "pagx/nodes/Text.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/LayerBuilder.h"
#include "renderer/TextHolder.h"
#include "tgfx/core/Typeface.h"

namespace pagx {

static int StylePriority(const std::string& style) {
  if (style == "Regular") {
    return 0;
  }
  if (style == "Medium") {
    return 1;
  }
  if (style == "Normal") {
    return 2;
  }
  return 3;
}

static std::shared_ptr<tgfx::Typeface> ResolveLayoutTypeface(const std::string& fontFamily,
                                                             const std::string& fontStyle) {
  auto namedTypeface = tgfx::Typeface::MakeFromName(fontFamily, fontStyle);
  auto exactLocation = SystemFonts::FindFont(fontFamily, fontStyle);
  // The platform reports the style under its own spelling, which may differ from the requested one
  // in case or spacing only, so compare the two the way every other font-name decision here does.
  bool exactStyleExists =
      namedTypeface != nullptr && !exactLocation.path.empty() &&
      (fontStyle.empty() || SystemFonts::FontNamesMatch(fontStyle, exactLocation.fontStyle));
  if (exactStyleExists) {
    // Preserve the platform's existing exact-style behavior. Some FreeType configurations cannot
    // load an installed exact face by name, and changing that behavior affects established layout
    // metrics. The same-family fallback below is only needed when the requested style is absent.
    return namedTypeface;
  }
  return SystemFonts::ResolveTypeface(fontFamily, fontStyle);
}

// Memoised `ResolveLayoutTypeface`: the platform lookup walks the installed font list, and a
// document repeats the same (family, style) pair for every text node that uses it. The two halves
// are joined with a separator byte that no family name contains, so distinct pairs cannot collide.
// A failed lookup is cached too — the platform answer does not change within one document.
static std::shared_ptr<tgfx::Typeface> ResolveCachedLayoutTypeface(
    std::unordered_map<std::string, std::shared_ptr<tgfx::Typeface>>& cache,
    const std::string& fontFamily, const std::string& fontStyle) {
  auto cacheKey = fontFamily + "\x1f" + fontStyle;
  auto it = cache.find(cacheKey);
  if (it == cache.end()) {
    it = cache.emplace(cacheKey, ResolveLayoutTypeface(fontFamily, fontStyle)).first;
  }
  return it->second;
}

LayoutContext::LayoutContext(FontConfig* fontConfig) : fontConfig(fontConfig) {
}

void LayoutContext::beginRuntime(const std::unordered_map<const Layer*, LayoutInput>* inputs,
                                 std::unordered_map<const LayoutNode*, LayoutResult>* results,
                                 std::unordered_map<const Text*, TextResult>* textResults,
                                 const RuntimeBinding* binding) {
  this->inputs = inputs;
  this->results = results;
  this->textResults = textResults;
  this->binding = binding;
  layoutTargets.clear();
  layoutMemoHits = 0;
}

void LayoutContext::endRuntime() {
  inputs = nullptr;
  results = nullptr;
  textResults = nullptr;
  binding = nullptr;
  layoutTargets.clear();
  layoutMemoHits = 0;
}

float LayoutContext::effectiveSize(const Layer& layer, bool widthAxis) const {
  if (inputs != nullptr) {
    auto it = inputs->find(&layer);
    if (it != inputs->end()) {
      float value = widthAxis ? it->second.width : it->second.height;
      if (!std::isnan(value)) {
        return value;
      }
    }
  }
  return widthAxis ? layer.width : layer.height;
}

LayoutResult& LayoutContext::result(LayoutNode& node) {
  if (results == nullptr) {
    return static_cast<LayoutResult&>(node);
  }
  auto [it, inserted] = results->try_emplace(&node);
  if (inserted) {
    it->second = LayoutResult{};
  }
  return it->second;
}

const LayoutResult& LayoutContext::read(const LayoutNode& node) const {
  if (results == nullptr) {
    return static_cast<const LayoutResult&>(node);
  }
  auto it = results->find(&node);
  if (it == results->end()) {
    LOGE("LayoutContext: read a node that was not measured in this pass.");
    static const LayoutResult empty = {};
    return empty;
  }
  return it->second;
}

LayoutResult& ResultOf(LayoutContext* context, LayoutNode& node) {
  return context != nullptr ? context->result(node) : static_cast<LayoutResult&>(node);
}

const LayoutResult& ReadResult(LayoutContext* context, const LayoutNode& node) {
  return context != nullptr ? context->read(node) : static_cast<const LayoutResult&>(node);
}

TextOutput LayoutContext::textOutput(Text& node) {
  if (textResults == nullptr) {
    return {node.textBounds, node.textScale, node.glyphData->layoutRuns, nullptr};
  }
  auto& entry = (*textResults)[&node];
  entry.valid = true;
  return {entry.textBounds, entry.textScale, entry.layoutRuns, &entry};
}

const Rect& LayoutContext::readTextBounds(const Text& node) const {
  if (textResults == nullptr) {
    return node.textBounds;
  }
  auto it = textResults->find(&node);
  if (it != textResults->end()) {
    return it->second.textBounds;
  }
  return node.textBounds;
}

float LayoutContext::readTextScale(const Text& node) const {
  if (textResults == nullptr) {
    return node.textScale;
  }
  auto it = textResults->find(&node);
  if (it != textResults->end()) {
    return it->second.textScale;
  }
  return node.textScale;
}

const TextResult* LayoutContext::readTextResult(const Text* node) const {
  if (textResults == nullptr || node == nullptr) {
    return nullptr;
  }
  auto it = textResults->find(node);
  return it != textResults->end() && it->second.valid ? &it->second : nullptr;
}

std::vector<TextElement> LayoutContext::makeTextElements(const std::vector<Text*>& nodes) const {
  std::vector<TextElement> elements = {};
  elements.reserve(nodes.size());
  for (auto* node : nodes) {
    TextGlyphParams glyph = MakeGlyphParams(node);
    if (binding != nullptr) {
      binding->effectiveGlyph(node, &glyph);
    }
    elements.push_back({node, std::move(glyph)});
  }
  return elements;
}

void LayoutContext::layoutLayers(const std::vector<Layer*>& layers, float containerW,
                                 float containerH) {
  subtreeFlowWrap.clear();
  wrapSolveInputs.clear();
  wrapContentSizes.clear();
  wrapNaturalCrossCache.clear();
  for (auto* layer : layers) {
    static_cast<LayoutNode*>(layer)->updateSize(this);
  }
  std::vector<LayoutNode*> nodes(layers.begin(), layers.end());
  LayoutNode::PerformConstraintLayout(nodes, containerW, containerH, {}, this);
}

std::shared_ptr<tgfx::Typeface> LayoutContext::findTypeface(const std::string& fontFamily,
                                                            const std::string& fontStyle) {
  if (fontConfig == nullptr) {
    if (!fontFamily.empty()) {
      return ResolveCachedLayoutTypeface(systemTypefaceCache, fontFamily, fontStyle);
    }
    return nullptr;
  }

  // Stage 1: Exact match in registered typefaces
  if (!fontFamily.empty()) {
    FontConfig::Data::FontKey key = {};
    key.family = fontFamily;
    key.style = fontStyle.empty() ? "Regular" : fontStyle;
    auto it = fontConfig->data->registeredTypefaces.find(key);
    if (it != fontConfig->data->registeredTypefaces.end()) {
      return it->second.getTypeface();
    }

    // Stage 2: Family-name match in registered typefaces (prefer Regular style)
    std::shared_ptr<tgfx::Typeface> bestTypeface = nullptr;
    int bestPriority = 4;
    std::string bestStyle = {};
    for (auto& pair : fontConfig->data->registeredTypefaces) {
      if (pair.first.family != fontFamily) {
        continue;
      }
      int priority = StylePriority(pair.first.style);
      bool preferred = (bestTypeface == nullptr) || (priority < bestPriority) ||
                       (priority == bestPriority && pair.first.style < bestStyle);
      if (preferred) {
        bestTypeface = pair.second.getTypeface();
        bestPriority = priority;
        bestStyle = pair.first.style;
      }
    }
    if (bestTypeface != nullptr) {
      return bestTypeface;
    }
  }

  // Stage 3: Family-name match in user fallback typefaces
  if (!fontFamily.empty()) {
    for (auto& holder : fontConfig->data->fallbackTypefaces) {
      if (holder.getFontFamily() == fontFamily) {
        return holder.getTypeface();
      }
    }
  }

#ifdef PAG_BUILD_FOR_WEB
  // Stage 4: On web, prefer the first registered fallback typeface over browser fonts.
  if (!fontConfig->data->fallbackTypefaces.empty()) {
    return fontConfig->data->fallbackTypefaces.front().getTypeface();
  }
#endif

  // Stage 5: System font lookup, including another available style when the requested one is
  // absent from the family.
  if (!fontFamily.empty()) {
    auto typeface = ResolveCachedLayoutTypeface(systemTypefaceCache, fontFamily, fontStyle);
    if (typeface != nullptr) {
      return typeface;
    }
  }

  // Stage 6: Family-name match in system fallback typefaces
  if (!fontFamily.empty()) {
    ensureSystemFallbacks();
    for (auto& holder : systemFallbacks) {
      if (holder.getFontFamily() == fontFamily) {
        return holder.getTypeface();
      }
    }
  }

  return nullptr;
}

std::shared_ptr<tgfx::Typeface> LayoutContext::fallbackTypeface(
    int32_t codepoint, const tgfx::Typeface* primaryTypeface) {
  if (fontConfig != nullptr) {
    // Search user-registered fallback fonts first.
    for (auto& holder : fontConfig->data->fallbackTypefaces) {
      auto typeface = holder.getTypeface();
      if (typeface == nullptr || typeface.get() == primaryTypeface) {
        continue;
      }
      if (typeface->getGlyphID(codepoint) != 0) {
        return typeface;
      }
    }
  }
  // Search system fallback fonts.
  ensureSystemFallbacks();
  for (auto& holder : systemFallbacks) {
    auto typeface = holder.getTypeface();
    if (typeface == nullptr || typeface.get() == primaryTypeface) {
      continue;
    }
    if (typeface->getGlyphID(codepoint) != 0) {
      return typeface;
    }
  }
  return nullptr;
}

void LayoutContext::ensureSystemFallbacks() {
  if (systemFallbacksLoaded) {
    return;
  }
  systemFallbacksLoaded = true;
  auto locations = SystemFonts::FallbackTypefaces();
  for (auto& loc : locations) {
    systemFallbacks.emplace_back(loc.path, loc.ttcIndex, loc.fontFamily, loc.fontStyle);
  }
}

}  // namespace pagx
