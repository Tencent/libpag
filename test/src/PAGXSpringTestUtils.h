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
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <memory>
#include <string>
#include <vector>
#include "base/PAGTest.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Keyframe.h"
#include "pagx/nodes/StateMachine.h"
#include "pagx/nodes/StateRegion.h"
#include "pagx/nodes/StateTransition.h"
#include "pagx/runtime/KeyframeEvaluator.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"

namespace pag {

// Returns true when any import error in `doc` contains `needle`.
inline bool HasSpringError(const std::shared_ptr<pagx::PAGXDocument>& doc,
                           const std::string& needle) {
  if (doc == nullptr) {
    return false;
  }
  for (const auto& error : doc->errors) {
    if (error.find(needle) != std::string::npos) {
      return true;
    }
  }
  return false;
}

// Builds a one-layer document whose first animation drives the box's alpha from 0 to 1 over 60
// frames; `keyAttributes` is spliced into the first key so tests can vary its spring declaration.
inline std::string MakeSpringKeyDocument(const std::string& keyAttributes) {
  return "<pagx width=\"100\" height=\"100\">\n"
         "  <Layer id=\"box\">\n"
         "    <Rectangle position=\"50,50\" size=\"80,60\"/>\n"
         "    <Fill color=\"#00FF00\"/>\n"
         "  </Layer>\n"
         "  <Animations>\n"
         "    <Animation id=\"a\" duration=\"60\" frameRate=\"60\">\n"
         "      <Object target=\"box\">\n"
         "        <Channel name=\"alpha\" type=\"float\">\n"
         "          <Key time=\"0\" value=\"0\" " +
         keyAttributes +
         "/>\n"
         "          <Key time=\"60\" value=\"1\"/>\n"
         "        </Channel>\n"
         "      </Object>\n"
         "    </Animation>\n"
         "  </Animations>\n"
         "</pagx>\n";
}

// Builds a state machine document with a single 10-frame transition whose attributes are supplied
// by `transitionAttributes`.
inline std::string MakeSpringTransitionDocument(const std::string& transitionAttributes) {
  return "<pagx width=\"100\" height=\"100\">\n"
         "  <Animations>\n"
         "    <StateMachine id=\"sm\">\n"
         "      <StateRegion name=\"main\" initialState=\"idle\">\n"
         "        <States>\n"
         "          <State name=\"idle\"/>\n"
         "        </States>\n"
         "        <Transitions>\n"
         "          <Transition from=\"idle\" to=\"idle\" duration=\"10\" " +
         transitionAttributes +
         "/>\n"
         "        </Transitions>\n"
         "      </StateRegion>\n"
         "    </StateMachine>\n"
         "  </Animations>\n"
         "</pagx>\n";
}

// Imports MakeSpringKeyDocument(keyAttributes) into a document.
inline std::shared_ptr<pagx::PAGXDocument> MakeSpringKey(const std::string& keyAttributes) {
  return pagx::PAGXImporter::FromXML(MakeSpringKeyDocument(keyAttributes));
}

// Returns the first float channel of the document's first animation object, or null.
inline pagx::TypedChannel<float>* FirstFloatChannel(
    const std::shared_ptr<pagx::PAGXDocument>& doc) {
  if (doc == nullptr || doc->animations.empty()) {
    return nullptr;
  }
  auto* animation = static_cast<pagx::Animation*>(doc->animations[0]);
  if (animation == nullptr) {
    return nullptr;
  }
  for (auto* object : animation->objects) {
    if (object == nullptr) {
      continue;
    }
    for (auto* channel : object->channels) {
      if (channel != nullptr && channel->valueType() == pagx::ChannelValueType::Float) {
        return static_cast<pagx::TypedChannel<float>*>(channel);
      }
    }
  }
  return nullptr;
}

// Returns the spring declaration of the first keyframe in the document's first float channel.
inline const pagx::SpringEasing* FirstKeySpring(const std::shared_ptr<pagx::PAGXDocument>& doc) {
  auto* channel = FirstFloatChannel(doc);
  if (channel == nullptr || channel->keyframes.empty()) {
    return nullptr;
  }
  return &channel->keyframes[0].spring;
}

// Returns the first transition of the document's first state machine region, or null.
inline const pagx::StateTransition* FirstStateTransition(
    const std::shared_ptr<pagx::PAGXDocument>& doc) {
  if (doc == nullptr) {
    return nullptr;
  }
  for (const auto& node : doc->nodes) {
    if (node == nullptr || node->nodeType() != pagx::NodeType::StateMachine) {
      continue;
    }
    auto* machine = static_cast<pagx::StateMachine*>(node.get());
    if (machine->regions.empty() || machine->regions[0] == nullptr ||
        machine->regions[0]->transitions.empty()) {
      continue;
    }
    return machine->regions[0]->transitions[0];
  }
  return nullptr;
}

// Builds a physical-v1 spring with the given parameters.
inline pagx::SpringEasing MakePhysicalSpring(float stiffness, float damping, float mass) {
  pagx::SpringEasing spring = {};
  spring.model = pagx::SpringEasingModel::PhysicalV1;
  spring.stiffness = stiffness;
  spring.damping = damping;
  spring.mass = mass;
  return spring;
}

// Builds a normalized-v1 spring with the given bounce.
inline pagx::SpringEasing MakeNormalizedSpring(float bounce) {
  pagx::SpringEasing spring = {};
  spring.model = pagx::SpringEasingModel::NormalizedV1;
  spring.bounce = bounce;
  return spring;
}

// Builds a spring-interpolated float keyframe.
inline pagx::Keyframe<float> MakeSpringFloatKey(pagx::Frame time, float value,
                                                const pagx::SpringEasing& spring) {
  pagx::Keyframe<float> key = {};
  key.time = time;
  key.value = value;
  key.interpolation = pagx::KeyframeInterpolationType::Spring;
  key.spring = spring;
  return key;
}

// Evaluates a spring segment's progress through the shared keyframe evaluator.
inline double PhysicalSpringValue(const pagx::SpringEasing& spring, double progress,
                                  double durationSeconds) {
  return pagx::EvaluateKeyframeInterpolationProgress(pagx::KeyframeInterpolationType::Spring,
                                                     pagx::Point{}, pagx::Point{}, spring, progress,
                                                     durationSeconds);
}

// Evaluates a normalized-v1 bounce at the given segment progress.
inline double NormalizedSpringProgress(float bounce, double progress) {
  return PhysicalSpringValue(MakeNormalizedSpring(bounce), progress, 0.0);
}

// Verifies that a trailing physical spring on a discrete keyframe sequence never leaks past the
// last keyframe boundary.
template <typename T>
inline void ExpectDiscreteTrailingSpringReturnsLast(const T& firstValue, const T& lastValue) {
  auto spring = MakePhysicalSpring(100.0f, 5.0f, 1.0f);
  pagx::Keyframe<T> left = {};
  left.time = 0;
  left.value = firstValue;
  left.interpolation = pagx::KeyframeInterpolationType::Spring;
  left.spring = spring;
  pagx::Keyframe<T> right = {};
  right.time = 60;
  right.value = lastValue;
  right.interpolation = pagx::KeyframeInterpolationType::Linear;
  std::vector<pagx::Keyframe<T>> keyframes = {left, right};
  EXPECT_EQ(pagx::EvaluateKeyframeSequence<T>(keyframes, 59.0, false, 60.0f), firstValue);
  EXPECT_EQ(pagx::EvaluateKeyframeSequence<T>(keyframes, 60.0, false, 60.0f), lastValue);
  EXPECT_EQ(pagx::EvaluateKeyframeSequence<T>(keyframes, 90.0, false, 60.0f), lastValue);
  EXPECT_EQ(pagx::EvaluateKeyframeSequence<T>(keyframes, 167.0, false, 60.0f), lastValue);
}

}  // namespace pag
