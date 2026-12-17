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

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "pagx/nodes/KeyValue.h"
#include "pagx/nodes/Node.h"
#include "pagx/runtime/FrameRate.h"

namespace pagx {

/**
 * Channel is the abstract base for a single animated channel within an AnimationObject. Concrete
 * subclasses are TypedChannel<T> specializations, each binding a KeyValue alternative to a set of
 * keyframes. The base exposes type-erased evaluation so callers can sample a Channel without
 * knowing its concrete value type.
 */
class Channel : public Node {
 public:
  /**
   * The name of the property this Channel drives on the target node (for example a transform or
   * color channel). Interpreted by the runtime when applying evaluated values to the layer tree.
   */
  std::string name = {};

  /**
   * Matrix interpolation mode. When true, the intermediate translation is spelled from the target
   * pose's fixed point so rotation and scale happen in place; SVG transform animations rotate about
   * their anchor, while CSS-style transforms expect the decomposed translation to interpolate
   * linearly. Ignored by non-Matrix channels.
   */
  bool pivotInterpolation = false;

  /**
   * Returns the value type of this Channel's keyframes. Each TypedChannel<T> specialization
   * reports a distinct ChannelValueType so callers can dispatch on the concrete type without
   * dynamic_cast or RTTI.
   */
  virtual ChannelValueType valueType() const = 0;

  /**
   * Evaluates the channel value at the given Frame index using the default 60 fps time base and
   * keeping any trailing physical spring tail. Equivalent to evaluateAtFrame(frame).
   * @param frame the frame index to sample.
   * @return the interpolated value at the given frame.
   */
  KeyValue evaluateAt(Frame frame) const {
    return evaluateAtFrame(frame);
  }

  /**
   * Evaluates the channel value at the given time in microseconds using frameRate to convert to a
   * frame position. This two-argument overload is the source-compatible microsecond entry;
   * frameRate has no default so a single argument always selects the frame overload. Equivalent to
   * evaluateAtTime(microseconds, frameRate), including its 60 fps normalization and enabled
   * trailing physical spring tail.
   * @param microseconds the time to sample, in microseconds.
   * @param frameRate the frame rate used to map microseconds to a frame position and as the time
   *        base for physical springs; non-positive or non-finite values fall back to the PAGX
   *        default of 60 fps.
   * @return the interpolated value at the given time.
   */
  KeyValue evaluateAt(int64_t microseconds, float frameRate) const {
    return evaluateAtTime(microseconds, frameRate);
  }

  /**
   * Evaluates the channel value at the given Frame position. The frame position is sampled
   * directly at the integer frame, so exact keyframe times resolve at their keyframe boundary.
   * @param frame the frame position to sample.
   * @param frameRate the animation frame rate used as the time base for physical springs;
   *        defaults to 60 fps and falls back to it when non-positive or non-finite.
   * @param includeTrailingSpringTail when false, a physical spring in the last segment returns the
   *        last keyframe value at and beyond its time instead of evaluating the spring response.
   *        Defaults to true so trailing physical springs keep their full response.
   * @return the interpolated value at the given frame.
   */
  KeyValue evaluateAtFrame(Frame frame, float frameRate = DEFAULT_PAGX_FRAME_RATE,
                           bool includeTrailingSpringTail = true) const {
    float effectiveFrameRate = NormalizeFrameRate(frameRate);
    return onEvaluateAtFrame(frame, effectiveFrameRate, includeTrailingSpringTail);
  }

  /**
   * Evaluates the channel value at the given time in microseconds. The normalized frame rate maps
   * microseconds to a continuous frame position and is also used as the time base for physical
   * springs. Implementations interpolate in double precision to avoid losing precision when the
   * timeline is driven by microsecond deltas.
   * @param microseconds the time to sample, in microseconds.
   * @param frameRate the frame rate used to map microseconds to a frame position and as the time
   *        base for physical springs; defaults to 60 fps and falls back to it when non-positive or
   *        non-finite.
   * @param includeTrailingSpringTail when false, a physical spring in the last segment returns the
   *        last keyframe value at and beyond its time instead of evaluating the spring response.
   *        Defaults to true so trailing physical springs keep their full response.
   * @return the interpolated value at the given time.
   */
  KeyValue evaluateAtTime(int64_t microseconds, float frameRate = DEFAULT_PAGX_FRAME_RATE,
                          bool includeTrailingSpringTail = true) const {
    float effectiveFrameRate = NormalizeFrameRate(frameRate);
    return onEvaluateAtMicros(microseconds, effectiveFrameRate, includeTrailingSpringTail);
  }

  NodeType nodeType() const override {
    return NodeType::Channel;
  }

 protected:
  Channel() = default;

 private:
  virtual KeyValue onEvaluateAtFrame(Frame frame, float frameRate,
                                     bool includeTrailingSpringTail) const = 0;
  virtual KeyValue onEvaluateAtMicros(int64_t microseconds, float frameRate,
                                      bool includeTrailingSpringTail) const = 0;

  friend class PAGXDocument;
};

/**
 * TypedChannel binds a concrete KeyValue alternative T to an ordered list of keyframes. Each
 * specialization reports a distinct ChannelValueType and provides interpolation for its value
 * type through the runtime KeyframeEvaluator.
 */
template <typename T>
class TypedChannel : public Channel {
 public:
  /**
   * The keyframes driving this channel, ordered by time. Interpolation between keyframes follows
   * each keyframe's KeyframeInterpolationType.
   */
  std::vector<Keyframe<T>> keyframes = {};

  ChannelValueType valueType() const override;

 private:
  // Defined in src/pagx/animation/Channel.cpp with explicit instantiations for the interpolatable
  // KeyValue alternatives (float, bool, int, std::string, ImageRef, Color, Matrix, Matrix3D). The
  // PAGImage alternative is excluded since it is not interpolated. The implementation runs through
  // the runtime KeyframeEvaluator helper so that bezier easing and Color/float lerp logic stay out
  // of this public header.
  KeyValue onEvaluateAtFrame(Frame frame, float frameRate,
                             bool includeTrailingSpringTail) const override;
  KeyValue onEvaluateAtMicros(int64_t microseconds, float frameRate,
                              bool includeTrailingSpringTail) const override;

  friend class PAGXDocument;
};

}  // namespace pagx
