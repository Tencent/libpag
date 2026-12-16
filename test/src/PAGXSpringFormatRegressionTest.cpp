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

#include <cstdlib>
#include <limits>
#include <memory>
#include <string>
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/StateMachine.h"
#include "pagx/nodes/StateRegion.h"
#include "pagx/nodes/StateTransition.h"
#include "pagx/utils/StringParser.h"
#include "utils/TestUtils.h"

namespace pag {

static bool HasSpringError(const std::shared_ptr<pagx::PAGXDocument>& doc,
                           const std::string& needle) {
  for (const auto& error : doc->errors) {
    if (error.find(needle) != std::string::npos) {
      return true;
    }
  }
  return false;
}

static std::string MakeSpringKeyDocument(const std::string& keyAttributes) {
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

static std::string MakeSpringTransitionDocument(const std::string& transitionAttributes) {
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

static const pagx::SpringEasing* FirstKeySpring(const std::shared_ptr<pagx::PAGXDocument>& doc) {
  if (doc == nullptr || doc->animations.empty()) {
    return nullptr;
  }
  auto* animation = static_cast<pagx::Animation*>(doc->animations[0]);
  if (animation == nullptr || animation->objects.empty() || animation->objects[0] == nullptr ||
      animation->objects[0]->channels.empty()) {
    return nullptr;
  }
  auto* channel = static_cast<pagx::TypedChannel<float>*>(animation->objects[0]->channels[0]);
  if (channel == nullptr || channel->keyframes.empty()) {
    return nullptr;
  }
  return &channel->keyframes[0].spring;
}

static const pagx::StateTransition* FirstStateTransition(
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

PAGX_TEST(PAGXSpringFormatRegressionTest, FloatToStringRoundTripsFixedDecimal) {
  const float tiny = 0.0000000016f;
  const std::string tinyText = pagx::FloatToString(tiny);
  EXPECT_EQ(tinyText.find('e'), std::string::npos);
  EXPECT_EQ(tinyText.find('E'), std::string::npos);
  EXPECT_EQ(std::strtof(tinyText.c_str(), nullptr), tiny);

  const float subnormal = std::numeric_limits<float>::denorm_min();
  const std::string subnormalText = pagx::FloatToString(subnormal);
  EXPECT_EQ(subnormalText.find('e'), std::string::npos);
  EXPECT_EQ(subnormalText.find('E'), std::string::npos);
  EXPECT_EQ(std::strtof(subnormalText.c_str(), nullptr), subnormal);

  const float maxValue = std::numeric_limits<float>::max();
  const std::string maxText = pagx::FloatToString(maxValue);
  EXPECT_EQ(maxText.find('e'), std::string::npos);
  EXPECT_EQ(maxText.find('E'), std::string::npos);
  EXPECT_EQ(std::strtof(maxText.c_str(), nullptr), maxValue);

  const float negative = -0.0000000016f;
  const std::string negativeText = pagx::FloatToString(negative);
  EXPECT_EQ(negativeText[0], '-');
  EXPECT_EQ(negativeText.find('e'), std::string::npos);
  EXPECT_EQ(negativeText.find('E'), std::string::npos);
  EXPECT_EQ(std::strtof(negativeText.c_str(), nullptr), negative);

  EXPECT_EQ(pagx::FloatToString(0.0f), "0");
  EXPECT_EQ(pagx::FloatToString(-0.0f), "0");
  EXPECT_EQ(pagx::FloatToString(std::numeric_limits<float>::quiet_NaN()), "0");
  EXPECT_EQ(pagx::FloatToString(std::numeric_limits<float>::infinity()), "0");
  EXPECT_EQ(pagx::FloatToString(-std::numeric_limits<float>::infinity()), "0");
}

PAGX_TEST(PAGXSpringFormatRegressionTest, SpringKeyTinyPhysicalParametersRoundTrip) {
  const float stiffness = 0.000000001f;
  const float damping = 0.0000000016f;
  const float mass = 0.000000001f;
  auto doc = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springModel=\"physical-v1\" "
                            "springStiffness=\"0.000000001\" springDamping=\"0.0000000016\" "
                            "springMass=\"0.000000001\""));
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
  const auto* spring = FirstKeySpring(doc);
  ASSERT_NE(spring, nullptr);
  EXPECT_FLOAT_EQ(spring->stiffness, stiffness);
  EXPECT_FLOAT_EQ(spring->damping, damping);
  EXPECT_FLOAT_EQ(spring->mass, mass);

  const std::string exported = pagx::PAGXExporter::ToXML(*doc);
  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
  const auto* reloadedSpring = FirstKeySpring(reloaded);
  ASSERT_NE(reloadedSpring, nullptr);
  EXPECT_FLOAT_EQ(reloadedSpring->stiffness, stiffness);
  EXPECT_FLOAT_EQ(reloadedSpring->damping, damping);
  EXPECT_FLOAT_EQ(reloadedSpring->mass, mass);
}

PAGX_TEST(PAGXSpringFormatRegressionTest, SpringTransitionTinyPhysicalParametersRoundTrip) {
  const float stiffness = 0.000000001f;
  const float damping = 0.0000000016f;
  const float mass = 0.000000001f;
  auto doc = pagx::PAGXImporter::FromXML(
      MakeSpringTransitionDocument("interpolation=\"spring\" springModel=\"physical-v1\" "
                                   "springStiffness=\"0.000000001\" springDamping=\"0.0000000016\" "
                                   "springMass=\"0.000000001\""));
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
  const auto* transition = FirstStateTransition(doc);
  ASSERT_NE(transition, nullptr);
  EXPECT_FLOAT_EQ(transition->spring.stiffness, stiffness);
  EXPECT_FLOAT_EQ(transition->spring.damping, damping);
  EXPECT_FLOAT_EQ(transition->spring.mass, mass);

  const std::string exported = pagx::PAGXExporter::ToXML(*doc);
  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
  const auto* reloadedTransition = FirstStateTransition(reloaded);
  ASSERT_NE(reloadedTransition, nullptr);
  EXPECT_FLOAT_EQ(reloadedTransition->spring.stiffness, stiffness);
  EXPECT_FLOAT_EQ(reloadedTransition->spring.damping, damping);
  EXPECT_FLOAT_EQ(reloadedTransition->spring.mass, mass);
}

PAGX_TEST(PAGXSpringFormatRegressionTest, UnknownSpringModelPreservedOnExport) {
  auto doc = pagx::PAGXImporter::FromXML(MakeSpringKeyDocument(
      "interpolation=\"spring\" springModel=\"physical-v2\" springStiffness=\"120.5\" "
      "springDamping=\"18\" springMass=\"2\""));
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasSpringError(doc, "Unsupported springModel"));

  const std::string exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exported.find("springModel=\"physical-v2\""), std::string::npos);
  EXPECT_NE(exported.find("springStiffness=\"120.5\""), std::string::npos);
  EXPECT_NE(exported.find("springDamping=\"18\""), std::string::npos);
  EXPECT_NE(exported.find("springMass=\"2\""), std::string::npos);
  EXPECT_EQ(exported.find("normalized-v1"), std::string::npos);
  EXPECT_EQ(exported.find("springBounce=\"0\""), std::string::npos);
  EXPECT_EQ(exported.find("springBounce"), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(HasSpringError(reloaded, "Unsupported springModel"));
}

PAGX_TEST(PAGXSpringFormatRegressionTest, MissingSpringBounceStaysMissingOnExport) {
  auto missingAll = pagx::PAGXImporter::FromXML(MakeSpringKeyDocument("interpolation=\"spring\""));
  ASSERT_NE(missingAll, nullptr);
  EXPECT_TRUE(HasSpringError(missingAll, "requires a 'springBounce'"));
  const std::string missingAllXml = pagx::PAGXExporter::ToXML(*missingAll);
  EXPECT_NE(missingAllXml.find("interpolation=\"spring\""), std::string::npos);
  EXPECT_EQ(missingAllXml.find("springBounce"), std::string::npos);
  EXPECT_EQ(missingAllXml.find("springModel"), std::string::npos);
  auto missingAllReloaded = pagx::PAGXImporter::FromXML(missingAllXml);
  ASSERT_NE(missingAllReloaded, nullptr);
  EXPECT_TRUE(HasSpringError(missingAllReloaded, "requires a 'springBounce'"));

  auto modelOnly = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springModel=\"normalized-v1\""));
  ASSERT_NE(modelOnly, nullptr);
  EXPECT_TRUE(HasSpringError(modelOnly, "requires a 'springBounce'"));
  const std::string modelOnlyXml = pagx::PAGXExporter::ToXML(*modelOnly);
  EXPECT_NE(modelOnlyXml.find("springModel=\"normalized-v1\""), std::string::npos);
  EXPECT_EQ(modelOnlyXml.find("springBounce"), std::string::npos);
  auto modelOnlyReloaded = pagx::PAGXImporter::FromXML(modelOnlyXml);
  ASSERT_NE(modelOnlyReloaded, nullptr);
  EXPECT_TRUE(HasSpringError(modelOnlyReloaded, "requires a 'springBounce'"));
}

