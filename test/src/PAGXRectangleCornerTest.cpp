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
//  License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the License for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <vector>
#include "base/PAGTest.h"
#include "pagx/HTMLExporter.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/PAGXNodeChannel.h"
#include "pagx/PAGXOptimizer.h"
#include "pagx/PPTExporter.h"
#include "pagx/SVGExporter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/DataBind.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Keyframe.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/svg/SVGPathParser.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/core/Matrix.h"
#include "tgfx/layers/DisplayList.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/vectors/FillStyle.h"
#include "tgfx/layers/vectors/Rectangle.h"
#include "tgfx/layers/vectors/SolidColor.h"
#include "utils/PAGXTestUtils.h"
#include "utils/ProjectPath.h"

namespace pag {
#ifdef PAG_TEST_ACCESS_PRIVATE
using namespace tgfx;

static std::vector<uint8_t> RenderPAGXScenePixels(const std::shared_ptr<pagx::PAGScene>& scene,
                                                  int width, int height) {
  if (scene == nullptr) {
    return {};
  }
  auto surface = pagx::PAGSurface::MakeOffscreen(width, height);
  if (surface == nullptr || !scene->draw(surface)) {
    return {};
  }
  return ReadPAGXSurfacePixels(surface);
}

static std::vector<uint8_t> RenderPAGXScenePixels(
    const std::shared_ptr<pagx::PAGScene>& scene,
    const std::shared_ptr<pagx::PAGSurface>& surface) {
  if (scene == nullptr || surface == nullptr || !scene->draw(surface)) {
    return {};
  }
  return ReadPAGXSurfacePixels(surface);
}

static std::vector<uint8_t> RenderTGFXPerCornerRectanglePixels(
    int surfaceWidth, int surfaceHeight, const tgfx::Matrix& matrix, float centerX, float centerY,
    float width, float height, const std::array<float, 4>& radii, bool reversed,
    const tgfx::Color& color) {
  pag::DeviceLockScope deviceLock;
  if (!static_cast<bool>(deviceLock)) {
    return {};
  }
  auto surface = tgfx::Surface::Make(deviceLock.context(), surfaceWidth, surfaceHeight);
  if (surface == nullptr) {
    return {};
  }
  auto layer = tgfx::VectorLayer::Make();
  layer->setMatrix(matrix);
  auto rect = tgfx::Rectangle::Make();
  rect->setPosition(tgfx::Point::Make(centerX, centerY));
  rect->setSize(tgfx::Size(width, height));
  rect->setRoundness(radii);
  rect->setReversed(reversed);
  auto fill = tgfx::FillStyle::Make(tgfx::SolidColor::Make(color));
  layer->setContents({rect, fill});
  tgfx::DisplayList displayList;
  displayList.root()->addChild(layer);
  displayList.render(surface.get(), true);
  return ReadReferenceSurfacePixels(surface);
}

static bool HasErrorContaining(const std::vector<std::string>& errors, const std::string& first,
                               const std::string& second = std::string()) {
  for (const auto& error : errors) {
    if (error.find(first) != std::string::npos &&
        (second.empty() || error.find(second) != std::string::npos)) {
      return true;
    }
  }
  return false;
}

struct FixtureCurve {
  double p1x = 0.42;
  double p1y = 0.0;
  double p2x = 0.24;
  double p2y = 1.0;
};

static double EvaluateCubicAxis(double p1, double p2, double t) {
  const double oneMinus = 1.0 - t;
  return 3.0 * oneMinus * oneMinus * t * p1 + 3.0 * oneMinus * t * t * p2 + t * t * t;
}

static double EvaluateFixtureEasing(const FixtureCurve& curve, double x) {
  if (x <= 0.0) {
    return 0.0;
  }
  if (x >= 1.0) {
    return 1.0;
  }
  double low = 0.0;
  double high = 1.0;
  for (int iteration = 0; iteration < 64; iteration++) {
    double mid = (low + high) * 0.5;
    if (EvaluateCubicAxis(curve.p1x, curve.p2x, mid) < x) {
      low = mid;
    } else {
      high = mid;
    }
  }
  return EvaluateCubicAxis(curve.p1y, curve.p2y, (low + high) * 0.5);
}

static double EvaluateFixtureTrack(const pagx::TypedChannel<float>* channel,
                                   const FixtureCurve& curve, double frame) {
  if (channel == nullptr || channel->keyframes.size() < 2) {
    return 0;
  }
  const auto& keys = channel->keyframes;
  if (frame <= keys.front().time) {
    return keys.front().value;
  }
  if (frame >= keys.back().time) {
    return keys.back().value;
  }
  for (size_t index = 0; index + 1 < keys.size(); index++) {
    if (frame <= keys[index + 1].time) {
      double span = keys[index + 1].time - keys[index].time;
      double fraction = (frame - keys[index].time) / span;
      double eased = EvaluateFixtureEasing(curve, fraction);
      return keys[index].value + (keys[index + 1].value - keys[index].value) * eased;
    }
  }
  return keys.back().value;
}

static std::shared_ptr<pagx::PAGXDocument> MakeCornerAnimationDocument(
    const std::vector<std::string>& channelOrder, bool separateObjects) {
  auto doc = pagx::PAGXDocument::Make(200, 150);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 200;
  layer->height = 150;
  doc->layers.push_back(layer);
  auto* rect = doc->makeNode<pagx::Rectangle>("R");
  rect->position = {100, 75};
  rect->size = {120, 80};
  rect->roundness = 5;
  rect->topLeftRadius = 8;
  rect->topRightRadius = 16;
  rect->bottomRightRadius = 22;
  rect->bottomLeftRadius = 12;
  layer->contents.push_back(rect);
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0, 0, 1, 1};
  fill->color = solid;
  layer->contents.push_back(fill);

