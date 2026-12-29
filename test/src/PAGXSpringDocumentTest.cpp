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

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>
#include "PAGXSpringTestUtils.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/SpringEasingRawMetadata.h"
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

static pagx::StateTransition* FindFirstTransition(pagx::PAGXDocument* doc) {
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

static std::string KeyElementAtTime(const std::string& xml, const std::string& time) {
  const std::string prefix = "<Key time=\"" + time + "\"";
  auto begin = xml.find(prefix);
  if (begin == std::string::npos) {
    return {};
  }
  auto end = xml.find("/>", begin);
  if (end == std::string::npos) {
    return {};
  }
  return xml.substr(begin, end - begin + 2);
}

static std::vector<std::string> KeyElementsAtTime(const std::string& xml, const std::string& time) {
  std::vector<std::string> elements = {};
  const std::string prefix = "<Key time=\"" + time + "\"";
  size_t begin = xml.find(prefix);
  while (begin != std::string::npos) {
    auto end = xml.find("/>", begin);
    if (end == std::string::npos) {
      break;
    }
    elements.push_back(xml.substr(begin, end - begin + 2));
    begin = xml.find(prefix, end + 2);
  }
  return elements;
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
  EXPECT_TRUE(loadedProp->keyframes[0].spring.isValid());
  EXPECT_EQ(
      pagx::detail::SpringRawMetadataAccess::GetKeyframeRaw(
          loaded.get(), loadedProp, loadedProp->keyframes[0].time, loadedProp->keyframes[0].spring),
      nullptr);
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
  EXPECT_TRUE(loadedProp->keyframes[0].spring.isValid());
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
  EXPECT_TRUE(loadedTransition->spring.isValid());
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
 * Test case: an invalid spring declaration exports verbatim while its failed fields hold quiet
 * NaN, and exports the edited fields once the caller makes the spring valid.
 */
PAGX_TEST(PAGXSpringDocumentTest, ModifiedInvalidSpringExportsEditedFields) {
  auto doc = MakeSpringKey("interpolation=\"spring\"");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasSpringError(doc, "requires a 'springBounce'"));
  auto* channel = FirstFloatChannel(doc);
  ASSERT_NE(channel, nullptr);
  ASSERT_FALSE(channel->keyframes.empty());
  EXPECT_FALSE(channel->keyframes[0].spring.isValid());
  EXPECT_TRUE(std::isnan(channel->keyframes[0].spring.bounce));
  ASSERT_NE(pagx::detail::SpringRawMetadataAccess::GetKeyframeRaw(
                doc.get(), channel, channel->keyframes[0].time, channel->keyframes[0].spring),
            nullptr);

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
  EXPECT_FALSE(transition->spring.isValid());

  const std::string exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exported.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_NE(exported.find("springBounce=\"1.5\""), std::string::npos);
  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(HasSpringError(reloaded, "springBounce must be within [-0.5, 1]"));
}

/**
 * Test case: an out-of-range springBounce marks the spring invalid with quiet NaN; assigning a
 * valid bounce makes the spring valid immediately and exports the edited value instead of the
 * retained raw declaration.
 */
PAGX_TEST(PAGXSpringDocumentTest, CorrectedOutOfRangeBounceExportsEditedValue) {
  auto doc = MakeSpringKey("interpolation=\"spring\" springBounce=\"1.5\"");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasSpringError(doc, "springBounce must be within [-0.5, 1]"));
  auto* channel = FirstFloatChannel(doc);
  ASSERT_NE(channel, nullptr);
  ASSERT_FALSE(channel->keyframes.empty());
  auto& spring = channel->keyframes[0].spring;
  EXPECT_FALSE(spring.isValid());
  EXPECT_TRUE(std::isnan(spring.bounce));
  ASSERT_NE(pagx::detail::SpringRawMetadataAccess::GetKeyframeRaw(
                doc.get(), channel, channel->keyframes[0].time, channel->keyframes[0].spring),
            nullptr);

  spring.bounce = 0.0f;
  EXPECT_TRUE(spring.isValid());
  const std::string exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exported.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_NE(exported.find("springBounce=\"0\""), std::string::npos);
  EXPECT_NE(exported.find("springModel=\"normalized-v1\""), std::string::npos);
  EXPECT_EQ(exported.find("springBounce=\"1.5\""), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
  const auto* reloadedSpring = FirstKeySpring(reloaded);
  ASSERT_NE(reloadedSpring, nullptr);
  EXPECT_TRUE(reloadedSpring->isValid());
  EXPECT_FLOAT_EQ(reloadedSpring->bounce, 0.0f);
}

/**
 * Test case: a physical spring missing springMass reports the missing attribute, keeps the parsed
 * stiffness, damping and model, and exports all three parameters once the caller supplies mass.
 */
PAGX_TEST(PAGXSpringDocumentTest, PhysicalSpringMissingMassKeepsParsedFields) {
  auto doc = MakeSpringKey(
      "interpolation=\"spring\" springModel=\"physical-v1\" springStiffness=\"120\" "
      "springDamping=\"18\"");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasSpringError(doc, "requires a 'springMass'"));
  auto* channel = FirstFloatChannel(doc);
  ASSERT_NE(channel, nullptr);
  ASSERT_FALSE(channel->keyframes.empty());
  auto& key = channel->keyframes[0];
  EXPECT_EQ(key.spring.model, pagx::SpringEasingModel::PhysicalV1);
  EXPECT_FLOAT_EQ(key.spring.stiffness, 120.0f);
  EXPECT_FLOAT_EQ(key.spring.damping, 18.0f);
  EXPECT_TRUE(std::isnan(key.spring.mass));
  EXPECT_FALSE(key.spring.isValid());
  ASSERT_NE(pagx::detail::SpringRawMetadataAccess::GetKeyframeRaw(
                doc.get(), channel, channel->keyframes[0].time, channel->keyframes[0].spring),
            nullptr);

  key.spring.mass = 1.0f;
  EXPECT_TRUE(key.spring.isValid());
  const std::string exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exported.find("springModel=\"physical-v1\""), std::string::npos);
  EXPECT_NE(exported.find("springStiffness=\"120\""), std::string::npos);
  EXPECT_NE(exported.find("springDamping=\"18\""), std::string::npos);
  EXPECT_NE(exported.find("springMass=\"1\""), std::string::npos);
  EXPECT_EQ(exported.find("springBounce"), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
  const auto* reloadedSpring = FirstKeySpring(reloaded);
  ASSERT_NE(reloadedSpring, nullptr);
  EXPECT_EQ(reloadedSpring->model, pagx::SpringEasingModel::PhysicalV1);
  EXPECT_FLOAT_EQ(reloadedSpring->stiffness, 120.0f);
  EXPECT_FLOAT_EQ(reloadedSpring->damping, 18.0f);
  EXPECT_FLOAT_EQ(reloadedSpring->mass, 1.0f);
  EXPECT_TRUE(reloadedSpring->isValid());
}

