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
#include <limits>
#include <string>
#include <vector>
#include "PAGXSpringTestUtils.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/SpringEasingRawMetadata.h"
#include "pagx/utils/FrameRate.h"
#include "pagx/utils/OutputView.h"
#include "utils/TestUtils.h"

namespace pag {

static bool HasError(const std::shared_ptr<pagx::PAGXDocument>& doc, const std::string& needle) {
  for (const auto& error : doc->errors) {
    if (error.find(needle) != std::string::npos) {
      return true;
    }
  }
  return false;
}

static std::string MakeAnimationFrameRateDocument(const std::string& frameRateAttribute) {
  return "<pagx width=\"100\" height=\"100\">\n"
         "  <Layer id=\"box\">\n"
         "    <Rectangle position=\"50,50\" size=\"80,60\"/>\n"
         "    <Fill color=\"#00FF00\"/>\n"
         "  </Layer>\n"
         "  <Animations>\n"
         "    <Animation id=\"a\" duration=\"60\" " +
         frameRateAttribute +
         ">\n"
         "      <Object target=\"box\">\n"
         "        <Channel name=\"alpha\" type=\"float\">\n"
         "          <Key time=\"0\" value=\"0\"/>\n"
         "          <Key time=\"60\" value=\"1\"/>\n"
         "        </Channel>\n"
         "      </Object>\n"
         "    </Animation>\n"
         "  </Animations>\n"
         "</pagx>\n";
}

/**
 * Test case: an Animation duration with trailing non-numeric characters ("123abc") is rejected by
 * GetInt64Attribute's strict trailing-char check (*endPtr != '\0'), surfacing an "Invalid value"
 * parse error rather than silently keeping the truncated 123.
 */
PAGX_TEST(PAGXImporterValidationTest, TrailingGarbageRejected) {
  std::string xml =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"box\">\n"
      "    <Rectangle position=\"50,50\" size=\"80,60\"/>\n"
      "    <Fill color=\"#00FF00\"/>\n"
      "  </Layer>\n"
      "  <Animations>\n"
      "    <Animation id=\"a\" duration=\"123abc\" frameRate=\"60\">\n"
      "      <Object target=\"box\">\n"
      "        <Channel name=\"alpha\" type=\"float\">\n"
      "          <Key time=\"0\" value=\"0\"/>\n"
      "          <Key time=\"60\" value=\"1\"/>\n"
      "        </Channel>\n"
      "      </Object>\n"
      "    </Animation>\n"
      "  </Animations>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(HasError(doc, "Invalid value"));
}

/**
 * Test case: an Animation duration that overflows int64 ("99999999999999999999999") trips strtoll's
 * ERANGE branch, producing a "Value out of range" parse error instead of an undefined clamped value.
 */
PAGX_TEST(PAGXImporterValidationTest, OutOfRangeRejected) {
  std::string xml =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"box\">\n"
      "    <Rectangle position=\"50,50\" size=\"80,60\"/>\n"
      "    <Fill color=\"#00FF00\"/>\n"
      "  </Layer>\n"
      "  <Animations>\n"
      "    <Animation id=\"a\" duration=\"99999999999999999999999\" frameRate=\"60\">\n"
      "      <Object target=\"box\">\n"
      "        <Channel name=\"alpha\" type=\"float\">\n"
      "          <Key time=\"0\" value=\"0\"/>\n"
      "          <Key time=\"60\" value=\"1\"/>\n"
      "        </Channel>\n"
      "      </Object>\n"
      "    </Animation>\n"
      "  </Animations>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(HasError(doc, "out of range"));
}

/**
 * Test case: a legitimate integer duration ("180") parses with no int64-related error, confirming
 * the strict trailing-char and ERANGE checks do not reject valid values.
 */
PAGX_TEST(PAGXImporterValidationTest, ValidDurationAccepted) {
  std::string xml =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"box\">\n"
      "    <Rectangle position=\"50,50\" size=\"80,60\"/>\n"
      "    <Fill color=\"#00FF00\"/>\n"
      "  </Layer>\n"
      "  <Animations>\n"
      "    <Animation id=\"a\" duration=\"180\" frameRate=\"60\">\n"
      "      <Object target=\"box\">\n"
      "        <Channel name=\"alpha\" type=\"float\">\n"
      "          <Key time=\"0\" value=\"0\"/>\n"
      "          <Key time=\"60\" value=\"1\"/>\n"
      "        </Channel>\n"
      "      </Object>\n"
      "    </Animation>\n"
      "  </Animations>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_FALSE(HasError(doc, "Invalid value"));
  EXPECT_FALSE(HasError(doc, "out of range"));
}

/**
 * Test case: a ColorMatrixFilter exposes only a full 20-element matrix with no animatable scalar
 * channel, so an Animation whose Object targets it is rejected at parse time with a clear error
 * rather than being silently dropped at runtime. The filter declares a valid 20-number matrix so
 * the animation rejection is the only relevant error.
 */
PAGX_TEST(PAGXImporterValidationTest, AnimatingColorMatrixRejected) {
  std::string xml =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"box\">\n"
      "    <Rectangle position=\"50,50\" size=\"80,60\"/>\n"
      "    <Fill color=\"#00FF00\"/>\n"
      "    <ColorMatrixFilter id=\"cmf\" "
      "matrix=\"1,0,0,0,0,0,1,0,0,0,0,0,1,0,0,0,0,0,1,0\"/>\n"
      "  </Layer>\n"
      "  <Animations>\n"
      "    <Animation id=\"a\" duration=\"60\" frameRate=\"60\">\n"
      "      <Object target=\"cmf\">\n"
      "        <Channel name=\"alpha\" type=\"float\">\n"
      "          <Key time=\"0\" value=\"0\"/>\n"
      "          <Key time=\"60\" value=\"1\"/>\n"
      "        </Channel>\n"
      "      </Object>\n"
      "    </Animation>\n"
      "  </Animations>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(HasError(doc, "Animating a ColorMatrixFilter is not supported"));
}

/**
 * Test case: the paired targetLayer/outputBounds root attributes round-trip through import and
 * export, and the parsed model stores the bare target id plus the document-space window.
 */
PAGX_TEST(PAGXImporterValidationTest, OutputViewRoundTrip) {
  std::string xml =
      "<pagx width=\"300\" height=\"500\" targetLayer=\"@target\" outputBounds=\"0,280,80,40\">\n"
      "  <Layer id=\"container\">\n"
      "    <Layer id=\"preceding\"/>\n"
      "    <Layer id=\"target\">\n"
      "      <Rectangle position=\"40,20\" size=\"80,40\"/>\n"
      "      <Fill color=\"#3366FF\"/>\n"
      "    </Layer>\n"
      "    <Layer id=\"later\"/>\n"
      "  </Layer>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->errors.empty());
  EXPECT_EQ(doc->targetLayerId, "target");
  ASSERT_TRUE(doc->outputBounds.has_value());
  EXPECT_EQ(doc->outputBounds->x, 0.0f);
  EXPECT_EQ(doc->outputBounds->y, 280.0f);
  EXPECT_EQ(doc->outputBounds->width, 80.0f);
  EXPECT_EQ(doc->outputBounds->height, 40.0f);

  auto exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exported.find("targetLayer=\"@target\""), std::string::npos);
  EXPECT_NE(exported.find("outputBounds=\"0,280,80,40\""), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_TRUE(reloaded != nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
  EXPECT_EQ(reloaded->targetLayerId, "target");
  ASSERT_TRUE(reloaded->outputBounds.has_value());
  EXPECT_EQ(reloaded->outputBounds->y, 280.0f);
}

/**
 * Test case: tiny positive output dimensions and origins round-trip exactly instead of being
 * rounded to zero, which would make a valid output view fail validation on reload.
 */
PAGX_TEST(PAGXImporterValidationTest, OutputViewTinyBoundsRoundTrip) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" "
      "outputBounds=\"-0.00000000000000000001,0.00000000000000000002,"
      "0.0000000001,0.000000000000000000000000000003\"><Layer id=\"target\"/></pagx>");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
  ASSERT_TRUE(doc->outputBounds.has_value());
  EXPECT_EQ(doc->outputBounds->x, -1e-20f);
  EXPECT_EQ(doc->outputBounds->y, 2e-20f);
  EXPECT_EQ(doc->outputBounds->width, 1e-10f);
  EXPECT_EQ(doc->outputBounds->height, 3e-30f);