  auto* animation = doc->makeNode<pagx::Animation>("cornerAnim");
  animation->duration = 120;
  animation->frameRate = 60;
  animation->loop = pagx::LoopMode::Once;
  doc->animations.push_back(animation);
  pagx::AnimationObject* sharedObject = nullptr;
  if (!separateObjects) {
    sharedObject = doc->makeNode<pagx::AnimationObject>();
    sharedObject->target = "R";
    animation->objects.push_back(sharedObject);
  }
  for (const auto& name : channelOrder) {
    pagx::AnimationObject* object = sharedObject;
    if (object == nullptr) {
      object = doc->makeNode<pagx::AnimationObject>();
      object->target = "R";
      animation->objects.push_back(object);
    }
    auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
    channel->name = name;
    if (name == "topLeftRadius") {
      channel->keyframes = {
          {0, 8.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
          {60, 80.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
          {120, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      };
    } else if (name == "topRightRadius") {
      channel->keyframes = {
          {0, 16.0f, pagx::KeyframeInterpolationType::Hold, {}, {}},
          {60, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
          {120, 16.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      };
    } else if (name == "bottomRightRadius") {
      channel->keyframes = {
          {0, 22.0f, pagx::KeyframeInterpolationType::Bezier, {0.42f, 0.0f}, {}},
          {60, 7.0f, pagx::KeyframeInterpolationType::Bezier, {0.42f, 0.0f}, {0.24f, 1.0f}},
          {120, 22.0f, pagx::KeyframeInterpolationType::Linear, {}, {0.24f, 1.0f}},
      };
    } else {
      channel->keyframes = {
          {0, 12.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
          {30, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
          {90, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
          {120, 12.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      };
    }
    object->channels.push_back(channel);
  }
  return doc;
}

/**
 * Test case: static Rectangle corner attributes distinguish unset (inherit roundness), explicit
 * zero, equal values and negative values. Export preserves attribute presence and old scalar
 * output stays unchanged, while malformed or non-finite XML radius values are rejected.
 */
PAGX_TEST(PAGXRectangleCornerTest, RectangleCornerRadiiStaticRoundTrip) {
  const std::string xml = R"(<pagx width="300" height="200">
  <Layer id="L" width="300" height="200">
    <Rectangle id="old" position="150,100" size="120,80" roundness="12"/>
    <Rectangle id="corners" position="150,100" size="200,140" topLeftRadius="8" topRightRadius="16" bottomRightRadius="22" bottomLeftRadius="12"/>
    <Rectangle id="partial" position="150,100" size="200,140" roundness="12" topLeftRadius="0"/>
    <Rectangle id="equal" position="150,100" size="200,140" topLeftRadius="14" topRightRadius="14" bottomRightRadius="14" bottomLeftRadius="14"/>
    <Rectangle id="zero" position="150,100" size="200,140" roundness="7" topLeftRadius="0" topRightRadius="0" bottomRightRadius="0" bottomLeftRadius="0"/>
    <Rectangle id="deflt" position="150,100" size="200,140"/>
  </Layer>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto* oldRect = doc->findNode<pagx::Rectangle>("old");
  auto* corners = doc->findNode<pagx::Rectangle>("corners");
  auto* partial = doc->findNode<pagx::Rectangle>("partial");
  auto* equal = doc->findNode<pagx::Rectangle>("equal");
  auto* zero = doc->findNode<pagx::Rectangle>("zero");
  auto* defaultRect = doc->findNode<pagx::Rectangle>("deflt");
  ASSERT_NE(oldRect, nullptr);
  ASSERT_NE(corners, nullptr);
  ASSERT_NE(partial, nullptr);
  ASSERT_NE(equal, nullptr);
  ASSERT_NE(zero, nullptr);
  ASSERT_NE(defaultRect, nullptr);

  EXPECT_EQ(oldRect->resolvedRoundness(), (std::array<float, 4>{12, 12, 12, 12}));
  EXPECT_TRUE(std::isnan(oldRect->topLeftRadius));
  EXPECT_EQ(corners->resolvedRoundness(), (std::array<float, 4>{8, 16, 22, 12}));
  EXPECT_EQ(partial->resolvedRoundness(), (std::array<float, 4>{0, 12, 12, 12}));
  EXPECT_FLOAT_EQ(partial->topLeftRadius, 0.0f);
  EXPECT_TRUE(std::isnan(partial->topRightRadius));
  EXPECT_EQ(equal->resolvedRoundness(), (std::array<float, 4>{14, 14, 14, 14}));
  EXPECT_EQ(zero->resolvedRoundness(), (std::array<float, 4>{0, 0, 0, 0}));
  EXPECT_EQ(defaultRect->resolvedRoundness(), (std::array<float, 4>{0, 0, 0, 0}));
  EXPECT_TRUE(std::isnan(defaultRect->topLeftRadius));

  auto exported = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(exported.empty());
  EXPECT_EQ(CountOccurrences(exported, "topLeftRadius="), 4);
  EXPECT_EQ(CountOccurrences(exported, "topRightRadius="), 3);
  EXPECT_EQ(CountOccurrences(exported, "bottomRightRadius="), 3);
  EXPECT_EQ(CountOccurrences(exported, "bottomLeftRadius="), 3);
  EXPECT_NE(exported.find("id=\"partial\" position=\"150,100\" size=\"200,140\" roundness=\"12\" "
                          "topLeftRadius=\"0\"/>"),
            std::string::npos)
      << exported;
  EXPECT_NE(exported.find("topLeftRadius=\"0\" topRightRadius=\"0\" bottomRightRadius=\"0\" "
                          "bottomLeftRadius=\"0\""),
            std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(exported);
  ASSERT_NE(reloaded, nullptr);
  ASSERT_TRUE(reloaded->errors.empty());
  auto* reloadedPartial = reloaded->findNode<pagx::Rectangle>("partial");
  ASSERT_NE(reloadedPartial, nullptr);
  EXPECT_FLOAT_EQ(reloadedPartial->topLeftRadius, 0.0f);
  EXPECT_TRUE(std::isnan(reloadedPartial->topRightRadius));
  EXPECT_FLOAT_EQ(reloadedPartial->roundness, 12.0f);
  auto* reloadedEqual = reloaded->findNode<pagx::Rectangle>("equal");
  ASSERT_NE(reloadedEqual, nullptr);
  EXPECT_FLOAT_EQ(reloadedEqual->topLeftRadius, 14.0f);
  EXPECT_FLOAT_EQ(reloadedEqual->bottomLeftRadius, 14.0f);
  auto* reloadedZero = reloaded->findNode<pagx::Rectangle>("zero");
  ASSERT_NE(reloadedZero, nullptr);
  EXPECT_FLOAT_EQ(reloadedZero->topLeftRadius, 0.0f);
  EXPECT_FLOAT_EQ(reloadedZero->bottomLeftRadius, 0.0f);
  auto* reloadedDefault = reloaded->findNode<pagx::Rectangle>("deflt");
  ASSERT_NE(reloadedDefault, nullptr);
  EXPECT_TRUE(std::isnan(reloadedDefault->topLeftRadius));
  auto secondExport = pagx::PAGXExporter::ToXML(*reloaded);
  EXPECT_EQ(secondExport, exported);

  auto oldDoc = pagx::PAGXDocument::Make(100, 100);
  auto* oldLayer = oldDoc->makeNode<pagx::Layer>("L");
  oldDoc->layers.push_back(oldLayer);
  auto* oldOnlyRect = oldDoc->makeNode<pagx::Rectangle>("old");
  oldOnlyRect->size = {40, 40};
  oldOnlyRect->roundness = 12;
  oldLayer->contents.push_back(oldOnlyRect);
  auto oldExport = pagx::PAGXExporter::ToXML(*oldDoc);
  EXPECT_NE(oldExport.find("roundness=\"12\""), std::string::npos);
  EXPECT_EQ(oldExport.find("topLeftRadius"), std::string::npos);
  EXPECT_EQ(oldExport.find("topRightRadius"), std::string::npos);
  EXPECT_EQ(oldExport.find("bottomRightRadius"), std::string::npos);
  EXPECT_EQ(oldExport.find("bottomLeftRadius"), std::string::npos);

  const std::string invalidXML = R"(<pagx width="100" height="100">
  <Layer id="L">
    <Rectangle id="bad" position="50,50" size="60,60" roundness="10" topLeftRadius="nan" topRightRadius="inf" bottomRightRadius="12abc" bottomLeftRadius="-4"/>
  </Layer>
</pagx>)";
  auto badDoc = pagx::PAGXImporter::FromXML(invalidXML);
  ASSERT_NE(badDoc, nullptr);
  EXPECT_FALSE(badDoc->errors.empty());
  auto* badRect = badDoc->findNode<pagx::Rectangle>("bad");
  ASSERT_NE(badRect, nullptr);
  EXPECT_TRUE(std::isnan(badRect->topLeftRadius));
  EXPECT_TRUE(std::isnan(badRect->topRightRadius));
  EXPECT_TRUE(std::isnan(badRect->bottomRightRadius));
  EXPECT_FLOAT_EQ(badRect->bottomLeftRadius, -4.0f);
  EXPECT_EQ(badRect->resolvedRoundness(), (std::array<float, 4>{10, 10, 10, 0}));
}

/**
 * Test case: the four corner channels are queryable, readable with resolved finite baselines,
 * writable with finite validation, resettable, copy-safe and survive XML round-trip.
 */
PAGX_TEST(PAGXRectangleCornerTest, RectangleCornerRadiiChannelsAndRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(200, 150);
  auto* rect = doc->makeNode<pagx::Rectangle>("R");
  rect->roundness = 12;
  rect->topLeftRadius = 0;
  const std::array<const char*, 4> names = {"topLeftRadius", "topRightRadius", "bottomRightRadius",
                                            "bottomLeftRadius"};
  const auto channels = pagx::ListChannels(pagx::NodeType::Rectangle);
  for (const char* name : names) {
    EXPECT_TRUE(pagx::ChannelExists(pagx::NodeType::Rectangle, name));
    EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::Rectangle, name));
    EXPECT_FALSE(pagx::RequiresLayout(pagx::NodeType::Rectangle, name));
    EXPECT_NE(std::find(channels.begin(), channels.end(), name), channels.end());
  }
  pagx::KeyValue out;
  EXPECT_TRUE(pagx::GetNodeChannel(rect, "topLeftRadius", &out));
  EXPECT_FLOAT_EQ(std::get<float>(out), 0.0f);
  EXPECT_FALSE(pagx::GetNodeChannel(rect, "topRightRadius", &out));
  EXPECT_FALSE(pagx::GetNodeChannel(rect, "bottomRightRadius", &out));
  EXPECT_FALSE(pagx::GetNodeChannel(rect, "bottomLeftRadius", &out));
  EXPECT_TRUE(pagx::SetNodeChannel(rect, "topRightRadius", pagx::KeyValue(20.0f)));
  EXPECT_FLOAT_EQ(rect->topRightRadius, 20.0f);
  EXPECT_TRUE(pagx::GetNodeChannel(rect, "topRightRadius", &out));
  EXPECT_FLOAT_EQ(std::get<float>(out), 20.0f);
  EXPECT_FALSE(pagx::SetNodeChannel(rect, "topRightRadius", pagx::KeyValue(NAN)));
  EXPECT_FALSE(pagx::SetNodeChannel(rect, "topRightRadius", pagx::KeyValue(INFINITY)));
  EXPECT_FALSE(pagx::SetNodeChannel(rect, "topRightRadius", pagx::KeyValue(std::string("x"))));
  EXPECT_FLOAT_EQ(rect->topRightRadius, 20.0f);
  EXPECT_TRUE(pagx::SetNodeChannelFromString(rect, "bottomLeftRadius", "7.5"));
  EXPECT_FLOAT_EQ(rect->bottomLeftRadius, 7.5f);
  EXPECT_FALSE(pagx::SetNodeChannelFromString(rect, "bottomLeftRadius", "nan"));
  EXPECT_FALSE(pagx::SetNodeChannelFromString(rect, "bottomLeftRadius", "inf"));
  EXPECT_FALSE(pagx::SetNodeChannelFromString(rect, "bottomLeftRadius", "abc"));
  EXPECT_FLOAT_EQ(rect->bottomLeftRadius, 7.5f);
  EXPECT_TRUE(pagx::ResetNodeChannel(rect, "topRightRadius"));
  EXPECT_TRUE(std::isnan(rect->topRightRadius));
  EXPECT_FALSE(pagx::GetNodeChannel(rect, "topRightRadius", &out));

  auto* layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);
  layer->contents.push_back(rect);
  auto* animation = doc->makeNode<pagx::Animation>("cornerAnim");
  animation->duration = 120;
  animation->frameRate = 60;
  doc->animations.push_back(animation);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "R";
  animation->objects.push_back(object);
  for (const char* name : names) {
    auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
    channel->name = name;
    channel->keyframes = {
        {0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
        {60, 10.0f, pagx::KeyframeInterpolationType::Bezier, {0.42f, 0.0f}, {}},
        {120, 20.0f, pagx::KeyframeInterpolationType::Linear, {}, {0.24f, 1.0f}},
    };
    object->channels.push_back(channel);
  }
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(reloaded, nullptr);
  ASSERT_TRUE(reloaded->errors.empty());
  auto* reloadedAnimation = reloaded->findNode<pagx::Animation>("cornerAnim");
  ASSERT_NE(reloadedAnimation, nullptr);
  ASSERT_EQ(reloadedAnimation->objects.size(), 1u);
  EXPECT_EQ(reloadedAnimation->objects[0]->target, "R");
  ASSERT_EQ(reloadedAnimation->objects[0]->channels.size(), 4u);
  for (size_t index = 0; index < names.size(); index++) {
    auto* channel = reloadedAnimation->objects[0]->channels[index];
    EXPECT_EQ(channel->name, names[index]);
    ASSERT_EQ(channel->valueType(), pagx::ChannelValueType::Float);
    auto* typed = static_cast<pagx::TypedChannel<float>*>(channel);
    ASSERT_EQ(typed->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(typed->keyframes[0].value, 0.0f);
    EXPECT_FLOAT_EQ(typed->keyframes[1].value, 10.0f);
    EXPECT_FLOAT_EQ(typed->keyframes[2].value, 20.0f);
    EXPECT_EQ(typed->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Bezier);
    EXPECT_FLOAT_EQ(typed->keyframes[1].bezierOut.x, 0.42f);
    EXPECT_FLOAT_EQ(typed->keyframes[2].bezierIn.y, 1.0f);
  }
}

PAGX_TEST(PAGXRectangleCornerTest, RectangleRadiusParsingTrimsWhitespace) {
  auto trimmedDoc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100">
    <Layer id="L">
      <Rectangle id="R" position="50,50" size="80,60" roundness=" 10 "
                 topLeftRadius=" 5 " topRightRadius="6" bottomRightRadius=" 0 " bottomLeftRadius="7"/>
    </Layer>
  </pagx>)");
  ASSERT_NE(trimmedDoc, nullptr);
  EXPECT_TRUE(trimmedDoc->errors.empty()) << trimmedDoc->errors.front();
  auto* trimmed = trimmedDoc->findNode<pagx::Rectangle>("R");
  ASSERT_NE(trimmed, nullptr);
  EXPECT_FLOAT_EQ(trimmed->roundness, 10.0f);
  EXPECT_FLOAT_EQ(trimmed->topLeftRadius, 5.0f);
  EXPECT_FLOAT_EQ(trimmed->topRightRadius, 6.0f);
  EXPECT_FLOAT_EQ(trimmed->bottomRightRadius, 0.0f);
  EXPECT_FLOAT_EQ(trimmed->bottomLeftRadius, 7.0f);

  auto unitDoc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100">
    <Layer id="L"><Rectangle id="R" position="50,50" size="80,60" roundness="10px" topLeftRadius="5px"/></Layer>
  </pagx>)");
  ASSERT_NE(unitDoc, nullptr);
  EXPECT_FALSE(HasErrorContaining(unitDoc->errors, "roundness"));
  EXPECT_TRUE(HasErrorContaining(unitDoc->errors, "topLeftRadius"));
  auto* unitRect = unitDoc->findNode<pagx::Rectangle>("R");
  ASSERT_NE(unitRect, nullptr);
  EXPECT_FLOAT_EQ(unitRect->roundness, 10.0f);
  EXPECT_TRUE(std::isnan(unitRect->topLeftRadius));
}

PAGX_TEST(PAGXRectangleCornerTest, RectangleRoundnessRequiresFinitePrefix) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100">
    <Layer>
      <Rectangle id="R" size="80,60" roundness=" 2.5em"/>
    </Layer>
  </pagx>)");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasErrorContaining(doc->errors, "roundness"));
  auto* rect = doc->findNode<pagx::Rectangle>("R");
  ASSERT_NE(rect, nullptr);
  EXPECT_FLOAT_EQ(rect->roundness, 2.5f);

  for (const std::string value : {"px10", "nan", "inf", "1e100px"}) {
    SCOPED_TRACE(value);
    auto invalidDoc = pagx::PAGXImporter::FromXML(
        R"(<pagx width="100" height="100"><Layer><Rectangle id="R" size="80,60" roundness=")" +
        value + R"("/></Layer></pagx>)");
    ASSERT_NE(invalidDoc, nullptr);
    EXPECT_TRUE(HasErrorContaining(invalidDoc->errors, "roundness"));
    auto* invalidRect = invalidDoc->findNode<pagx::Rectangle>("R");
    ASSERT_NE(invalidRect, nullptr);
    EXPECT_FLOAT_EQ(invalidRect->roundness, 0.0f);
  }
}

/**
 * Test case: conflicting uniform and per-corner corner animation modes are rejected with the
 * target id and conflicting channel names, consistently for XML import and programmatic builds,
 * while allowed combinations keep building.
 */
PAGX_TEST(PAGXRectangleCornerTest, RectangleCornerRadiiValidation) {
  const std::string mixedXML = R"(<pagx width="100" height="100">
  <Layer id="L"><Rectangle id="R" position="50,50" size="80,60" roundness="10"/></Layer>
  <Animations>
    <Animation id="a" duration="60">
      <Object target="R">
        <Channel name="roundness" type="float"><Key time="0" value="0"/><Key time="60" value="30"/></Channel>
        <Channel name="topLeftRadius" type="float"><Key time="0" value="8"/><Key time="60" value="20"/></Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)";
  auto mixedDoc = pagx::PAGXImporter::FromXML(mixedXML);
  ASSERT_NE(mixedDoc, nullptr);
  EXPECT_TRUE(HasErrorContaining(mixedDoc->errors, "Rectangle 'R'", "roundness"));
  EXPECT_TRUE(HasErrorContaining(mixedDoc->errors, "topLeftRadius"));
  EXPECT_EQ(pagx::PAGScene::Make(mixedDoc), nullptr);

  const std::string crossTimelineXML = R"(<pagx width="100" height="100">
  <Layer id="L"><Rectangle id="R" position="50,50" size="80,60"/></Layer>
  <Animations>
    <Animation id="a" duration="60">
      <Object target="R">
        <Channel name="roundness" type="float"><Key time="0" value="0"/></Channel>
      </Object>
    </Animation>
    <Animation id="b" duration="60">
      <Object target="R">
        <Channel name="bottomRightRadius" type="float"><Key time="0" value="12"/></Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)";
  auto crossDoc = pagx::PAGXImporter::FromXML(crossTimelineXML);
  ASSERT_NE(crossDoc, nullptr);
  EXPECT_TRUE(HasErrorContaining(crossDoc->errors, "bottomRightRadius"));
  EXPECT_TRUE(HasErrorContaining(crossDoc->errors, "roundness"));
  EXPECT_EQ(pagx::PAGScene::Make(crossDoc), nullptr);

  const std::string staticOverrideXML = R"(<pagx width="100" height="100">
  <Layer id="L"><Rectangle id="R" position="50,50" size="80,60" topLeftRadius="4"/></Layer>
  <Animations>
    <Animation id="a" duration="60">
      <Object target="R">
        <Channel name="roundness" type="float"><Key time="0" value="0"/></Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)";
  auto overrideDoc = pagx::PAGXImporter::FromXML(staticOverrideXML);
  ASSERT_NE(overrideDoc, nullptr);
  EXPECT_TRUE(HasErrorContaining(overrideDoc->errors, "topLeftRadius"));
  EXPECT_TRUE(HasErrorContaining(overrideDoc->errors, "roundness"));
  EXPECT_EQ(pagx::PAGScene::Make(overrideDoc), nullptr);

