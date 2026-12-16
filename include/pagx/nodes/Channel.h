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
   * Evaluates the channel value at the given Frame index. Useful for unit tests and any caller
   * operating in frame-discrete time. Physical springs use the PAGX default frame rate of 60
   * because this entry point has no animation context.
   * @param frame the frame index to sample.
   * @return the interpolated value at the given frame.
   */
  KeyValue evaluateAt(Frame frame) const {
    return onEvaluateAtFrame(frame, 60.0f);
  }

  /**
   * Evaluates the channel value at the given Frame index using the supplied frameRate as the
   * time base for physical springs. The frame position is sampled directly at the integer frame,
   * so exact keyframe times resolve at their keyframe boundary. Non-positive frame rates fall
   * back to the PAGX default of 60 fps.
   * @param frame the frame index to sample.
   * @param frameRate the animation frame rate used by physical springs; non-positive values use
   *        the PAGX default of 60 fps.
   * @return the interpolated value at the given frame.
   */
  KeyValue evaluateAtFrame(Frame frame, float frameRate) const {
    return onEvaluateAtFrame(frame, frameRate > 0.0f ? frameRate : 60.0f);
  }

  /**
   * Evaluates the channel value at the given time in microseconds, using the supplied frameRate
   * to convert microseconds to a continuous frame position. Implementations perform interpolation
   * in double precision to avoid losing precision when the timeline is driven by microsecond
   * deltas. Trailing physical spring tails are enabled.
   * @param microseconds the time to sample, in microseconds.
   * @param frameRate the frame rate used to map microseconds to a frame position.
   * @return the interpolated value at the given time.
   */
  KeyValue evaluateAt(int64_t microseconds, float frameRate) const {
    return onEvaluateAtMicros(microseconds, frameRate, true);
  }

  /**
   * Evaluates the channel value at the given time in microseconds, optionally suppressing a
   * trailing physical spring tail.
   * @param microseconds the time to sample, in microseconds.
   * @param frameRate the frame rate used to map microseconds to a frame position.
   * @param includeTrailingSpringTail when false, a physical spring in the last segment returns the
   *        last keyframe value at and beyond its time instead of evaluating the spring response.
   * @return the interpolated value at the given time.
   */
  KeyValue evaluateAt(int64_t microseconds, float frameRate, bool includeTrailingSpringTail) const {
    return onEvaluateAtMicros(microseconds, frameRate, includeTrailingSpringTail);
  }

  NodeType nodeType() const override {
    return NodeType::Channel;
  }

 protected:
  Channel() = default;

 private:
  virtual KeyValue onEvaluateAtFrame(Frame frame, float frameRate) const = 0;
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
  KeyValue onEvaluateAtFrame(Frame frame, float frameRate) const override;
  KeyValue onEvaluateAtMicros(int64_t microseconds, float frameRate,
                              bool includeTrailingSpringTail) const override;

  friend class PAGXDocument;
};

}  // namespace pagx