  auto reloaded = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc));
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
  EXPECT_EQ(pagx::ResolveOutputView(reloaded.get(), nullptr, nullptr),
            pagx::OutputViewStatus::Valid);
  EXPECT_EQ(reloaded->targetLayerId, "target");
  ASSERT_TRUE(reloaded->outputBounds.has_value());
  EXPECT_EQ(reloaded->outputBounds->x, -1e-20f);
  EXPECT_EQ(reloaded->outputBounds->y, 2e-20f);
  EXPECT_EQ(reloaded->outputBounds->width, 1e-10f);
  EXPECT_EQ(reloaded->outputBounds->height, 3e-30f);
}

/**
 * Test case: a single target view attribute is rejected instead of guessing a default window.
 */
PAGX_TEST(PAGXImporterValidationTest, OutputViewRequiresPairedAttributes) {
  std::string xml =
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\">\n"
      "  <Layer id=\"target\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(HasError(doc, "must be specified together"));
  EXPECT_EQ(pagx::ResolveOutputView(doc.get(), nullptr, nullptr), pagx::OutputViewStatus::Invalid);

  std::string boundsOnly =
      "<pagx width=\"100\" height=\"100\" outputBounds=\"0,0,10,10\">\n"
      "  <Layer id=\"target\"/>\n"
      "</pagx>\n";
  auto boundsDoc = pagx::PAGXImporter::FromXML(boundsOnly);
  ASSERT_TRUE(boundsDoc != nullptr);
  EXPECT_TRUE(HasError(boundsDoc, "must be specified together"));
}