  const std::string allowedXML = R"(<pagx width="100" height="100">
  <Layer id="L"><Rectangle id="R" position="50,50" size="80,60" roundness="12" bottomLeftRadius="0"/></Layer>
  <Animations>
    <Animation id="a" duration="60">
      <Object target="R">
        <Channel name="topLeftRadius" type="float"><Key time="0" value="8"/></Channel>
        <Channel name="bottomRightRadius" type="float"><Key time="0" value="30"/></Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)";
  auto allowedDoc = pagx::PAGXImporter::FromXML(allowedXML);
  ASSERT_NE(allowedDoc, nullptr);
  EXPECT_TRUE(allowedDoc->errors.empty());
  EXPECT_NE(pagx::PAGScene::Make(allowedDoc), nullptr);

  const std::string cornerOnlyXML = R"(<pagx width="100" height="100">
  <Layer id="L"><Rectangle id="R" position="50,50" size="80,60"/></Layer>
  <Animations>
    <Animation id="a" duration="60">
      <Object target="R">
        <Channel name="topRightRadius" type="float"><Key time="0" value="0"/><Key time="50" value="20"/></Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)";
  auto cornerOnlyDoc = pagx::PAGXImporter::FromXML(cornerOnlyXML);
  ASSERT_NE(cornerOnlyDoc, nullptr);
  EXPECT_TRUE(cornerOnlyDoc->errors.empty());
  auto cornerOnlyScene = pagx::PAGScene::Make(cornerOnlyDoc);
  ASSERT_NE(cornerOnlyScene, nullptr);
  auto* cornerOnlyRect = cornerOnlyDoc->findNode<pagx::Rectangle>("R");
  ASSERT_NE(cornerOnlyRect, nullptr);
  auto cornerOnlyTgfx = cornerOnlyScene->mutableBinding()->get<tgfx::Rectangle>(cornerOnlyRect);
  ASSERT_NE(cornerOnlyTgfx, nullptr);
  auto cornerOnlyTimeline = cornerOnlyScene->getAnimation("a");
  ASSERT_NE(cornerOnlyTimeline, nullptr);
  cornerOnlyTimeline->setCurrentTime(500000);
  cornerOnlyTimeline->apply(1.0f);
  EXPECT_FLOAT_EQ(cornerOnlyTgfx->roundness()[1], 12.0f);
  EXPECT_FLOAT_EQ(cornerOnlyTgfx->roundness()[0], 0.0f);
  cornerOnlyTimeline->setCurrentTime(833333);
  cornerOnlyTimeline->apply(1.0f);
  EXPECT_NEAR(cornerOnlyTgfx->roundness()[1], 20.0f, 0.02f);

  const std::string badTypeXML = R"(<pagx width="100" height="100">
  <Layer id="L"><Rectangle id="R" position="50,50" size="80,60"/></Layer>
  <Animations>
    <Animation id="a" duration="60">
      <Object target="R">
        <Channel name="topLeftRadius" type="string"><Key time="0" value="x"/></Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)";
  auto badTypeDoc = pagx::PAGXImporter::FromXML(badTypeXML);
  ASSERT_NE(badTypeDoc, nullptr);
  EXPECT_TRUE(HasErrorContaining(badTypeDoc->errors, "topLeftRadius", "float"));

  auto programmatic =
      MakeCornerAnimationDocument({"roundness", "topLeftRadius"}, /*separateObjects=*/false);
  EXPECT_TRUE(pagx::PAGXExporter::ToXML(*programmatic).empty());
  std::string error;
  EXPECT_EQ(pagx::PAGXExporter::ToData(*programmatic, {}, &error), nullptr);
  EXPECT_TRUE(HasErrorContaining({error}, "Rectangle 'R'", "roundness"));
  EXPECT_TRUE(HasErrorContaining({error}, "topLeftRadius"));
  auto programmaticScene = pagx::PAGScene::Make(programmatic);
  EXPECT_EQ(programmaticScene, nullptr);
  EXPECT_TRUE(programmatic->errors.empty());
}