/**
 * Test case: a non-Spring declaration with stray spring attributes does not retain a raw spring
 * sidecar; changing its interpolation to Spring exports the current default spring instead of
 * resurrecting the discarded authored attributes.
 */
PAGX_TEST(PAGXSpringDocumentTest, NonSpringAttributesDoNotReviveAsRawSpring) {
  auto keyDoc = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"hold\" springBounce=\"0.25\""));
  ASSERT_NE(keyDoc, nullptr);
  EXPECT_TRUE(HasSpringError(keyDoc, "require interpolation=\"spring\""));
  auto* keyChannel = FirstFloatChannel(keyDoc);
  ASSERT_NE(keyChannel, nullptr);
  ASSERT_FALSE(keyChannel->keyframes.empty());
  EXPECT_EQ(
      pagx::detail::SpringRawMetadataAccess::GetKeyframeRaw(
          keyDoc.get(), keyChannel, keyChannel->keyframes[0].time, keyChannel->keyframes[0].spring),
      nullptr);
  EXPECT_TRUE(keyChannel->keyframes[0].spring.isValid());
  keyChannel->keyframes[0].interpolation = pagx::KeyframeInterpolationType::Spring;
  const std::string keyXml = pagx::PAGXExporter::ToXML(*keyDoc);
  EXPECT_NE(keyXml.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_NE(keyXml.find("springBounce=\"0\""), std::string::npos);
  EXPECT_EQ(keyXml.find("springBounce=\"0.25\""), std::string::npos);

  auto transitionDoc = pagx::PAGXImporter::FromXML(
      MakeSpringTransitionDocument("interpolation=\"hold\" springBounce=\"0.25\""));
  ASSERT_NE(transitionDoc, nullptr);
  EXPECT_TRUE(HasSpringError(transitionDoc, "require interpolation=\"spring\""));
  auto* transition = FindFirstTransition(transitionDoc.get());
  ASSERT_NE(transition, nullptr);
  EXPECT_EQ(pagx::detail::SpringRawMetadataAccess::GetTransitionRaw(transitionDoc.get(), transition,
                                                                    transition->spring),
            nullptr);
  EXPECT_TRUE(transition->spring.isValid());
  transition->interpolation = pagx::KeyframeInterpolationType::Spring;
  const std::string transitionXml = pagx::PAGXExporter::ToXML(*transitionDoc);
  EXPECT_NE(transitionXml.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_NE(transitionXml.find("springBounce=\"0\""), std::string::npos);
  EXPECT_EQ(transitionXml.find("springBounce=\"0.25\""), std::string::npos);
}

/**
 * Test case: a programmatically assigned unknown spring model has no authored declaration to
 * preserve, so export falls back to Linear and writes no spring attributes.
 */
PAGX_TEST(PAGXSpringDocumentTest, UnknownProgrammaticSpringModelExportsLinear) {
  auto keyDoc = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springBounce=\"0.25\""));
  ASSERT_NE(keyDoc, nullptr);
  auto* channel = FirstFloatChannel(keyDoc);
  ASSERT_NE(channel, nullptr);
  ASSERT_FALSE(channel->keyframes.empty());
  channel->keyframes[0].spring.model = static_cast<pagx::SpringEasingModel>(99);
  const std::string keyXml = pagx::PAGXExporter::ToXML(*keyDoc);
  EXPECT_EQ(keyXml.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_EQ(keyXml.find("springModel"), std::string::npos);
  EXPECT_EQ(keyXml.find("springBounce"), std::string::npos);
  auto reloaded = pagx::PAGXImporter::FromXML(keyXml);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
  const auto* reloadedChannel = FirstFloatChannel(reloaded);
  ASSERT_NE(reloadedChannel, nullptr);
  ASSERT_FALSE(reloadedChannel->keyframes.empty());
  EXPECT_EQ(reloadedChannel->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Linear);

  auto transitionDoc = pagx::PAGXImporter::FromXML(
      MakeSpringTransitionDocument("interpolation=\"spring\" springBounce=\"0.25\""));
  ASSERT_NE(transitionDoc, nullptr);
  auto* transition = FindFirstTransition(transitionDoc.get());
  ASSERT_NE(transition, nullptr);
  transition->spring.model = static_cast<pagx::SpringEasingModel>(99);
  const std::string transitionXml = pagx::PAGXExporter::ToXML(*transitionDoc);
  EXPECT_EQ(transitionXml.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_EQ(transitionXml.find("springModel"), std::string::npos);
  EXPECT_EQ(transitionXml.find("springBounce"), std::string::npos);
}

/**
 * Test case: an invalid known spring model without raw attributes writes only its finite fields,
 * so export never turns a non-finite marker into a valid zero value on reload.
 */
PAGX_TEST(PAGXSpringDocumentTest, InvalidKnownSpringWithoutRawSkipsNonFiniteFields) {
  auto normalizedDoc = MakeSpringKey("interpolation=\"spring\" springBounce=\"1.5\"");
  ASSERT_NE(normalizedDoc, nullptr);
  auto* normalizedChannel = FirstFloatChannel(normalizedDoc);
  ASSERT_NE(normalizedChannel, nullptr);
  ASSERT_FALSE(normalizedChannel->keyframes.empty());
  pagx::detail::SpringRawMetadataAccess::SetKeyframeRaw(
      normalizedDoc.get(), normalizedChannel, normalizedChannel->keyframes[0].time,
      normalizedChannel->keyframes[0].spring, nullptr);
  const std::string normalizedXml = pagx::PAGXExporter::ToXML(*normalizedDoc);
  EXPECT_NE(normalizedXml.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_NE(normalizedXml.find("springModel=\"normalized-v1\""), std::string::npos);
  EXPECT_EQ(normalizedXml.find("springBounce"), std::string::npos);
  auto normalizedReloaded = pagx::PAGXImporter::FromXML(normalizedXml);
  ASSERT_NE(normalizedReloaded, nullptr);
  EXPECT_TRUE(HasSpringError(normalizedReloaded, "requires a 'springBounce'"));

  auto physicalDoc = MakeSpringKey(
      "interpolation=\"spring\" springModel=\"physical-v1\" springStiffness=\"120\" "
      "springDamping=\"18\"");
  ASSERT_NE(physicalDoc, nullptr);
  auto* physicalChannel = FirstFloatChannel(physicalDoc);
  ASSERT_NE(physicalChannel, nullptr);
  ASSERT_FALSE(physicalChannel->keyframes.empty());
  pagx::detail::SpringRawMetadataAccess::SetKeyframeRaw(
      physicalDoc.get(), physicalChannel, physicalChannel->keyframes[0].time,
      physicalChannel->keyframes[0].spring, nullptr);
  const std::string physicalXml = pagx::PAGXExporter::ToXML(*physicalDoc);
  EXPECT_NE(physicalXml.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_NE(physicalXml.find("springModel=\"physical-v1\""), std::string::npos);
  EXPECT_NE(physicalXml.find("springStiffness=\"120\""), std::string::npos);
  EXPECT_NE(physicalXml.find("springDamping=\"18\""), std::string::npos);
  EXPECT_EQ(physicalXml.find("springMass"), std::string::npos);
  auto physicalReloaded = pagx::PAGXImporter::FromXML(physicalXml);
  ASSERT_NE(physicalReloaded, nullptr);
  EXPECT_TRUE(HasSpringError(physicalReloaded, "requires a 'springMass'"));
}

/**
 * Test case: invalid spring declarations keep their authored raw attributes attached to their
 * keyframe time when keys are inserted, erased or reordered.
 */
PAGX_TEST(PAGXSpringDocumentTest, InvalidSpringRawFollowsKeyframeTimeAcrossInsertEraseReorder) {
  const std::string xml = R"PAGX(<pagx width="100" height="100">
  <Layer id="box">
    <Rectangle position="50,50" size="80,60"/>
    <Fill color="#00FF00"/>
  </Layer>
  <Animations>
    <Animation id="a" duration="60" frameRate="60">
      <Object target="box">
        <Channel name="alpha" type="float">
          <Key time="0" value="0"/>
          <Key time="20" value="0.25" interpolation="spring" springBounce="1.5"/>
          <Key time="40" value="0.5"/>
          <Key time="60" value="0.75" interpolation="spring" springModel="physical-v1" springStiffness="120" springDamping="18"/>
        </Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>
)PAGX";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasSpringError(doc, "springBounce must be within [-0.5, 1]"));
  EXPECT_TRUE(HasSpringError(doc, "requires a 'springMass'"));
  auto* channel = FirstFloatChannel(doc);
  ASSERT_NE(channel, nullptr);
  ASSERT_EQ(channel->keyframes.size(), 4u);

  auto exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(KeyElementAtTime(exported, "20").find("springBounce=\"1.5\""), std::string::npos);
  EXPECT_NE(KeyElementAtTime(exported, "60").find("springStiffness=\"120\""), std::string::npos);
  EXPECT_NE(KeyElementAtTime(exported, "60").find("springDamping=\"18\""), std::string::npos);
  EXPECT_EQ(KeyElementAtTime(exported, "60").find("springMass"), std::string::npos);

  pagx::Keyframe<float> inserted = {};
  inserted.time = 10;
  inserted.value = 0.1f;
  channel->keyframes.insert(channel->keyframes.begin() + 1, inserted);
  ASSERT_EQ(channel->keyframes.size(), 5u);
  exported = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(KeyElementAtTime(exported, "10").empty());
  EXPECT_EQ(KeyElementAtTime(exported, "10").find("spring"), std::string::npos);
  EXPECT_NE(KeyElementAtTime(exported, "20").find("springBounce=\"1.5\""), std::string::npos);
  EXPECT_NE(KeyElementAtTime(exported, "60").find("springStiffness=\"120\""), std::string::npos);

  channel->keyframes.erase(channel->keyframes.begin());
  ASSERT_EQ(channel->keyframes.size(), 4u);
  exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(KeyElementAtTime(exported, "20").find("springBounce=\"1.5\""), std::string::npos);
  EXPECT_NE(KeyElementAtTime(exported, "60").find("springStiffness=\"120\""), std::string::npos);

  std::reverse(channel->keyframes.begin(), channel->keyframes.end());
  ASSERT_EQ(channel->keyframes.front().time, 60);
  exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(KeyElementAtTime(exported, "20").find("springBounce=\"1.5\""), std::string::npos);
  EXPECT_NE(KeyElementAtTime(exported, "60").find("springDamping=\"18\""), std::string::npos);

  for (auto it = channel->keyframes.begin(); it != channel->keyframes.end(); ++it) {
    if (it->time == 20) {
      channel->keyframes.erase(it);
      break;
    }
  }
  exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_EQ(exported.find("springBounce=\"1.5\""), std::string::npos);
  EXPECT_NE(KeyElementAtTime(exported, "60").find("springStiffness=\"120\""), std::string::npos);
}

/**
 * Test case: raw spring metadata is validated against both time and spring parameters on export,
 * so editing the key time or replacing the invalid spring does not reuse stale raw attributes.
 */
PAGX_TEST(PAGXSpringDocumentTest, InvalidSpringRawRequiresMatchingTimeAndSpring) {
  auto doc = MakeSpringKey("interpolation=\"spring\" springBounce=\"1.5\"");
  ASSERT_NE(doc, nullptr);
  auto* channel = FirstFloatChannel(doc);
  ASSERT_NE(channel, nullptr);
  ASSERT_FALSE(channel->keyframes.empty());

  channel->keyframes[0].time = 15;
  auto exported = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(KeyElementAtTime(exported, "15").empty());
  EXPECT_EQ(exported.find("springBounce=\"1.5\""), std::string::npos);

  channel->keyframes[0].time = 0;
  channel->keyframes[0].spring.bounce = 2.0f;
  exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_EQ(exported.find("springBounce=\"1.5\""), std::string::npos);

  auto transitionDoc = pagx::PAGXImporter::FromXML(
      MakeSpringTransitionDocument("interpolation=\"spring\" springBounce=\"1.5\""));
  ASSERT_NE(transitionDoc, nullptr);
  auto* transition = FindFirstTransition(transitionDoc.get());
  ASSERT_NE(transition, nullptr);
  transition->spring.bounce = 2.0f;
  auto transitionXml = pagx::PAGXExporter::ToXML(*transitionDoc);
  EXPECT_EQ(transitionXml.find("springBounce=\"1.5\""), std::string::npos);
}

/**
 * Test case: duplicate-time invalid spring keys with the same spring fingerprint each keep their
 * own raw declaration in export order instead of sharing or overwriting one metadata entry.
 */
PAGX_TEST(PAGXSpringDocumentTest, DuplicateTimeInvalidSpringRawStaysPerKeyframe) {
  const std::string xml = R"PAGX(<pagx width="100" height="100">
  <Layer id="box">
    <Rectangle position="50,50" size="80,60"/>
    <Fill color="#00FF00"/>
  </Layer>
  <Animations>
    <Animation id="a" duration="120" frameRate="60">
      <Object target="box">
        <Channel name="alpha" type="float">
          <Key time="0" value="0"/>
          <Key time="60" value="0.25" interpolation="spring" springBounce="1.5"/>
          <Key time="60" value="0.75" interpolation="spring"/>
          <Key time="120" value="1"/>
        </Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>
)PAGX";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  auto* channel = FirstFloatChannel(doc);
  ASSERT_NE(channel, nullptr);
  ASSERT_EQ(channel->keyframes.size(), 4u);
  EXPECT_FALSE(channel->keyframes[1].spring.isValid());
  EXPECT_FALSE(channel->keyframes[2].spring.isValid());
  EXPECT_TRUE(pagx::detail::SpringRawMetadataAccess::IsSameSpring(channel->keyframes[1].spring,
                                                                  channel->keyframes[2].spring));

  auto exported = pagx::PAGXExporter::ToXML(*doc);
  auto duplicateKeys = KeyElementsAtTime(exported, "60");
  ASSERT_EQ(duplicateKeys.size(), 2u);
  EXPECT_NE(duplicateKeys[0].find("springBounce=\"1.5\""), std::string::npos);
  EXPECT_EQ(duplicateKeys[1].find("springBounce"), std::string::npos);
}

}  // namespace pag
