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

#include <memory>
#include <string>
#include "PAGXSpringTestUtils.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/State.h"
#include "pagx/nodes/StateMachine.h"
#include "pagx/nodes/StateRegion.h"
#include "pagx/nodes/StateTransition.h"
#include "utils/TestUtils.h"

namespace pag {

static pagx::StateMachine* FindFirstStateMachine(const std::shared_ptr<pagx::PAGXDocument>& doc) {
  if (doc == nullptr) {
    return nullptr;
  }
  for (const auto& node : doc->nodes) {
    if (node != nullptr && node->nodeType() == pagx::NodeType::StateMachine) {
      return static_cast<pagx::StateMachine*>(node.get());
    }
  }
  return nullptr;
}

/**
 * Test case: Spring interpolation preserves Bounce and the model through XML round-trip.
 */
PAGX_TEST(PAGXSpringDocumentTest, SpringInterpolationRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);

  auto animation = doc->makeNode<pagx::Animation>("spring");
  animation->duration = 60;
  doc->animations.push_back(animation);

  auto object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  animation->objects.push_back(object);

  auto prop = doc->makeNode<pagx::TypedChannel<float>>();
  prop->name = "alpha";

  pagx::Keyframe<float> first = {};
  first.time = 0;
  first.value = 0.0f;
  first.interpolation = pagx::KeyframeInterpolationType::Spring;
  first.spring.bounce = 0.35f;
  prop->keyframes.push_back(first);

  pagx::Keyframe<float> second = {};
  second.time = 60;
  second.value = 1.0f;
  prop->keyframes.push_back(second);
  object->channels.push_back(prop);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_NE(xml.find("springModel=\"normalized-v1\""), std::string::npos);

  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());
  ASSERT_EQ(loaded->animations.size(), 1u);
  auto* loadedAnimation = static_cast<pagx::Animation*>(loaded->animations[0]);
  auto* loadedProp =
      static_cast<pagx::TypedChannel<float>*>(loadedAnimation->objects[0]->channels[0]);
  ASSERT_EQ(loadedProp->keyframes.size(), 2u);
  EXPECT_EQ(loadedProp->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Spring);
  EXPECT_FLOAT_EQ(loadedProp->keyframes[0].spring.bounce, 0.35f);
  EXPECT_EQ(loadedProp->keyframes[0].spring.model, pagx::SpringEasingModel::NormalizedV1);
  EXPECT_TRUE(loadedProp->keyframes[0].spring.valid);
  EXPECT_EQ(loadedProp->keyframes[0].rawSpring, nullptr);
  EXPECT_EQ(loadedProp->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Linear);
}

/**
 * Test case: physical spring parameters survive XML round-trip.
 */
PAGX_TEST(PAGXSpringDocumentTest, PhysicalSpringInterpolationRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);

  auto animation = doc->makeNode<pagx::Animation>("spring");
  animation->duration = 60;
  doc->animations.push_back(animation);

  auto object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  animation->objects.push_back(object);

  auto prop = doc->makeNode<pagx::TypedChannel<float>>();
  prop->name = "alpha";

  pagx::Keyframe<float> first = {};
  first.time = 0;
  first.value = 0.0f;
  first.interpolation = pagx::KeyframeInterpolationType::Spring;
  first.spring.model = pagx::SpringEasingModel::PhysicalV1;
  first.spring.stiffness = 120.0f;
  first.spring.damping = 18.0f;
  first.spring.mass = 1.0f;
  prop->keyframes.push_back(first);

  pagx::Keyframe<float> second = {};
  second.time = 60;
  second.value = 1.0f;
  prop->keyframes.push_back(second);
  object->channels.push_back(prop);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_NE(xml.find("springModel=\"physical-v1\""), std::string::npos);
  EXPECT_NE(xml.find("springStiffness=\"120\""), std::string::npos);
  EXPECT_NE(xml.find("springDamping=\"18\""), std::string::npos);
  EXPECT_NE(xml.find("springMass=\"1\""), std::string::npos);
  EXPECT_EQ(xml.find("springBounce"), std::string::npos);

  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());
  ASSERT_EQ(loaded->animations.size(), 1u);
  auto* loadedAnimation = static_cast<pagx::Animation*>(loaded->animations[0]);
  auto* loadedProp =
      static_cast<pagx::TypedChannel<float>*>(loadedAnimation->objects[0]->channels[0]);
  ASSERT_EQ(loadedProp->keyframes.size(), 2u);
  EXPECT_EQ(loadedProp->keyframes[0].spring.model, pagx::SpringEasingModel::PhysicalV1);
  EXPECT_FLOAT_EQ(loadedProp->keyframes[0].spring.stiffness, 120.0f);
  EXPECT_FLOAT_EQ(loadedProp->keyframes[0].spring.damping, 18.0f);
  EXPECT_FLOAT_EQ(loadedProp->keyframes[0].spring.mass, 1.0f);
  EXPECT_TRUE(loadedProp->keyframes[0].spring.valid);
}

/**
 * Test case: a Transition using Spring interpolation preserves its Bounce and model through XML
 * round-trip.
 */