/**
 * Test case: per-corner animation affects only its own slot, evaluates independent of channel
 * object order, supports staggered easing, reverse seek, mixing and seeking back to the first
 * frame, and restores the static radii on notifyChange refresh.
 */
PAGX_TEST(PAGXRectangleCornerTest, RectangleCornerAnimationRuntime) {
  auto doc = MakeCornerAnimationDocument(
      {"topLeftRadius", "topRightRadius", "bottomRightRadius", "bottomLeftRadius"},
      /*separateObjects=*/false);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* rect = doc->findNode<pagx::Rectangle>("R");
  auto* layer = doc->findNode<pagx::Layer>("L");
  ASSERT_NE(rect, nullptr);
  ASSERT_NE(layer, nullptr);
  auto* binding = scene->mutableBinding();
  auto tgfxRect = binding->get<tgfx::Rectangle>(rect);
  ASSERT_NE(tgfxRect, nullptr);
  EXPECT_EQ(tgfxRect->roundness(), (std::array<float, 4>{8, 16, 22, 12}));
  auto timeline = scene->getAnimation("cornerAnim");
  ASSERT_NE(timeline, nullptr);
  auto* animation = doc->findNode<pagx::Animation>("cornerAnim");
  ASSERT_NE(animation, nullptr);
  ASSERT_EQ(animation->objects.size(), 1u);
  ASSERT_EQ(animation->objects[0]->channels.size(), 4u);
  auto* topLeft = static_cast<pagx::TypedChannel<float>*>(animation->objects[0]->channels[0]);
  auto* topRight = static_cast<pagx::TypedChannel<float>*>(animation->objects[0]->channels[1]);
  auto* bottomRight = static_cast<pagx::TypedChannel<float>*>(animation->objects[0]->channels[2]);
  auto* bottomLeft = static_cast<pagx::TypedChannel<float>*>(animation->objects[0]->channels[3]);

  timeline->setCurrentTime(500000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[0], 44.0f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[1], 16.0f);
  EXPECT_NEAR(tgfxRect->roundness()[2], std::get<float>(bottomRight->evaluateAt(30)), 1e-4f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[3], 40.0f);

  timeline->setCurrentTime(1000000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[0], 80.0f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[1], 0.0f);
  EXPECT_NEAR(tgfxRect->roundness()[2], std::get<float>(bottomRight->evaluateAt(60)), 1e-4f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[3], 20.0f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[0], std::get<float>(topLeft->evaluateAt(60)));
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[1], std::get<float>(topRight->evaluateAt(60)));
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[3], std::get<float>(bottomLeft->evaluateAt(60)));

  timeline->setCurrentTime(500000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[0], 44.0f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[1], 16.0f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[3], 40.0f);
  EXPECT_NEAR(tgfxRect->roundness()[2], std::get<float>(bottomRight->evaluateAt(30)), 1e-4f);

  timeline->setCurrentTime(0);
  timeline->apply(1.0f);
  EXPECT_EQ(tgfxRect->roundness(), (std::array<float, 4>{8, 16, 22, 12}));
  timeline->setCurrentTime(1000000);
  timeline->apply(0.5f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[0], 44.0f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[1], 8.0f);
  EXPECT_NEAR(tgfxRect->roundness()[2], 14.5f, 1e-4f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[3], 16.0f);
  timeline->apply(0.0f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[0], 44.0f);

  auto orderDocA = MakeCornerAnimationDocument(
      {"topLeftRadius", "topRightRadius", "bottomRightRadius", "bottomLeftRadius"},
      /*separateObjects=*/false);
  auto orderDocB = MakeCornerAnimationDocument(
      {"bottomLeftRadius", "bottomRightRadius", "topRightRadius", "topLeftRadius"},
      /*separateObjects=*/true);
  auto sceneA = pagx::PAGScene::Make(orderDocA);
  auto sceneB = pagx::PAGScene::Make(orderDocB);
  ASSERT_NE(sceneA, nullptr);
  ASSERT_NE(sceneB, nullptr);
  auto timelineA = sceneA->getAnimation("cornerAnim");
  auto timelineB = sceneB->getAnimation("cornerAnim");
  ASSERT_NE(timelineA, nullptr);
  ASSERT_NE(timelineB, nullptr);
  auto tgfxA =
      sceneA->mutableBinding()->get<tgfx::Rectangle>(orderDocA->findNode<pagx::Rectangle>("R"));
  auto tgfxB =
      sceneB->mutableBinding()->get<tgfx::Rectangle>(orderDocB->findNode<pagx::Rectangle>("R"));
  ASSERT_NE(tgfxA, nullptr);
  ASSERT_NE(tgfxB, nullptr);
  const int64_t times[] = {0, 150000, 500000, 750000, 1000000, 1500000, 2000000};
  for (int64_t time : times) {
    timelineA->setCurrentTime(time);
    timelineB->setCurrentTime(time);
    timelineA->apply(1.0f);
    timelineB->apply(1.0f);
    EXPECT_EQ(tgfxA->roundness(), tgfxB->roundness()) << "time " << time;
  }
  EXPECT_FLOAT_EQ(tgfxA->roundness()[0], 0.0f);
  EXPECT_FLOAT_EQ(tgfxA->roundness()[1], 16.0f);
  EXPECT_FLOAT_EQ(tgfxA->roundness()[2], 22.0f);
  EXPECT_FLOAT_EQ(tgfxA->roundness()[3], 12.0f);
  timelineA->setCurrentTime(500000);
  timelineB->setCurrentTime(500000);
  timelineA->apply(1.0f);
  timelineB->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxA->roundness()[0], 44.0f);
  EXPECT_FLOAT_EQ(tgfxA->roundness()[1], 16.0f);
  EXPECT_NEAR(tgfxA->roundness()[2], std::get<float>(bottomRight->evaluateAt(30)), 1e-4f);
  EXPECT_FLOAT_EQ(tgfxA->roundness()[3], 40.0f);

  // A fresh scene starts from the authored static corners instead of the previous runtime values.
  auto freshScene = pagx::PAGScene::Make(orderDocA);
  ASSERT_NE(freshScene, nullptr);
  auto freshRect =
      freshScene->mutableBinding()->get<tgfx::Rectangle>(orderDocA->findNode<pagx::Rectangle>("R"));
  ASSERT_NE(freshRect, nullptr);
  EXPECT_EQ(freshRect->roundness(), (std::array<float, 4>{8, 16, 22, 12}));
}