/**
 * Test case: invalid outputBounds values, including malformed separators and field counts, are
 * rejected rather than producing a zero-sized or partially parsed window.
 */
PAGX_TEST(PAGXImporterValidationTest, OutputViewInvalidBoundsRejected) {
  const char* bounds[] = {"0,0,0,40",   "0,0,80,-1", "0,0,80,40x",   "a,b,c,d",    "0,0,inf,40",
                          "0,0,10.5.5", "0,0,10+20", "0 0 10 20",    "0,0,,10,20", ",0,0,10,20",
                          "0,0,10,20,", "0,0,10",    "0,0,10,20,30", "0,0,10,",    "0,0,1e+,20"};
  for (const auto* value : bounds) {
    std::string xml =
        "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" "
        "outputBounds=\"" +
        std::string(value) + "\">\n  <Layer id=\"target\"/>\n</pagx>\n";
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_TRUE(doc != nullptr) << value;
    EXPECT_TRUE(HasError(doc, "Invalid value")) << value;
    EXPECT_FALSE(doc->outputBounds.has_value()) << value;
  }
}

/**
 * Test case: the bounds text parser accepts exactly the schema's RectType lexical space. Exponents,
 * hex floats, a leading '+', whitespace and a trailing '.' parse through strtof but fail
 * `pagx verify`, so they are rejected here instead of producing a document only one entry point
 * accepts.
 */
PAGX_TEST(PAGXImporterValidationTest, OutputViewBoundsFollowRectTypeLexicalSpace) {
  const char* accepted[] = {".5,.5,10,20", "-.5,-.5,10.0,20", "000,0.0,10,20"};
  for (const auto* value : accepted) {
    std::string xml = "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"" +
                      std::string(value) + "\"><Layer id=\"target\"/></pagx>";
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_NE(doc, nullptr) << value;
    EXPECT_TRUE(doc->errors.empty()) << value;
    EXPECT_TRUE(doc->outputBounds.has_value()) << value;
  }

  const char* rejected[] = {"1e2,0,10,20", "1, 2, 3, 4", "0x10,0,1,1", "+1,2,3,4",
                            " 0,0,10,10",  "0,0,10,10 ", "0,0,12.,20"};
  for (const auto* value : rejected) {
    std::string xml = "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"" +
                      std::string(value) + "\"><Layer id=\"target\"/></pagx>";
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_NE(doc, nullptr) << value;
    EXPECT_TRUE(HasError(doc, "Invalid value")) << value;
    EXPECT_FALSE(doc->outputBounds.has_value()) << value;
  }
}

/**
 * Test case: the importer's text parser and the runtime resolver apply the same numeric rule, so
 * the same geometry is accepted or rejected through both entry points.
 */
PAGX_TEST(PAGXImporterValidationTest, OutputViewBoundsValidationIsShared) {
  struct BoundsCase {
    const char* text;
    pagx::Rect bounds;
    bool valid;
  };
  const BoundsCase cases[] = {
      {"0,0,10,20", pagx::Rect::MakeXYWH(0, 0, 10, 20), true},
      {"-10,-20,30,40", pagx::Rect::MakeXYWH(-10, -20, 30, 40), true},
      {"0,0,-0,40", pagx::Rect::MakeXYWH(0, 0, -0.0f, 40), false},
      {"0,0,80,-1", pagx::Rect::MakeXYWH(0, 0, 80, -1), false},
      {nullptr, pagx::Rect::MakeXYWH(0, 0, 1e-10f, 3e-30f), true},
      {nullptr, pagx::Rect::MakeXYWH(0, 0, 1e-45f, 1e-45f), true},
      {nullptr, pagx::Rect::MakeXYWH(0, 0, 0, 40), false},
      {nullptr, pagx::Rect::MakeXYWH(0, 0, std::numeric_limits<float>::infinity(), 40), false},
      {nullptr, pagx::Rect::MakeXYWH(0, 0, std::numeric_limits<float>::quiet_NaN(), 40), false},
      {nullptr, pagx::Rect::MakeXYWH(3.4e38f, 0, 3.4e38f, 40), false},
      {nullptr, pagx::Rect::MakeXYWH(0, 3.4e38f, 40, 3.4e38f), false},
  };
  auto programmatic = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" "
      "outputBounds=\"0,0,10,10\"><Layer id=\"target\"/></pagx>");
  ASSERT_NE(programmatic, nullptr);
  ASSERT_TRUE(programmatic->errors.empty());
  for (const auto& testCase : cases) {
    if (testCase.text != nullptr) {
      std::string xml =
          "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"" +
          std::string(testCase.text) + "\"><Layer id=\"target\"/></pagx>";
      auto imported = pagx::PAGXImporter::FromXML(xml);
      ASSERT_NE(imported, nullptr) << testCase.text;
      EXPECT_EQ(imported->errors.empty(), testCase.valid) << testCase.text;
    }

    programmatic->outputBounds = testCase.bounds;
    auto status = pagx::ResolveOutputView(programmatic.get(), nullptr, nullptr);
    EXPECT_EQ(status == pagx::OutputViewStatus::Valid, testCase.valid);
    EXPECT_EQ(pagx::IsValidOutputBounds(testCase.bounds), testCase.valid);
  }
}