PAGX_TEST(PAGXSpringFormatRegressionTest, BezierTransitionSpringAttributesPreserved) {
  auto doc = pagx::PAGXImporter::FromXML(MakeSpringTransitionDocument(
      "interpolation=\"bezier\" bezierOut=\"0.2,0\" bezierIn=\"0.8,1\" "
      "springBounce=\"0.25\""));
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasSpringError(doc, "require interpolation=\"spring\""));

  const std::string exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exported.find("interpolation=\"bezier\""), std::string::npos);
  EXPECT_NE(exported.find("springBounce=\"0.25\""), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(HasSpringError(reloaded, "require interpolation=\"spring\""));
}

PAGX_TEST(PAGXSpringFormatRegressionTest, NonSpringKeySpringAttributesPreserved) {
  auto doc = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"hold\" springBounce=\"0.25\""));
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasSpringError(doc, "require interpolation=\"spring\""));

  const std::string exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exported.find("interpolation=\"hold\""), std::string::npos);
  EXPECT_NE(exported.find("springBounce=\"0.25\""), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(HasSpringError(reloaded, "require interpolation=\"spring\""));
}

PAGX_TEST(PAGXSpringFormatRegressionTest, SpringAttributesUseStrictDecimalParsing) {
  auto exponent = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springBounce=\"2e-1\""));
  ASSERT_NE(exponent, nullptr);
  EXPECT_TRUE(HasSpringError(exponent, "Invalid value '2e-1'"));

  auto hex = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springBounce=\"0x1p-1\""));
  ASSERT_NE(hex, nullptr);
  EXPECT_TRUE(HasSpringError(hex, "Invalid value '0x1p-1'"));

  auto outOfRange = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springBounce=\"1.00000001\""));
  ASSERT_NE(outOfRange, nullptr);
  EXPECT_TRUE(HasSpringError(outOfRange, "springBounce must be within [-0.5, 1]"));

  auto emptyModel = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springBounce=\"0.35\" springModel=\"\""));
  ASSERT_NE(emptyModel, nullptr);
  EXPECT_TRUE(HasSpringError(emptyModel, "springModel must not be empty"));

  auto validNormalized = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springBounce=\"0.35\""));
  ASSERT_NE(validNormalized, nullptr);
  EXPECT_TRUE(validNormalized->errors.empty());
  const auto* normalizedSpring = FirstKeySpring(validNormalized);
  ASSERT_NE(normalizedSpring, nullptr);
  EXPECT_FLOAT_EQ(normalizedSpring->bounce, 0.35f);

  auto validPhysical = pagx::PAGXImporter::FromXML(MakeSpringKeyDocument(
      "interpolation=\"spring\" springModel=\"physical-v1\" springStiffness=\"120\" "
      "springDamping=\"0.35\" springMass=\"1\""));
  ASSERT_NE(validPhysical, nullptr);
  EXPECT_TRUE(validPhysical->errors.empty());
  const auto* physicalSpring = FirstKeySpring(validPhysical);
  ASSERT_NE(physicalSpring, nullptr);
  EXPECT_FLOAT_EQ(physicalSpring->stiffness, 120.0f);
  EXPECT_FLOAT_EQ(physicalSpring->damping, 0.35f);
  EXPECT_FLOAT_EQ(physicalSpring->mass, 1.0f);
}

}  // namespace pag