/**
 * Test case: a four-corner rectangle renders pixel-identically to a directly constructed TGFX
 * four-corner rectangle for normal, reversed and negative-radius inputs, and a static corner
 * radius stays constrained by an animated size without being written back.
 */
PAGX_TEST(PAGXRectangleCornerTest, RectangleCornerRadiiPixelMatchAndSizeClamp) {
  const tgfx::Color blue = {0x27 / 255.0f, 0x58 / 255.0f, 0xEB / 255.0f, 1.0f};
  for (bool reversed : {false, true}) {
    auto xml = R"(<pagx width="240" height="180">
      <Layer id="L" width="240" height="180">
        <Rectangle id="R" position="120,90" size="200,140" topLeftRadius="8" topRightRadius="16" bottomRightRadius="22" bottomLeftRadius="12"/>
        <Fill color="#2758EB"/>
      </Layer>
    </pagx>)";
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_NE(doc, nullptr);
    ASSERT_TRUE(doc->errors.empty());
    auto* rect = doc->findNode<pagx::Rectangle>("R");
    ASSERT_NE(rect, nullptr);
    rect->reversed = reversed;
    auto scene = pagx::PAGScene::Make(doc);
    ASSERT_NE(scene, nullptr);
    auto pagxPixels = RenderPAGXScenePixels(scene, 240, 180);
    ASSERT_FALSE(pagxPixels.empty());
    auto reference = RenderTGFXPerCornerRectanglePixels(240, 180, tgfx::Matrix::I(), 120, 90, 200,
                                                        140, {8, 16, 22, 12}, reversed, blue);
    ASSERT_FALSE(reference.empty());
    EXPECT_EQ(CountPixelDifferences(pagxPixels, reference), 0) << "reversed " << reversed;
  }

  auto negativeXml = R"(<pagx width="240" height="180">
    <Layer id="L" width="240" height="180">
      <Rectangle id="R" position="120,90" size="200,140" roundness="10" topLeftRadius="-5" bottomRightRadius="0"/>
      <Fill color="#2758EB"/>
    </Layer>
  </pagx>)";
  auto negativeDoc = pagx::PAGXImporter::FromXML(negativeXml);
  ASSERT_NE(negativeDoc, nullptr);
  ASSERT_TRUE(negativeDoc->errors.empty());
  auto negativeScene = pagx::PAGScene::Make(negativeDoc);
  ASSERT_NE(negativeScene, nullptr);
  auto negativePixels = RenderPAGXScenePixels(negativeScene, 240, 180);
  ASSERT_FALSE(negativePixels.empty());
  auto negativeReference = RenderTGFXPerCornerRectanglePixels(
      240, 180, tgfx::Matrix::I(), 120, 90, 200, 140, {0, 10, 0, 10}, false, blue);
  ASSERT_FALSE(negativeReference.empty());
  EXPECT_EQ(CountPixelDifferences(negativePixels, negativeReference), 0);

  auto doc = pagx::PAGXDocument::Make(240, 180);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 240;
  layer->height = 180;
  doc->layers.push_back(layer);
  auto* rect = doc->makeNode<pagx::Rectangle>("R");
  rect->position = {120, 90};
  rect->size = {200, 140};
  rect->topLeftRadius = 100;
  rect->topRightRadius = 0;
  rect->bottomRightRadius = 0;
  rect->bottomLeftRadius = 0;
  layer->contents.push_back(rect);
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0x27 / 255.0f, 0x58 / 255.0f, 0xEB / 255.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(fill);
  auto* animation = doc->makeNode<pagx::Animation>("heightAnim");
  animation->duration = 60;
  animation->frameRate = 60;
  doc->animations.push_back(animation);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "R";
  animation->objects.push_back(object);
  auto* heightChannel = doc->makeNode<pagx::TypedChannel<float>>();
  heightChannel->name = "size.height";
  heightChannel->keyframes = {
      {0, 140.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {30, 70.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {60, 140.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
  };
  object->channels.push_back(heightChannel);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto tgfxRect = scene->mutableBinding()->get<tgfx::Rectangle>(rect);
  ASSERT_NE(tgfxRect, nullptr);
  auto timeline = scene->getAnimation("heightAnim");
  ASSERT_NE(timeline, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(240, 180);
  ASSERT_NE(surface, nullptr);
  timeline->setCurrentTime(500000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxRect->size().height, 70.0f);
  EXPECT_EQ(tgfxRect->roundness(), (std::array<float, 4>{100, 0, 0, 0}));
  auto smallPixels = RenderPAGXScenePixels(scene, surface);
  ASSERT_FALSE(smallPixels.empty());
  auto smallReference = RenderTGFXPerCornerRectanglePixels(240, 180, tgfx::Matrix::I(), 120, 90,
                                                           200, 70, {100, 0, 0, 0}, false, blue);
  ASSERT_FALSE(smallReference.empty());
  EXPECT_EQ(CountPixelDifferences(smallPixels, smallReference), 0);

  timeline->setCurrentTime(0);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxRect->size().height, 140.0f);
  EXPECT_FLOAT_EQ(tgfxRect->roundness()[0], 100.0f);
  auto restoredPixels = RenderPAGXScenePixels(scene, surface);
  ASSERT_FALSE(restoredPixels.empty());
  auto restoredReference = RenderTGFXPerCornerRectanglePixels(
      240, 180, tgfx::Matrix::I(), 120, 90, 200, 140, {100, 0, 0, 0}, false, blue);
  ASSERT_FALSE(restoredReference.empty());
  EXPECT_EQ(CountPixelDifferences(restoredPixels, restoredReference), 0);
  auto initialPixels = RenderPAGXScenePixels(scene, surface);
  EXPECT_EQ(CountPixelDifferences(initialPixels, restoredPixels), 0);
}

/**
 * Test case: rounded rectangles behave correctly as alpha masks when a per-corner channel changes
 * over time, and ModifierResolver keeps the native top-right start point through TrimPath.
 */
PAGX_TEST(PAGXRectangleCornerTest, RectangleCornerRadiiClipAndTrimStart) {
  auto maskDoc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100">
    <Layer id="maskLayer" visible="false">
      <Rectangle id="maskRect" position="50,50" size="80,80" topLeftRadius="0" topRightRadius="0" bottomRightRadius="0" bottomLeftRadius="0"/>
      <Fill color="#FFFFFF"/>
    </Layer>
    <Layer id="host" width="100" height="100" mask="@maskLayer" maskType="alpha">
      <Rectangle position="50,50" size="100,100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="maskAnim" duration="60" frameRate="60" loop="once">
        <Object target="maskRect">
          <Channel name="topRightRadius" type="float">
            <Key time="0" value="0"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)");
  ASSERT_NE(maskDoc, nullptr);
  ASSERT_TRUE(maskDoc->errors.empty());
  auto maskScene = pagx::PAGScene::Make(maskDoc);
  ASSERT_NE(maskScene, nullptr);
  auto maskTimeline = maskScene->getAnimation("maskAnim");
  ASSERT_NE(maskTimeline, nullptr);
  maskTimeline->setCurrentTime(0);
  maskTimeline->apply(1.0f);
  auto surface = pagx::PAGSurface::MakeOffscreen(100, 100);
  ASSERT_NE(surface, nullptr);
  auto sharpPixels = RenderPAGXScenePixels(maskScene, surface);
  ASSERT_EQ(sharpPixels.size(), 100u * 100u * 4u);
  EXPECT_EQ(sharpPixels[(15 * 100 + 85) * 4 + 3], 255);
  maskTimeline->setCurrentTime(1000000);
  maskTimeline->apply(1.0f);
  auto roundedPixels = RenderPAGXScenePixels(maskScene, surface);
  ASSERT_EQ(roundedPixels.size(), 100u * 100u * 4u);
  EXPECT_EQ(roundedPixels[(15 * 100 + 85) * 4 + 3], 0);
  EXPECT_EQ(roundedPixels[(50 * 100 + 50) * 4 + 3], 255);

  auto trimDoc = pagx::PAGXDocument::Make(200, 150);
  auto* trimLayer = trimDoc->makeNode<pagx::Layer>("L");
  trimLayer->width = 200;
  trimLayer->height = 150;
  trimDoc->layers.push_back(trimLayer);
  auto* trimRect = trimDoc->makeNode<pagx::Rectangle>("R");
  trimRect->position = {100, 75};
  trimRect->size = {120, 80};
  trimRect->roundness = 10;
  trimRect->topLeftRadius = 8;
  trimRect->topRightRadius = 16;
  trimRect->bottomRightRadius = 22;
  trimRect->bottomLeftRadius = 12;
  trimLayer->contents.push_back(trimRect);
  auto* trim = trimDoc->makeNode<pagx::TrimPath>();
  trim->start = 0.0f;
  trim->end = 0.5f;
  trimLayer->contents.push_back(trim);
  auto* trimFill = trimDoc->makeNode<pagx::Fill>();
  auto* trimSolid = trimDoc->makeNode<pagx::SolidColor>();
  trimSolid->color = {1, 0, 0, 1};
  trimFill->color = trimSolid;
  trimLayer->contents.push_back(trimFill);
  auto svg = pagx::SVGExporter::ToSVG(*trimDoc);
  ASSERT_FALSE(svg.empty());
  auto dPos = svg.find(" d=\"");
  ASSERT_NE(dPos, std::string::npos);
  auto dStart = dPos + 4;
  auto dEnd = svg.find('"', dStart);
  ASSERT_GT(dEnd, dStart);
  auto pathData = pagx::PathDataFromSVGString(svg.substr(dStart, dEnd - dStart));
  ASSERT_FALSE(pathData.verbs().empty());
  EXPECT_NEAR(pathData.points()[0].x, 160.0f, 0.1f);
  EXPECT_NEAR(pathData.points()[0].y, 51.0f, 0.1f);
}

/**
 * Test case: SVG, HTML and PPT static exports preserve non-uniform radii, and HTML animation
 * export binds the four corner channels to CSS border-radius keyframes.
 */
PAGX_TEST(PAGXRectangleCornerTest, RectangleCornerRadiiExportFallbacks) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="150">
    <Layer id="L" width="200" height="150">
      <Rectangle id="R" position="100,75" size="160,100" roundness="10" topLeftRadius="0" topRightRadius="30" bottomRightRadius="10" bottomLeftRadius="20"/>
      <Fill color="#2758EB"/>
    </Layer>
  </pagx>)");
  ASSERT_NE(doc, nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  EXPECT_NE(svg.find("<path"), std::string::npos);
  EXPECT_EQ(svg.find("rx=\""), std::string::npos);

  auto resourceDir = ProjectPath::Absolute("test/out/PAGXTest/corner_export_html");
  std::string htmlError;
  auto html =
      pagx::HTMLExporter::ToHTML(*doc, resourceDir, pagx::HTMLOutputMode::Fragment, {}, &htmlError);
  ASSERT_FALSE(html.empty()) << htmlError;
  EXPECT_NE(html.find("border-radius:0 30px 10px 20px"), std::string::npos) << html;

  auto animatedDoc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="150">
    <Layer id="L" width="200" height="150">
      <Rectangle id="R" position="100,75" size="160,100" roundness="10"/>
      <Fill color="#2758EB"/>
    </Layer>
    <Animations>
      <Animation id="a" duration="60" frameRate="60">
        <Object target="R">
          <Channel name="topLeftRadius" type="float"><Key time="0" value="0"/><Key time="60" value="30"/></Channel>
          <Channel name="topRightRadius" type="float"><Key time="0" value="20"/><Key time="60" value="0"/></Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)");
  ASSERT_NE(animatedDoc, nullptr);
  ASSERT_TRUE(animatedDoc->errors.empty());
  std::string animatedError;
  auto animatedHtml = pagx::HTMLExporter::ToHTML(
      *animatedDoc, ProjectPath::Absolute("test/out/PAGXTest/corner_export_html_anim"),
      pagx::HTMLOutputMode::Fragment, {}, /*exportAnimations=*/true, &animatedError);
  ASSERT_FALSE(animatedHtml.empty()) << animatedError;
  EXPECT_NE(animatedHtml.find("@keyframes"), std::string::npos);
  EXPECT_NE(animatedHtml.find("0% { border-radius: 0px 20px 10px 10px; }"), std::string::npos)
      << animatedHtml;
  EXPECT_NE(animatedHtml.find("100% { border-radius: 30px 0px 10px 10px; }"), std::string::npos)
      << animatedHtml;

  auto strokeDoc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="150">
    <Layer id="L" width="200" height="150">
      <Rectangle id="R" position="100,75" size="160,100" roundness="10"/>
      <Stroke color="#000000" width="4"/>
    </Layer>
    <Animations>
      <Animation id="a" duration="60" frameRate="60">
        <Object target="R">
          <Channel name="topLeftRadius" type="float"><Key time="0" value="0"/><Key time="60" value="30"/></Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)");
  ASSERT_NE(strokeDoc, nullptr);
  ASSERT_TRUE(strokeDoc->errors.empty());
  std::string strokeError;
  auto strokeHtml = pagx::HTMLExporter::ToHTML(
      *strokeDoc, ProjectPath::Absolute("test/out/PAGXTest/corner_export_html_stroke"),
      pagx::HTMLOutputMode::Fragment, {}, /*exportAnimations=*/true, &strokeError);
  ASSERT_FALSE(strokeHtml.empty()) << strokeError;
  EXPECT_NE(strokeHtml.find("d: path("), std::string::npos) << strokeHtml;

  auto pptData = pagx::PPTExporter::ToData({doc.get()});
  EXPECT_NE(pptData, nullptr);
}