/**
 * Test case: the target must be a unique Layer reachable from the document layer tree. A missing
 * node, a non-Layer node, a duplicated id, and a Target inside a Composition resource are all
 * rejected with distinct diagnostics.
 */
PAGX_TEST(PAGXImporterValidationTest, OutputViewRejectsInvalidTargets) {
  std::string missing =
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@nope\" outputBounds=\"0,0,10,10\">\n"
      "  <Layer id=\"target\"/>\n"
      "</pagx>\n";
  auto missingDoc = pagx::PAGXImporter::FromXML(missing);
  ASSERT_TRUE(missingDoc != nullptr);
  EXPECT_TRUE(HasError(missingDoc, "does not match any node"));

  std::string notLayer =
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@shape\" outputBounds=\"0,0,10,10\">\n"
      "  <Layer id=\"target\">\n"
      "    <Rectangle id=\"shape\" position=\"5,5\" size=\"10,10\"/>\n"
      "  </Layer>\n"
      "</pagx>\n";
  auto notLayerDoc = pagx::PAGXImporter::FromXML(notLayer);
  ASSERT_TRUE(notLayerDoc != nullptr);
  EXPECT_TRUE(HasError(notLayerDoc, "does not resolve to a Layer"));

  std::string unreachable =
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@inner\" outputBounds=\"0,0,10,10\">\n"
      "  <Resources>\n"
      "    <Composition id=\"comp\">\n"
      "      <Layer id=\"inner\"/>\n"
      "    </Composition>\n"
      "  </Resources>\n"
      "  <Layer id=\"host\" composition=\"@comp\"/>\n"
      "</pagx>\n";
  auto unreachableDoc = pagx::PAGXImporter::FromXML(unreachable);
  ASSERT_TRUE(unreachableDoc != nullptr);
  EXPECT_TRUE(HasError(unreachableDoc, "not reachable"));

  std::string duplicate =
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"0,0,10,10\">\n"
      "  <Layer id=\"target\"/>\n"
      "  <Layer id=\"target\"/>\n"
      "</pagx>\n";
  auto duplicateDoc = pagx::PAGXImporter::FromXML(duplicate);
  ASSERT_TRUE(duplicateDoc != nullptr);
  EXPECT_TRUE(HasError(duplicateDoc, "ambiguous: the id is used by multiple nodes"));
}

/**
 * Test case: the importer coalesces duplicate ids into one node, and the repeated pointer must not
 * invalidate an otherwise unique target reference.
 */
PAGX_TEST(PAGXImporterValidationTest, OutputViewIgnoresUnrelatedDuplicateIds) {
  std::string xml =
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"0,0,10,10\">\n"
      "  <Layer id=\"dup\"/>\n"
      "  <Layer id=\"dup\"/>\n"
      "  <Layer id=\"target\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const pagx::Layer* target = nullptr;
  std::string error;
  EXPECT_EQ(pagx::ResolveOutputView(doc.get(), &target, &error), pagx::OutputViewStatus::Valid);
  EXPECT_TRUE(error.empty());
  ASSERT_NE(target, nullptr);
  EXPECT_EQ(target->id, "target");
}

/**
 * Test case: target view documents are static-only this round. Declaring animations or data binds
 * alongside the target fields is rejected at parse time so consumers never silently ignore motion.
 */
PAGX_TEST(PAGXImporterValidationTest, OutputViewRejectsDynamicContent) {
  std::string xml =
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"0,0,10,10\">\n"
      "  <Layer id=\"target\"/>\n"
      "  <Animations>\n"
      "    <Animation id=\"a\" duration=\"60\" frameRate=\"60\">\n"
      "      <Object target=\"target\">\n"
      "        <Channel name=\"alpha\" type=\"float\">\n"
      "          <Key time=\"0\" value=\"0\"/>\n"
      "          <Key time=\"60\" value=\"1\"/>\n"
      "        </Channel>\n"
      "      </Object>\n"
      "    </Animation>\n"
      "  </Animations>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(HasError(doc, "animations"));
}

/**
 * Test case: the static output contract includes loaded external documents at every depth.
 * A static two-level composition stays valid, while an animation in its inner document is rejected.
 */
