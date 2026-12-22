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

#include <cmath>
#include <cstdlib>
#include <limits>
#include <memory>
#include <string>
#include "PAGXSpringTestUtils.h"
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

PAGX_TEST(PAGXSpringFormatRegressionTest, BezierTransitionSpringAttributesDroppedOnExport) {
  auto doc = pagx::PAGXImporter::FromXML(MakeSpringTransitionDocument(
      "interpolation=\"bezier\" bezierOut=\"0.2,0\" bezierIn=\"0.8,1\" "
      "springBounce=\"0.25\""));
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasSpringError(doc, "require interpolation=\"spring\""));

  const std::string exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exported.find("interpolation=\"bezier\""), std::string::npos);
  EXPECT_NE(exported.find("bezierOut="), std::string::npos);
  EXPECT_NE(exported.find("bezierIn="), std::string::npos);
  EXPECT_EQ(exported.find("springBounce"), std::string::npos);
  EXPECT_EQ(exported.find("springModel"), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
  EXPECT_FALSE(HasSpringError(reloaded, "require interpolation=\"spring\""));
  const auto* transition = FirstStateTransition(reloaded);
  ASSERT_NE(transition, nullptr);
  EXPECT_EQ(transition->interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_NEAR(transition->bezierOut.x, 0.2f, 1.0e-6f);
  EXPECT_NEAR(transition->bezierOut.y, 0.0f, 1.0e-6f);
  EXPECT_NEAR(transition->bezierIn.x, 0.8f, 1.0e-6f);
  EXPECT_NEAR(transition->bezierIn.y, 1.0f, 1.0e-6f);
}

PAGX_TEST(PAGXSpringFormatRegressionTest, NonSpringKeySpringAttributesDroppedOnExport) {
  auto doc = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"hold\" springBounce=\"0.25\""));
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasSpringError(doc, "require interpolation=\"spring\""));

  const std::string exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exported.find("interpolation=\"hold\""), std::string::npos);
  EXPECT_EQ(exported.find("springBounce"), std::string::npos);
  EXPECT_EQ(exported.find("springModel"), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_FALSE(HasSpringError(reloaded, "require interpolation=\"spring\""));
  auto* channel = FirstFloatChannel(reloaded);
  ASSERT_NE(channel, nullptr);
  ASSERT_FALSE(channel->keyframes.empty());
  EXPECT_EQ(channel->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Hold);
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

  auto longOutOfRange = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springBounce=\"1.0000000000000001\""));
  ASSERT_NE(longOutOfRange, nullptr);
  EXPECT_TRUE(HasSpringError(longOutOfRange, "springBounce must be within [-0.5, 1]"));

  auto longNegativeOutOfRange = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springBounce=\"-0.50000000000000001\""));
  ASSERT_NE(longNegativeOutOfRange, nullptr);
  EXPECT_TRUE(HasSpringError(longNegativeOutOfRange, "springBounce must be within [-0.5, 1]"));

  auto longTrailingZeros = pagx::PAGXImporter::FromXML(MakeSpringKeyDocument(
      "interpolation=\"spring\" springBounce=\"0.500000000000000000000000000000000000000000\""));
  ASSERT_NE(longTrailingZeros, nullptr);
  EXPECT_TRUE(longTrailingZeros->errors.empty());
  const auto* longTrailingSpring = FirstKeySpring(longTrailingZeros);
  ASSERT_NE(longTrailingSpring, nullptr);
  EXPECT_FLOAT_EQ(longTrailingSpring->bounce, 0.5f);

  const std::string hugeBounceText(400, '9');
  auto hugeBounce = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springBounce=\"" + hugeBounceText + "\""));
  ASSERT_NE(hugeBounce, nullptr);
  EXPECT_TRUE(HasSpringError(hugeBounce,
                             "Value '" + hugeBounceText + "' for 'springBounce' is out of range."));

  auto overflow = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springModel=\"physical-v1\" "
                            "springStiffness=\"999999999999999999999999999999999999999999\" "
                            "springDamping=\"10\" springMass=\"1\""));
  ASSERT_NE(overflow, nullptr);
  EXPECT_TRUE(HasSpringError(overflow,
                             "Value '999999999999999999999999999999999999999999' for "
                             "'springStiffness' is out of range."));

  const std::string underflowText = "0." + std::string(320, '0') + "1";
  auto underflow = pagx::PAGXImporter::FromXML(MakeSpringKeyDocument(
      "interpolation=\"spring\" springModel=\"physical-v1\" springStiffness=\"" + underflowText +
      "\" springDamping=\"10\" springMass=\"1\""));
  ASSERT_NE(underflow, nullptr);
  EXPECT_TRUE(HasSpringError(
      underflow, "Value '" + underflowText + "' for 'springStiffness' is too small to represent."));

  const float subnormal = std::numeric_limits<float>::denorm_min();
  const std::string subnormalText = pagx::FloatToString(subnormal);
  EXPECT_EQ(subnormalText.find('e'), std::string::npos);
  auto validSubnormal = pagx::PAGXImporter::FromXML(MakeSpringKeyDocument(
      "interpolation=\"spring\" springModel=\"physical-v1\" springStiffness=\"" + subnormalText +
      "\" springDamping=\"10\" springMass=\"1\""));
  ASSERT_NE(validSubnormal, nullptr);
  EXPECT_TRUE(validSubnormal->errors.empty()) << subnormalText;
  const auto* subnormalSpring = FirstKeySpring(validSubnormal);
  ASSERT_NE(subnormalSpring, nullptr);
  EXPECT_FLOAT_EQ(subnormalSpring->stiffness, subnormal);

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
  EXPECT_TRUE(normalizedSpring->isValid());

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
  EXPECT_TRUE(physicalSpring->isValid());
}