PAGX_TEST(PAGXRectangleCornerTest, RectangleCornerAnimationPreservesFlattenedGroupMatrix) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="300" height="300">
    <Layer id="L" width="300" height="300">
      <Group id="G" position="30,40">
        <Rectangle id="R" position="100,100" size="80,60" roundness="10"/>
        <Fill color="#2758EB"/>
      </Group>
    </Layer>
    <Animations>
      <Animation id="a" duration="60" frameRate="60">
        <Object target="R">
          <Channel name="topLeftRadius" type="float">
            <Key time="0" value="0"/><Key time="60" value="20"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)");
  ASSERT_NE(doc, nullptr);
  ASSERT_TRUE(doc->errors.empty());
  std::string error;
  auto html = pagx::HTMLExporter::ToHTML(
      *doc, ProjectPath::Absolute("test/out/PAGXTest/corner_export_html_group"),
      pagx::HTMLOutputMode::Fragment, {}, /*exportAnimations=*/true, &error);
  ASSERT_FALSE(html.empty()) << error;
  // The flattened Group's translation is baked into the static outline, so the rebuilt corner
  // keyframes must land on the same translated geometry instead of jumping back to local space.
  EXPECT_NE(html.find("0% { d: path(\"M170 120"), std::string::npos) << html;
  EXPECT_NE(html.find("100% { d: path(\"M170 120"), std::string::npos) << html;
  EXPECT_EQ(html.find("d: path(\"M140 80"), std::string::npos) << html;
}

PAGX_TEST(PAGXRectangleCornerTest, FlattenedZeroRadiusUsesKeyframeTopology) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="300" height="300">
    <Layer width="300" height="300"><Group position="30,40">
      <Rectangle id="R" position="100,100" size="80,60"/><Fill color="#2758EB"/></Group></Layer>
    <Animations><Animation id="a" duration="60"><Object target="R">
      <Channel name="topLeftRadius" type="float">
        <Key time="0" value="0"/><Key time="60" value="20"/>
      </Channel>
    </Object></Animation></Animations></pagx>)");
  ASSERT_NE(doc, nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto html = pagx::HTMLExporter::ToHTML(
      *doc, ProjectPath::Absolute("test/out/PAGXTest/corner_export_html_group"),
      pagx::HTMLOutputMode::Fragment, {}, true, nullptr);
  auto start = html.find(" d=\"M170 110");
  ASSERT_NE(start, std::string::npos) << html;
  start += 4;
  auto end = html.find('"', start);
  ASSERT_NE(end, std::string::npos);
  EXPECT_NE(html.find("0% { d: path(\"" + html.substr(start, end - start) + "\")"),
            std::string::npos)
      << html;
  EXPECT_EQ(std::count(html.begin() + start, html.begin() + end, 'C'), 4);
}

PAGX_TEST(PAGXRectangleCornerTest, ValidateBeforeRefreshingLayerBatch) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100">
    <Layer><Rectangle id="R" size="40,40"/><Fill color="#FF0000"/></Layer>
    <Layer/><Layer/><Layer/>
    <Animations><Animation id="a" duration="60"><Object target="R">
      <Channel name="roundness" type="float"><Key time="0" value="5"/></Channel>
    </Object></Animation></Animations></pagx>)");
  ASSERT_NE(doc, nullptr);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto root = scene->rootComposition();
  ASSERT_NE(root, nullptr);
  ASSERT_EQ(root->getChildren().size(), 4u);
  auto* rect = doc->findNode<pagx::Rectangle>("R");
  ASSERT_NE(rect, nullptr);
  std::vector<pagx::Node*> dirty(doc->layers.begin(), doc->layers.end());
  doc->notifyChange(dirty, false);
  // Reject a conflicting edit before syncing the child list, then accept the corrected batch.
  doc->layers.pop_back();
  dirty.pop_back();
  rect->topLeftRadius = 8;
  doc->notifyChange(dirty, false);
  EXPECT_EQ(root->getChildren().size(), 4u);
  rect->topLeftRadius = NAN;
  doc->notifyChange(dirty, false);
  EXPECT_EQ(root->getChildren().size(), 3u);
}