PAGX_TEST(PAGXImporterValidationTest, OutputViewValidatesNestedExternalDocuments) {
  for (bool hasAnimation : {false, true}) {
    SCOPED_TRACE(hasAnimation);
    auto doc = pagx::PAGXImporter::FromXML(
        "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"0,0,100,100\">"
        "<Layer id=\"target\" composition=\"outer.pagx\"/></pagx>");
    ASSERT_NE(doc, nullptr);
    std::string outerXML =
        "<pagx width=\"100\" height=\"100\"><Layer id=\"innerSlot\" composition=\"inner.pagx\">";
    if (hasAnimation) {
      outerXML += "<Timelines><Animation ref=\"@fade\" playing=\"true\"/></Timelines>";
    }
    outerXML += "</Layer></pagx>";
    ASSERT_TRUE(doc->loadFileData("outer.pagx",
                                  pagx::Data::MakeWithCopy(outerXML.data(), outerXML.size())));
    std::string innerXML =
        "<pagx width=\"100\" height=\"100\"><Layer id=\"content\">"
        "<Rectangle position=\"50,50\" size=\"100,100\"/><Fill color=\"#FF0000\"/></Layer>";
    if (hasAnimation) {
      innerXML +=
          "<Animations><Animation id=\"fade\" duration=\"60\" frameRate=\"60\">"
          "<Object target=\"content\"><Channel name=\"alpha\" type=\"float\">"
          "<Key time=\"0\" value=\"0\"/><Key time=\"60\" value=\"1\"/>"
          "</Channel></Object></Animation></Animations>";
    }
    innerXML += "</pagx>";
    ASSERT_TRUE(doc->loadFileData("inner.pagx",
                                  pagx::Data::MakeWithCopy(innerXML.data(), innerXML.size())));
    EXPECT_TRUE(doc->errors.empty());
    EXPECT_TRUE(doc->animations.empty());
    EXPECT_TRUE(doc->getExternalFilePaths().empty());
    auto* target = doc->findNode<pagx::Layer>("target");
    ASSERT_NE(target, nullptr);
    ASSERT_NE(target->externalDoc, nullptr);
    EXPECT_TRUE(target->externalDoc->animations.empty());
    auto* innerSlot = target->externalDoc->findNode<pagx::Layer>("innerSlot");
    ASSERT_NE(innerSlot, nullptr);
    ASSERT_NE(innerSlot->externalDoc, nullptr);
    EXPECT_EQ(innerSlot->externalDoc->animations.size(), hasAnimation ? 1u : 0u);

    const pagx::Layer* resolved = nullptr;
    std::string error;
    auto status = pagx::ResolveOutputView(doc.get(), &resolved, &error);
    if (hasAnimation) {
      EXPECT_EQ(status, pagx::OutputViewStatus::Invalid);
      EXPECT_EQ(resolved, nullptr);
      EXPECT_EQ(error,
                "Target view documents with animations, state machines or data binds are not "
                "supported.");
      EXPECT_EQ(pagx::PAGScene::Make(doc), nullptr);
    } else {
      EXPECT_EQ(status, pagx::OutputViewStatus::Valid);
      EXPECT_EQ(resolved, target);
      EXPECT_TRUE(error.empty());
      EXPECT_NE(pagx::PAGScene::Make(doc), nullptr);
    }
  }
}

/**
 * Test case: a target view declaration that fails to parse keeps its authored attributes through
 * export, so reloading the exported file reports the same error instead of silently becoming a
 * whole-canvas document.
 */
PAGX_TEST(PAGXImporterValidationTest, OutputViewInvalidDeclarationSurvivesExport) {
  struct Case {
    std::string declaration = {};
    std::vector<std::string> expectedAttributes = {};
  };
  const Case cases[] = {
      {"targetLayer=\"\"", {"targetLayer=\"\""}},
      {"outputBounds=\"\"", {"outputBounds=\"\""}},
      {"targetLayer=\"\" outputBounds=\"\"", {"targetLayer=\"\"", "outputBounds=\"\""}},
      {"targetLayer=\"\" outputBounds=\"0,0,10,10\"",
       {"targetLayer=\"\"", "outputBounds=\"0,0,10,10\""}},
      {"targetLayer=\"@target\" outputBounds=\"\"",
       {"targetLayer=\"@target\"", "outputBounds=\"\""}},
      {"targetLayer=\"@target\"", {"targetLayer=\"@target\""}},
      {"targetLayer=\"target\" outputBounds=\"0,0,10,10\"",
       {"targetLayer=\"target\"", "outputBounds=\"0,0,10,10\""}},
      {"targetLayer=\"@target\" outputBounds=\"0,0,0,10\"",
       {"targetLayer=\"@target\"", "outputBounds=\"0,0,0,10\""}},
  };
  for (const auto& testCase : cases) {
    std::string xml = "<pagx width=\"100\" height=\"100\" " + testCase.declaration +
                      ">\n  <Layer id=\"target\"/>\n</pagx>\n";
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_TRUE(doc != nullptr) << testCase.declaration;
    EXPECT_EQ(pagx::ResolveOutputView(doc.get(), nullptr, nullptr), pagx::OutputViewStatus::Invalid)
        << testCase.declaration;
    EXPECT_TRUE(pagx::HasDeclaredOutputView(*doc)) << testCase.declaration;
    EXPECT_EQ(pagx::PAGScene::Make(doc), nullptr) << testCase.declaration;

    auto exported = pagx::PAGXExporter::ToXML(*doc);
    for (const auto& expected : testCase.expectedAttributes) {
      EXPECT_NE(exported.find(expected), std::string::npos) << testCase.declaration;
    }
    auto reloaded = pagx::PAGXImporter::FromXML(exported);
    ASSERT_TRUE(reloaded != nullptr) << testCase.declaration;
    EXPECT_EQ(pagx::ResolveOutputView(reloaded.get(), nullptr, nullptr),
              pagx::OutputViewStatus::Invalid)
        << testCase.declaration;
    EXPECT_EQ(pagx::PAGScene::Make(reloaded), nullptr) << testCase.declaration;
  }
}