PAGX_TEST(PAGXSpringFormatRegressionTest, SpringEmptyAttributeReportsEmptyDiagnostic) {
  auto emptyBounce = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springBounce=\"\""));
  ASSERT_NE(emptyBounce, nullptr);
  EXPECT_TRUE(HasSpringError(emptyBounce, "Spring attribute 'springBounce' must not be empty."));
  EXPECT_FALSE(HasSpringError(emptyBounce, "requires a 'springBounce'"));
  const auto* emptySpring = FirstKeySpring(emptyBounce);
  ASSERT_NE(emptySpring, nullptr);
  EXPECT_FALSE(emptySpring->isValid());
  EXPECT_TRUE(std::isnan(emptySpring->bounce));

  auto whitespaceBounce = pagx::PAGXImporter::FromXML(
      MakeSpringKeyDocument("interpolation=\"spring\" springBounce=\"   \""));
  ASSERT_NE(whitespaceBounce, nullptr);
  EXPECT_TRUE(
      HasSpringError(whitespaceBounce, "Spring attribute 'springBounce' must not be empty."));

  auto emptyStiffness = pagx::PAGXImporter::FromXML(MakeSpringKeyDocument(
      "interpolation=\"spring\" springModel=\"physical-v1\" springStiffness=\"\" "
      "springDamping=\"18\" springMass=\"1\""));
  ASSERT_NE(emptyStiffness, nullptr);
  EXPECT_TRUE(
      HasSpringError(emptyStiffness, "Spring attribute 'springStiffness' must not be empty."));
  const auto* stiffnessSpring = FirstKeySpring(emptyStiffness);
  ASSERT_NE(stiffnessSpring, nullptr);
  EXPECT_TRUE(std::isnan(stiffnessSpring->stiffness));
  EXPECT_FLOAT_EQ(stiffnessSpring->damping, 18.0f);
  EXPECT_FLOAT_EQ(stiffnessSpring->mass, 1.0f);
  EXPECT_FALSE(stiffnessSpring->isValid());
}

PAGX_TEST(PAGXSpringFormatRegressionTest, PhysicalSpringAccumulatesAllAttributeErrors) {
  auto semanticErrors = pagx::PAGXImporter::FromXML(MakeSpringKeyDocument(
      "interpolation=\"spring\" springModel=\"physical-v1\" springStiffness=\"0\" "
      "springDamping=\"-1\" springMass=\"0\""));
  ASSERT_NE(semanticErrors, nullptr);
  EXPECT_TRUE(HasSpringError(semanticErrors, "springStiffness must be greater than 0."));
  EXPECT_TRUE(HasSpringError(semanticErrors, "springDamping must be greater than or equal to 0."));
  EXPECT_TRUE(HasSpringError(semanticErrors, "springMass must be greater than 0."));
  const auto* semanticSpring = FirstKeySpring(semanticErrors);
  ASSERT_NE(semanticSpring, nullptr);
  EXPECT_TRUE(std::isnan(semanticSpring->stiffness));
  EXPECT_TRUE(std::isnan(semanticSpring->damping));
  EXPECT_TRUE(std::isnan(semanticSpring->mass));
  EXPECT_FALSE(semanticSpring->isValid());

  const std::string hugeText(400, '9');
  const std::string tinyText = "0." + std::string(320, '0') + "1";
  auto mixedErrors = pagx::PAGXImporter::FromXML(MakeSpringKeyDocument(
      "interpolation=\"spring\" springModel=\"physical-v1\" springStiffness=\"abc\" "
      "springDamping=\"" +
      hugeText + "\" springMass=\"" + tinyText + "\""));
  ASSERT_NE(mixedErrors, nullptr);
  EXPECT_TRUE(HasSpringError(mixedErrors, "Invalid value 'abc' for 'springStiffness' attribute."));
  EXPECT_TRUE(
      HasSpringError(mixedErrors, "Value '" + hugeText + "' for 'springDamping' is out of range."));
  EXPECT_TRUE(HasSpringError(
      mixedErrors, "Value '" + tinyText + "' for 'springMass' is too small to represent."));
  const auto* mixedSpring = FirstKeySpring(mixedErrors);
  ASSERT_NE(mixedSpring, nullptr);
  EXPECT_TRUE(std::isnan(mixedSpring->stiffness));
  EXPECT_TRUE(std::isnan(mixedSpring->damping));
  EXPECT_TRUE(std::isnan(mixedSpring->mass));
  EXPECT_FALSE(mixedSpring->isValid());
}

}  // namespace pag
