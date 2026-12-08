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

#include "pagx/html/animation/HTMLAnimationDomBundles.h"
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/html/animation/HTMLAnimationDocumentIndex.h"
#include "pagx/html/animation/HTMLAnimationMixedLayout.h"
#include "pagx/html/animation/HTMLAnimationTargets.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LayerFilter.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextModifier.h"

namespace pagx {
namespace html_animation {

namespace {

// The geometry node owns the tag its rule rewrites. A RoundCorner only points at that tag and renders
// none of its own, so it must never become the bundle's host - not even when its object is authored
// first, which used to leave the rule driven by a modifier.
void PreferGeometryPrimaryHost(DomTargetBundle& bundle, const Node* host) {
  if (bundle.primaryHost == nullptr || bundle.primaryHost->nodeType() == NodeType::RoundCorner) {
    bundle.primaryHost = host;
  }
}

// The Text a target belongs to: the Text itself, or the Text whose modifier / selector it is. Only
// such a target can carry a layout channel, and only the animations driving one lose their pose.
const Text* TextOfTarget(HTMLWriterContext& ctx, const Node* targetNode) {
  if (targetNode == nullptr) {
    return nullptr;
  }
  if (targetNode->nodeType() == NodeType::Text) {
    return static_cast<const Text*>(targetNode);
  }
  for (const auto& glyph : ctx.animation.rangeSelectorGlyphs) {
    if (glyph.modifier == targetNode || glyph.selector == targetNode) {
      return glyph.ownerText;
    }
  }
  return nullptr;
}

// The animation that contributed this object. A merged mount collects objects from several
// animations, and a failure belongs to exactly one of them.
const Animation* SourceAnimationOf(
    const std::unordered_map<const AnimationObject*, const Animation*>& objectSources,
    const Animation* fallback, const AnimationObject* obj) {
  auto it = objectSources.find(obj);
  return it != objectSources.end() && it->second != nullptr ? it->second : fallback;
}

bool AnimatesLayoutChannel(const AnimationObject* obj) {
  for (const auto* ch : obj->channels) {
    if (ch != nullptr && (ch->name == "fontSize" || ch->name == "letterSpacing")) {
      return true;
    }
  }
  return false;
}

// Keeps the first bundle that already carries `domId`: the tag keeps the host and the objects that
// reached it first, which is the order the bundles were built in.
bool FindMatchingBundle(const std::vector<DomTargetBundle>& merged, const std::string& domId,
                        size_t& outIndex) {
  for (size_t index = 0; index < merged.size(); ++index) {
    if (!merged[index].domId.empty() && merged[index].domId == domId) {
      outIndex = index;
      return true;
    }
  }
  return false;
}

// True when the object's channels fit the composed glyph route, or when no composed glyph targets
// it at all. Answered before any object of the same contribution reaches a bundle.
bool ComposedChannelsSupported(HTMLWriterContext& ctx, const AnimationObject* obj,
                               const Node* targetNode) {
  for (const auto& glyph : ctx.animation.rangeSelectorGlyphs) {
    if (!glyph.composed || (glyph.ownerText != targetNode && glyph.modifier != targetNode &&
                            glyph.selector != targetNode)) {
      continue;
    }
    return MixedObjectSupported(obj, targetNode);
  }
  return true;
}

// Appends the bundles a composed glyph's fan-out needs, and reports through `composedTarget` that a
// composed bundle was added. Whether this animation can drive the Text at all is decided by the
// caller's first pass, so an object that passes here always has a surviving contribution.
void AppendGlyphBundles(HTMLWriterContext& ctx, const AnimationObject* obj, const Node* targetNode,
                        std::vector<DomTargetBundle>& bundles, bool& composedTarget) {
  for (size_t index = 0; index < ctx.animation.rangeSelectorGlyphs.size(); ++index) {
    const auto& glyph = ctx.animation.rangeSelectorGlyphs[index];
    if (!glyph.composed || (glyph.ownerText != targetNode && glyph.modifier != targetNode &&
                            glyph.selector != targetNode)) {
      continue;
    }
    DomTargetBundle glyphBundle;
    glyphBundle.domId = glyph.id;
    glyphBundle.primaryHost = glyph.ownerText;
    glyphBundle.objects.push_back(obj);
    glyphBundle.rangeGlyphIndex = static_cast<int>(index);
    glyphBundle.composedGlyph = true;
    glyphBundle.glyphScope = glyph.scope;
    bundles.push_back(std::move(glyphBundle));
    composedTarget = true;
  }
}

void AppendModifierGlyphBundles(HTMLWriterContext& ctx, const AnimationObject* obj,
                                const Node* targetNode, std::vector<DomTargetBundle>& bundles) {
  const auto& glyphs = ctx.animation.rangeSelectorGlyphs;
  for (size_t index = 0; index < glyphs.size(); ++index) {
    if (glyphs[index].composed || glyphs[index].modifier != targetNode ||
        !glyphs[index].fromModifier) {
      continue;
    }
    DomTargetBundle glyphBundle;
    glyphBundle.domId = glyphs[index].id;
    glyphBundle.primaryHost = targetNode;
    glyphBundle.objects.push_back(obj);
    glyphBundle.rangeGlyphIndex = static_cast<int>(index);
    bundles.push_back(std::move(glyphBundle));
  }
}

void AppendSelectorGlyphBundles(HTMLWriterContext& ctx, const AnimationObject* obj,
                                const Node* targetNode, std::vector<DomTargetBundle>& bundles) {
  const auto& glyphs = ctx.animation.rangeSelectorGlyphs;
  for (size_t index = 0; index < glyphs.size(); ++index) {
    if (glyphs[index].composed || glyphs[index].selector != targetNode) {
      continue;
    }
    DomTargetBundle glyphBundle;
    glyphBundle.domId = glyphs[index].id;
    glyphBundle.primaryHost = targetNode;
    glyphBundle.objects.push_back(obj);
    glyphBundle.rangeGlyphIndex = static_cast<int>(index);
    bundles.push_back(std::move(glyphBundle));
  }
}

void AppendRepeaterBundles(HTMLWriterContext& ctx, const AnimationObject* obj,
                           const Node* targetNode, size_t mountScope,
                           std::vector<DomTargetBundle>& bundles) {
  for (const auto& copy : ctx.animation.repeaterCopies) {
    // Only the copies this mount rendered: the same source Repeater paints one set per mount, and a
    // copy id is unique per mount, so a foreign one would drive another instance.
    if (copy.repeater != targetNode || copy.scope != mountScope) {
      continue;
    }
    DomTargetBundle copyBundle;
    copyBundle.domId = copy.id;
    copyBundle.primaryHost = targetNode;
    copyBundle.objects.push_back(obj);
    copyBundle.repeaterIndex = copy.index;
    copyBundle.repeaterApplyDecay =
        ctx.animation.repeaterDecays.count(static_cast<const Repeater*>(targetNode)) > 0;
    bundles.push_back(std::move(copyBundle));
  }
}

// Appends the bundle of a target whose rule lives on an element tag the writer already emitted:
// a shadow style's own div, a gradient stop, the gradient element, a flooding filter's <feFlood>, or
// a text's own tag. Returns false when no such tag exists, so the caller falls back to the general
// host resolution.
bool AppendDirectTagBundle(HTMLWriterContext& ctx, const AnimationObject* obj,
                           const Node* targetNode, std::vector<DomTargetBundle>& bundles) {
  const auto nType = targetNode->nodeType();
  if (nType == NodeType::DropShadowStyle) {
    auto idIt = ctx.animation.elementIds.find(targetNode);
    auto boxIt = ctx.animation.shadowBoxes.find(targetNode);
    if (idIt != ctx.animation.elementIds.end() && boxIt != ctx.animation.shadowBoxes.end()) {
      DomTargetBundle shadowBundle;
      shadowBundle.domId = idIt->second;
      shadowBundle.primaryHost = targetNode;
      shadowBundle.objects.push_back(obj);
      shadowBundle.hasShadowBox = true;
      shadowBundle.shadowBox = boxIt->second;
      bundles.push_back(std::move(shadowBundle));
      return true;
    }
  }
  if (nType == NodeType::ColorStop) {
    auto idIt = ctx.animation.elementIds.find(targetNode);
    if (idIt != ctx.animation.elementIds.end()) {
      DomTargetBundle stopBundle;
      stopBundle.domId = idIt->second;
      stopBundle.primaryHost = targetNode;
      stopBundle.objects.push_back(obj);
      bundles.push_back(std::move(stopBundle));
      return true;
    }
  }
  if (nType == NodeType::LinearGradient || nType == NodeType::RadialGradient ||
      nType == NodeType::ConicGradient || nType == NodeType::DiamondGradient) {
    auto idIt = ctx.animation.elementIds.find(targetNode);
    if (idIt != ctx.animation.elementIds.end()) {
      DomTargetBundle gradientBundle;
      gradientBundle.domId = idIt->second;
      gradientBundle.primaryHost = targetNode;
      gradientBundle.objects.push_back(obj);
      bundles.push_back(std::move(gradientBundle));
      return true;
    }
  }
  if (nType == NodeType::InnerShadowFilter || nType == NodeType::BlendFilter ||
      nType == NodeType::InnerShadowStyle) {
    auto idIt = ctx.animation.elementIds.find(targetNode);
    if (idIt != ctx.animation.elementIds.end()) {
      DomTargetBundle floodBundle;
      floodBundle.domId = idIt->second;
      floodBundle.primaryHost = targetNode;
      floodBundle.objects.push_back(obj);
      bundles.push_back(std::move(floodBundle));
      return true;
    }
  }
  if (nType == NodeType::Text) {
    auto originIt = ctx.animation.textOrigins.find(targetNode);
    if (originIt != ctx.animation.textOrigins.end()) {
      DomTargetBundle textBundle;
      textBundle.domId = targetNode->id;
      textBundle.primaryHost = targetNode;
      textBundle.objects.push_back(obj);
      textBundle.hasTextOrigin = true;
      textBundle.textOriginX = originIt->second.first;
      textBundle.textOriginY = originIt->second.second;
      bundles.push_back(std::move(textBundle));
      return true;
    }
  }
  return false;
}

// Resolves the tag a target's rule rewrites and the host whose element the rule styles. Returns false
// when the target drives no tag of its own.
bool ResolveObjectHost(HTMLWriterContext& ctx, const Node* targetNode,
                       const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
                       const std::unordered_map<const LayerFilter*, const Layer*>& filterToLayer,
                       const std::unordered_map<const Path*, Layer*>& maskPathToLayer,
                       DomTargetBundle& bundle) {
  bundle.primaryHost = targetNode;
  const auto nType = targetNode->nodeType();
  if (nType == NodeType::Layer) {
    bundle.domId = targetNode->id;
  } else if (nType == NodeType::Group || nType == NodeType::TextBox || nType == NodeType::Text ||
             nType == NodeType::Fill || nType == NodeType::Stroke || nType == NodeType::Rectangle ||
             nType == NodeType::Ellipse || nType == NodeType::Polystar) {
    auto it = ctx.animation.elementIds.find(targetNode);
    if (it != ctx.animation.elementIds.end()) {
      bundle.domId = it->second;
    }
  } else if (nType == NodeType::SolidColor) {
    auto sIt = solidToPainter.find(static_cast<const SolidColor*>(targetNode));
    if (sIt != solidToPainter.end() && sIt->second != nullptr) {
      bundle.primaryHost = sIt->second;
      auto idIt = ctx.animation.elementIds.find(bundle.primaryHost);
      if (idIt != ctx.animation.elementIds.end()) {
        bundle.domId = idIt->second;
      }
    }
  } else if (nType == NodeType::TrimPath || nType == NodeType::RoundCorner) {
    auto idIt = ctx.animation.elementIds.find(targetNode);
    if (idIt != ctx.animation.elementIds.end()) {
      bundle.domId = idIt->second;
    }
  } else if (nType == NodeType::BlurFilter || nType == NodeType::DropShadowFilter) {
    auto fIt = filterToLayer.find(static_cast<const LayerFilter*>(targetNode));
    if (fIt != filterToLayer.end() && fIt->second != nullptr) {
      bundle.primaryHost = fIt->second;
      bundle.domId = bundle.primaryHost->id;
    }
  } else if (nType == NodeType::Path) {
    auto* pathNode = static_cast<const Path*>(targetNode);
    auto mIt = maskPathToLayer.find(pathNode);
    if (mIt != maskPathToLayer.end() && mIt->second != nullptr) {
      if (MaskPathHasOwnTag(mIt->second)) {
        // A coverage mask paints inside the masked element's inline <mask> on a tag of its own.
        // Keying that tag's bundle by the masked layer merged the layer's alpha / position /
        // filter channels into the mask rule, which only rewrites `d` and dropped them.
        bundle.maskPath = pathNode;
        auto idIt = ctx.animation.elementIds.find(pathNode);
        if (idIt != ctx.animation.elementIds.end()) {
          bundle.domId = idIt->second;
        }
      } else {
        // A contour mask is a clip outline, so its animated geometry lands on the masked element.
        bundle.maskPathAsClip = true;
        bundle.primaryHost = mIt->second;
        bundle.domId = bundle.primaryHost->id;
      }
    } else {
      auto idIt = ctx.animation.elementIds.find(pathNode);
      if (idIt != ctx.animation.elementIds.end()) {
        bundle.domId = idIt->second;
      }
    }
  }
  return !bundle.domId.empty();
}

void AppendOrMergeBundle(std::vector<DomTargetBundle>& bundles,
                         std::unordered_map<std::string, size_t>& bundleIndex,
                         HTMLWriterContext& ctx, const AnimationObject* obj,
                         DomTargetBundle bundle) {
  auto bIt = bundleIndex.find(bundle.domId);
  if (bIt == bundleIndex.end()) {
    bundleIndex[bundle.domId] = bundles.size();
    if (bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::Layer) {
      auto residualIt = ctx.animation.residualFilterIds.find(bundle.primaryHost);
      if (residualIt != ctx.animation.residualFilterIds.end()) {
        bundle.residualFilterId = residualIt->second;
      }
    }
    bundle.objects.push_back(obj);
    bundles.push_back(std::move(bundle));
    return;
  }
  DomTargetBundle& existing = bundles[bIt->second];
  existing.objects.push_back(obj);
  PreferGeometryPrimaryHost(existing, bundle.primaryHost);
  if (existing.residualFilterId.empty() && bundle.primaryHost != nullptr &&
      bundle.primaryHost->nodeType() == NodeType::Layer) {
    auto residualIt = ctx.animation.residualFilterIds.find(bundle.primaryHost);
    if (residualIt != ctx.animation.residualFilterIds.end()) {
      existing.residualFilterId = residualIt->second;
    }
  }
}

}  // namespace

std::vector<DomTargetBundle> GroupObjectsIntoDomBundles(
    PAGXDocument& doc, const Animation* anim, HTMLWriterContext& ctx,
    const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
    const std::unordered_map<const LayerFilter*, const Layer*>& filterToLayer,
    const std::unordered_map<const Path*, Layer*>& maskPathToLayer, size_t mountScope,
    const std::vector<AnimationObject*>* objectsOverride,
    const std::unordered_map<const AnimationObject*, const Animation*>& objectSources,
    std::unordered_set<const Animation*>& liveSources) {
  std::vector<DomTargetBundle> bundles;
  std::unordered_map<std::string, size_t> bundleIndex;
  std::set<std::pair<const Animation*, const Text*>> failedContributions = {};

  const auto& sourceObjects = objectsOverride != nullptr ? *objectsOverride : anim->objects;

  // First pass: decide which (animation, Text) contributions cannot be expressed, before any of
  // their objects reach a bundle. Deciding while building would keep whichever objects came first,
  // which is the partial animation this pass exists to prevent.
  for (auto* obj : sourceObjects) {
    if (obj == nullptr || obj->channels.empty()) {
      continue;
    }
    Node* targetNode = ResolveTargetNode(doc, obj->target);
    if (targetNode == nullptr) {
      continue;
    }
    const Animation* source = SourceAnimationOf(objectSources, anim, obj);
    const Text* layoutOwner = TextOfTarget(ctx, targetNode);
    if (layoutOwner == nullptr) {
      continue;
    }
    const auto contribution = std::make_pair(source, layoutOwner);
    if (failedContributions.count(contribution) > 0) {
      continue;
    }
    auto unsupported = ctx.animation.unsupportedLayoutTexts.find(layoutOwner);
    if (unsupported != ctx.animation.unsupportedLayoutTexts.end() && AnimatesLayoutChannel(obj)) {
      failedContributions.insert(contribution);
      ReportSkippedAnimationTarget(ctx, *source, *layoutOwner, unsupported->second);
      continue;
    }
    if (!ComposedChannelsSupported(ctx, obj, targetNode)) {
      failedContributions.insert(contribution);
      ReportSkippedAnimationTarget(ctx, *source, *layoutOwner,
                                   "mixed text animation has unsupported or unordered channels");
    }
  }

  // Second pass: build bundles from the objects that survived. A Text whose layout channels the
  // composed route cannot carry keeps the animations that do not drive them.
  for (auto* obj : sourceObjects) {
    if (obj == nullptr || obj->channels.empty()) {
      continue;
    }
    Node* targetNode = ResolveTargetNode(doc, obj->target);
    if (targetNode == nullptr) {
      continue;
    }
    const Animation* source = SourceAnimationOf(objectSources, anim, obj);
    const Text* layoutOwner = TextOfTarget(ctx, targetNode);
    if (layoutOwner != nullptr && failedContributions.count({source, layoutOwner}) > 0) {
      continue;
    }
    liveSources.insert(source);
    const auto nType = targetNode->nodeType();
    bool composedTarget = false;
    AppendGlyphBundles(ctx, obj, targetNode, bundles, composedTarget);
    if (composedTarget && nType == NodeType::Text) {
      continue;
    }
    if (AppendDirectTagBundle(ctx, obj, targetNode, bundles)) {
      continue;
    }
    if (nType == NodeType::TextModifier) {
      AppendModifierGlyphBundles(ctx, obj, targetNode, bundles);
      continue;
    }
    if (nType == NodeType::RangeSelector) {
      AppendSelectorGlyphBundles(ctx, obj, targetNode, bundles);
      continue;
    }
    if (nType == NodeType::Repeater) {
      AppendRepeaterBundles(ctx, obj, targetNode, mountScope, bundles);
      continue;
    }
    DomTargetBundle bundle;
    if (!ResolveObjectHost(ctx, targetNode, solidToPainter, filterToLayer, maskPathToLayer,
                           bundle)) {
      continue;
    }
    AppendOrMergeBundle(bundles, bundleIndex, ctx, obj, std::move(bundle));
  }
  return bundles;
}

// Two targets can share one DOM tag: a RoundCorner points its animation at the shape it rounds, so
// the shape's own geometry channels arrive as a second bundle with the same id. Merging them keeps
// one channel set per tag, which is what lets the geometry emitter rebuild `d` from both the shape
// channels and the modifier.
void MergeBundlesByDomId(std::vector<DomTargetBundle>& bundles) {
  std::vector<DomTargetBundle> merged;
  for (auto& bundle : bundles) {
    size_t sameIndex = 0;
    if (!FindMatchingBundle(merged, bundle.domId, sameIndex)) {
      merged.push_back(std::move(bundle));
      continue;
    }
    DomTargetBundle& same = merged[sameIndex];
    same.objects.insert(same.objects.end(), bundle.objects.begin(), bundle.objects.end());
    PreferGeometryPrimaryHost(same, bundle.primaryHost);
  }
  bundles = std::move(merged);
}

}  // namespace html_animation
}  // namespace pagx