/**
 * Test case: clearing the declaration removes the authored text too, so an imported invalid
 * declaration does not resurface on export after the caller deletes it.
 */
PAGX_TEST(PAGXImporterValidationTest, OutputViewClearRemovesInvalidDeclaration) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\" targetLayer=\"\" outputBounds=\"\">"
      "<Layer id=\"target\"/></pagx>");
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(pagx::ResolveOutputView(doc.get(), nullptr, nullptr), pagx::OutputViewStatus::Invalid);
  EXPECT_TRUE(pagx::HasDeclaredOutputView(*doc));

  doc->clearOutputView();
  EXPECT_EQ(pagx::ResolveOutputView(doc.get(), nullptr, nullptr), pagx::OutputViewStatus::None);
  EXPECT_FALSE(pagx::HasDeclaredOutputView(*doc));
  auto exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_EQ(exported.find("targetLayer="), std::string::npos);
  EXPECT_EQ(exported.find("outputBounds="), std::string::npos);
}

PAGX_TEST(PAGXImporterValidationTest, OutputViewSetterReplacesInvalidDeclaration) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\" targetLayer=\"\" outputBounds=\"\">"
      "<Layer id=\"target\"/></pagx>");
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(pagx::ResolveOutputView(doc.get(), nullptr, nullptr), pagx::OutputViewStatus::Invalid);
  ASSERT_TRUE(pagx::OutputViewDeclarationAccess::DeclaredTargetLayer(*doc).has_value());
  ASSERT_TRUE(pagx::OutputViewDeclarationAccess::DeclaredBounds(*doc).has_value());

  doc->setOutputView("target", pagx::Rect::MakeXYWH(0, 0, 10, 10));
  EXPECT_FALSE(pagx::OutputViewDeclarationAccess::DeclaredTargetLayer(*doc).has_value());
  EXPECT_FALSE(pagx::OutputViewDeclarationAccess::DeclaredBounds(*doc).has_value());
  EXPECT_EQ(pagx::ResolveOutputView(doc.get(), nullptr, nullptr), pagx::OutputViewStatus::Valid);

  auto exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exported.find("targetLayer=\"@target\""), std::string::npos);
  EXPECT_NE(exported.find("outputBounds="), std::string::npos);
  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_EQ(pagx::ResolveOutputView(reloaded.get(), nullptr, nullptr),
            pagx::OutputViewStatus::Valid);
  EXPECT_NE(pagx::PAGScene::Make(reloaded), nullptr);
}

PAGX_TEST(PAGXImporterValidationTest, AbsentOutputViewStaysAbsentAfterExport) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\"><Layer id=\"target\"/></pagx>");
  ASSERT_NE(doc, nullptr);
  auto exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_EQ(exported.find("targetLayer="), std::string::npos);
  EXPECT_EQ(exported.find("outputBounds="), std::string::npos);
  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_EQ(pagx::ResolveOutputView(reloaded.get(), nullptr, nullptr),
            pagx::OutputViewStatus::None);
  EXPECT_NE(pagx::PAGScene::Make(reloaded), nullptr);
}

/**
 * Test case: a spring keyframe omitting springModel uses the documented normalized-v1 default.
 */
PAGX_TEST(PAGXImporterValidationTest, SpringModelDefaultsToNormalizedV1) {
  auto doc = MakeSpringKey("interpolation=\"spring\" springBounce=\"0.2\"");
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->errors.empty());
  const auto* spring = FirstKeySpring(doc);
  ASSERT_NE(spring, nullptr);
  EXPECT_EQ(spring->model, pagx::SpringEasingModel::NormalizedV1);
  EXPECT_FLOAT_EQ(spring->bounce, 0.2f);
  EXPECT_TRUE(spring->isValid());
}

/**
 * Test case: Spring interpolation without a springBounce attribute reports an error instead of
 * silently playing another curve.
 */
PAGX_TEST(PAGXImporterValidationTest, SpringMissingBounceRejected) {
  auto doc = MakeSpringKey("interpolation=\"spring\"");
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(HasError(doc, "requires a 'springBounce'"));
}

