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

#include "pagx/nodes/Channel.h"
#include <string>
#include "pagx/animation/ChannelInternal.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "pagx/utils/FrameRate.h"

namespace pagx {

namespace {
// Evaluates a channel's keyframes. A Layer's perspective is the one channel whose value reaches the
// renderer as a projection coefficient (-1/d), so its keyframes blend that coefficient; every other
// channel blends its values. Kept here rather than in the evaluator because the channel name is what
// identifies the field, the same way Matrix3DComponentFromChannel maps names to components.
KeyValue EvaluateChannel(const std::vector<Keyframe<float>>& keyframes, double framePosition,
                         const std::string& name, bool pivotInterpolation, float frameRate,
                         bool includeTrailingSpringTail) {
  if (name == "perspective") {
    return EvaluatePerspectiveSequence(keyframes, framePosition, frameRate,
                                       includeTrailingSpringTail);
  }
  return EvaluateKeyframeSequence<float>(keyframes, framePosition, pivotInterpolation, frameRate,
                                         includeTrailingSpringTail);
}

template <typename T>
KeyValue EvaluateChannel(const std::vector<Keyframe<T>>& keyframes, double framePosition,
                         const std::string& /*name*/, bool pivotInterpolation, float frameRate,
                         bool includeTrailingSpringTail) {
  return EvaluateKeyframeSequence<T>(keyframes, framePosition, pivotInterpolation, frameRate,
                                     includeTrailingSpringTail);
}

template <typename T>
KeyValue EvaluateTypedChannel(const TypedChannel<T>* channel, double framePosition, float frameRate,
                              bool includeTrailingSpringTail) {
  return EvaluateChannel(channel->keyframes, framePosition, channel->name,
                         channel->pivotInterpolation, frameRate, includeTrailingSpringTail);
}

KeyValue EvaluateChannelAtPosition(const Channel* channel, double framePosition, float frameRate,
                                   bool includeTrailingSpringTail) {
  if (channel == nullptr) {
    return {};
  }
  const float effectiveFrameRate = NormalizeFrameRate(frameRate);
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      return EvaluateTypedChannel(static_cast<const TypedChannel<float>*>(channel), framePosition,
                                  effectiveFrameRate, includeTrailingSpringTail);
    case ChannelValueType::Bool:
      return EvaluateTypedChannel(static_cast<const TypedChannel<bool>*>(channel), framePosition,
                                  effectiveFrameRate, includeTrailingSpringTail);
    case ChannelValueType::Int:
      return EvaluateTypedChannel(static_cast<const TypedChannel<int>*>(channel), framePosition,
                                  effectiveFrameRate, includeTrailingSpringTail);
    case ChannelValueType::String:
      return EvaluateTypedChannel(static_cast<const TypedChannel<std::string>*>(channel),
                                  framePosition, effectiveFrameRate, includeTrailingSpringTail);
    case ChannelValueType::ImageRef:
      return EvaluateTypedChannel(static_cast<const TypedChannel<ImageRef>*>(channel),
                                  framePosition, effectiveFrameRate, includeTrailingSpringTail);
    case ChannelValueType::Color:
      return EvaluateTypedChannel(static_cast<const TypedChannel<Color>*>(channel), framePosition,
                                  effectiveFrameRate, includeTrailingSpringTail);
    case ChannelValueType::Matrix:
      return EvaluateTypedChannel(static_cast<const TypedChannel<Matrix>*>(channel), framePosition,
                                  effectiveFrameRate, includeTrailingSpringTail);
    case ChannelValueType::Matrix3D:
      return EvaluateTypedChannel(static_cast<const TypedChannel<Matrix3D>*>(channel),
                                  framePosition, effectiveFrameRate, includeTrailingSpringTail);
    case ChannelValueType::PAGImage:
      break;
  }
  return {};
}
}  // namespace

namespace detail {

KeyValue EvaluateChannelAtFrame(const Channel* channel, Frame frame, float frameRate,
                                bool includeTrailingSpringTail) {
  return EvaluateChannelAtPosition(channel, static_cast<double>(frame), frameRate,
                                   includeTrailingSpringTail);
}

KeyValue EvaluateChannelAtTime(const Channel* channel, int64_t microseconds, float frameRate,
                               bool includeTrailingSpringTail) {
  const float effectiveFrameRate = NormalizeFrameRate(frameRate);
  const double framePosition =
      static_cast<double>(microseconds) * static_cast<double>(effectiveFrameRate) / 1.0e6;
  return EvaluateChannelAtPosition(channel, framePosition, effectiveFrameRate,
                                   includeTrailingSpringTail);
}

}  // namespace detail

template <typename T>
KeyValue TypedChannel<T>::onEvaluateAtFrame(Frame frame) const {
  return EvaluateChannel(keyframes, static_cast<double>(frame), name, pivotInterpolation,
                         DEFAULT_PAGX_FRAME_RATE, true);
}

template <typename T>
KeyValue TypedChannel<T>::onEvaluateAtMicros(int64_t microseconds, float frameRate) const {
  double framePosition =
      frameRate > 0.0f ? static_cast<double>(microseconds) * static_cast<double>(frameRate) / 1.0e6
                       : 0.0;
  return EvaluateChannel(keyframes, framePosition, name, pivotInterpolation,
                         NormalizeFrameRate(frameRate), true);
}

template <>
ChannelValueType TypedChannel<float>::valueType() const {
  return ChannelValueType::Float;
}

template <>
ChannelValueType TypedChannel<bool>::valueType() const {
  return ChannelValueType::Bool;
}

template <>
ChannelValueType TypedChannel<int>::valueType() const {
  return ChannelValueType::Int;
}

template <>
ChannelValueType TypedChannel<std::string>::valueType() const {
  return ChannelValueType::String;
}

template <>
ChannelValueType TypedChannel<ImageRef>::valueType() const {
  return ChannelValueType::ImageRef;
}

template <>
ChannelValueType TypedChannel<Color>::valueType() const {
  return ChannelValueType::Color;
}

template <>
ChannelValueType TypedChannel<Matrix>::valueType() const {
  return ChannelValueType::Matrix;
}

template <>
ChannelValueType TypedChannel<Matrix3D>::valueType() const {
  return ChannelValueType::Matrix3D;
}

// Explicit instantiations for every keyframe-animatable alternative of KeyValue (PAGImage is
// excluded — it is not interpolated).
template class TypedChannel<float>;
template class TypedChannel<bool>;
template class TypedChannel<int>;
template class TypedChannel<std::string>;
template class TypedChannel<ImageRef>;
template class TypedChannel<Color>;
template class TypedChannel<Matrix>;
template class TypedChannel<Matrix3D>;

}  // namespace pagx