PAGX_TEST(PAGXRectangleCornerTest, ValidateExternalBatchChannels) {
  auto doc = pagx::PAGXDocument::Make(200, 150);
  auto* host = doc->makeNode<pagx::Layer>("host");
  doc->layers.push_back(host);
  auto child = MakeCornerAnimationDocument({"topLeftRadius"}, false);
  auto* comp = doc->makeNode<pagx::Composition>("comp");
  comp->width = child->width;
  comp->height = child->height;
  comp->layers = child->layers;
  comp->animations = child->animations;
  host->composition = comp;
  host->externalDoc = child;
  ASSERT_NE(pagx::PAGScene::Make(doc), nullptr);
  auto* animation = static_cast<pagx::Animation*>(child->animations.front());
  animation->objects.front()->channels.front()->name = "roundness";
  EXPECT_EQ(pagx::PAGScene::Make(doc), nullptr);
}

PAGX_TEST(PAGXRectangleCornerTest, RectangleCornerDataBindConflicts) {
  const std::string staticCornerXML = R"(<pagx width="100" height="100" viewModel="@VM">
    <Resources>
      <ViewModel id="VM"><Property name="r" type="Number" default="10"/></ViewModel>
    </Resources>
    <Layer id="L"><Rectangle id="R" position="50,50" size="80,60" topLeftRadius="4"/></Layer>
    <DataBind source="$vm.r" target="@R" channel="roundness"/>
  </pagx>)";
  auto staticDoc = pagx::PAGXImporter::FromXML(staticCornerXML);
  ASSERT_NE(staticDoc, nullptr);
  EXPECT_TRUE(HasErrorContaining(staticDoc->errors, "Rectangle 'R'", "roundness"));
  EXPECT_TRUE(HasErrorContaining(staticDoc->errors, "topLeftRadius"));
  EXPECT_EQ(pagx::PAGScene::Make(staticDoc), nullptr);

  const std::string mixedXML = R"(<pagx width="100" height="100" viewModel="@VM">
    <Resources>
      <ViewModel id="VM"><Property name="r" type="Number" default="10"/></ViewModel>
    </Resources>
    <Layer id="L"><Rectangle id="R" position="50,50" size="80,60" roundness="10"/></Layer>
    <DataBind source="$vm.r" target="@R" channel="topLeftRadius"/>
    <Animations>
      <Animation id="a" duration="60">
        <Object target="R">
          <Channel name="roundness" type="float"><Key time="0" value="0"/></Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  auto mixedDoc = pagx::PAGXImporter::FromXML(mixedXML);
  ASSERT_NE(mixedDoc, nullptr);
  EXPECT_TRUE(HasErrorContaining(mixedDoc->errors, "Rectangle 'R'", "roundness"));
  EXPECT_TRUE(HasErrorContaining(mixedDoc->errors, "topLeftRadius"));
  EXPECT_EQ(pagx::PAGScene::Make(mixedDoc), nullptr);

  const std::string allowedXML = R"(<pagx width="100" height="100" viewModel="@VM">
    <Resources>
      <ViewModel id="VM"><Property name="r" type="Number" default="10"/></ViewModel>
    </Resources>
    <Layer id="L"><Rectangle id="R" position="50,50" size="80,60" roundness="12"/></Layer>
    <DataBind source="$vm.r" target="@R" channel="topLeftRadius"/>
  </pagx>)";
  auto allowedDoc = pagx::PAGXImporter::FromXML(allowedXML);
  ASSERT_NE(allowedDoc, nullptr);
  EXPECT_TRUE(allowedDoc->errors.empty());
  EXPECT_NE(pagx::PAGScene::Make(allowedDoc), nullptr);
}

PAGX_TEST(PAGXRectangleCornerTest, RectangleCornerConflictsRejectAllExporters) {
  auto doc = MakeCornerAnimationDocument({"roundness", "topLeftRadius"},
                                         /*separateObjects=*/false);
  EXPECT_TRUE(pagx::PAGXExporter::ToXML(*doc).empty());

  std::string htmlError;
  auto html = pagx::HTMLExporter::ToHTML(
      *doc, ProjectPath::Absolute("test/out/PAGXTest/corner_export_invalid"),
      pagx::HTMLOutputMode::Fragment, {}, &htmlError);
  EXPECT_TRUE(html.empty());
  EXPECT_TRUE(HasErrorContaining({htmlError}, "Rectangle 'R'", "roundness")) << htmlError;

  std::vector<std::string> warnings = {};
  auto svg = pagx::SVGExporter::ToSVG(*doc, {}, &warnings);
  EXPECT_TRUE(svg.empty());
  ASSERT_FALSE(warnings.empty());
  EXPECT_TRUE(HasErrorContaining(warnings, "Rectangle 'R'", "roundness")) << warnings.front();

  std::string pptError;
  auto ppt = pagx::PPTExporter::ToData({doc.get()}, {}, &pptError);
  EXPECT_EQ(ppt, nullptr);
  EXPECT_TRUE(HasErrorContaining({pptError}, "Rectangle 'R'", "roundness")) << pptError;
}

/**
 * Test case: rebuild the independent-corner native XML fixture with four corner channels plus height and center Y.
 * Verify all 241 integer frames and mid-segment subframes against an independent bezier curve
 * evaluator and the native TGFX rectangle, and pixel-compare the clamped right-edge frames 136-148
 * and other representative frames against a directly constructed TGFX four-corner rectangle.
 */