/**
 * Test case: a springBounce outside the supported range reports an error.
 */
PAGX_TEST(PAGXImporterValidationTest, SpringOutOfRangeBounceRejected) {
  auto doc = MakeSpringKey("interpolation=\"spring\" springBounce=\"1.5\"");
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(HasError(doc, "springBounce must be within [-0.5, 1]"));
}

/**
 * Test case: an unknown springModel reports an error instead of being treated as the default
 * mapping.
 */
PAGX_TEST(PAGXImporterValidationTest, SpringUnknownModelRejected) {
  auto doc =
      MakeSpringKey("interpolation=\"spring\" springBounce=\"0.2\" springModel=\"normalized-v2\"");
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(HasError(doc, "Unsupported springModel"));
  const auto* spring = FirstKeySpring(doc);
  ASSERT_NE(spring, nullptr);
  EXPECT_EQ(spring->model, pagx::SpringEasingModel::NormalizedV1);
  EXPECT_TRUE(std::isnan(spring->bounce));
  EXPECT_FALSE(spring->isValid());
  auto* channel = FirstFloatChannel(doc);
  ASSERT_NE(channel, nullptr);
  ASSERT_FALSE(channel->keyframes.empty());
  ASSERT_NE(pagx::detail::SpringRawMetadataAccess::GetKeyframeRaw(
                doc.get(), channel, channel->keyframes[0].time, channel->keyframes[0].spring),
            nullptr);
}

/**
 * Test case: spring attributes on a non-spring keyframe report an error rather than being dropped,
 * and do not retain a raw spring sidecar.
 */
PAGX_TEST(PAGXImporterValidationTest, SpringAttributesWithoutSpringRejected) {
  auto doc = MakeSpringKey("interpolation=\"linear\" springBounce=\"0.2\"");
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(HasError(doc, "require interpolation=\"spring\""));
  auto* channel = FirstFloatChannel(doc);
  ASSERT_NE(channel, nullptr);
  ASSERT_FALSE(channel->keyframes.empty());
  EXPECT_EQ(pagx::detail::SpringRawMetadataAccess::GetKeyframeRaw(
                doc.get(), channel, channel->keyframes[0].time, channel->keyframes[0].spring),
            nullptr);
  EXPECT_TRUE(channel->keyframes[0].spring.isValid());
}

/**
 * Test case: a physical spring missing one of its three parameters reports an error instead of
 * evaluating with a zero value.
 */
PAGX_TEST(PAGXImporterValidationTest, PhysicalSpringMissingParameterRejected) {
  auto doc = MakeSpringKey(
      "interpolation=\"spring\" springModel=\"physical-v1\" springStiffness=\"100\" "
      "springDamping=\"10\"");
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(HasError(doc, "requires a 'springMass'"));
}

/**
 * Test case: non-positive stiffness or mass and negative damping report errors.
 */
PAGX_TEST(PAGXImporterValidationTest, PhysicalSpringInvalidValuesRejected) {
  auto stiffness = MakeSpringKey(
      "interpolation=\"spring\" springModel=\"physical-v1\" springStiffness=\"0\" "
      "springDamping=\"10\" springMass=\"1\"");
  ASSERT_TRUE(stiffness != nullptr);
  EXPECT_TRUE(HasError(stiffness, "springStiffness must be greater than 0"));

  auto damping = MakeSpringKey(
      "interpolation=\"spring\" springModel=\"physical-v1\" springStiffness=\"100\" "
      "springDamping=\"-1\" springMass=\"1\"");
  ASSERT_TRUE(damping != nullptr);
  EXPECT_TRUE(HasError(damping, "springDamping must be greater than or equal to 0"));

  auto mass = MakeSpringKey(
      "interpolation=\"spring\" springModel=\"physical-v1\" springStiffness=\"100\" "
      "springDamping=\"10\" springMass=\"0\"");
  ASSERT_TRUE(mass != nullptr);
  EXPECT_TRUE(HasError(mass, "springMass must be greater than 0"));
}

/**
 * Test case: mixing normalized and physical spring attributes in one keyframe reports an error.
 */
PAGX_TEST(PAGXImporterValidationTest, PhysicalSpringRejectsBounce) {
  auto doc = MakeSpringKey(
      "interpolation=\"spring\" springModel=\"physical-v1\" springBounce=\"0.2\" "
      "springStiffness=\"100\" springDamping=\"10\" springMass=\"1\"");
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(HasError(doc, "springBounce requires springModel=\"normalized-v1\""));
  const auto* spring = FirstKeySpring(doc);
  ASSERT_NE(spring, nullptr);
  EXPECT_EQ(spring->model, pagx::SpringEasingModel::PhysicalV1);
  EXPECT_FLOAT_EQ(spring->stiffness, 100.0f);
  EXPECT_FLOAT_EQ(spring->damping, 10.0f);
  EXPECT_TRUE(std::isnan(spring->mass));
  EXPECT_FALSE(spring->isValid());
}

