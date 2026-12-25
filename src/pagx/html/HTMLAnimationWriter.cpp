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

#include "pagx/html/HTMLAnimationWriter.h"
#include <string>
#include <utility>
#include <vector>
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelRoles.h"
#include "pagx/html/animation/HTMLAnimationCompiler.h"
#include "pagx/html/animation/HTMLAnimationDocumentIndex.h"
#include "pagx/html/animation/HTMLAnimationTargets.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Layer.h"

namespace pagx {

namespace {

using html_animation::AnimationMount;
using html_animation::BuildDocumentIndex;
using html_animation::HasBindableChannel;
using html_animation::LookupChannelBinding;
using html_animation::LookupChannelRole;
using html_animation::PrepareAnimationTargets;
using html_animation::ResolveTargetNode;
using html_animation::TargetChannelRole;
using html_animation::TargetResolver;

bool IsOuterLayerAnimationRole(TargetChannelRole role) {
  switch (role) {
    case TargetChannelRole::Opacity:
    case TargetChannelRole::LayerX:
    case TargetChannelRole::LayerY:
    case TargetChannelRole::LayerMatrix:
    case TargetChannelRole::LayerVisibility:
    case TargetChannelRole::LayerBlendMode:
    case TargetChannelRole::Rotation:
    case TargetChannelRole::ScaleX:
    case TargetChannelRole::ScaleY:
    case TargetChannelRole::AnchorX:
    case TargetChannelRole::AnchorY:
    case TargetChannelRole::AnchorZ:
    case TargetChannelRole::Skew:
    case TargetChannelRole::SkewAxis:
    case TargetChannelRole::LayerSkewX:
    case TargetChannelRole::LayerSkewY:
    case TargetChannelRole::LayerRotationX:
    case TargetChannelRole::LayerRotationY:
    case TargetChannelRole::LayerZ:
    case TargetChannelRole::LayerPerspective:
    case TargetChannelRole::LayerMatrix3D:
      return true;
    default:
      return false;
  }
}

void MarkTextureBakeAnimationTargets(PAGXDocument& doc,
                                     const std::vector<const Animation*>& animations,
                                     HTMLWriterContext& ctx) {
  for (const auto* animation : animations) {
    if (animation == nullptr) {
      continue;
    }
    for (const auto* object : animation->objects) {
      if (object == nullptr || object->channels.empty()) {
        continue;
      }
      auto* target = ResolveTargetNode(doc, object->target);
      if (target == nullptr) {
        continue;
      }
      if (!HasBindableChannel(object, target->nodeType())) {
        continue;
      }
      ctx.animation.textureBakeAnimatedNodes.insert(target);
      bool outerLayerOnly = target->nodeType() == NodeType::Layer;
      if (outerLayerOnly) {
        for (const auto* channel : object->channels) {
          if (channel == nullptr ||
              LookupChannelBinding(NodeType::Layer, channel->name) == nullptr) {
            continue;
          }
          if (!IsOuterLayerAnimationRole(LookupChannelRole(NodeType::Layer, channel->name))) {
            outerLayerOnly = false;
            break;
          }
        }
      }
      if (!outerLayerOnly) {
        ctx.animation.textureBakeUnsafeNodes.insert(target);
      }
    }
  }
}

}  // namespace

HTMLAnimationSession::HTMLAnimationSession(PAGXDocument& doc, HTMLWriterContext& ctx, bool enabled)
    : _doc(doc), _ctx(ctx) {
  if (!enabled) {
    return;
  }
  auto index = BuildDocumentIndex(doc);
  if (index.animations.empty()) {
    return;
  }
  _active = true;
  _ctx.animationsActive = true;

  _solidToPainter = std::move(index.solidToPainter);
  _filterToLayer = std::move(index.filterToLayer);
  _maskPathToLayer = std::move(index.maskPathToLayer);
  _timelineOffsets = std::move(index.timelineOffsets);

  MarkTextureBakeAnimationTargets(doc, index.animations, ctx);
  resolveAnimationTargets(index.animations);
  for (const auto& [rect, host] : index.maskRectangles) {
    if (ctx.animation.elementIds.count(rect) != 0) {
      ctx.animation.animatedMaskHosts.insert(host);
    }
  }
}

void HTMLAnimationSession::resolveAnimationTargets(
    const std::vector<const Animation*>& animations) {
  TargetResolver resolver = {
      _doc, _ctx, _solidToPainter, _filterToLayer, _maskPathToLayer, _restoredNodeIds};
  PrepareAnimationTargets(resolver, animations);
}

HTMLAnimationSession::~HTMLAnimationSession() {
  for (auto& kv : _restoredNodeIds) {
    kv.first->id = kv.second;
  }

  // The whole animation state belongs to this session; dropping it as one unit cannot leave a
  // half-cleared scope or registry behind for the next export.
  _ctx.animation.Reset();
}

std::vector<AnimationMount> HTMLAnimationSession::collectAnimationMounts() const {
  return html_animation::CollectAnimationMounts(_doc, _ctx, _timelineOffsets);
}

std::string HTMLAnimationSession::emitKeyframesAndWeave(std::string& bodyHtml,
                                                        std::string* errorMsg) {
  if (!_active) {
    return {};
  }
  return html_animation::CompileAnimation(_doc, _ctx, bodyHtml, collectAnimationMounts(),
                                          _solidToPainter, _filterToLayer, _maskPathToLayer,
                                          errorMsg);
}

}  // namespace pagx