PAGX_TEST(PAGXRectangleCornerTest, RectangleCornerIndependentFixture) {
  auto fixturePath = ProjectPath::Absolute("resources/pagx/independent_corners_g01.pagx");
  VerifyFile(fixturePath, "independent_corners_g01");
  auto doc = pagx::PAGXImporter::FromFile(fixturePath);
  ASSERT_NE(doc, nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto* rectNode = doc->findNode<pagx::Rectangle>("g01_rect");
  auto* animation = doc->findNode<pagx::Animation>("g01_motion");
  ASSERT_NE(rectNode, nullptr);
  ASSERT_NE(animation, nullptr);
  ASSERT_EQ(animation->objects.size(), 1u);
  auto* object = animation->objects[0];
  EXPECT_EQ(object->target, "g01_rect");
  ASSERT_EQ(object->channels.size(), 6u);
  pagx::Channel* channels[6] = {};
  for (auto* channel : object->channels) {
    if (channel->name == "topLeftRadius") {
      channels[0] = channel;
    } else if (channel->name == "topRightRadius") {
      channels[1] = channel;
    } else if (channel->name == "bottomRightRadius") {
      channels[2] = channel;
    } else if (channel->name == "bottomLeftRadius") {
      channels[3] = channel;
    } else if (channel->name == "size.height") {
      channels[4] = channel;
    } else if (channel->name == "position.y") {
      channels[5] = channel;
    }
  }
  const int totalFrames = static_cast<int>(animation->duration);
  ASSERT_GT(totalFrames, 0);
  for (size_t index = 0; index < 6; index++) {
    ASSERT_NE(channels[index], nullptr) << "channel " << index;
    auto* typed = static_cast<pagx::TypedChannel<float>*>(channels[index]);
    EXPECT_GE(typed->keyframes.size(), 2u) << typed->name;
  }

  const FixtureCurve ease = {0.42, 0.0, 0.24, 1.0};
  const FixtureCurve heightCurve = {0.16, 1.0, 0.30, 1.0};

  for (int frame = 0; frame <= totalFrames; frame++) {
    for (size_t corner = 0; corner < 4; corner++) {
      auto* typed = static_cast<pagx::TypedChannel<float>*>(channels[corner]);
      double expected = EvaluateFixtureTrack(typed, ease, frame);
      double actual =
          std::get<float>(channels[corner]->evaluateAt(static_cast<pagx::Frame>(frame)));
      EXPECT_NEAR(actual, expected, 0.05) << "frame " << frame << " corner " << corner;
    }
    auto* heightChannel = static_cast<pagx::TypedChannel<float>*>(channels[4]);
    auto* positionChannel = static_cast<pagx::TypedChannel<float>*>(channels[5]);
    EXPECT_NEAR(std::get<float>(channels[4]->evaluateAt(static_cast<pagx::Frame>(frame))),
                EvaluateFixtureTrack(heightChannel, heightCurve, frame), 0.05)
        << "frame " << frame << " height";
    EXPECT_NEAR(std::get<float>(channels[5]->evaluateAt(static_cast<pagx::Frame>(frame))),
                EvaluateFixtureTrack(positionChannel, heightCurve, frame), 0.05)
        << "frame " << frame << " position.y";
  }

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();
  auto tgfxRect = binding->get<tgfx::Rectangle>(rectNode);
  ASSERT_NE(tgfxRect, nullptr);
  auto timeline = scene->getAnimation("g01_motion");
  ASSERT_NE(timeline, nullptr);
  std::vector<int64_t> allTimes = {};
  for (int frame = 0; frame <= totalFrames; frame++) {
    allTimes.push_back(static_cast<int64_t>(std::llround(frame * 1000000.0 / 60.0)));
  }
  const int64_t subframeTimes[] = {8333,    250000,  275000,  508333,  1000000, 1458333, 2000000,
                                   2275000, 2500000, 2750000, 3000000, 3500000, 3999000};
  for (int64_t time : subframeTimes) {
    allTimes.push_back(time);
  }
  for (int64_t time : allTimes) {
    timeline->setCurrentTime(time);
    timeline->apply(1.0f);
    double frame = static_cast<double>(time) * animation->frameRate / 1000000.0;
    for (size_t corner = 0; corner < 4; corner++) {
      auto* typed = static_cast<pagx::TypedChannel<float>*>(channels[corner]);
      double expected = EvaluateFixtureTrack(typed, ease, frame);
      EXPECT_NEAR(tgfxRect->roundness()[corner], expected, 0.05)
          << "time " << time << " corner " << corner;
      EXPECT_NEAR(std::get<float>(channels[corner]->evaluateAt(time, animation->frameRate)),
                  expected, 0.05)
          << "time " << time << " evaluated corner " << corner;
    }
    auto* heightChannel = static_cast<pagx::TypedChannel<float>*>(channels[4]);
    auto* positionChannel = static_cast<pagx::TypedChannel<float>*>(channels[5]);
    EXPECT_NEAR(tgfxRect->size().height, EvaluateFixtureTrack(heightChannel, heightCurve, frame),
                0.05)
        << "time " << time << " height";
    EXPECT_NEAR(tgfxRect->position().y, EvaluateFixtureTrack(positionChannel, heightCurve, frame),
                0.05)
        << "time " << time << " position.y";
  }

  const tgfx::Color blue = {0x27 / 255.0f, 0x58 / 255.0f, 0xEB / 255.0f, 1.0f};
  auto g01Surface = pagx::PAGSurface::MakeOffscreen(800, 450);
  ASSERT_NE(g01Surface, nullptr);
  std::vector<int64_t> pixelTimes = {0,       250000,  500000, 1000000, 1500000, 2000000, 3000000,
                                     3500000, 4000000, 16666,  508333,  2275000, 3999000};
  for (int frame = 136; frame <= 148; frame++) {
    pixelTimes.push_back(static_cast<int64_t>(std::llround(frame * 1000000.0 / 60.0)));
  }
  for (int64_t time : pixelTimes) {
    timeline->setCurrentTime(time);
    timeline->apply(1.0f);
    auto pagxPixels = RenderPAGXScenePixels(scene, g01Surface);
    ASSERT_FALSE(pagxPixels.empty()) << "time " << time;
    auto reference = RenderTGFXPerCornerRectanglePixels(
        800, 450, tgfx::Matrix::MakeTrans(300, 155), tgfxRect->position().x, tgfxRect->position().y,
        tgfxRect->size().width, tgfxRect->size().height, tgfxRect->roundness(), false, blue);
    ASSERT_FALSE(reference.empty()) << "time " << time;
    EXPECT_EQ(CountPixelDifferences(pagxPixels, reference), 0) << "pixel mismatch at time " << time;
    if (time == 0) {
      ASSERT_EQ(pagxPixels.size(), 800u * 450u * 4u);
      EXPECT_EQ(pagxPixels[(225 * 800 + 400) * 4 + 3], 255);
      EXPECT_EQ(pagxPixels[(156 * 800 + 301) * 4 + 3], 0);
    }
  }
}

/**
 * Test case: optimizer keeps rectangular alpha masks whose rectangle has a valid corner radius
 * or is driven by a per-corner animation, instead of folding them into plain scrollRect clips.
 */
PAGX_TEST(PAGXRectangleCornerTest, RectangleCornerOptimizerPreservesMask) {
  auto staticDoc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="100">
    <Layer id="maskLayer" visible="false">
      <Rectangle position="50,50" size="80,60" topLeftRadius="0" topRightRadius="20" bottomRightRadius="0" bottomLeftRadius="0"/>
      <Fill color="#FFFFFF"/>
    </Layer>
    <Layer id="owner" width="200" height="100" mask="@maskLayer" maskType="alpha">
      <Rectangle position="100,50" size="200,100"/>
      <Fill color="#FF0000"/>
    </Layer>
  </pagx>)");
  ASSERT_NE(staticDoc, nullptr);
  ASSERT_TRUE(staticDoc->errors.empty());
  pagx::PAGXOptimizer::Optimize(staticDoc.get());
  auto* staticOwner = staticDoc->findNode<pagx::Layer>("owner");
  ASSERT_NE(staticOwner, nullptr);
  EXPECT_NE(staticOwner->mask, nullptr);
  EXPECT_FALSE(staticOwner->hasScrollRect);

  auto animatedDoc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="100">
    <Layer id="maskLayer" visible="false">
      <Rectangle id="maskRect" position="50,50" size="80,60"/>
      <Fill color="#FFFFFF"/>
    </Layer>
    <Layer id="owner" width="200" height="100" mask="@maskLayer" maskType="alpha">
      <Rectangle position="100,50" size="200,100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="maskAnim" duration="60">
        <Object target="maskRect">
          <Channel name="topRightRadius" type="float"><Key time="0" value="0"/><Key time="60" value="30"/></Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)");
  ASSERT_NE(animatedDoc, nullptr);
  ASSERT_TRUE(animatedDoc->errors.empty());
  pagx::PAGXOptimizer::Optimize(animatedDoc.get());
  auto* animatedOwner = animatedDoc->findNode<pagx::Layer>("owner");
  ASSERT_NE(animatedOwner, nullptr);
  EXPECT_NE(animatedOwner->mask, nullptr);
  EXPECT_FALSE(animatedOwner->hasScrollRect);

  auto fillAnimatedDoc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="100">
    <Layer id="maskLayer" visible="false">
      <Rectangle position="50,50" size="80,60"/>
      <Fill id="maskFill" color="#FFFFFF"/>
    </Layer>
    <Layer id="owner" width="200" height="100" mask="@maskLayer" maskType="alpha">
      <Rectangle position="100,50" size="200,100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="maskAnim" duration="60">
        <Object target="maskFill">
          <Channel name="alpha" type="float"><Key time="0" value="1"/><Key time="60" value="0.5"/></Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)");
  ASSERT_NE(fillAnimatedDoc, nullptr);
  ASSERT_TRUE(fillAnimatedDoc->errors.empty());
  pagx::PAGXOptimizer::Optimize(fillAnimatedDoc.get());
  auto* fillAnimatedOwner = fillAnimatedDoc->findNode<pagx::Layer>("owner");
  ASSERT_NE(fillAnimatedOwner, nullptr);
  EXPECT_NE(fillAnimatedOwner->mask, nullptr);
  EXPECT_FALSE(fillAnimatedOwner->hasScrollRect);

  auto colorAnimatedDoc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="100">
    <Layer id="maskLayer" visible="false">
      <Rectangle position="50,50" size="80,60"/>
      <Fill><SolidColor id="maskColor" color="#FFFFFF"/></Fill>
    </Layer>
    <Layer id="owner" width="200" height="100" mask="@maskLayer" maskType="alpha">
      <Rectangle position="100,50" size="200,100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="maskAnim" duration="60">
        <Object target="maskColor">
          <Channel name="color" type="color">
            <Key time="0" value="#FFFFFF"/><Key time="60" value="#FF0000"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)");
  ASSERT_NE(colorAnimatedDoc, nullptr);
  ASSERT_TRUE(colorAnimatedDoc->errors.empty());
  pagx::PAGXOptimizer::Optimize(colorAnimatedDoc.get());
  auto* colorAnimatedOwner = colorAnimatedDoc->findNode<pagx::Layer>("owner");
  ASSERT_NE(colorAnimatedOwner, nullptr);
  EXPECT_NE(colorAnimatedOwner->mask, nullptr);
  EXPECT_FALSE(colorAnimatedOwner->hasScrollRect);
}

PAGX_TEST(PAGXRectangleCornerTest, BoundMaskPreservesDynamicTargets) {
  for (const std::string target : {"maskRect", "maskFill", "maskColor"}) {
    SCOPED_TRACE(target);
    auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100">
      <Layer id="maskLayer" visible="false">
        <Rectangle id="maskRect" position="25,25" size="50,50"/>
        <Fill id="maskFill"><SolidColor id="maskColor" color="#FFFFFF"/></Fill>
      </Layer>
      <Layer id="owner" width="100" height="100" mask="@maskLayer" maskType="alpha">
        <Group>
          <Rectangle position="50,50" size="100,100"/>
          <Fill color="#00FF00"/>
        </Group>
      </Layer>
    </pagx>)");
    ASSERT_NE(doc, nullptr);
    ASSERT_TRUE(doc->errors.empty());
    auto* owner = doc->findNode<pagx::Layer>("owner");
    ASSERT_NE(owner, nullptr);
    ASSERT_NE(owner->mask, nullptr);
    auto* bind = doc->makeNode<pagx::DataBind>();
    bind->target = "@" + target;
    bind->channel = target == "maskRect"   ? "topLeftRadius"
                    : target == "maskFill" ? "alpha"
                                           : "color";
    bind->source = "$vm.value";
    if (target == "maskColor") {
      auto* comp = doc->makeNode<pagx::Composition>("comp");
      comp->layers.swap(doc->layers);
      comp->dataBinds.push_back(bind);
      auto* host = doc->makeNode<pagx::Layer>();
      host->composition = comp;
      doc->layers.push_back(host);
    } else {
      doc->dataBinds.push_back(bind);
    }
    pagx::PAGXOptimizer::Optimize(doc.get());
    EXPECT_NE(owner->mask, nullptr);
    EXPECT_FALSE(owner->hasScrollRect);
  }
}

#endif
}  // namespace pag