PAGX_TEST(PAGXSpringDocumentTest, StateTransitionSpringRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto sm = doc->makeNode<pagx::StateMachine>("btnSM");
  doc->animations.push_back(sm);

  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "visual";
  region->initialState = "normal";
  sm->regions.push_back(region);

  auto state = doc->makeNode<pagx::AnimationState>();
  state->name = "normal";
  region->states.push_back(state);

  auto transition = doc->makeNode<pagx::StateTransition>();
  transition->from = "normal";
  transition->to = "normal";
  transition->duration = 10;
  transition->interpolation = pagx::KeyframeInterpolationType::Spring;
  transition->spring.bounce = -0.2f;
  region->transitions.push_back(transition);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("interpolation=\"spring\""), std::string::npos);

  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());

  auto* loadedSM = FindFirstStateMachine(loaded);
  ASSERT_TRUE(loadedSM != nullptr);
  ASSERT_EQ(loadedSM->regions.size(), 1u);
  ASSERT_EQ(loadedSM->regions[0]->transitions.size(), 1u);
  auto* loadedTransition = loadedSM->regions[0]->transitions[0];
  EXPECT_EQ(loadedTransition->interpolation, pagx::KeyframeInterpolationType::Spring);
  EXPECT_FLOAT_EQ(loadedTransition->spring.bounce, -0.2f);
  EXPECT_EQ(loadedTransition->spring.model, pagx::SpringEasingModel::NormalizedV1);
  EXPECT_TRUE(loadedTransition->spring.valid);
}

/**
 * Test case: a Transition using a physical spring preserves its three parameters through XML
 * round-trip.
 */
PAGX_TEST(PAGXSpringDocumentTest, StateTransitionPhysicalSpringRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto sm = doc->makeNode<pagx::StateMachine>("btnSM");
  doc->animations.push_back(sm);

  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "visual";
  region->initialState = "normal";
  sm->regions.push_back(region);

  auto state = doc->makeNode<pagx::AnimationState>();
  state->name = "normal";
  region->states.push_back(state);

  auto transition = doc->makeNode<pagx::StateTransition>();
  transition->from = "normal";
  transition->to = "normal";
  transition->duration = 10;
  transition->interpolation = pagx::KeyframeInterpolationType::Spring;
  transition->spring.model = pagx::SpringEasingModel::PhysicalV1;
  transition->spring.stiffness = 120.0f;
  transition->spring.damping = 18.0f;
  transition->spring.mass = 1.0f;
  region->transitions.push_back(transition);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("springModel=\"physical-v1\""), std::string::npos);

  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());

  auto* loadedSM = FindFirstStateMachine(loaded);
  ASSERT_TRUE(loadedSM != nullptr);
  ASSERT_EQ(loadedSM->regions.size(), 1u);
  ASSERT_EQ(loadedSM->regions[0]->transitions.size(), 1u);
  auto* loadedTransition = loadedSM->regions[0]->transitions[0];
  EXPECT_EQ(loadedTransition->spring.model, pagx::SpringEasingModel::PhysicalV1);
  EXPECT_FLOAT_EQ(loadedTransition->spring.stiffness, 120.0f);
  EXPECT_FLOAT_EQ(loadedTransition->spring.damping, 18.0f);
  EXPECT_FLOAT_EQ(loadedTransition->spring.mass, 1.0f);
  EXPECT_FLOAT_EQ(loadedTransition->spring.bounce, 0.0f);
}

/**
 * Test case: an invalid spring declaration exports verbatim while its parsed fields remain the
 * placeholder, and exports the edited fields once the caller changes them.
 */
PAGX_TEST(PAGXSpringDocumentTest, ModifiedInvalidSpringExportsEditedFields) {
  auto doc = MakeSpringKey("interpolation=\"spring\"");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasSpringError(doc, "requires a 'springBounce'"));
  auto* channel = FirstFloatChannel(doc);
  ASSERT_NE(channel, nullptr);
  ASSERT_FALSE(channel->keyframes.empty());
  EXPECT_FALSE(channel->keyframes[0].spring.valid);
  ASSERT_NE(channel->keyframes[0].rawSpring, nullptr);

  const std::string preserved = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(preserved.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_EQ(preserved.find("springBounce"), std::string::npos);

  channel->keyframes[0].spring.bounce = 0.25f;
  const std::string edited = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(edited.find("springBounce=\"0.25\""), std::string::npos);
  EXPECT_NE(edited.find("springModel=\"normalized-v1\""), std::string::npos);
  auto reloaded = pagx::PAGXImporter::FromXML(edited);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
  const auto* reloadedSpring = FirstKeySpring(reloaded);
  ASSERT_NE(reloadedSpring, nullptr);
  EXPECT_FLOAT_EQ(reloadedSpring->bounce, 0.25f);
}

/**
 * Test case: an invalid spring transition declaration keeps its authored attributes on export so
 * reloading reports the same error.
 */
PAGX_TEST(PAGXSpringDocumentTest, InvalidTransitionSpringDeclarationSurvivesExport) {
  auto doc = pagx::PAGXImporter::FromXML(
      MakeSpringTransitionDocument("interpolation=\"spring\" springBounce=\"1.5\""));
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasSpringError(doc, "springBounce must be within [-0.5, 1]"));
  const auto* transition = FirstStateTransition(doc);
  ASSERT_NE(transition, nullptr);
  EXPECT_FALSE(transition->spring.valid);

  const std::string exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exported.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_NE(exported.find("springBounce=\"1.5\""), std::string::npos);
  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(HasSpringError(reloaded, "springBounce must be within [-0.5, 1]"));
}

}  // namespace pag