/**
 * Test case: physical spring attributes without a physical springModel report an error while the
 * recognized normalized model is kept and marked invalid.
 */
PAGX_TEST(PAGXImporterValidationTest, NormalizedSpringRejectsPhysicalAttributes) {
  auto doc = MakeSpringKey("interpolation=\"spring\" springBounce=\"0.2\" springStiffness=\"100\"");
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(HasError(doc, "require springModel=\"physical-v1\""));
  const auto* spring = FirstKeySpring(doc);
  ASSERT_NE(spring, nullptr);
  EXPECT_EQ(spring->model, pagx::SpringEasingModel::NormalizedV1);
  EXPECT_TRUE(std::isnan(spring->bounce));
  EXPECT_FALSE(spring->isValid());
}

/**
 * Test case: a transition frame rate must be positive; zero and negative values are rejected.
 */
PAGX_TEST(PAGXImporterValidationTest, TransitionFrameRateMustBePositive) {
  const char* rates[] = {"0", "-30"};
  for (const auto* rate : rates) {
    auto doc = pagx::PAGXImporter::FromXML(
        MakeSpringTransitionDocument(std::string("frameRate=\"") + rate + "\""));
    ASSERT_NE(doc, nullptr) << rate;
    EXPECT_TRUE(HasSpringError(doc, "Transition frameRate must be greater than 0.")) << rate;
  }
  const char* malformedRates[] = {"nan", "inf", "60abc"};
  for (const auto* rate : malformedRates) {
    auto doc = pagx::PAGXImporter::FromXML(
        MakeSpringTransitionDocument(std::string("frameRate=\"") + rate + "\""));
    ASSERT_NE(doc, nullptr) << rate;
    EXPECT_TRUE(
        HasSpringError(doc, "Invalid value '" + std::string(rate) + "' for 'frameRate' attribute."))
        << rate;
    EXPECT_FALSE(HasSpringError(doc, "Transition frameRate must be greater than 0.")) << rate;
    const auto* transition = FirstStateTransition(doc);
    ASSERT_NE(transition, nullptr) << rate;
    EXPECT_EQ(transition->frameRate, pagx::DEFAULT_PAGX_FRAME_RATE) << rate;
  }
  auto valid = pagx::PAGXImporter::FromXML(MakeSpringTransitionDocument("frameRate=\"60\""));
  ASSERT_NE(valid, nullptr);
  EXPECT_TRUE(valid->errors.empty());
  const auto* transition = FirstStateTransition(valid);
  ASSERT_NE(transition, nullptr);
  EXPECT_FLOAT_EQ(transition->frameRate, 60.0f);
}

/**
 * Test case: an Animation frame rate must be positive, while malformed, non-finite and
 * trailing-garbage values report an Invalid value diagnostic and fall back to the default rate.
 */
PAGX_TEST(PAGXImporterValidationTest, AnimationFrameRateValidated) {
  const char* nonPositive[] = {"0", "-30"};
  for (const auto* rate : nonPositive) {
    auto doc = pagx::PAGXImporter::FromXML(
        MakeAnimationFrameRateDocument(std::string("frameRate=\"") + rate + "\""));
    ASSERT_NE(doc, nullptr) << rate;
    EXPECT_TRUE(HasError(doc, "Animation frameRate must be greater than 0.")) << rate;
    ASSERT_FALSE(doc->animations.empty());
    auto* animation = static_cast<pagx::Animation*>(doc->animations[0]);
    EXPECT_FALSE(pagx::IsValidFrameRate(animation->frameRate)) << rate;
  }

  const char* malformed[] = {"nan", "inf", "60abc"};
  for (const auto* rate : malformed) {
    auto doc = pagx::PAGXImporter::FromXML(
        MakeAnimationFrameRateDocument(std::string("frameRate=\"") + rate + "\""));
    ASSERT_NE(doc, nullptr) << rate;
    EXPECT_TRUE(
        HasError(doc, "Invalid value '" + std::string(rate) + "' for 'frameRate' attribute."))
        << rate;
    EXPECT_FALSE(HasError(doc, "Animation frameRate must be greater than 0.")) << rate;
    ASSERT_FALSE(doc->animations.empty());
    auto* animation = static_cast<pagx::Animation*>(doc->animations[0]);
    EXPECT_EQ(animation->frameRate, pagx::DEFAULT_PAGX_FRAME_RATE) << rate;
  }

  auto valid = pagx::PAGXImporter::FromXML(MakeAnimationFrameRateDocument("frameRate=\"30.5\""));
  ASSERT_NE(valid, nullptr);
  EXPECT_TRUE(valid->errors.empty());
  ASSERT_FALSE(valid->animations.empty());
  auto* validAnimation = static_cast<pagx::Animation*>(valid->animations[0]);
  EXPECT_FLOAT_EQ(validAnimation->frameRate, 30.5f);
}

}  // namespace pag
