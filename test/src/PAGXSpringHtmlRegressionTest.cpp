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
#include <memory>
#include <string>
#include "base/PAGTest.h"
#include "pagx/HTMLExporter.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "utils/ProjectPath.h"

namespace pag {

static std::string ConvertSpringDocToHTML(const std::shared_ptr<pagx::PAGXDocument>& doc) {
  if (doc == nullptr) {
    return "";
  }
  pagx::HTMLExportOptions options = {};
  options.extractStyleSheet = false;
  auto tmpAssets = ProjectPath::Absolute("test/out/PAGXSpringHtmlRegressionTest/tmp-assets");
  return pagx::HTMLExporter::ToHTML(*doc, tmpAssets, pagx::HTMLOutputMode::Fragment, options, true);
}

static std::string FindTagContaining(const std::string& html, const std::string& marker) {
  auto markerPos = html.find(marker);
  if (markerPos == std::string::npos) {
    return "";
  }
  auto tagStart = html.rfind('<', markerPos);
  auto tagEnd = html.find('>', markerPos);
  if (tagStart == std::string::npos || tagEnd == std::string::npos || tagEnd < tagStart) {
    return "";
  }
  return html.substr(tagStart, tagEnd - tagStart + 1);
}

static std::string AnimationNameOfTag(const std::string& tag) {
  auto pos = tag.find("animation:");
  if (pos == std::string::npos) {
    return "";
  }
  pos += 10;
  auto end = tag.find(' ', pos);
  return end == std::string::npos ? "" : tag.substr(pos, end - pos);
}

static std::string KeyframesRuleNamed(const std::string& html, const std::string& name) {
  if (name.empty()) {
    return "";
  }
  auto start = html.find("@keyframes " + name + " {\n");
  if (start == std::string::npos) {
    return "";
  }
  auto end = html.find("\n}", start);
  return end == std::string::npos ? "" : html.substr(start, end - start + 2);
}

static std::string RuleStopAt(const std::string& rule, const std::string& percent) {
  auto start = rule.find("\n  " + percent + " { ");
  if (start == std::string::npos) {
    return "";
  }
  auto end = rule.find('\n', start + 1);
  return end == std::string::npos ? "" : rule.substr(start + 1, end - start - 1);
}

static size_t CountOccurrences(const std::string& text, const std::string& needle) {
  size_t count = 0;
  size_t pos = 0;
  while ((pos = text.find(needle, pos)) != std::string::npos) {
    count++;
    pos += needle.size();
  }
  return count;
}

static float ParseTranslateX(const std::string& stop) {
  auto pos = stop.find("translate(");
  if (pos == std::string::npos) {
    return std::nanf("");
  }
  pos += 10;
  return static_cast<float>(std::strtod(stop.c_str() + pos, nullptr));
}

static const pagx::TypedChannel<float>* FindFloatChannel(const pagx::PAGXDocument& doc,
                                                         const std::string& target,
                                                         const std::string& name) {
  for (auto* node : doc.animations) {
    if (node == nullptr || node->nodeType() != pagx::NodeType::Animation) {
      continue;
    }
    const auto* anim = static_cast<const pagx::Animation*>(node);
    for (const auto* obj : anim->objects) {
      if (obj == nullptr || obj->target != target) {
        continue;
      }
      for (const auto* channel : obj->channels) {
        if (channel != nullptr && channel->name == name &&
            channel->valueType() == pagx::ChannelValueType::Float) {
          return static_cast<const pagx::TypedChannel<float>*>(channel);
        }
      }
    }
  }
  return nullptr;
}

static std::string BuildPhysicalSpringXML(const std::string& frameRateText) {
  return R"(<pagx width="200" height="200">
    <Layer id="physBox" width="100" height="100">
      <Rectangle width="100" height="100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="physMove" duration="30" frameRate=")" +
         frameRateText + R"(" loop="once">
        <Object target="physBox">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="spring" springModel="physical-v1"
                 springStiffness="100" springDamping="20" springMass="1"/>
            <Key time="30" value="100"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
}

static std::string KeyframeRuleOfTag(const std::string& html, const std::string& idMarker) {
  auto tag = FindTagContaining(html, idMarker);
  if (tag.empty()) {
    return "";
  }
  return KeyframesRuleNamed(html, AnimationNameOfTag(tag));
}

