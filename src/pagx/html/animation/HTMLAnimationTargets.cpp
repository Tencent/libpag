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

#include "pagx/html/animation/HTMLAnimationTargets.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include "base/utils/MathUtil.h"
#include "pagx/PAGXDocument.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelRoles.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Element.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "pagx/utils/FrameRate.h"

namespace pagx {
namespace html_animation {

std::string GenerateUnusedNodeId(const PAGXDocument& doc, HTMLWriterContext& ctx,
                                 const std::string& prefix) {
  std::string id = ctx.nextId(prefix);
  while (doc.findNode(id) != nullptr) {
    id = ctx.nextId(prefix);
  }
  return id;
}

std::string TargetDomId(const Node* node, const std::string& target, PAGXDocument& doc,
                        HTMLWriterContext& ctx, const char* prefix) {
  if (node != nullptr && !node->id.empty()) {
    return node->id;
  }
  std::string stripped = StripAtPrefix(target);
  if (!stripped.empty()) {
    return stripped;
  }
  return GenerateUnusedNodeId(doc, ctx, prefix);
}

Node* ResolveTargetNode(PAGXDocument& doc, const std::string& target) {
  if (target.empty()) {
    return nullptr;
  }
  auto* node = doc.findNode(target);
  if (node != nullptr) {
    return node;
  }
  std::string stripped = StripAtPrefix(target);
  if (stripped != target) {
    return doc.findNode(stripped);
  }
  return nullptr;
}

std::string EnsureNodeId(TargetResolver& resolver, const Node* node, const char* prefix) {
  if (node == nullptr) {
    return {};
  }
  if (!node->id.empty()) {
    return node->id;
  }
  // The session writes the id and restores it on destruction, so it needs the mutable node the
  // document owns; the index only ever hands out const pointers to those same objects.
  auto* mutableNode = const_cast<Node*>(node);
  resolver.restoredIds.emplace_back(mutableNode, mutableNode->id);
  mutableNode->id = GenerateUnusedNodeId(resolver.doc, resolver.ctx, prefix);
  return mutableNode->id;
}

namespace {

// The peak copy count a `copies` channel reaches. A Bezier or spring easing may overshoot past both
// endpoints, so the peak can sit inside a segment: the curve is sampled instead of trusting only
// the keys, or the DOM runs out of copies mid-playback.
int MaxRepeaterCopies(const Channel* channel, const Repeater* repeater, const Animation* anim) {
  float maxCopies = std::isfinite(repeater->copies) ? repeater->copies : 0.0f;
  const auto& copiesKeys = static_cast<const TypedChannel<float>*>(channel)->keyframes;
  for (const auto& key : copiesKeys) {
    if (std::isfinite(key.value)) {
      maxCopies = std::max(maxCopies, key.value);
    }
  }
  constexpr int COPIES_SAMPLES = 32;
  for (size_t k = 0; k + 1 < copiesKeys.size(); ++k) {
    if (copiesKeys[k].interpolation != KeyframeInterpolationType::Bezier) {
      continue;
    }
    // Same rule as the stop emitter: a segment reads its own two keys' handles. The
    // borrowed-fallback this used to copy was removed, and duplicating it here would bound the
    // copies with a different curve than the one that plays.
    Point out = copiesKeys[k].bezierOut;
    Point in = copiesKeys[k + 1].bezierIn;
    if (FloatNearlyZero(out.x) && FloatNearlyZero(out.y) && FloatNearlyZero(in.x) &&
        FloatNearlyZero(in.y)) {
      continue;
    }
    float v0 = copiesKeys[k].value;
    float v1 = copiesKeys[k + 1].value;
    for (int sample = 1; sample < COPIES_SAMPLES; ++sample) {
      double u = static_cast<double>(sample) / COPIES_SAMPLES;
      double eased = CubicBezierEase(out.x, out.y, in.x, in.y, u);
      auto sampled = static_cast<float>(v0 + (v1 - v0) * eased);
      if (std::isfinite(sampled)) {
        maxCopies = std::max(maxCopies, sampled);
      }
    }
  }
  if (anim == nullptr || copiesKeys.empty() || anim->duration <= 0) {
    return static_cast<int>(std::ceil(std::max(maxCopies, 0.0f)));
  }
  ChannelTimingExtraction extracted = {};
  ExtractChannelTimesAndEasing(channel, extracted);
  const Frame duration = anim->duration;
  const float frameRate = NormalizeFrameRate(anim->frameRate);
  const bool suppressAtEnd = anim->loop == LoopMode::Once;
  constexpr int MAX_SPRING_SAMPLES = 4096;
  for (const auto& entry : extracted.springSegments) {
    const SpringSegmentRange& range = entry.second;
    const Frame rangeEnd = range.extendToWindowEnd ? duration : std::min(range.end, duration);
    const Frame start = std::max<Frame>(entry.first, 0);
    const Frame end = std::min(rangeEnd, duration);
    if (end < start) {
      continue;
    }
    Frame activeEnd = SpringActiveEndFrame(range, entry.first, end, frameRate);
    activeEnd = std::clamp(activeEnd, entry.first, end);
    if (activeEnd < start) {
      activeEnd = start;
    }
    const double span = static_cast<double>(activeEnd - start);
    int sampleCount = static_cast<int>(std::ceil(span * 4.0));
    if (sampleCount < 1) {
      sampleCount = 1;
    }
    if (sampleCount > MAX_SPRING_SAMPLES) {
      sampleCount = MAX_SPRING_SAMPLES;
    }
    for (int index = 0; index <= sampleCount; ++index) {
      const double position = static_cast<double>(start) +
                              span * static_cast<double>(index) / static_cast<double>(sampleCount);
      const bool includeTail = !(suppressAtEnd && position >= static_cast<double>(duration));
      const float sampled =
          EvaluateKeyframeSequence<float>(copiesKeys, position, false, frameRate, includeTail);
      if (std::isfinite(sampled)) {
        maxCopies = std::max(maxCopies, sampled);
      }
    }
  }
  return static_cast<int>(std::ceil(std::max(maxCopies, 0.0f)));
}

void PrepareLayerTarget(TargetResolver& resolver, Node* targetNode, const AnimationObject* obj) {
  auto nType = targetNode->nodeType();
  if (nType == NodeType::Layer) {
    auto* layer = static_cast<Layer*>(targetNode);
    resolver.ctx.animation.elementIds[layer] = EnsureNodeId(resolver, layer, "animL");
    for (auto* ch : obj->channels) {
      if (ch == nullptr) {
        continue;
      }
      auto role = LookupChannelRole(nType, ch->name);
      // A pose channel makes the frame emit a full transform list that also carries the authored
      // x/y, so the tag drops its left/top. A pure x/y or matrix animation keeps the previous split
      // (left/top plus a delta translate), so those roles are excluded.
      if (role == TargetChannelRole::Rotation || role == TargetChannelRole::ScaleX ||
          role == TargetChannelRole::ScaleY || role == TargetChannelRole::LayerSkewX ||
          role == TargetChannelRole::LayerSkewY || role == TargetChannelRole::AnchorX ||
          role == TargetChannelRole::AnchorY || role == TargetChannelRole::AnchorZ ||
          role == TargetChannelRole::LayerRotationX || role == TargetChannelRole::LayerRotationY ||
          role == TargetChannelRole::LayerZ || role == TargetChannelRole::LayerPerspective ||
          role == TargetChannelRole::LayerMatrix3D) {
        resolver.ctx.animation.poseDrivenLayers.insert(layer);
      }
      if (role == TargetChannelRole::LayerMatrix) {
        // The runtime lets a matrix channel own the translation, so the tag must not carry the
        // layer's x/y as well; see LayerPositionForCSS.
        resolver.ctx.animation.matrixDrivenLayers.insert(layer);
      }
      if (role == TargetChannelRole::LayerVisibility && ch->valueType() == ChannelValueType::Bool) {
        resolver.ctx.animation.visibleLayers.insert(layer);
      }
      if (role == TargetChannelRole::Opacity && !layer->groupOpacity) {
        // The authored `groupOpacity` is left alone: flipping it to true turned per-child alpha into
        // one layer-wide opacity, which composites overlapping children differently from the runtime
        // (0.5 over 0.5 instead of 0.75 in the overlap). The alpha animation is written to the
        // layer's own box either way; distributing it to the paint hosts is the follow-up this flag
        // records.
        resolver.ctx.animation.groupedAlphaLayers.insert(layer);
      }
    }
    return;
  }
  if (nType == NodeType::BlurFilter || nType == NodeType::DropShadowFilter) {
    auto* filter = static_cast<const LayerFilter*>(targetNode);
    auto it = resolver.filterToLayer.find(filter);
    if (it != resolver.filterToLayer.end() && it->second != nullptr) {
      EnsureNodeId(resolver, it->second, "animF");
    }
    return;
  }
  // The filter def is written while the body is emitted, so decide the id here, before it; the def
  // emitter picks it up from this map.
  for (auto* ch : obj->channels) {
    if (ch != nullptr &&
        LookupChannelRole(nType, ch->name) == TargetChannelRole::FilterFloodColor) {
      std::string floodId = GenerateUnusedNodeId(resolver.doc, resolver.ctx, "flood");
      resolver.ctx.animation.filterFloodIds[targetNode] = floodId;
      resolver.ctx.animation.elementIds[targetNode] = floodId;
    }
  }
}

void PreparePaintTarget(TargetResolver& resolver, Node* targetNode, const AnimationObject* obj) {
  auto nType = targetNode->nodeType();
  if (nType == NodeType::SolidColor) {
    auto* solid = static_cast<const SolidColor*>(targetNode);
    auto it = resolver.solidToPainter.find(solid);
    if (it != resolver.solidToPainter.end() && it->second != nullptr) {
      resolver.ctx.animation.elementIds[it->second] =
          TargetDomId(solid, obj->target, resolver.doc, resolver.ctx, "animC");
    }
    return;
  }
  if (nType == NodeType::Fill || nType == NodeType::Stroke) {
    resolver.ctx.animation.elementIds[targetNode] =
        TargetDomId(targetNode, obj->target, resolver.doc, resolver.ctx, "animP");
    return;
  }
  if (nType == NodeType::ColorStop) {
    for (auto* channel : obj->channels) {
      if (channel != nullptr &&
          LookupChannelRole(nType, channel->name) == TargetChannelRole::StopColor) {
        std::string id = GenerateUnusedNodeId(resolver.doc, resolver.ctx, "stopAnim");
        resolver.ctx.animation.colorStopIds[targetNode] = id;
        resolver.ctx.animation.elementIds[targetNode] = id;
      }
    }
    return;
  }
  if (nType == NodeType::LinearGradient || nType == NodeType::RadialGradient ||
      nType == NodeType::ConicGradient || nType == NodeType::DiamondGradient) {
    bool hasGradientChannel = false;
    for (auto* channel : obj->channels) {
      auto role =
          channel != nullptr ? LookupChannelRole(nType, channel->name) : TargetChannelRole::Unknown;
      if (role != TargetChannelRole::Unknown) {
        hasGradientChannel = true;
        break;
      }
    }
    if (hasGradientChannel) {
      // The gradient element is written while the body is emitted, so the id has to exist by then;
      // the def emitter picks it up from this map.
      std::string id = GenerateUnusedNodeId(resolver.doc, resolver.ctx, "gradAnim");
      resolver.ctx.animation.gradientIds[targetNode] = id;
      resolver.ctx.animation.elementIds[targetNode] = id;
    }
    return;
  }
  if (nType == NodeType::InnerShadowStyle) {
    for (auto* channel : obj->channels) {
      if (channel != nullptr &&
          LookupChannelRole(nType, channel->name) == TargetChannelRole::FilterFloodColor) {
        std::string floodId = GenerateUnusedNodeId(resolver.doc, resolver.ctx, "flood");
        resolver.ctx.animation.filterFloodIds[targetNode] = floodId;
        resolver.ctx.animation.elementIds[targetNode] = floodId;
      }
    }
    return;
  }
  for (auto* channel : obj->channels) {
    auto role =
        channel != nullptr ? LookupChannelRole(nType, channel->name) : TargetChannelRole::Unknown;
    if (role == TargetChannelRole::ShadowOffsetX || role == TargetChannelRole::ShadowOffsetY ||
        role == TargetChannelRole::ShadowColor || role == TargetChannelRole::ShadowSpread) {
      std::string id = GenerateUnusedNodeId(resolver.doc, resolver.ctx, "shadow");
      resolver.ctx.animation.shadowStyleIds[targetNode] = id;
      resolver.ctx.animation.elementIds[targetNode] = id;
      break;
    }
  }
}

void PrepareGeometryTarget(TargetResolver& resolver, Node* targetNode, const AnimationObject* obj) {
  auto nType = targetNode->nodeType();
  if (nType == NodeType::Rectangle || nType == NodeType::Ellipse || nType == NodeType::Polystar) {
    bool hasGeometryChannel = false;
    for (auto* channel : obj->channels) {
      if (channel == nullptr) {
        continue;
      }
      auto role = LookupChannelRole(nType, channel->name);
      if (role != TargetChannelRole::Unknown) {
        hasGeometryChannel = true;
      }
      if (nType == NodeType::Rectangle && (role == TargetChannelRole::RectangleRoundness ||
                                           role == TargetChannelRole::RectangleTopLeftRadius ||
                                           role == TargetChannelRole::RectangleTopRightRadius ||
                                           role == TargetChannelRole::RectangleBottomRightRadius ||
                                           role == TargetChannelRole::RectangleBottomLeftRadius)) {
        resolver.ctx.animation.radiusAnimatedShapes.insert(targetNode);
      }
      if (nType == NodeType::Rectangle && (role == TargetChannelRole::RectangleTopLeftRadius ||
                                           role == TargetChannelRole::RectangleTopRightRadius ||
                                           role == TargetChannelRole::RectangleBottomRightRadius ||
                                           role == TargetChannelRole::RectangleBottomLeftRadius)) {
        resolver.ctx.animation.perCornerAnimatedShapes.insert(targetNode);
      }
    }
    if (hasGeometryChannel && resolver.ctx.animation.elementIds.find(targetNode) ==
                                  resolver.ctx.animation.elementIds.end()) {
      resolver.ctx.animation.elementIds[targetNode] =
          TargetDomId(targetNode, obj->target, resolver.doc, resolver.ctx, "animGeo");
    }
    return;
  }
  if (nType == NodeType::TrimPath) {
    auto* trim = static_cast<const TrimPath*>(targetNode);
    // The host is claimed for exactly the channels the binder accepts, so a trim that binds can
    // never end up without a DOM target. An animated `offset` only needs a separate trim: the
    // authored start/end become the dash window it shifts.
    if (trim->type == TrimType::Separate) {
      for (auto* channel : obj->channels) {
        auto role = channel != nullptr ? LookupChannelRole(nType, channel->name)
                                       : TargetChannelRole::Unknown;
        const bool binds =
            role == TargetChannelRole::TrimOffset ||
            (role == TargetChannelRole::TrimStart && trim->offset == 0.0f) ||
            (role == TargetChannelRole::TrimEnd && trim->start == 0.0f && trim->offset == 0.0f);
        if (!binds) {
          continue;
        }
        resolver.ctx.animation.elementIds[trim] =
            TargetDomId(trim, obj->target, resolver.doc, resolver.ctx, "animTrim");
        break;
      }
    }
    return;
  }
  if (nType == NodeType::RoundCorner) {
    auto* roundCorner = static_cast<RoundCorner*>(targetNode);
    std::vector<const Element*> shapes = {};
    if (FindRoundCornerShapes(resolver.doc.layers, roundCorner, shapes) && shapes.size() == 1) {
      // The rounded geometry has to be emitted as an inline <path> the keyframes can rewrite, so it
      // claims an id like an animated geometry node.
      const Element* shape = shapes.front();
      resolver.ctx.animation.roundCornerShapes[roundCorner] = shape;
      // The modifier renders no tag of its own: it rewrites the shape's tag, so both have to carry
      // one id. The modifier's own id names the tag when it has one, otherwise the id the shape
      // already claimed (its own, or one generated for its geometry) stays. Deciding here and never
      // in the geometry branch keeps the object order from picking a different tag.
      std::string id = roundCorner->id;
      if (id.empty()) {
        auto shapeId = resolver.ctx.animation.elementIds.find(shape);
        if (shapeId != resolver.ctx.animation.elementIds.end()) {
          id = shapeId->second;
        } else {
          id = !shape->id.empty() ? shape->id
                                  : GenerateUnusedNodeId(resolver.doc, resolver.ctx, "animGeo");
        }
      }
      resolver.ctx.animation.elementIds[shape] = id;
      resolver.ctx.animation.elementIds[roundCorner] = id;
    }
    return;
  }
  if (nType == NodeType::Group || nType == NodeType::TextBox) {
    auto* group = static_cast<Group*>(targetNode);
    resolver.ctx.animation.elementIds[group] =
        TargetDomId(group, obj->target, resolver.doc, resolver.ctx, "animG");
    return;
  }
  resolver.ctx.animation.elementIds[targetNode] =
      TargetDomId(targetNode, obj->target, resolver.doc, resolver.ctx, "animPath");
}

void PrepareMaskTarget(TargetResolver& resolver, const Path* pathNode, Layer* hostLayer) {
  if (!MaskPathHasOwnTag(hostLayer)) {
    // A contour mask is a clip outline: the animated geometry lands on the masked element's own
    // `clip-path`, so that element carries the id its bundle is keyed by.
    resolver.ctx.animation.elementIds.emplace(hostLayer,
                                              EnsureNodeId(resolver, hostLayer, "animM"));
    return;
  }
  // The mask geometry animates on its own tag inside the inline <mask>, so that tag carries the id,
  // not the masked layer. The id is generated rather than authored: it reaches the CSS text, where an
  // authored id could break the rule or close the <style> element, and it has to survive the escaping
  // an id attribute applies.
  resolver.ctx.animation.elementIds[pathNode] =
      GenerateUnusedNodeId(resolver.doc, resolver.ctx, "maskPath");
  // Coverage masks keep their paint, so they are emitted as an inline <mask> whose geometry is
  // animated instead of being reduced to a clip polygon.
  resolver.ctx.animation.maskPaths.insert(pathNode);
  resolver.ctx.animation.animatedMaskHosts.insert(hostLayer);
}

void PrepareRepeaterTarget(TargetResolver& resolver, Node* targetNode, const AnimationObject* obj,
                           const Animation* anim) {
  auto nType = targetNode->nodeType();
  if (nType == NodeType::Repeater) {
    auto* repeater = static_cast<Repeater*>(targetNode);
    for (auto* ch : obj->channels) {
      if (ch == nullptr) {
        continue;
      }
      auto repeaterRole = LookupChannelRole(nType, ch->name);
      // Every repeater channel is fanned out per copy, so any bound one makes the node animated.
      if (!IsRepeaterRole(repeaterRole)) {
        continue;
      }
      // The repeater itself renders nothing: its copies do. Record the node so writeRepeater hands
      // every copy an id, and keep the base id stable across mounts.
      resolver.ctx.animation.animatedRepeaters.insert(repeater);
      EnsureNodeId(resolver, repeater, "animRep");
      if (repeaterRole == TargetChannelRole::RepeaterCopies &&
          ch->valueType() == ChannelValueType::Float) {
        auto& slot = resolver.ctx.animation.repeaterMaxCopies[repeater];
        slot = std::max(slot, MaxRepeaterCopies(ch, repeater, anim));
      }
    }
    return;
  }
  if (nType == NodeType::RangeSelector) {
    auto* selector = static_cast<RangeSelector*>(targetNode);
    bool bound = false;
    for (auto* ch : obj->channels) {
      if (ch == nullptr) {
        continue;
      }
      auto role = LookupChannelRole(nType, ch->name);
      if (role == TargetChannelRole::RangeSelectorStart ||
          role == TargetChannelRole::RangeSelectorEnd ||
          role == TargetChannelRole::RangeSelectorOffset ||
          role == TargetChannelRole::RangeEaseIn || role == TargetChannelRole::RangeEaseOut ||
          role == TargetChannelRole::RangeWeight) {
        bound = bound || ch->valueType() == ChannelValueType::Float;
      }
    }
    // Channel evaluation covers Linear, Hold, Bezier and Spring selector channels; the factor
    // sampler fits or splits each piece against the evaluated values.
    if (bound) {
      resolver.ctx.animation.animatedRangeSelectors.insert(selector);
      EnsureNodeId(resolver, selector, "animRS");
    }
    return;
  }
  for (auto* channel : obj->channels) {
    if (channel != nullptr &&
        LookupChannelRole(nType, channel->name) != TargetChannelRole::Unknown) {
      auto* modifier = static_cast<TextModifier*>(targetNode);
      if (!modifier->id.empty()) {
        resolver.ctx.animation.animatedModifiers.insert(modifier);
      }
      break;
    }
  }
}

void PrepareTextTarget(TargetResolver& resolver, Node* targetNode, const AnimationObject* obj) {
  auto* text = static_cast<Text*>(targetNode);
  // A Text renders as a span that can carry font-size / letter-spacing keyframes. The id is not
  // restored afterwards: it only has to be unique within this export.
  resolver.ctx.animation.elementIds[text] =
      TargetDomId(text, obj->target, resolver.doc, resolver.ctx, "animT");
  for (const auto* channel : obj->channels) {
    if (channel != nullptr && (channel->name == "fontSize" || channel->name == "letterSpacing")) {
      resolver.ctx.animation.layoutAnimatedTexts.insert(text);
    }
  }
}

void PreparePathTarget(TargetResolver& resolver, Node* targetNode, const AnimationObject* obj) {
  auto* pathNode = static_cast<const Path*>(targetNode);
  auto maskIt = resolver.maskPathToLayer.find(pathNode);
  if (maskIt != resolver.maskPathToLayer.end() && maskIt->second != nullptr) {
    PrepareMaskTarget(resolver, pathNode, maskIt->second);
    return;
  }
  PrepareGeometryTarget(resolver, targetNode, obj);
}

}  // namespace

// True when at least one channel of the object has a CSS mapping on that node type. A channel the
// binding table does not know has no CSS form, so an object made only of such channels cannot drive
// its target at all and would otherwise vanish without a word.
bool HasBindableChannel(const AnimationObject* obj, NodeType nodeType) {
  for (const auto* ch : obj->channels) {
    if (ch == nullptr) {
      continue;
    }
    if (LookupChannelBinding(nodeType, ch->name) != nullptr) {
      return true;
    }
    if (nodeType == NodeType::Path) {
      size_t index = 0;
      bool isX = false;
      if (ParsePathPointChannel(ch->name, index, isX)) {
        return true;
      }
    }
  }
  return false;
}

void PrepareAnimationTargets(TargetResolver& resolver,
                             const std::vector<const Animation*>& animations) {
  for (auto* anim : animations) {
    for (auto* obj : anim->objects) {
      if (obj == nullptr || obj->channels.empty()) {
        continue;
      }
      Node* targetNode = ResolveTargetNode(resolver.doc, obj->target);
      if (targetNode == nullptr) {
        continue;
      }
      const auto nType = targetNode->nodeType();
      if (!HasBindableChannel(obj, nType)) {
        ReportSkippedAnimationTarget(resolver.ctx, *anim, *targetNode,
                                     "no channel of this animation can be expressed in CSS");
        continue;
      }
      // A layer that fades its children one by one cannot share one opacity for the draws of a
      // single paint: the overlap would lose the extra opacity the second paint adds. Only a channel
      // that actually binds as `opacity` reaches the paints, though: registering an unbound one
      // would drop the layer's authored alpha instead of animating it.
      for (auto* ch : obj->channels) {
        if (ch != nullptr && ch->valueType() == ChannelValueType::Float &&
            LookupChannelRole(nType, ch->name) == TargetChannelRole::Opacity) {
          resolver.ctx.animation.alphaAnimatedNodes.insert(targetNode);
          break;
        }
      }
      if (nType == NodeType::Layer || nType == NodeType::BlurFilter ||
          nType == NodeType::DropShadowFilter || nType == NodeType::InnerShadowFilter ||
          nType == NodeType::BlendFilter) {
        PrepareLayerTarget(resolver, targetNode, obj);
      } else if (nType == NodeType::Repeater || nType == NodeType::RangeSelector ||
                 nType == NodeType::TextModifier) {
        PrepareRepeaterTarget(resolver, targetNode, obj, anim);
      } else if (nType == NodeType::Text) {
        PrepareTextTarget(resolver, targetNode, obj);
      } else if (nType == NodeType::Path) {
        PreparePathTarget(resolver, targetNode, obj);
      } else if (nType == NodeType::Rectangle || nType == NodeType::Ellipse ||
                 nType == NodeType::Polystar || nType == NodeType::TrimPath ||
                 nType == NodeType::RoundCorner || nType == NodeType::Group ||
                 nType == NodeType::TextBox) {
        PrepareGeometryTarget(resolver, targetNode, obj);
      } else {
        PreparePaintTarget(resolver, targetNode, obj);
      }
    }
  }
}

}  // namespace html_animation
}  // namespace pagx
