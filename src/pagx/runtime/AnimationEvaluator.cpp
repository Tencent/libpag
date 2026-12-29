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

#include "AnimationEvaluator.h"
#include <algorithm>
#include <cmath>
#include "pagx/PAGXChannelTable.h"
#include "pagx/PAGXDocument.h"
#include "pagx/animation/ChannelInternal.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Image.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/utils/FrameRate.h"
#include "pagx/utils/LayerTransformUtils.h"
#include "renderer/LayerBuilder.h"

namespace pagx {

bool FramesToUsChecked(Frame frames, float frameRate, int64_t* out) {
  if (out == nullptr || !std::isfinite(frameRate) || frameRate <= 0) {
    return false;
  }
  double microseconds = static_cast<double>(frames) / frameRate * 1000000.0;
  if (!std::isfinite(microseconds) || microseconds < -0x1p63 || microseconds >= 0x1p63) {
    return false;
  }
  *out = static_cast<int64_t>(microseconds);
  return true;
}

bool AnimationDurationUs(const Animation* animation, int64_t* out) {
  int64_t duration = 0;
  if (animation == nullptr || out == nullptr || animation->duration <= 0 ||
      !FramesToUsChecked(animation->duration, NormalizeFrameRate(animation->frameRate),
                         &duration) ||
      duration <= 0) {
    return false;
  }
  switch (animation->loop) {
    case LoopMode::Once:
    case LoopMode::Loop:
      break;
    case LoopMode::PingPong:
      if (duration > INT64_MAX / 2) {
        return false;
      }
      break;
    default:
      return false;
  }
  *out = duration;
  return true;
}

static int64_t PositiveModulo(int64_t time, int64_t period) {
  auto result = time % period;
  return result < 0 ? result + period : result;
}

bool ResolveContentTime(int64_t elapsedUs, int64_t offsetUs, int64_t durationUs, LoopMode loop,
                        int64_t* out, bool* includeTrailingSpringTail) {
  if (durationUs <= 0 || out == nullptr) {
    return false;
  }
  if (loop == LoopMode::Once) {
    bool includeTail = true;
    if (elapsedUs <= offsetUs) {
      *out = 0;
    } else if (offsetUs < 0 && elapsedUs > INT64_MAX + offsetUs) {
      *out = durationUs;
      includeTail = false;
    } else {
      auto elapsedFromOffset = elapsedUs - offsetUs;
      if (elapsedFromOffset >= durationUs) {
        *out = durationUs;
        includeTail = false;
      } else {
        *out = elapsedFromOffset;
      }
    }
    if (includeTrailingSpringTail != nullptr) {
      *includeTrailingSpringTail = includeTail;
    }
    return true;
  }
  if (loop != LoopMode::Loop && loop != LoopMode::PingPong) {
    return false;
  }
  if (loop == LoopMode::PingPong && durationUs > INT64_MAX / 2) {
    return false;
  }
  auto period = loop == LoopMode::PingPong ? durationUs * 2 : durationUs;
  auto phase = PositiveModulo(elapsedUs, period) - PositiveModulo(offsetUs, period);
  phase = PositiveModulo(phase, period);
  *out = loop == LoopMode::PingPong && phase > durationUs ? period - phase : phase;
  if (includeTrailingSpringTail != nullptr) {
    *includeTrailingSpringTail = true;
  }
  return true;
}

bool ResolveAnimationContentTime(Animation* animation, int64_t elapsedUs, int64_t offsetUs,
                                 int64_t* out, bool* includeTrailingSpringTail) {
  int64_t duration = 0;
  return AnimationDurationUs(animation, &duration) &&
         ResolveContentTime(elapsedUs, offsetUs, duration, animation->loop, out,
                            includeTrailingSpringTail);
}

static bool IsFiniteRuntimeValue(const KeyValue& value) {
  if (auto* number = std::get_if<float>(&value)) {
    return std::isfinite(*number);
  }
  if (auto* color = std::get_if<Color>(&value)) {
    return std::isfinite(color->red) && std::isfinite(color->green) && std::isfinite(color->blue) &&
           std::isfinite(color->alpha);
  }
  if (auto* matrix = std::get_if<Matrix>(&value)) {
    return IsFiniteMatrix(*matrix);
  }
  if (auto* matrix = std::get_if<Matrix3D>(&value)) {
    return IsFiniteMatrix3D(*matrix);
  }
  return true;
}

static bool ResolveRuntimeValue(Node* targetNode, Channel* channel, PAGXDocument* contextDoc,
                                int64_t microseconds, float frameRate,
                                bool includeTrailingSpringTail, KeyValue* out) {
  auto value =
      detail::EvaluateChannelAtTime(channel, microseconds, frameRate, includeTrailingSpringTail);
  if (targetNode->nodeType() == NodeType::Path &&
      IsValidPathPointChannel(targetNode, channel->name)) {
    if (!std::holds_alternative<float>(value) || !IsFiniteRuntimeValue(value)) {
      return false;
    }
    *out = std::move(value);
    return true;
  }
  auto* definition = FindAnimationChannelDef(targetNode->nodeType(), channel->name);
  if (definition == nullptr || !HasFlag(definition->flags, ChannelFlags::Animatable)) {
    return false;
  }
  if (value.index() != static_cast<size_t>(definition->runtimeType)) {
    if (value.index() != static_cast<size_t>(definition->authorType)) {
      return false;
    }
    if (definition->runtimeType == ChannelValueType::PAGImage) {
      auto* reference = std::get_if<ImageRef>(&value);
      auto* resource = reference != nullptr ? contextDoc->findNode(reference->id) : nullptr;
      if (resource == nullptr || resource->nodeType() != NodeType::Image) {
        return false;
      }
      auto* image = static_cast<Image*>(resource);
      auto runtimeImage = image->getRuntimeImage();
      if (runtimeImage == nullptr) {
        if (image->data != nullptr) {
          runtimeImage = PAGImage::MakeFromData(image->data);
        } else if (image->filePath.rfind("data:", 0) == 0) {
          runtimeImage = PAGImage::MakeFromDataURI(image->filePath);
        } else if (!image->filePath.empty()) {
          runtimeImage = PAGImage::MakeFromPath(image->filePath);
        }
      }
      if (runtimeImage == nullptr) {
        return false;
      }
      value = runtimeImage;
    } else if (definition->convertToRuntime == nullptr ||
               !definition->convertToRuntime(value, &value)) {
      return false;
    }
  }
  // Runtime writers own numeric clamping, so non-finite values reach them to map or ignore.
  if (definition->isRuntimeValueValid != nullptr && !definition->isRuntimeValueValid(value)) {
    return false;
  }
  *out = std::move(value);
  return true;
}

bool ApplyResolvedAnimationToBinding(const ResolvedAnimationTargets& resolvedTargets,
                                     Animation* animation, RuntimeBinding* binding,
                                     PAGXDocument* contextDoc, int64_t elapsedUs, int64_t offsetUs,
                                     float mix, bool skipUnsupported) {
  if (animation == nullptr || binding == nullptr || contextDoc == nullptr || !std::isfinite(mix)) {
    return false;
  }
  auto clamped = std::clamp(mix, 0.0f, 1.0f);
  if (clamped <= 0) {
    return true;
  }
  int64_t contentTime = 0;
  bool includeTrailingSpringTail = true;
  if (!ResolveAnimationContentTime(animation, elapsedUs, offsetUs, &contentTime,
                                   &includeTrailingSpringTail)) {
    return false;
  }
  const float frameRate = NormalizeFrameRate(animation->frameRate);
  bool applied = true;
  for (const auto& entry : resolvedTargets) {
    auto* targetNode = entry.first;
    for (auto* channel : entry.second) {
      KeyValue value;
      // A static authored matrix overrides these writes, so the target ignores them by design.
      if (targetNode->nodeType() == NodeType::Layer &&
          IsLayerChannelMaskedByStaticTransform(static_cast<const Layer*>(targetNode),
                                                channel->name)) {
        continue;
      }
      if (!binding->contains(targetNode) || !binding->hasWriter(targetNode, channel->name)) {
        if (skipUnsupported) {
          continue;
        }
        applied = false;
        continue;
      }
      if (!ResolveRuntimeValue(targetNode, channel, contextDoc, contentTime, frameRate,
                               includeTrailingSpringTail, &value) ||
          !binding->apply(targetNode, channel->name, value, clamped)) {
        applied = false;
      }
    }
  }
  return applied;
}

// Priority spans every object of one animation, but never suppresses another animation's writer.
static void FilterLayerChannels(std::vector<Channel*>* channels) {
  bool hasMatrix = false;
  bool hasMatrix3D = false;
  for (auto* channel : *channels) {
    hasMatrix = hasMatrix || channel->name == "matrix";
    hasMatrix3D = hasMatrix3D || channel->name == "matrix3D";
  }
  if (!hasMatrix && !hasMatrix3D) {
    return;
  }
  auto component = Matrix3DComponent::RotateX;
  auto end = channels->begin();
  for (auto* channel : *channels) {
    const auto& name = channel->name;
    bool overridden = name == "x" || name == "y" || Matrix3DComponentFromChannel(name, &component);
    if (hasMatrix3D) {
      overridden = overridden || name == "z" || name == "matrix";
    }
    if (!overridden) {
      *end++ = channel;
    }
  }
  channels->erase(end, channels->end());
}

ResolvedAnimationTargets ResolveAnimationTargets(Animation* animation,
                                                 const RuntimeBinding* effectiveBinding,
                                                 PAGXDocument* contextDoc) {
  ResolvedAnimationTargets resolvedTargets;
  if (animation == nullptr || contextDoc == nullptr || effectiveBinding == nullptr) {
    return resolvedTargets;
  }
  for (auto* object : animation->objects) {
    if (object == nullptr) {
      continue;
    }
    auto* targetNode = contextDoc->findNode(object->target);
    if (targetNode == nullptr || !effectiveBinding->contains(targetNode)) {
      continue;
    }
    std::vector<Channel*>* channels = nullptr;
    for (auto& entry : resolvedTargets) {
      if (entry.first == targetNode) {
        channels = &entry.second;
        break;
      }
    }
    if (channels == nullptr) {
      resolvedTargets.emplace_back(targetNode, std::vector<Channel*>{});
      channels = &resolvedTargets.back().second;
    }
    for (auto* channel : object->channels) {
      if (channel != nullptr) {
        channels->push_back(channel);
      }
    }
  }
  size_t count = 0;
  for (size_t index = 0; index < resolvedTargets.size(); ++index) {
    auto& entry = resolvedTargets[index];
    if (entry.first->nodeType() == NodeType::Layer) {
      FilterLayerChannels(&entry.second);
    }
    if (entry.second.empty()) {
      continue;
    }
    if (count != index) {
      resolvedTargets[count] = std::move(entry);
    }
    ++count;
  }
  resolvedTargets.resize(count);
  return resolvedTargets;
}

bool ApplyAnimationToBinding(Animation* animation, RuntimeBinding* binding,
                             PAGXDocument* contextDoc, int64_t elapsedUs, int64_t offsetUs,
                             float mix, bool skipUnsupported) {
  if (animation == nullptr || binding == nullptr || contextDoc == nullptr || !std::isfinite(mix)) {
    return false;
  }
  if (mix <= 0) {
    return true;
  }
  auto resolvedTargets = ResolveAnimationTargets(animation, binding, contextDoc);
  for (const auto* object : animation->objects) {
    if (object == nullptr) {
      continue;
    }
    if (contextDoc->findNode(object->target) == nullptr) {
      return false;
    }
  }
  return ApplyResolvedAnimationToBinding(resolvedTargets, animation, binding, contextDoc, elapsedUs,
                                         offsetUs, mix, skipUnsupported);
}

}  // namespace pagx