// A normalized spring on a pure translation must not take the raw-key track route: that route has
// no CSS spring timing function and would play the segment linearly. The per-stop rule samples the
// spring, so the 25% stop carries the runtime's overshoot value instead of the linear 25.
PAGX_TEST(PAGXSpringHtmlRegressionTest, NormalizedSpringPureTranslationSamplesOvershoot) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="springBox" width="100" height="100">
      <Rectangle width="100" height="100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="springMove" duration="60" frameRate="60" loop="once">
        <Object target="springBox">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="spring" springBounce="0.5"
                 springModel="normalized-v1"/>
            <Key time="60" value="100"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "springBox", "x");
  ASSERT_NE(channel, nullptr);
  const float expected =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 15.0, false, 60.0f);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"springBox\"");
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_GT(CountOccurrences(rule, "transform:"), 2u) << rule;
  EXPECT_EQ(rule.find("animation-timing-function"), std::string::npos) << rule;
  auto stopAt25 = RuleStopAt(rule, "25%");
  ASSERT_FALSE(stopAt25.empty()) << rule;
  const float actual = ParseTranslateX(stopAt25);
  EXPECT_NEAR(actual, expected, 0.05f) << stopAt25;
  EXPECT_GT(std::fabs(actual - 25.0f), 50.0f) << stopAt25;
  EXPECT_NE(html.find("spring easing sampled into linear stops"), std::string::npos) << html;
}

// A physical spring reads its segment span in seconds, so the channel must be evaluated with the
// animation's actual frame rate. The same 30-frame move at 30 fps and 60 fps gives different values
// at frame 15; both exports must match their own runtime frame rate.
PAGX_TEST(PAGXSpringHtmlRegressionTest, PhysicalSpringUsesAnimationFrameRate) {
  const std::string rates[] = {"30", "60"};
  float exported[2] = {0.0f, 0.0f};
  for (int index = 0; index < 2; ++index) {
    auto doc = pagx::PAGXImporter::FromXML(BuildPhysicalSpringXML(rates[index]));
    ASSERT_NE(doc, nullptr);
    const auto* channel = FindFloatChannel(*doc, "physBox", "x");
    ASSERT_NE(channel, nullptr);
    const float frameRate = index == 0 ? 30.0f : 60.0f;
    const float expected =
        pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 15.0, false, frameRate);

    auto html = ConvertSpringDocToHTML(doc);
    ASSERT_FALSE(html.empty());
    auto rule = KeyframeRuleOfTag(html, "id=\"physBox\"");
    ASSERT_FALSE(rule.empty()) << html;
    auto stopAt50 = RuleStopAt(rule, "50%");
    ASSERT_FALSE(stopAt50.empty()) << rule;
    exported[index] = ParseTranslateX(stopAt50);
    EXPECT_NEAR(exported[index], expected, 0.05f) << rates[index] << " " << stopAt50;
  }
  EXPECT_GT(std::fabs(exported[0] - exported[1]), 5.0f);
}

// A physical spring on the last key segment keeps oscillating after the last keyframe; the stop
// range has to cover the rest of the window. Without the tail samples, the 50% stop would fall on
// the linear chord between the last key and the window end instead of the runtime's tail value.
PAGX_TEST(PAGXSpringHtmlRegressionTest, PhysicalSpringTailSamplesToWindowEnd) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="tailBox" width="100" height="100">
      <Rectangle width="100" height="100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="tailMove" duration="180" frameRate="60" loop="once">
        <Object target="tailBox">
          <Channel name="x" type="float">
            <Key time="0" value="50" interpolation="spring" springModel="physical-v1"
                 springStiffness="100" springDamping="5" springMass="1"/>
            <Key time="60" value="150"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "tailBox", "x");
  ASSERT_NE(channel, nullptr);
  const float expectedAt90 =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 90.0, false, 60.0f);
  const float expectedAt135 =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 135.0, false, 60.0f);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("spring easing sampled into linear stops"), std::string::npos) << html;
  auto rule = KeyframeRuleOfTag(html, "id=\"tailBox\"");
  ASSERT_FALSE(rule.empty()) << html;
  auto stopAt50 = RuleStopAt(rule, "50%");
  ASSERT_FALSE(stopAt50.empty()) << rule;
  const float actualAt90 = ParseTranslateX(stopAt50);
  EXPECT_NEAR(actualAt90, expectedAt90, 0.05f) << stopAt50;
  auto stopAt75 = RuleStopAt(rule, "75%");
  ASSERT_FALSE(stopAt75.empty()) << rule;
  const float actualAt135 = ParseTranslateX(stopAt75);
  EXPECT_NEAR(actualAt135, expectedAt135, 0.05f) << stopAt75;
  EXPECT_GT(CountOccurrences(rule, "transform:"), 100u) << rule;
}

}  // namespace pag
