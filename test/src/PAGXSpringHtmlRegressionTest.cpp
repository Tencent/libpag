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
#include <cstdlib>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "PAGXSpringTestUtils.h"
#include "base/PAGTest.h"
#include "pagx/HTMLExporter.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationRangeSelector.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/runtime/EasingMath.h"
#include "pagx/runtime/KeyframeEvaluator.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "utils/ProjectPath.h"

namespace pag {

struct HtmlKeyframeStop {
  std::string percentText = {};
  double percent = 0.0;
  std::string declarations = {};
};

static bool IsHtmlSpace(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static std::string TrimHtmlText(const std::string& text) {
  size_t begin = 0;
  size_t end = text.size();
  while (begin < end && IsHtmlSpace(text[begin])) {
    ++begin;
  }
  while (end > begin && IsHtmlSpace(text[end - 1])) {
    --end;
  }
  return text.substr(begin, end - begin);
}

static size_t FindMatchingBrace(const std::string& text, size_t openIndex) {
  if (openIndex >= text.size() || text[openIndex] != '{') {
    return std::string::npos;
  }
  int depth = 1;
  for (size_t index = openIndex + 1; index < text.size(); ++index) {
    if (text[index] == '{') {
      ++depth;
    } else if (text[index] == '}') {
      --depth;
      if (depth == 0) {
        return index;
      }
    }
  }
  return std::string::npos;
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
  while (pos < tag.size() && tag[pos] == ' ') {
    ++pos;
  }
  auto end = tag.find_first_of(" ;\"", pos);
  return end == std::string::npos ? "" : tag.substr(pos, end - pos);
}

static std::string KeyframesRuleNamed(const std::string& html, const std::string& name) {
  if (name.empty()) {
    return "";
  }
  size_t pos = 0;
  while ((pos = html.find("@keyframes", pos)) != std::string::npos) {
    size_t cursor = pos + 10;
    while (cursor < html.size() && IsHtmlSpace(html[cursor])) {
      ++cursor;
    }
    size_t nameEnd = cursor;
    while (nameEnd < html.size() && !IsHtmlSpace(html[nameEnd]) && html[nameEnd] != '{') {
      ++nameEnd;
    }
    const std::string ruleName = html.substr(cursor, nameEnd - cursor);
    size_t open = html.find('{', nameEnd);
    if (open == std::string::npos) {
      return "";
    }
    size_t close = FindMatchingBrace(html, open);
    if (close == std::string::npos) {
      return "";
    }
    if (ruleName == name) {
      return html.substr(pos, close - pos + 1);
    }
    pos = close + 1;
  }
  return "";
}

static std::string FindRuleContaining(const std::string& html, const std::string& needle) {
  size_t pos = 0;
  while ((pos = html.find("@keyframes", pos)) != std::string::npos) {
    size_t open = html.find('{', pos);
    if (open == std::string::npos) {
      return "";
    }
    size_t close = FindMatchingBrace(html, open);
    if (close == std::string::npos) {
      return "";
    }
    std::string rule = html.substr(pos, close - pos + 1);
    if (rule.find(needle) != std::string::npos) {
      return rule;
    }
    pos = close + 1;
  }
  return "";
}

static std::vector<HtmlKeyframeStop> ParseKeyframeStops(const std::string& rule) {
  std::vector<HtmlKeyframeStop> stops = {};
  size_t bodyStart = rule.find('{');
  size_t bodyEnd =
      bodyStart == std::string::npos ? std::string::npos : FindMatchingBrace(rule, bodyStart);
  if (bodyStart == std::string::npos || bodyEnd == std::string::npos || bodyEnd <= bodyStart) {
    return stops;
  }
  size_t pos = bodyStart + 1;
  while (pos < bodyEnd) {
    while (pos < bodyEnd && IsHtmlSpace(rule[pos])) {
      ++pos;
    }
    if (pos >= bodyEnd) {
      break;
    }
    size_t open = rule.find('{', pos);
    if (open == std::string::npos || open >= bodyEnd) {
      break;
    }
    std::string selector = TrimHtmlText(rule.substr(pos, open - pos));
    size_t close = FindMatchingBrace(rule, open);
    if (close == std::string::npos || close > bodyEnd) {
      break;
    }
    char* endPtr = nullptr;
    double percent = std::strtod(selector.c_str(), &endPtr);
    if (endPtr != selector.c_str() && selector.find('%') != std::string::npos) {
      HtmlKeyframeStop stop = {};
      stop.percentText = selector;
      stop.percent = percent;
      stop.declarations = TrimHtmlText(rule.substr(open + 1, close - open - 1));
      stops.push_back(stop);
    }
    pos = close + 1;
  }
  return stops;
}

static bool FindStopByPercent(const std::string& rule, double percent, HtmlKeyframeStop* outStop) {
  if (outStop == nullptr) {
    return false;
  }
  auto stops = ParseKeyframeStops(rule);
  double bestDistance = 0.02;
  bool found = false;
  for (const auto& stop : stops) {
    const double distance = std::fabs(stop.percent - percent);
    if (distance <= bestDistance) {
      bestDistance = distance;
      *outStop = stop;
      found = true;
    }
  }
  return found;
}

static bool FindStopForFrame(const std::string& rule, double frame, double duration,
                             HtmlKeyframeStop* outStop) {
  if (duration <= 0.0) {
    return false;
  }
  return FindStopByPercent(rule, frame * 100.0 / duration, outStop);
}

static std::string FindCssDeclaration(const std::string& declarations,
                                      const std::string& property) {
  size_t pos = 0;
  while (pos <= declarations.size()) {
    size_t end = declarations.find(';', pos);
    if (end == std::string::npos) {
      end = declarations.size();
    }
    const std::string part = TrimHtmlText(declarations.substr(pos, end - pos));
    const size_t colon = part.find(':');
    if (colon != std::string::npos && TrimHtmlText(part.substr(0, colon)) == property) {
      return TrimHtmlText(part.substr(colon + 1));
    }
    if (end >= declarations.size()) {
      break;
    }
    pos = end + 1;
  }
  return "";
}

static std::vector<double> ParseNumbers(const std::string& text) {
  std::vector<double> numbers = {};
  const char* ptr = text.c_str();
  const char* end = ptr + text.size();
  while (ptr < end) {
    if ((*ptr >= '0' && *ptr <= '9') || *ptr == '-' || *ptr == '+' || *ptr == '.') {
      char* numberEnd = nullptr;
      const double value = std::strtod(ptr, &numberEnd);
      if (numberEnd != ptr) {
        numbers.push_back(value);
        ptr = numberEnd;
        continue;
      }
    }
    ++ptr;
  }
  return numbers;
}

static double ParseFirstNumber(const std::string& text) {
  auto numbers = ParseNumbers(text);
  return numbers.empty() ? std::numeric_limits<double>::quiet_NaN() : numbers[0];
}

static std::vector<std::vector<double>> FindCssFunctionCalls(const std::string& declarations,
                                                             const std::string& property,
                                                             const std::string& function) {
  std::vector<std::vector<double>> calls = {};
  const std::string value = FindCssDeclaration(declarations, property);
  if (value.empty()) {
    return calls;
  }
  const std::string prefix = function + "(";
  size_t pos = 0;
  while ((pos = value.find(prefix, pos)) != std::string::npos) {
    const size_t argsStart = pos + prefix.size();
    int depth = 1;
    size_t cursor = argsStart;
    while (cursor < value.size() && depth > 0) {
      if (value[cursor] == '(') {
        ++depth;
      } else if (value[cursor] == ')') {
        --depth;
      }
      ++cursor;
    }
    const size_t argsEnd = depth == 0 ? cursor - 1 : value.size();
    calls.push_back(ParseNumbers(value.substr(argsStart, argsEnd - argsStart)));
    pos = depth == 0 ? cursor : value.size();
  }
  return calls;
}

static std::string FindCssPathData(const std::string& declarations) {
  const std::string value = FindCssDeclaration(declarations, "d");
  if (value.empty()) {
    return "";
  }
  const size_t quoteStart = value.find('"');
  if (quoteStart == std::string::npos) {
    return "";
  }
  const size_t quoteEnd = value.find('"', quoteStart + 1);
  if (quoteEnd == std::string::npos) {
    return "";
  }
  return value.substr(quoteStart + 1, quoteEnd - quoteStart - 1);
}

static bool GetTranslate(const std::string& declarations, size_t callIndex, double* x, double* y) {
  auto calls = FindCssFunctionCalls(declarations, "transform", "translate");
  if (callIndex >= calls.size() || calls[callIndex].size() < 2) {
    return false;
  }
  *x = calls[callIndex][0];
  *y = calls[callIndex][1];
  return true;
}

static double StopTranslateX(const std::string& declarations) {
  double x = std::numeric_limits<double>::quiet_NaN();
  double y = std::numeric_limits<double>::quiet_NaN();
  GetTranslate(declarations, 0, &x, &y);
  return x;
}

static double StopTranslateY(const std::string& declarations) {
  double x = std::numeric_limits<double>::quiet_NaN();
  double y = std::numeric_limits<double>::quiet_NaN();
  GetTranslate(declarations, 0, &x, &y);
  return y;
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

static pagx::TypedChannel<float>* AddBezierHtmlChannel(pagx::PAGXDocument* doc,
                                                       const std::string& name, float from,
                                                       float to) {
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = name;
  pagx::Keyframe<float> start = {};
  start.time = 0;
  start.value = from;
  start.interpolation = pagx::KeyframeInterpolationType::Bezier;
  start.bezierOut = {0.8f, 0.0f};
  pagx::Keyframe<float> end = {};
  end.time = 60;
  end.value = to;
  end.interpolation = pagx::KeyframeInterpolationType::Linear;
  end.bezierIn = {0.2f, 1.0f};
  channel->keyframes = {start, end};
  return channel;
}

static pagx::TypedChannel<float>* AddSpringHtmlChannel(pagx::PAGXDocument* doc,
                                                       const std::string& name, float from,
                                                       float to) {
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = name;
  channel->keyframes = {MakeSpringFloatKey(0, from, MakeNormalizedSpring(0.5f)),
                        pagx::Keyframe<float>{60, to}};
  return channel;
}

static pagx::TypedChannel<float>* AddNormalizedSpringHtmlChannel(pagx::PAGXDocument* doc,
                                                                 const std::string& name,
                                                                 float from, float to,
                                                                 float bounce) {
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = name;
  channel->keyframes = {MakeSpringFloatKey(0, from, MakeNormalizedSpring(bounce)),
                        pagx::Keyframe<float>{60, to}};
  return channel;
}

static double CssTimingProgress(const std::string& declarations, double progress) {
  const std::string timing = FindCssDeclaration(declarations, "animation-timing-function");
  if (timing.empty() || timing == "linear") {
    return progress;
  }
  if (timing == "steps(1, end)") {
    return progress >= 1.0 ? 1.0 : 0.0;
  }
  const std::string prefix = "cubic-bezier(";
  if (timing.rfind(prefix, 0) == 0) {
    const auto numbers = ParseNumbers(timing);
    if (numbers.size() == 4) {
      return pagx::html_animation::CubicBezierEase(numbers[0], numbers[1], numbers[2], numbers[3],
                                                   progress);
    }
  }
  return progress;
}

static double StopGlyphFactor(const std::string& declarations, double modifierY) {
  double x = 0.0;
  double y = 0.0;
  if (modifierY == 0.0 || !GetTranslate(declarations, 1, &x, &y)) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  return y / modifierY;
}

static double EvaluateExportedGlyphFactor(const std::vector<HtmlKeyframeStop>& stops,
                                          double duration, double frame, double modifierY) {
  if (stops.empty() || duration <= 0.0) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  const double percent = frame * 100.0 / duration;
  if (percent <= stops.front().percent) {
    return StopGlyphFactor(stops.front().declarations, modifierY);
  }
  for (size_t i = 0; i + 1 < stops.size(); ++i) {
    if (percent > stops[i + 1].percent) {
      continue;
    }
    const double span = stops[i + 1].percent - stops[i].percent;
    const double progress = span > 0.0 ? (percent - stops[i].percent) / span : 1.0;
    const double fromFactor = StopGlyphFactor(stops[i].declarations, modifierY);
    const double toFactor = StopGlyphFactor(stops[i + 1].declarations, modifierY);
    return fromFactor +
           (toFactor - fromFactor) * CssTimingProgress(stops[i].declarations, progress);
  }
  return StopGlyphFactor(stops.back().declarations, modifierY);
}

static float EvaluateOffsetRangeFactor(const pagx::RangeSelector* selector,
                                       const pagx::TypedChannel<float>* offsetChannel,
                                       size_t glyphIndex, size_t totalGlyphs, double frame,
                                       float frameRate, bool includeTrailingSpringTail) {
  const float offset = pagx::EvaluateKeyframeSequence<float>(offsetChannel->keyframes, frame, false,
                                                             frameRate, includeTrailingSpringTail);
  return pagx::ComputeRangeSelectorFactor(selector, glyphIndex, totalGlyphs, selector->start,
                                          selector->end, offset, selector->easeIn,
                                          selector->easeOut, selector->weight);
}

static float EvaluateStartRangeFactor(const pagx::RangeSelector* selector,
                                      const pagx::TypedChannel<float>* startChannel,
                                      size_t glyphIndex, size_t totalGlyphs, double frame,
                                      float frameRate) {
  const float start =
      pagx::EvaluateKeyframeSequence<float>(startChannel->keyframes, frame, false, frameRate);
  return pagx::ComputeRangeSelectorFactor(selector, glyphIndex, totalGlyphs, start, selector->end,
                                          selector->offset, selector->easeIn, selector->easeOut,
                                          selector->weight);
}

static bool RangeGlyphStopsAreValid(const std::vector<HtmlKeyframeStop>& stops, double modifierY) {
  if (stops.empty()) {
    return false;
  }
  double previousPercent = 0.0;
  for (const auto& stop : stops) {
    if (!std::isfinite(stop.percent) || stop.percent < 0.0 || stop.percent > 100.0 ||
        stop.percent < previousPercent - 0.001) {
      return false;
    }
    previousPercent = stop.percent;
    const double factor = StopGlyphFactor(stop.declarations, modifierY);
    if (!std::isfinite(factor) || factor < -1.001 || factor > 1.001) {
      return false;
    }
    const std::string timing = FindCssDeclaration(stop.declarations, "animation-timing-function");
    if (timing.empty() || timing == "linear" || timing == "steps(1, end)") {
      continue;
    }
    if (timing.rfind("cubic-bezier(", 0) != 0) {
      return false;
    }
    const auto numbers = ParseNumbers(timing);
    if (numbers.size() != 4) {
      return false;
    }
    if (numbers[0] < 0.0 || numbers[0] > 1.0 || numbers[2] < 0.0 || numbers[2] > 1.0 ||
        !std::isfinite(numbers[1]) || !std::isfinite(numbers[3])) {
      return false;
    }
  }
  return true;
}

static void AppendRangeGlyphTestStops(const pagx::html_animation::BundleChannelSet& chSet,
                                      double tolerance,
                                      pagx::html_animation::RangeGlyphFitBudget& budget,
                                      std::vector<pagx::html_animation::RangeGlyphStop>& stops) {
  pagx::html_animation::AppendRangeGlyphPiece(chSet, 0.0, 60.0, tolerance, false, 0, budget, stops);
  stops.push_back({60.0, pagx::html_animation::RangeGlyphFactorAt(chSet, 60.0), {}});
}

static bool DirectRangeGlyphStopsAreValid(
    const std::vector<pagx::html_animation::RangeGlyphStop>& stops) {
  if (stops.empty()) {
    return false;
  }
  double previousTime = -1.0;
  for (const auto& stop : stops) {
    if (!std::isfinite(stop.time) || !std::isfinite(stop.factor) || stop.time <= previousTime ||
        stop.factor < -1.001 || stop.factor > 1.001) {
      return false;
    }
    previousTime = stop.time;
    if (stop.easing.empty() || stop.easing == "linear" || stop.easing == "steps(1, end)") {
      continue;
    }
    if (stop.easing.rfind("cubic-bezier(", 0) != 0) {
      return false;
    }
    const auto numbers = ParseNumbers(stop.easing);
    if (numbers.size() != 4 || numbers[0] < 0.0 || numbers[0] > 1.0 || numbers[2] < 0.0 ||
        numbers[2] > 1.0 || !std::isfinite(numbers[1]) || !std::isfinite(numbers[3])) {
      return false;
    }
  }
  return true;
}

static double EvaluateDirectRangeGlyphStops(
    const std::vector<pagx::html_animation::RangeGlyphStop>& stops, double frame) {
  if (stops.empty()) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  if (frame <= stops.front().time) {
    return stops.front().factor;
  }
  for (size_t i = 0; i + 1 < stops.size(); ++i) {
    if (frame > stops[i + 1].time) {
      continue;
    }
    const double span = stops[i + 1].time - stops[i].time;
    const double progress = span > 0.0 ? (frame - stops[i].time) / span : 1.0;
    double eased = progress;
    if (stops[i].easing == "steps(1, end)") {
      eased = progress >= 1.0 ? 1.0 : 0.0;
    } else if (stops[i].easing.rfind("cubic-bezier(", 0) == 0) {
      const auto numbers = ParseNumbers(stops[i].easing);
      if (numbers.size() == 4) {
        eased = pagx::html_animation::CubicBezierEase(numbers[0], numbers[1], numbers[2],
                                                      numbers[3], progress);
      }
    }
    return stops[i].factor + (stops[i + 1].factor - stops[i].factor) * eased;
  }
  return stops.back().factor;
}

static std::string KeyframeRuleOfTag(const std::string& html, const std::string& idMarker) {
  auto tag = FindTagContaining(html, idMarker);
  if (tag.empty()) {
    return "";
  }
  return KeyframesRuleNamed(html, AnimationNameOfTag(tag));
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

static std::string BuildInvalidSpringXML(const std::string& springAttributes) {
  return R"(<pagx width="200" height="200">
    <Layer id="badSpringBox" width="100" height="100">
      <Rectangle width="100" height="100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="badSpring" duration="60" frameRate="60" loop="once">
        <Object target="badSpringBox">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="spring" )" +
         springAttributes + R"(/>
            <Key time="60" value="100"/>
          </Channel>
          <Channel name="rotation.z" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="30" value="45"/>
            <Key time="60" value="90"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
}

static std::string BuildPhysicalTailLoopXML(const std::string& loopMode) {
  return R"(<pagx width="200" height="200">
    <Layer id="tailLoopBox" width="100" height="100">
      <Rectangle width="100" height="100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="tailLoopMove" duration="60" frameRate="60" loop=")" +
         loopMode + R"(">
        <Object target="tailLoopBox">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="spring" springModel="physical-v1"
                 springStiffness="100" springDamping="5" springMass="1"/>
            <Key time="60" value="100"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
}

static std::string BuildManySpringSegmentsXML(int segmentCount, pagx::Frame segmentFrames) {
  std::string xml =
      "<pagx width=\"200\" height=\"200\">\n"
      "  <Layer id=\"budgetBox\" width=\"100\" height=\"100\">\n"
      "    <Rectangle width=\"100\" height=\"100\"/>\n"
      "    <Fill color=\"#FF0000\"/>\n"
      "  </Layer>\n"
      "  <Animations>\n"
      "    <Animation id=\"budgetMove\" duration=\"" +
      std::to_string(segmentCount * segmentFrames) +
      "\" frameRate=\"60\" loop=\"once\">\n"
      "      <Object target=\"budgetBox\">\n"
      "        <Channel name=\"x\" type=\"float\">\n";
  for (int index = 0; index <= segmentCount; ++index) {
    const pagx::Frame time = static_cast<pagx::Frame>(index) * segmentFrames;
    const float value = static_cast<float>(index) * 10.0f;
    xml += "          <Key time=\"" + std::to_string(time) + "\" value=\"" +
           std::to_string(static_cast<int>(value)) + "\"";
    if (index < segmentCount) {
      xml += " interpolation=\"spring\" springBounce=\"0.5\" springModel=\"normalized-v1\"";
    }
    xml += "/>\n";
  }
  xml +=
      "        </Channel>\n"
      "      </Object>\n"
      "    </Animation>\n"
      "  </Animations>\n"
      "</pagx>\n";
  return xml;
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
  EXPECT_GT(expected, 100.0f);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  // The spring guard rejects the registered scalar track route for both axes.
  EXPECT_EQ(html.find("@property"), std::string::npos) << html;
  EXPECT_EQ(html.find("var(--"), std::string::npos) << html;
  auto rule = KeyframeRuleOfTag(html, "id=\"springBox\"");
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_EQ(rule.find("animation-timing-function"), std::string::npos) << rule;
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GT(stops.size(), 2u) << rule;
  HtmlKeyframeStop stop;
  ASSERT_TRUE(FindStopByPercent(rule, 25.0, &stop)) << rule;
  const double actual = StopTranslateX(stop.declarations);
  EXPECT_TRUE(std::isfinite(actual)) << stop.declarations;
  EXPECT_NEAR(actual, expected, 0.05) << stop.declarations;
  EXPECT_GT(actual, 100.0) << stop.declarations;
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
    HtmlKeyframeStop stop;
    ASSERT_TRUE(FindStopByPercent(rule, 50.0, &stop)) << rule;
    exported[index] = static_cast<float>(StopTranslateX(stop.declarations));
    EXPECT_NEAR(exported[index], expected, 0.05f) << rates[index] << " " << stop.declarations;
  }
}

// An animation whose frame rate is zero, negative or non-finite normalizes to the default 60 fps
// at export: it still emits a rule, its shorthand duration divides by 60, and channel sampling
// uses the same 60 fps time base as the runtime.
PAGX_TEST(PAGXSpringHtmlRegressionTest, InvalidAnimationFrameRateFallsBackToDefault) {
  const float invalidRates[] = {0.0f, -30.0f, std::numeric_limits<float>::quiet_NaN(),
                                std::numeric_limits<float>::infinity()};
  for (float invalidRate : invalidRates) {
    auto doc = pagx::PAGXImporter::FromXML(BuildPhysicalSpringXML("60"));
    ASSERT_NE(doc, nullptr);
    ASSERT_FALSE(doc->animations.empty());
    auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
    ASSERT_NE(animation, nullptr);
    animation->frameRate = invalidRate;
    const auto* channel = FindFloatChannel(*doc, "physBox", "x");
    ASSERT_NE(channel, nullptr);
    const float expected =
        pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 15.0, false, 60.0f);

    auto html = ConvertSpringDocToHTML(doc);
    ASSERT_FALSE(html.empty()) << invalidRate;
    auto tag = FindTagContaining(html, "id=\"physBox\"");
    ASSERT_FALSE(tag.empty()) << html;
    EXPECT_NE(tag.find("0.5s linear"), std::string::npos) << invalidRate << " " << tag;
    EXPECT_EQ(tag.find("nan"), std::string::npos) << tag;
    EXPECT_EQ(tag.find("inf"), std::string::npos) << tag;
    auto rule = KeyframeRuleOfTag(html, "id=\"physBox\"");
    ASSERT_FALSE(rule.empty()) << invalidRate << " " << html;
    HtmlKeyframeStop stop;
    ASSERT_TRUE(FindStopByPercent(rule, 50.0, &stop)) << invalidRate << " " << rule;
    EXPECT_NEAR(StopTranslateX(stop.declarations), expected, 0.05)
        << invalidRate << " " << stop.declarations;
  }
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
  HtmlKeyframeStop stopAt90;
  ASSERT_TRUE(FindStopByPercent(rule, 50.0, &stopAt90)) << rule;
  const double actualAt90 = StopTranslateX(stopAt90.declarations);
  EXPECT_NEAR(actualAt90, expectedAt90, 0.05) << stopAt90.declarations;
  HtmlKeyframeStop stopAt135;
  ASSERT_TRUE(FindStopByPercent(rule, 75.0, &stopAt135)) << rule;
  const double actualAt135 = StopTranslateX(stopAt135.declarations);
  EXPECT_NEAR(actualAt135, expectedAt135, 0.05) << stopAt135.declarations;

  auto settle = pagx::EvaluateSpringSettleDurationSeconds(MakePhysicalSpring(100.0f, 5.0f, 1.0f));
  ASSERT_TRUE(settle.has_value());
  const double activeFrames = std::ceil(*settle * 60.0);
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GE(stops.size(), static_cast<size_t>(activeFrames));
  EXPECT_LE(stops.size(), static_cast<size_t>(activeFrames) + 4u) << rule;
  for (const auto& stop : stops) {
    const double frame = stop.percent * 180.0 / 100.0;
    if (frame > activeFrames + 0.5 && frame < 179.5) {
      ADD_FAILURE() << "tail stop after settle: " << stop.percentText;
    }
  }
}

// Once freezes on the last key at its window end instead of showing an unconverged physical tail;
// Loop and PingPong keep sampling the trailing spring tail past the last key.
PAGX_TEST(PAGXSpringHtmlRegressionTest, OnceTrailingSpringEndUsesLastKeyframeValue) {
  auto doc = pagx::PAGXImporter::FromXML(BuildPhysicalTailLoopXML("once"));
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "tailLoopBox", "x");
  ASSERT_NE(channel, nullptr);
  const float midExpected =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 30.0, false, 60.0f);
  const float endExpected =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 60.0, false, 60.0f, false);
  const float tailExpected =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 60.0, false, 60.0f, true);
  EXPECT_FLOAT_EQ(endExpected, 100.0f);
  EXPECT_GT(tailExpected, 100.0f);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"tailLoopBox\"");
  ASSERT_FALSE(rule.empty()) << html;
  HtmlKeyframeStop midStop;
  ASSERT_TRUE(FindStopByPercent(rule, 50.0, &midStop)) << rule;
  EXPECT_NEAR(StopTranslateX(midStop.declarations), midExpected, 0.05) << midStop.declarations;
  HtmlKeyframeStop endStop;
  ASSERT_TRUE(FindStopByPercent(rule, 100.0, &endStop)) << rule;
  const double actualEnd = StopTranslateX(endStop.declarations);
  EXPECT_NEAR(actualEnd, endExpected, 0.05) << endStop.declarations;

  const char* loopModes[] = {"loop", "pingPong"};
  for (const auto* loopMode : loopModes) {
    auto loopDoc = pagx::PAGXImporter::FromXML(BuildPhysicalTailLoopXML(loopMode));
    ASSERT_NE(loopDoc, nullptr) << loopMode;
    const auto* loopChannel = FindFloatChannel(*loopDoc, "tailLoopBox", "x");
    ASSERT_NE(loopChannel, nullptr) << loopMode;
    const float loopTail =
        pagx::EvaluateKeyframeSequence<float>(loopChannel->keyframes, 60.0, false, 60.0f, true);
    EXPECT_GT(loopTail, 100.0f) << loopMode;
    auto loopHtml = ConvertSpringDocToHTML(loopDoc);
    ASSERT_FALSE(loopHtml.empty()) << loopMode;
    auto loopRule = KeyframeRuleOfTag(loopHtml, "id=\"tailLoopBox\"");
    ASSERT_FALSE(loopRule.empty()) << loopMode << loopHtml;
    HtmlKeyframeStop loopEndStop;
    ASSERT_TRUE(FindStopByPercent(loopRule, 100.0, &loopEndStop)) << loopMode << loopRule;
    const double actualLoopTail = StopTranslateX(loopEndStop.declarations);
    EXPECT_NEAR(actualLoopTail, loopTail, 0.05) << loopMode << loopEndStop.declarations;
    EXPECT_GT(actualLoopTail, 100.0) << loopMode << loopEndStop.declarations;
  }
}

// A spring channel before a Bezier channel on the same stop cannot hide the Bezier segment: the
// Bezier curve becomes the stop's representative and its segment end drives the extra samples.
PAGX_TEST(PAGXSpringHtmlRegressionTest, MixedSpringAndBezierChannelsSampleBezierSegment) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="mixBox" width="100" height="100">
      <Rectangle width="100" height="100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="mixMove" duration="60" frameRate="60" loop="once">
        <Object target="mixBox">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="spring" springBounce="0.5"
                 springModel="normalized-v1"/>
            <Key time="30" value="100"/>
          </Channel>
          <Channel name="y" type="float">
            <Key time="0" value="0" interpolation="bezier" bezierOut="0.8,0"/>
            <Key time="60" value="100" bezierIn="0.2,1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* xChannel = FindFloatChannel(*doc, "mixBox", "x");
  const auto* yChannel = FindFloatChannel(*doc, "mixBox", "y");
  ASSERT_NE(xChannel, nullptr);
  ASSERT_NE(yChannel, nullptr);
  const float expectedX =
      pagx::EvaluateKeyframeSequence<float>(xChannel->keyframes, 15.0, false, 60.0f);
  const float expectedY30 =
      pagx::EvaluateKeyframeSequence<float>(yChannel->keyframes, 30.0, false, 60.0f);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"mixBox\"");
  ASSERT_FALSE(rule.empty()) << html;
  HtmlKeyframeStop xStop;
  ASSERT_TRUE(FindStopByPercent(rule, 25.0, &xStop)) << rule;
  EXPECT_NEAR(StopTranslateX(xStop.declarations), expectedX, 0.05) << xStop.declarations;

  const auto stops = ParseKeyframeStops(rule);
  bool foundBezierTailStop = false;
  for (const auto& stop : stops) {
    if (stop.percent <= 50.5 || stop.percent >= 90.0) {
      continue;
    }
    const double frame = std::llround(stop.percent * 60.0 / 100.0);
    const float expectedY =
        pagx::EvaluateKeyframeSequence<float>(yChannel->keyframes, frame, false, 60.0f);
    const float linearY =
        expectedY30 + (100.0f - expectedY30) * static_cast<float>((frame - 30.0) / 30.0);
    if (std::fabs(expectedY - linearY) < 1.0f) {
      continue;
    }
    foundBezierTailStop = true;
    EXPECT_NEAR(StopTranslateY(stop.declarations), expectedY, 0.1f)
        << stop.percentText << " " << stop.declarations;
  }
  EXPECT_TRUE(foundBezierTailStop) << rule;
}

// A long trailing physical spring is sampled densely only until it settles; past that point only
// the constant endpoint survives, so the stop count stays bounded by the active frames.
PAGX_TEST(PAGXSpringHtmlRegressionTest, PhysicalSpringTailSettlesCompactStops) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="longTailBox" width="100" height="100">
      <Rectangle width="100" height="100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="longTailMove" duration="600" frameRate="60" loop="once">
        <Object target="longTailBox">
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
  const auto* channel = FindFloatChannel(*doc, "longTailBox", "x");
  ASSERT_NE(channel, nullptr);
  auto settle = pagx::EvaluateSpringSettleDurationSeconds(MakePhysicalSpring(100.0f, 5.0f, 1.0f));
  ASSERT_TRUE(settle.has_value());
  const double activeFrames = std::ceil(*settle * 60.0);
  const float expectedAt15 =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 15.0, false, 60.0f);
  const float expectedAt120 =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 120.0, false, 60.0f, true);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"longTailBox\"");
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GE(stops.size(), static_cast<size_t>(activeFrames));
  EXPECT_LE(stops.size(), static_cast<size_t>(activeFrames) + 4u) << rule;
  for (const auto& stop : stops) {
    const double frame = stop.percent * 600.0 / 100.0;
    if (frame > activeFrames + 0.5 && frame < 599.5) {
      ADD_FAILURE() << "settled tail stop: " << stop.percentText;
    }
  }
  HtmlKeyframeStop stopAt15;
  ASSERT_TRUE(FindStopForFrame(rule, 15.0, 600.0, &stopAt15)) << rule;
  EXPECT_NEAR(StopTranslateX(stopAt15.declarations), expectedAt15, 0.05) << stopAt15.declarations;
  HtmlKeyframeStop stopAt120;
  ASSERT_TRUE(FindStopForFrame(rule, 120.0, 600.0, &stopAt120)) << rule;
  EXPECT_NEAR(StopTranslateX(stopAt120.declarations), expectedAt120, 0.05)
      << stopAt120.declarations;
  HtmlKeyframeStop endStop;
  ASSERT_TRUE(FindStopByPercent(rule, 100.0, &endStop)) << rule;
  EXPECT_NEAR(StopTranslateX(endStop.declarations), 150.0, 0.05) << endStop.declarations;
}

// A trailing physical spring and a normalized spring sharing one start key merge into one range.
// The physical settle time must not cut the normalized spring short, so stops between the settle
// frame and the normalized end keep following the runtime curve instead of a linear chord.
PAGX_TEST(PAGXSpringHtmlRegressionTest, MergedSpringSegmentsKeepNormalizedOscillation) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="mergeBox" width="100" height="100">
      <Rectangle width="100" height="100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="mergeMove" duration="120" frameRate="60" loop="once">
        <Object target="mergeBox">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="spring" springModel="physical-v1"
                 springStiffness="100" springDamping="20" springMass="1"/>
            <Key time="10" value="100"/>
          </Channel>
          <Channel name="y" type="float">
            <Key time="0" value="0" interpolation="spring" springBounce="0.5"
                 springModel="normalized-v1"/>
            <Key time="120" value="100"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* yChannel = FindFloatChannel(*doc, "mergeBox", "y");
  ASSERT_NE(yChannel, nullptr);
  auto settle = pagx::EvaluateSpringSettleDurationSeconds(MakePhysicalSpring(100.0f, 20.0f, 1.0f));
  ASSERT_TRUE(settle.has_value());
  const pagx::Frame settleFrame = static_cast<pagx::Frame>(std::ceil(*settle * 60.0));
  EXPECT_GT(settleFrame, 0);
  EXPECT_LT(settleFrame, 120);
  const float yAtSettle = pagx::EvaluateKeyframeSequence<float>(
      yChannel->keyframes, static_cast<double>(settleFrame), false, 60.0f);
  const float yAtEnd =
      pagx::EvaluateKeyframeSequence<float>(yChannel->keyframes, 120.0, false, 60.0f);

  pagx::Frame deviationFrame = -1;
  float maxDeviation = 0.0f;
  for (pagx::Frame frame = settleFrame + 1; frame < 120; ++frame) {
    const float expected = pagx::EvaluateKeyframeSequence<float>(
        yChannel->keyframes, static_cast<double>(frame), false, 60.0f);
    const float chord = yAtSettle + (yAtEnd - yAtSettle) * static_cast<float>(frame - settleFrame) /
                                        static_cast<float>(120 - settleFrame);
    const float deviation = std::fabs(expected - chord);
    if (deviation > maxDeviation) {
      maxDeviation = deviation;
      deviationFrame = frame;
    }
  }
  ASSERT_GT(deviationFrame, 0);
  EXPECT_GT(maxDeviation, 0.5f);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"mergeBox\"");
  ASSERT_FALSE(rule.empty()) << html;
  HtmlKeyframeStop stop;
  ASSERT_TRUE(FindStopForFrame(rule, static_cast<double>(deviationFrame), 120.0, &stop)) << rule;
  const double actual = StopTranslateY(stop.declarations);
  const float expected = pagx::EvaluateKeyframeSequence<float>(
      yChannel->keyframes, static_cast<double>(deviationFrame), false, 60.0f);
  EXPECT_NEAR(actual, expected, 0.05) << deviationFrame << " " << stop.declarations;
  const float chord = yAtSettle + (yAtEnd - yAtSettle) *
                                      static_cast<float>(deviationFrame - settleFrame) /
                                      static_cast<float>(120 - settleFrame);
  EXPECT_GT(std::fabs(static_cast<float>(actual) - chord), 0.5f) << stop.declarations;
}

// A paused mount holds one pose; spring stops must not explode into one equal stop per frame.
PAGX_TEST(PAGXSpringHtmlRegressionTest, PausedSpringMountKeepsSinglePose) {
  const char* xml = R"(<pagx width="200" height="200">
    <Resources><Composition id="card" width="60" height="40">
      <Layer id="slide" x="20" y="20" width="30" height="20">
        <Rectangle position="15,10" size="30,20"/>
        <Fill color="#1D4ED8"/>
      </Layer>
      <Animations>
        <Animation id="slideX" duration="60" frameRate="60" loop="once">
          <Object target="slide">
            <Channel name="x" type="float">
              <Key time="0" value="30" interpolation="spring" springModel="physical-v1"
                   springStiffness="100" springDamping="20" springMass="1"/>
              <Key time="60" value="120"/>
            </Channel>
          </Object>
        </Animation>
      </Animations>
    </Composition></Resources>
    <Layer x="0" y="0" width="60" height="40" composition="@card">
      <Timelines><Animation ref="@slideX" playing="false"/></Timelines>
    </Layer>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"slide\"");
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GE(stops.size(), 2u) << rule;
  EXPECT_LE(stops.size(), 3u) << rule;
  for (const auto& stop : stops) {
    EXPECT_NEAR(StopTranslateX(stop.declarations), 10.0, 0.05) << stop.declarations;
    EXPECT_NEAR(StopTranslateY(stop.declarations), 0.0, 0.05) << stop.declarations;
  }
}

// Many spring segments share the stop budget so later segments still carry samples, and exporting
// the same document twice yields identical output.
PAGX_TEST(PAGXSpringHtmlRegressionTest, SpringSegmentsShareBudgetAndExportDeterministically) {
  constexpr int SEGMENT_COUNT = 20;
  constexpr pagx::Frame SEGMENT_FRAMES = 300;
  constexpr pagx::Frame TOTAL_FRAMES = SEGMENT_COUNT * SEGMENT_FRAMES;
  auto doc = pagx::PAGXImporter::FromXML(BuildManySpringSegmentsXML(SEGMENT_COUNT, SEGMENT_FRAMES));
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "budgetBox", "x");
  ASSERT_NE(channel, nullptr);

  auto first = ConvertSpringDocToHTML(doc);
  auto second = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(first.empty());
  EXPECT_EQ(first, second);
  auto rule = KeyframeRuleOfTag(first, "id=\"budgetBox\"");
  ASSERT_FALSE(rule.empty()) << first;
  const auto stops = ParseKeyframeStops(rule);
  std::vector<size_t> perSegment(SEGMENT_COUNT, 0);
  bool foundLastSegmentStop = false;
  for (const auto& stop : stops) {
    const double frame = stop.percent * static_cast<double>(TOTAL_FRAMES) / 100.0;
    const int segment = static_cast<int>(frame / static_cast<double>(SEGMENT_FRAMES));
    if (segment < 0 || segment >= SEGMENT_COUNT) {
      continue;
    }
    const double segmentStart = static_cast<double>(segment) * SEGMENT_FRAMES;
    if (frame > segmentStart + 0.5) {
      ++perSegment[static_cast<size_t>(segment)];
    }
    if (segment == SEGMENT_COUNT - 1 && frame > segmentStart + 0.5 &&
        frame < static_cast<double>(TOTAL_FRAMES) - 0.5) {
      const double roundedFrame = std::llround(frame);
      const float expected =
          pagx::EvaluateKeyframeSequence<float>(channel->keyframes, roundedFrame, false, 60.0f);
      EXPECT_NEAR(StopTranslateX(stop.declarations), expected, 0.1)
          << stop.percentText << " " << stop.declarations;
      foundLastSegmentStop = true;
    }
  }
  for (int index = 0; index < SEGMENT_COUNT; ++index) {
    EXPECT_GE(perSegment[static_cast<size_t>(index)], 10u) << "segment " << index;
  }
  EXPECT_TRUE(foundLastSegmentStop) << rule;
}

// A spring copies channel overshoots past its largest key; the DOM must still emit enough copies
// for the peak count instead of trusting only the authored endpoints.
PAGX_TEST(PAGXSpringHtmlRegressionTest, RepeaterSpringPeakCopiesCoverOvershoot) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle position="40,100" size="60,60" roundness="10"/>
      <Fill color="#9333EA"/>
      <Repeater id="copyCount" copies="1" offset="0" anchor="0,0" position="60,0" scale="1,1"
                startAlpha="1" endAlpha="1"/>
    </Layer>
    <Animations>
      <Animation id="copySpring" duration="60" frameRate="60" loop="once">
        <Object target="copyCount">
          <Channel name="copies" type="float">
            <Key time="0" value="1" interpolation="spring" springBounce="0.8"
                 springModel="normalized-v1"/>
            <Key time="60" value="3"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "copyCount", "copies");
  ASSERT_NE(channel, nullptr);
  double peak = 0.0;
  for (int i = 0; i <= 6000; ++i) {
    const double position = static_cast<double>(i) / 100.0;
    peak = std::max(peak, static_cast<double>(pagx::EvaluateKeyframeSequence<float>(
                              channel->keyframes, position, false, 60.0f)));
  }
  const int expectedCopies = static_cast<int>(std::ceil(peak));
  EXPECT_GT(expectedCopies, 3);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  const size_t copies = CountOccurrences(html, "id=\"copyCount_copy");
  EXPECT_GE(copies, static_cast<size_t>(expectedCopies)) << html;
  for (int index = 0; index < expectedCopies; ++index) {
    auto marker = "id=\"copyCount_copy" + std::to_string(index) + "\"";
    EXPECT_FALSE(FindTagContaining(html, marker).empty()) << index;
  }
}

// A spring pointCount overshoots and rebounds across the same integer several times; the exported
// stops must keep the floored polygon vertex count of the runtime at every stop.
PAGX_TEST(PAGXSpringHtmlRegressionTest, PolystarSpringPointCountSamplesMultipleCrossings) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Polystar id="star" position="160,100" type="polygon" pointCount="5" outerRadius="80"
                rotation="-90"/>
      <Fill color="#B45309"/>
    </Layer>
    <Animations>
      <Animation id="pointSpring" duration="60" frameRate="60" loop="once">
        <Object target="star">
          <Channel name="pointCount" type="float">
            <Key time="0" value="5" interpolation="spring" springBounce="0.5"
                 springModel="normalized-v1"/>
            <Key time="60" value="8"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "star", "pointCount");
  ASSERT_NE(channel, nullptr);
  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"star\"");
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GT(stops.size(), 2u) << rule;
  std::set<int> observedFloors;
  bool droppedAfterPeak = false;
  bool roseBackAfterDrop = false;
  int previousFloor = -1;
  for (const auto& stop : stops) {
    const long long frame = std::clamp<long long>(std::llround(stop.percent * 60.0 / 100.0), 0, 60);
    const float pointCount = pagx::EvaluateKeyframeSequence<float>(
        channel->keyframes, static_cast<double>(frame), false, 60.0f);
    const int expectedPoints = static_cast<int>(std::floor(pointCount));
    const std::string pathData = FindCssPathData(stop.declarations);
    ASSERT_FALSE(pathData.empty()) << stop.declarations;
    const int lineCount = static_cast<int>(std::count(pathData.begin(), pathData.end(), 'L'));
    EXPECT_EQ(lineCount, std::max(expectedPoints - 1, 0)) << stop.percentText << " " << pathData;
    observedFloors.insert(expectedPoints);
    if (previousFloor == 8 && expectedPoints == 7) {
      droppedAfterPeak = true;
    }
    if (droppedAfterPeak && previousFloor == 7 && expectedPoints == 8) {
      roseBackAfterDrop = true;
    }
    previousFloor = expectedPoints;
  }
  EXPECT_EQ(observedFloors.count(5), 1u);
  EXPECT_EQ(observedFloors.count(6), 1u);
  EXPECT_EQ(observedFloors.count(7), 1u);
  EXPECT_EQ(observedFloors.count(8), 1u);
  EXPECT_TRUE(droppedAfterPeak);
  EXPECT_TRUE(roseBackAfterDrop);
}

// A spring pointCount shares a bundle with a held outerRadius. The point count's spring start must
// not enter the shared timing as a mixed stop: the rule keeps the hold `steps(1, end)` and every
// interior geometry stop still draws the held radius instead of a linear interpolation.
PAGX_TEST(PAGXSpringHtmlRegressionTest, PolystarPointCountSpringKeepsOuterRadiusHold) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Polystar id="holdStar" position="160,100" type="polygon" pointCount="5" outerRadius="80"
                rotation="-90"/>
      <Fill color="#B45309"/>
    </Layer>
    <Animations>
      <Animation id="pointHold" duration="60" frameRate="60" loop="once">
        <Object target="holdStar">
          <Channel name="pointCount" type="float">
            <Key time="0" value="5" interpolation="spring" springBounce="0.5"
                 springModel="normalized-v1"/>
            <Key time="60" value="8"/>
          </Channel>
          <Channel name="outerRadius" type="float">
            <Key time="0" value="0" interpolation="hold"/>
            <Key time="60" value="30"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  auto* star = doc->findNode<pagx::Polystar>("holdStar");
  ASSERT_NE(star, nullptr);
  const auto* pointChannel = FindFloatChannel(*doc, "holdStar", "pointCount");
  const auto* radiusChannel = FindFloatChannel(*doc, "holdStar", "outerRadius");
  ASSERT_NE(pointChannel, nullptr);
  ASSERT_NE(radiusChannel, nullptr);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("spring easing sampled into linear stops"), std::string::npos) << html;
  auto rule = KeyframeRuleOfTag(html, "id=\"holdStar\"");
  ASSERT_FALSE(rule.empty()) << html;
  HtmlKeyframeStop firstStop;
  ASSERT_TRUE(FindStopByPercent(rule, 0.0, &firstStop)) << rule;
  EXPECT_NE(firstStop.declarations.find("animation-timing-function: steps(1, end)"),
            std::string::npos)
      << firstStop.declarations;
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GT(stops.size(), 2u) << rule;
  int interiorStops = 0;
  for (const auto& stop : stops) {
    const pagx::Frame frame = static_cast<pagx::Frame>(std::llround(stop.percent * 60.0 / 100.0));
    const std::string pathData = FindCssPathData(stop.declarations);
    ASSERT_FALSE(pathData.empty()) << stop.percentText << " " << stop.declarations;
    pagx::PolystarValues values = pagx::PolystarValuesFrom(star);
    // Position and rotation ride on `transform`, so the rebuilt `d` uses the local frame.
    values.centerX = 0.0f;
    values.centerY = 0.0f;
    values.rotation = 0.0f;
    values.pointCount = std::floor(pagx::EvaluateKeyframeSequence<float>(
        pointChannel->keyframes, static_cast<double>(frame), false, 60.0f));
    values.outerRadius = pagx::EvaluateKeyframeSequence<float>(
        radiusChannel->keyframes, static_cast<double>(frame), false, 60.0f);
    EXPECT_EQ(pathData, pagx::BuildPolystarPath(star, values, false))
        << stop.percentText << " " << stop.declarations;
    if (frame < 60) {
      EXPECT_FLOAT_EQ(values.outerRadius, 0.0f) << stop.percentText;
      ++interiorStops;
    }
  }
  EXPECT_GT(interiorStops, 2);
}

// A spring on the RangeSelector start channel moves the glyph factors along the spring curve rather
// than freezing them at the first key.
PAGX_TEST(PAGXSpringHtmlRegressionTest, RangeSelectorSpringStartUsesCurve) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="48" position="60,120"/>
      <TextModifier id="mod" position="0,-18">
        <RangeSelector id="sel" start="0" end="1" offset="0" unit="percentage" shape="rampUp"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="rangeSpring" duration="60" frameRate="60" loop="once">
        <Object target="sel">
          <Channel name="start" type="float">
            <Key time="0" value="0" interpolation="spring" springBounce="0.5"
                 springModel="normalized-v1"/>
            <Key time="60" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* startChannel = FindFloatChannel(*doc, "sel", "start");
  ASSERT_NE(startChannel, nullptr);
  auto* selector = doc->findNode<pagx::RangeSelector>("sel");
  ASSERT_NE(selector, nullptr);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"sel_g1\"");
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GT(stops.size(), 2u) << rule;
  const float staticFactor = pagx::ComputeRangeSelectorFactor(selector, 1, 2);
  const double staticOffsetY = -18.0f * static_cast<double>(staticFactor);
  bool checkedInteriorStop = false;
  bool sawCurveDifference = false;
  for (const auto& stop : stops) {
    if (stop.percent <= 1.0 || stop.percent >= 99.0) {
      continue;
    }
    double offsetX = 0.0;
    double offsetY = std::numeric_limits<double>::quiet_NaN();
    if (!GetTranslate(stop.declarations, 1, &offsetX, &offsetY)) {
      continue;
    }
    const double frame = stop.percent * 60.0 / 100.0;
    const float start =
        pagx::EvaluateKeyframeSequence<float>(startChannel->keyframes, frame, false, 60.0f);
    const float factor = pagx::ComputeRangeSelectorFactor(
        selector, 1, 2, start, 1.0f, 0.0f, selector->easeIn, selector->easeOut, selector->weight);
    const double expectedOffsetY = -18.0f * static_cast<double>(factor);
    EXPECT_NEAR(offsetY, expectedOffsetY, 0.1) << stop.percentText << " " << stop.declarations;
    if (std::fabs(expectedOffsetY - staticOffsetY) > 0.5) {
      sawCurveDifference = true;
    }
    checkedInteriorStop = true;
  }
  EXPECT_TRUE(checkedInteriorStop) << rule;
  EXPECT_TRUE(sawCurveDifference) << rule;
}

// The shared float-channel evaluator covers Bezier and Spring curves and honors the bundle's
// trailing-spring suppression flag.
PAGX_TEST(PAGXSpringHtmlRegressionTest, RangeSelectorChannelEvaluationUsesRuntimeCurves) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* bezierChannel = doc->makeNode<pagx::TypedChannel<float>>();
  bezierChannel->name = "bezier";
  pagx::Keyframe<float> bezierStart = {};
  bezierStart.time = 0;
  bezierStart.value = 0.0f;
  bezierStart.interpolation = pagx::KeyframeInterpolationType::Bezier;
  bezierStart.bezierOut = {0.4f, 0.0f};
  pagx::Keyframe<float> bezierEnd = {};
  bezierEnd.time = 60;
  bezierEnd.value = 100.0f;
  bezierEnd.interpolation = pagx::KeyframeInterpolationType::Linear;
  bezierEnd.bezierIn = {0.2f, 1.0f};
  bezierChannel->keyframes = {bezierStart, bezierEnd};

  auto* springChannel = doc->makeNode<pagx::TypedChannel<float>>();
  springChannel->name = "spring";
  springChannel->keyframes = {MakeSpringFloatKey(0, 0.0f, MakeNormalizedSpring(0.5f)),
                              pagx::Keyframe<float>{60, 100.0f}};

  auto* holdChannel = doc->makeNode<pagx::TypedChannel<float>>();
  holdChannel->name = "hold";
  holdChannel->keyframes = {{0, 25.0f, pagx::KeyframeInterpolationType::Hold, {}, {}},
                            {60, 75.0f, pagx::KeyframeInterpolationType::Linear, {}, {}}};

  auto* physicalChannel = doc->makeNode<pagx::TypedChannel<float>>();
  physicalChannel->name = "physical";
  auto spring = MakePhysicalSpring(100.0f, 5.0f, 1.0f);
  physicalChannel->keyframes = {MakeSpringFloatKey(0, 50.0f, spring),
                                pagx::Keyframe<float>{60, 150.0f}};

  pagx::html_animation::BundleChannelSet chSet = {};
  chSet.frameRate = 60.0f;
  const double bezierValue =
      pagx::html_animation::EvalChannelFloatAt(chSet, bezierChannel, 30.0, -1.0);
  EXPECT_NEAR(bezierValue,
              pagx::EvaluateKeyframeSequence<float>(bezierChannel->keyframes, 30.0, false, 60.0f),
              1.0e-4);
  EXPECT_GT(bezierValue, 0.0);
  const double springValue =
      pagx::html_animation::EvalChannelFloatAt(chSet, springChannel, 30.0, -1.0);
  EXPECT_NEAR(springValue,
              pagx::EvaluateKeyframeSequence<float>(springChannel->keyframes, 30.0, false, 60.0f),
              1.0e-4);
  EXPECT_GT(springValue, 0.0);
  const double holdValue = pagx::html_animation::EvalChannelFloatAt(chSet, holdChannel, 30.0, -1.0);
  EXPECT_DOUBLE_EQ(holdValue, 25.0);

  const double tailValue =
      pagx::html_animation::EvalChannelFloatAt(chSet, physicalChannel, 60.0, -1.0);
  EXPECT_NEAR(
      tailValue,
      pagx::EvaluateKeyframeSequence<float>(physicalChannel->keyframes, 60.0, false, 60.0f, true),
      1.0e-4);
  chSet.suppressTrailingSpringTailAtEnd = true;
  chSet.trailingSpringTailWindowEnd = 60;
  const double suppressedValue =
      pagx::html_animation::EvalChannelFloatAt(chSet, physicalChannel, 60.0, -1.0);
  EXPECT_DOUBLE_EQ(suppressedValue, 150.0);
  EXPECT_GT(tailValue, 150.0);
}

// Every RangeSelector numeric channel feeds the glyph factor through the runtime evaluator, so
// Bezier and Spring range edges do not collapse to a held or static pose.
PAGX_TEST(PAGXSpringHtmlRegressionTest, RangeSelectorFactorUsesCurvesForAllChannels) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->start = 0.2f;
  selector->end = 0.8f;
  selector->offset = 0.1f;
  selector->easeIn = 0.0f;
  selector->easeOut = 0.0f;
  selector->weight = 0.5f;
  selector->unit = pagx::SelectorUnit::Percentage;
  selector->shape = pagx::SelectorShape::Triangle;

  auto* startCh = AddSpringHtmlChannel(doc.get(), "start", 0.0f, 0.5f);
  auto* endCh = AddBezierHtmlChannel(doc.get(), "end", 0.9f, 0.6f);
  auto* offsetCh = AddSpringHtmlChannel(doc.get(), "offset", 0.0f, 0.2f);
  auto* easeInCh = AddBezierHtmlChannel(doc.get(), "easeIn", 0.0f, 0.6f);
  auto* easeOutCh = AddSpringHtmlChannel(doc.get(), "easeOut", 0.0f, 0.4f);
  auto* weightCh = AddSpringHtmlChannel(doc.get(), "weight", 0.5f, 1.0f);

  pagx::html_animation::BundleChannelSet chSet = {};
  chSet.frameRate = 60.0f;
  chSet.rangeStartCh = startCh;
  chSet.rangeEndCh = endCh;
  chSet.rangeOffsetCh = offsetCh;
  chSet.rangeEaseInCh = easeInCh;
  chSet.rangeEaseOutCh = easeOutCh;
  chSet.rangeWeightCh = weightCh;
  pagx::HTMLWriterContext::AnimationState::RangeSelectorGlyph glyph = {};
  glyph.selector = selector;
  glyph.glyphIndex = 1;
  glyph.totalGlyphs = 2;
  chSet.rangeGlyph = &glyph;

  const float start = pagx::EvaluateKeyframeSequence<float>(startCh->keyframes, 30.0, false, 60.0f);
  const float end = pagx::EvaluateKeyframeSequence<float>(endCh->keyframes, 30.0, false, 60.0f);
  const float offset =
      pagx::EvaluateKeyframeSequence<float>(offsetCh->keyframes, 30.0, false, 60.0f);
  const float easeIn =
      pagx::EvaluateKeyframeSequence<float>(easeInCh->keyframes, 30.0, false, 60.0f);
  const float easeOut =
      pagx::EvaluateKeyframeSequence<float>(easeOutCh->keyframes, 30.0, false, 60.0f);
  const float weight =
      pagx::EvaluateKeyframeSequence<float>(weightCh->keyframes, 30.0, false, 60.0f);
  const float expected =
      pagx::ComputeRangeSelectorFactor(selector, 1, 2, start, end, offset, easeIn, easeOut, weight);
  const double actual = pagx::html_animation::RangeGlyphFactorAt(chSet, 30.0);
  EXPECT_NEAR(actual, std::clamp(static_cast<double>(expected), -1.0, 1.0), 1.0e-4);
  const float staticFactor = pagx::ComputeRangeSelectorFactor(selector, 1, 2);
  EXPECT_GT(std::fabs(static_cast<float>(actual) - staticFactor), 0.01f);
}

// A Once trailing physical spring freezes on its last key at the window end. The fitted last
// segment must end on the spring's left limit, hold through a steps stop, and jump to the
// suppressed last-key factor at 100% instead of leaking the tail into that stop.
PAGX_TEST(PAGXSpringHtmlRegressionTest, RangeSelectorTrailingSpringTailEmitsLeftLimitStop) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="48" position="60,120"/>
      <TextModifier id="mod" position="0,-18">
        <RangeSelector id="sel" start="0" end="1" offset="0" unit="percentage" shape="rampUp"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="rangeSpringTail" duration="60" frameRate="60" loop="once">
        <Object target="sel">
          <Channel name="offset" type="float">
            <Key time="0" value="0" interpolation="spring" springModel="physical-v1"
                 springStiffness="100" springDamping="5" springMass="1"/>
            <Key time="60" value="0.3"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* offsetChannel = FindFloatChannel(*doc, "sel", "offset");
  ASSERT_NE(offsetChannel, nullptr);
  auto* selector = doc->findNode<pagx::RangeSelector>("sel");
  ASSERT_NE(selector, nullptr);
  auto* modifier = doc->findNode<pagx::TextModifier>("mod");
  ASSERT_NE(modifier, nullptr);
  pagx::HTMLWriterContext::AnimationState::RangeSelectorGlyph glyph = {};
  glyph.modifier = modifier;
  glyph.fontSize = 48.0f;
  const double tolerance = pagx::html_animation::RangeGlyphFactorTolerance(glyph);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"sel_g1\"");
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  ASSERT_GE(stops.size(), 3u) << rule;
  ASSERT_TRUE(RangeGlyphStopsAreValid(stops, -18.0)) << rule;
  EXPECT_NEAR(stops.front().percent, 0.0, 0.01) << rule;
  EXPECT_NEAR(stops.back().percent, 100.0, 0.01) << rule;

  const float suppressedFactor =
      EvaluateOffsetRangeFactor(selector, offsetChannel, 1, 2, 60.0, 60.0f, false);
  const double endFactor = StopGlyphFactor(stops.back().declarations, -18.0);
  EXPECT_NEAR(endFactor, suppressedFactor, 1.0e-3) << stops.back().declarations;

  const HtmlKeyframeStop& leftStop = stops[stops.size() - 2];
  EXPECT_LT(leftStop.percent, 100.0) << rule;
  EXPECT_NE(leftStop.declarations.find("animation-timing-function: steps(1, end)"),
            std::string::npos)
      << leftStop.declarations;
  const double leftFrame = leftStop.percent * 60.0 / 100.0;
  const float leftExpected =
      EvaluateOffsetRangeFactor(selector, offsetChannel, 1, 2, leftFrame, 60.0f, true);
  const double leftFactor = StopGlyphFactor(leftStop.declarations, -18.0);
  EXPECT_NEAR(leftFactor, leftExpected, 2.0e-3) << leftStop.declarations;
  EXPECT_GT(std::fabs(leftFactor - endFactor), 0.01) << rule;

  double maxError = 0.0;
  for (int i = 0; i <= 600; ++i) {
    const double frame = 60.0 * static_cast<double>(i) / 600.0;
    const float expected =
        EvaluateOffsetRangeFactor(selector, offsetChannel, 1, 2, frame, 60.0f, i < 600);
    const double actual = EvaluateExportedGlyphFactor(stops, 60.0, frame, -18.0);
    maxError = std::max(maxError, std::fabs(actual - static_cast<double>(expected)));
  }
  EXPECT_LE(maxError, tolerance + 2.0e-4) << rule;
}

// A sharper spring overshoot makes the selector factor rise past its endpoint and fall back. The
// exported rule must keep that peak instead of clipping it to the endpoint chord.
PAGX_TEST(PAGXSpringHtmlRegressionTest, RangeSelectorSpringOvershootPeakIsKept) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="48" position="60,120"/>
      <TextModifier id="mod" position="0,-18">
        <RangeSelector id="sel" start="0" end="1" offset="0" unit="percentage" shape="rampUp"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="rangeSpringOvershoot" duration="60" frameRate="60" loop="once">
        <Object target="sel">
          <Channel name="offset" type="float">
            <Key time="0" value="0" interpolation="spring" springBounce="0.8"
                 springModel="normalized-v1"/>
            <Key time="60" value="-0.1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* offsetChannel = FindFloatChannel(*doc, "sel", "offset");
  ASSERT_NE(offsetChannel, nullptr);
  auto* selector = doc->findNode<pagx::RangeSelector>("sel");
  ASSERT_NE(selector, nullptr);
  auto* modifier = doc->findNode<pagx::TextModifier>("mod");
  ASSERT_NE(modifier, nullptr);
  pagx::HTMLWriterContext::AnimationState::RangeSelectorGlyph glyph = {};
  glyph.modifier = modifier;
  glyph.fontSize = 48.0f;
  const double tolerance = pagx::html_animation::RangeGlyphFactorTolerance(glyph);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"sel_g0\"");
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  ASSERT_GT(stops.size(), 2u) << rule;
  ASSERT_TRUE(RangeGlyphStopsAreValid(stops, -18.0)) << rule;
  EXPECT_LT(stops.size(), 100u) << rule;

  double peakFrame = 0.0;
  double peakFactor = -2.0;
  for (int i = 0; i <= 2400; ++i) {
    const double frame = 60.0 * static_cast<double>(i) / 2400.0;
    const float factor =
        EvaluateOffsetRangeFactor(selector, offsetChannel, 0, 2, frame, 60.0f, true);
    if (factor > peakFactor) {
      peakFactor = factor;
      peakFrame = frame;
    }
  }
  const float startFactor =
      EvaluateOffsetRangeFactor(selector, offsetChannel, 0, 2, 0.0, 60.0f, true);
  const float endFactor =
      EvaluateOffsetRangeFactor(selector, offsetChannel, 0, 2, 60.0, 60.0f, true);
  EXPECT_GT(peakFactor, std::max(startFactor, endFactor) + 0.02) << rule;
  const double cssPeak = EvaluateExportedGlyphFactor(stops, 60.0, peakFrame, -18.0);
  EXPECT_NEAR(cssPeak, peakFactor, tolerance + 3.0e-4) << rule;

  double maxError = 0.0;
  for (int i = 0; i <= 480; ++i) {
    const double frame = 60.0 * static_cast<double>(i) / 480.0;
    const float expected =
        EvaluateOffsetRangeFactor(selector, offsetChannel, 0, 2, frame, 60.0f, true);
    const double actual = EvaluateExportedGlyphFactor(stops, 60.0, frame, -18.0);
    maxError = std::max(maxError, std::fabs(actual - static_cast<double>(expected)));
  }
  EXPECT_LE(maxError, tolerance + 3.0e-4) << rule;
}

// A spring-heavy selector makes the factor curve non-monotone with steep bends. Every emitted
// cubic-bezier segment has to stay inside the glyph tolerance and the stop list stays bounded.
PAGX_TEST(PAGXSpringHtmlRegressionTest, RangeSelectorNonMonotoneSpringStaysWithinTolerance) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="48" position="60,120"/>
      <TextModifier id="mod" position="0,-18">
        <RangeSelector id="sel" start="0" end="1" offset="0" unit="percentage" shape="rampUp"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="rangeSharpSpring" duration="60" frameRate="60" loop="once">
        <Object target="sel">
          <Channel name="start" type="float">
            <Key time="0" value="0" interpolation="spring" springBounce="0.8"
                 springModel="normalized-v1"/>
            <Key time="60" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* startChannel = FindFloatChannel(*doc, "sel", "start");
  ASSERT_NE(startChannel, nullptr);
  auto* selector = doc->findNode<pagx::RangeSelector>("sel");
  ASSERT_NE(selector, nullptr);
  auto* modifier = doc->findNode<pagx::TextModifier>("mod");
  ASSERT_NE(modifier, nullptr);
  pagx::HTMLWriterContext::AnimationState::RangeSelectorGlyph glyph = {};
  glyph.modifier = modifier;
  glyph.fontSize = 48.0f;
  const double tolerance = pagx::html_animation::RangeGlyphFactorTolerance(glyph);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"sel_g1\"");
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  ASSERT_GT(stops.size(), 2u) << rule;
  ASSERT_TRUE(RangeGlyphStopsAreValid(stops, -18.0)) << rule;
  EXPECT_LT(stops.size(), 128u) << rule;

  int cubicCount = 0;
  double maxCubicError = 0.0;
  for (size_t i = 0; i + 1 < stops.size(); ++i) {
    if (FindCssDeclaration(stops[i].declarations, "animation-timing-function")
            .rfind("cubic-bezier(", 0) != 0) {
      continue;
    }
    ++cubicCount;
    const double fromFrame = stops[i].percent * 60.0 / 100.0;
    const double toFrame = stops[i + 1].percent * 60.0 / 100.0;
    const double fromFactor = StopGlyphFactor(stops[i].declarations, -18.0);
    const double toFactor = StopGlyphFactor(stops[i + 1].declarations, -18.0);
    for (int k = 0; k <= 16; ++k) {
      const double progress = static_cast<double>(k) / 16.0;
      const double frame = fromFrame + (toFrame - fromFrame) * progress;
      const float expected = EvaluateStartRangeFactor(selector, startChannel, 1, 2, frame, 60.0f);
      const double eased = CssTimingProgress(stops[i].declarations, progress);
      const double actual = fromFactor + (toFactor - fromFactor) * eased;
      maxCubicError = std::max(maxCubicError, std::fabs(actual - static_cast<double>(expected)));
    }
  }
  EXPECT_GT(cubicCount, 0) << rule;
  EXPECT_LE(maxCubicError, tolerance + 3.0e-4) << rule;
}

// An eight-glyph spring RangeSelector still emits a bounded, valid rule for every glyph.
PAGX_TEST(PAGXSpringHtmlRegressionTest, RangeSelectorMultiGlyphSpringExportStaysBounded) {
  const char* xml = R"(<pagx width="640" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text text="ABCDEFGH" fontFamily="Arial" fontStyle="Bold" fontSize="48" position="40,120"/>
      <TextModifier id="mod" position="0,-18">
        <RangeSelector id="sel" start="0" end="1" offset="0" unit="percentage" shape="rampUp"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="rangeManyGlyphs" duration="60" frameRate="60" loop="once">
        <Object target="sel">
          <Channel name="start" type="float">
            <Key time="0" value="0" interpolation="spring" springBounce="0.6"
                 springModel="normalized-v1"/>
            <Key time="60" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  for (int index = 0; index < 8; ++index) {
    auto rule = KeyframeRuleOfTag(html, "id=\"sel_g" + std::to_string(index) + "\"");
    ASSERT_FALSE(rule.empty()) << index << html;
    const auto stops = ParseKeyframeStops(rule);
    ASSERT_FALSE(stops.empty()) << index << rule;
    EXPECT_TRUE(RangeGlyphStopsAreValid(stops, -18.0)) << index << rule;
    EXPECT_NEAR(stops.front().percent, 0.0, 0.01) << index << rule;
    EXPECT_NEAR(stops.back().percent, 100.0, 0.01) << index << rule;
    EXPECT_LT(stops.size(), 128u) << index << rule;
  }
}

// The per-glyph fitting budget is deterministic: normal and nearly exhausted budgets emit the same
// stops on repeated calls, and an exhausted budget still falls back to accurate sampled stops.
PAGX_TEST(PAGXSpringHtmlRegressionTest, RangeSelectorGlyphFitBudgetIsDeterministicAndFallsBack) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->start = 0.0f;
  selector->end = 1.0f;
  selector->offset = 0.0f;
  selector->easeIn = 0.0f;
  selector->easeOut = 0.0f;
  selector->weight = 1.0f;
  selector->unit = pagx::SelectorUnit::Percentage;
  selector->shape = pagx::SelectorShape::RampUp;
  auto* offsetCh = AddNormalizedSpringHtmlChannel(doc.get(), "offset", 0.0f, -0.1f, 0.8f);
  auto* modifier = doc->makeNode<pagx::TextModifier>();
  modifier->position.y = -18.0f;

  pagx::HTMLWriterContext::AnimationState::RangeSelectorGlyph glyph = {};
  glyph.selector = selector;
  glyph.modifier = modifier;
  glyph.fontSize = 48.0f;
  glyph.glyphIndex = 0;
  glyph.totalGlyphs = 2;
  pagx::html_animation::BundleChannelSet chSet = {};
  chSet.frameRate = 60.0f;
  chSet.rangeOffsetCh = offsetCh;
  chSet.rangeGlyph = &glyph;
  const double tolerance = pagx::html_animation::RangeGlyphFactorTolerance(glyph);

  std::vector<pagx::html_animation::RangeGlyphStop> normalA = {};
  pagx::html_animation::RangeGlyphFitBudget normalBudgetA = {};
  normalBudgetA.remainingCandidateEvaluations = pagx::html_animation::RANGE_GLYPH_FIT_BUDGET;
  AppendRangeGlyphTestStops(chSet, tolerance, normalBudgetA, normalA);
  EXPECT_GE(normalBudgetA.remainingCandidateEvaluations, 0);
  ASSERT_FALSE(normalA.empty());
  EXPECT_TRUE(DirectRangeGlyphStopsAreValid(normalA));
  EXPECT_NEAR(normalA.front().time, 0.0, 1.0e-9);
  EXPECT_NEAR(normalA.back().time, 60.0, 1.0e-9);

  std::vector<pagx::html_animation::RangeGlyphStop> normalB = {};
  pagx::html_animation::RangeGlyphFitBudget normalBudgetB = {};
  normalBudgetB.remainingCandidateEvaluations = pagx::html_animation::RANGE_GLYPH_FIT_BUDGET;
  AppendRangeGlyphTestStops(chSet, tolerance, normalBudgetB, normalB);
  ASSERT_EQ(normalA.size(), normalB.size());
  for (size_t i = 0; i < normalA.size(); ++i) {
    EXPECT_EQ(normalA[i].time, normalB[i].time) << i;
    EXPECT_EQ(normalA[i].factor, normalB[i].factor) << i;
    EXPECT_EQ(normalA[i].easing, normalB[i].easing) << i;
  }

  const int smallBudgets[] = {0, 16};
  for (int budgetValue : smallBudgets) {
    std::vector<pagx::html_animation::RangeGlyphStop> stopsA = {};
    pagx::html_animation::RangeGlyphFitBudget budgetA = {};
    budgetA.remainingCandidateEvaluations = budgetValue;
    AppendRangeGlyphTestStops(chSet, tolerance, budgetA, stopsA);
    std::vector<pagx::html_animation::RangeGlyphStop> stopsB = {};
    pagx::html_animation::RangeGlyphFitBudget budgetB = {};
    budgetB.remainingCandidateEvaluations = budgetValue;
    AppendRangeGlyphTestStops(chSet, tolerance, budgetB, stopsB);
    ASSERT_FALSE(stopsA.empty()) << budgetValue;
    EXPECT_GE(budgetA.remainingCandidateEvaluations, 0) << budgetValue;
    ASSERT_TRUE(DirectRangeGlyphStopsAreValid(stopsA)) << budgetValue;
    ASSERT_EQ(stopsA.size(), stopsB.size()) << budgetValue;
    for (size_t i = 0; i < stopsA.size(); ++i) {
      EXPECT_EQ(stopsA[i].time, stopsB[i].time) << budgetValue << " " << i;
      EXPECT_EQ(stopsA[i].factor, stopsB[i].factor) << budgetValue << " " << i;
      EXPECT_EQ(stopsA[i].easing, stopsB[i].easing) << budgetValue << " " << i;
    }
    double maxError = 0.0;
    for (int i = 0; i <= 240; ++i) {
      const double frame = 60.0 * static_cast<double>(i) / 240.0;
      const float expected =
          EvaluateOffsetRangeFactor(selector, offsetCh, 0, 2, frame, 60.0f, true);
      const double actual = EvaluateDirectRangeGlyphStops(stopsA, frame);
      maxError = std::max(maxError, std::fabs(actual - static_cast<double>(expected)));
    }
    EXPECT_LE(maxError, tolerance + 5.0e-4) << budgetValue;
  }
}

// A spring repeater scale must not take the registered-variable track route; its sampled stops
// follow the spring curve including overshoot.
PAGX_TEST(PAGXSpringHtmlRegressionTest, RepeaterSpringScaleSkipsRegisteredVariable) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle id="repShape" position="40,100" size="40,40"/>
      <Fill color="#1D4ED8"/>
      <Repeater id="rep" copies="3" offset="0" anchor="0,0" position="56,0"
                rotation="0" scale="1,1" startAlpha="1" endAlpha="1"/>
    </Layer>
    <Animations>
      <Animation id="repAnim" duration="60" frameRate="60" loop="once">
        <Object target="rep">
          <Channel name="scale.x" type="float">
            <Key time="0" value="1" interpolation="spring" springBounce="0.5"
                 springModel="normalized-v1"/>
            <Key time="60" value="2"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "rep", "scale.x");
  ASSERT_NE(channel, nullptr);
  const float scaleAt15 =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 15.0, false, 60.0f);
  EXPECT_GT(scaleAt15, 2.0f);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("@property --pagx_rep"), std::string::npos) << html;
  EXPECT_EQ(html.find("pow(var(--pagx_rep"), std::string::npos) << html;
  auto rule = KeyframeRuleOfTag(html, "id=\"rep_copy0\"");
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GT(stops.size(), 10u) << rule;
  HtmlKeyframeStop stopAt25;
  ASSERT_TRUE(FindStopByPercent(rule, 25.0, &stopAt25)) << rule;
  auto scaleCalls = FindCssFunctionCalls(stopAt25.declarations, "transform", "scale");
  if (scaleCalls.empty()) {
    scaleCalls = FindCssFunctionCalls(stopAt25.declarations, "transform", "scaleX");
  }
  ASSERT_FALSE(scaleCalls.empty()) << stopAt25.declarations;
  ASSERT_FALSE(scaleCalls[0].empty()) << stopAt25.declarations;
  const float expectedCopyScale = std::pow(scaleAt15, 2.0f);
  EXPECT_NEAR(scaleCalls[0][0], expectedCopyScale, 0.02) << stopAt25.declarations;
}

// A spring anchor on a repeater must keep its sampled stops instead of falling onto the two-key
// anchor-only fast path.
PAGX_TEST(PAGXSpringHtmlRegressionTest, RepeaterAnchorOnlySpringStillSamples) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle id="repShape" position="40,100" size="40,40"/>
      <Fill color="#1D4ED8"/>
      <Repeater id="rep" copies="3" offset="0" anchor="0,0" position="56,0"
                rotation="30" scale="1,1" startAlpha="1" endAlpha="1"/>
    </Layer>
    <Animations>
      <Animation id="repAnim" duration="60" frameRate="60" loop="once">
        <Object target="rep">
          <Channel name="anchor.x" type="float">
            <Key time="0" value="0" interpolation="spring" springBounce="0.5"
                 springModel="normalized-v1"/>
            <Key time="60" value="20"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "rep", "anchor.x");
  ASSERT_NE(channel, nullptr);
  auto* repeater = doc->findNode<pagx::Repeater>("rep");
  ASSERT_NE(repeater, nullptr);
  const float anchorAt30 =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 30.0, false, 60.0f);
  auto values = pagx::RepeaterValuesFrom(repeater);
  values.anchorX = anchorAt30;
  auto expectedMatrix = pagx::BuildRepeaterCopyMatrixAtProg(repeater, 2.0f, values);
  const std::string expectedTransform = pagx::MatrixTransformToCSS(expectedMatrix);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"rep_copy0\"");
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GT(stops.size(), 10u) << rule;
  HtmlKeyframeStop stopAt50;
  ASSERT_TRUE(FindStopByPercent(rule, 50.0, &stopAt50)) << rule;
  EXPECT_NE(FindCssDeclaration(stopAt50.declarations, "transform").find(expectedTransform),
            std::string::npos)
      << stopAt50.declarations << "\nexpected: " << expectedTransform;
}

// An animated alpha mask path with a spring point channel exports sampled path stops matching the
// runtime's evaluated geometry.
PAGX_TEST(PAGXSpringHtmlRegressionTest, MaskSpringPointChannelSamplesPath) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Layer id="softMask" visible="false">
        <Path id="maskPath" data="M 40 20 L 280 20 L 280 180 L 40 180 Z"/>
        <Fill>
          <LinearGradient startPoint="0.6,0.5" endPoint="1,0.5">
            <ColorStop offset="0" color="#FFFFFFFF"/>
            <ColorStop offset="1" color="#FFFFFF00"/>
          </LinearGradient>
        </Fill>
      </Layer>
      <Layer mask="@softMask" maskType="alpha">
        <Rectangle position="160,100" size="240,160"/>
        <Fill color="#2563EB"/>
      </Layer>
    </Layer>
    <Animations>
      <Animation id="maskSpring" duration="60" frameRate="60" loop="once">
        <Object target="maskPath">
          <Channel name="point1.x" type="float">
            <Key time="0" value="220" interpolation="spring" springBounce="0.5"
                 springModel="normalized-v1"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "maskPath", "point1.x");
  ASSERT_NE(channel, nullptr);
  const float expectedAt15 =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 15.0, false, 60.0f);
  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "d=\"M40 20L280 20L280 180L40 180Z\"");
  ASSERT_FALSE(tag.empty()) << html;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GT(stops.size(), 10u) << rule;
  HtmlKeyframeStop stopAt25;
  ASSERT_TRUE(FindStopByPercent(rule, 25.0, &stopAt25)) << rule;
  const std::string pathData = FindCssPathData(stopAt25.declarations);
  ASSERT_FALSE(pathData.empty()) << stopAt25.declarations;
  const auto numbers = ParseNumbers(pathData);
  ASSERT_GE(numbers.size(), 3u) << pathData;
  EXPECT_NEAR(numbers[2], expectedAt15, 0.05) << pathData;
  HtmlKeyframeStop endStop;
  ASSERT_TRUE(FindStopByPercent(rule, 100.0, &endStop)) << rule;
  const auto endNumbers = ParseNumbers(FindCssPathData(endStop.declarations));
  ASSERT_GE(endNumbers.size(), 3u) << endStop.declarations;
  EXPECT_NEAR(endNumbers[2], 40.0, 0.05) << endStop.declarations;
}

// A spring TextModifier position reaches every glyph through sampled stops and keeps the runtime's
// spring-eased offset at a midpoint stop.
PAGX_TEST(PAGXSpringHtmlRegressionTest, ModifierSpringPositionSamplesGlyphStops) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="48" position="60,120"/>
      <TextModifier id="mod" position="0,-12">
        <RangeSelector id="sel" start="0" end="1" offset="0" unit="percentage" shape="rampUp"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="modSpring" duration="60" frameRate="60" loop="once">
        <Object target="mod">
          <Channel name="position.y" type="float">
            <Key time="0" value="-12" interpolation="spring" springBounce="0.5"
                 springModel="normalized-v1"/>
            <Key time="60" value="-36"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "mod", "position.y");
  ASSERT_NE(channel, nullptr);
  auto* selector = doc->findNode<pagx::RangeSelector>("sel");
  ASSERT_NE(selector, nullptr);
  const float positionAt30 =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 30.0, false, 60.0f);
  const float factor = pagx::ComputeRangeSelectorFactor(
      selector, 1, 2, 0.0f, 1.0f, 0.0f, selector->easeIn, selector->easeOut, selector->weight);
  const float expectedOffsetY = positionAt30 * factor;

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframeRuleOfTag(html, "id=\"mod_g1\"");
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GT(stops.size(), 10u) << rule;
  HtmlKeyframeStop stopAt50;
  ASSERT_TRUE(FindStopByPercent(rule, 50.0, &stopAt50)) << rule;
  double offsetX = 0.0;
  double offsetY = std::numeric_limits<double>::quiet_NaN();
  ASSERT_TRUE(GetTranslate(stopAt50.declarations, 1, &offsetX, &offsetY)) << stopAt50.declarations;
  EXPECT_NEAR(offsetY, expectedOffsetY, 0.05) << stopAt50.declarations;
}

// A spring blur filter exports sampled `filter` stops carrying the runtime's blur value.
PAGX_TEST(PAGXSpringHtmlRegressionTest, FilterSpringBlurSamplesStops) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="blurBox" x="60" y="60" width="140" height="100">
      <Polystar type="polygon" pointCount="6" outerRadius="50" position="70,50"/>
      <Fill color="#15803D"/>
      <BlurFilter id="soften" blurX="0" blurY="0"/>
    </Layer>
    <Animations>
      <Animation id="blurSpring" duration="60" frameRate="60" loop="once">
        <Object target="soften">
          <Channel name="blurX" type="float">
            <Key time="0" value="0" interpolation="spring" springBounce="0.5"
                 springModel="normalized-v1"/>
            <Key time="60" value="12"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "soften", "blurX");
  ASSERT_NE(channel, nullptr);
  const float expectedAt15 =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 15.0, false, 60.0f);
  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = FindRuleContaining(html, "blur(");
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GT(stops.size(), 10u) << rule;
  HtmlKeyframeStop stopAt25;
  ASSERT_TRUE(FindStopByPercent(rule, 25.0, &stopAt25)) << rule;
  auto blurCalls = FindCssFunctionCalls(stopAt25.declarations, "filter", "blur");
  ASSERT_FALSE(blurCalls.empty()) << stopAt25.declarations;
  ASSERT_FALSE(blurCalls[0].empty()) << stopAt25.declarations;
  EXPECT_NEAR(blurCalls[0][0], expectedAt15 * 0.5, 0.05) << stopAt25.declarations;
  HtmlKeyframeStop endStop;
  ASSERT_TRUE(FindStopByPercent(rule, 100.0, &endStop)) << rule;
  auto endBlurCalls = FindCssFunctionCalls(endStop.declarations, "filter", "blur");
  ASSERT_FALSE(endBlurCalls.empty()) << endStop.declarations;
  EXPECT_NEAR(endBlurCalls[0][0], 6.0, 0.05) << endStop.declarations;
}

// A spring stroke width paint channel exports sampled `stroke-width` stops matching the runtime.
PAGX_TEST(PAGXSpringHtmlRegressionTest, PaintSpringStrokeWidthSamplesStops) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Path id="paintPath" data="M 20 20 L 180 20 L 180 160 L 20 160 Z"/>
      <Fill color="#2563EB"/>
      <Stroke id="paintStroke" color="#BE123C" width="2"/>
    </Layer>
    <Animations>
      <Animation id="strokeSpring" duration="60" frameRate="60" loop="once">
        <Object target="paintStroke">
          <Channel name="width" type="float">
            <Key time="0" value="2" interpolation="spring" springBounce="0.5"
                 springModel="normalized-v1"/>
            <Key time="60" value="8"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "paintStroke", "width");
  ASSERT_NE(channel, nullptr);
  const float expectedAt15 =
      pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 15.0, false, 60.0f);
  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto rule = FindRuleContaining(html, "stroke-width");
  ASSERT_FALSE(rule.empty()) << html;
  const auto stops = ParseKeyframeStops(rule);
  EXPECT_GT(stops.size(), 10u) << rule;
  HtmlKeyframeStop stopAt25;
  ASSERT_TRUE(FindStopByPercent(rule, 25.0, &stopAt25)) << rule;
  const std::string declaration = FindCssDeclaration(stopAt25.declarations, "stroke-width");
  ASSERT_FALSE(declaration.empty()) << stopAt25.declarations;
  EXPECT_NEAR(ParseFirstNumber(declaration), expectedAt15, 0.05) << stopAt25.declarations;
  HtmlKeyframeStop endStop;
  ASSERT_TRUE(FindStopByPercent(rule, 100.0, &endStop)) << rule;
  const std::string endDeclaration = FindCssDeclaration(endStop.declarations, "stroke-width");
  ASSERT_FALSE(endDeclaration.empty()) << endStop.declarations;
  EXPECT_NEAR(ParseFirstNumber(endDeclaration), 8.0, 0.05) << endStop.declarations;
}

// An invalid spring declaration plays as clamped linear in the runtime, so the HTML rule must
// carry no spring samples or curve: the 50% stop matches the linear runtime value and the rule
// keeps only the key stops plus the rotation key that forces the per-stop route.
PAGX_TEST(PAGXSpringHtmlRegressionTest, InvalidSpringFallsBackToLinear) {
  const std::string variants[] = {R"(springBounce="1.5" springModel="normalized-v1")",
                                  R"(springModel="unknown-v9")"};
  for (const auto& attributes : variants) {
    auto doc = pagx::PAGXImporter::FromXML(BuildInvalidSpringXML(attributes));
    ASSERT_NE(doc, nullptr) << attributes;
    const auto* channel = FindFloatChannel(*doc, "badSpringBox", "x");
    ASSERT_NE(channel, nullptr) << attributes;
    ASSERT_FALSE(channel->keyframes.empty()) << attributes;
    EXPECT_FALSE(channel->keyframes.front().spring.isValid()) << attributes;
    const float expectedAt30 =
        pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 30.0, false, 60.0f);
    EXPECT_NEAR(expectedAt30, 50.0f, 1.0e-4f) << attributes;

    auto html = ConvertSpringDocToHTML(doc);
    ASSERT_FALSE(html.empty()) << attributes;
    EXPECT_EQ(html.find("spring easing sampled into linear stops"), std::string::npos) << html;
    auto rule = KeyframeRuleOfTag(html, "id=\"badSpringBox\"");
    ASSERT_FALSE(rule.empty()) << attributes << " " << html;
    const auto stops = ParseKeyframeStops(rule);
    EXPECT_EQ(stops.size(), 3u) << attributes << " " << rule;
    EXPECT_EQ(rule.find("animation-timing-function"), std::string::npos) << rule;
    EXPECT_EQ(rule.find("cubic-bezier"), std::string::npos) << rule;
    EXPECT_EQ(rule.find("linear("), std::string::npos) << rule;
    EXPECT_EQ(rule.find("steps("), std::string::npos) << rule;
    EXPECT_EQ(rule.find("spring"), std::string::npos) << rule;
    HtmlKeyframeStop stopAt50;
    ASSERT_TRUE(FindStopByPercent(rule, 50.0, &stopAt50)) << attributes << " " << rule;
    EXPECT_NEAR(StopTranslateX(stopAt50.declarations), expectedAt30, 0.05)
        << attributes << " " << stopAt50.declarations;
  }
}

// A pure translation with an invalid spring falls back to linear, so the registered scalar track
// stays available: its keys carry the plain linear endpoints with no timing function attached.
PAGX_TEST(PAGXSpringHtmlRegressionTest, InvalidSpringPureTranslationStaysLinearTrack) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="badTrackBox" width="100" height="100">
      <Rectangle width="100" height="100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="badTrack" duration="60" frameRate="60" loop="once">
        <Object target="badTrackBox">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="spring" springBounce="1.5"
                 springModel="normalized-v1"/>
            <Key time="60" value="100"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  const auto* channel = FindFloatChannel(*doc, "badTrackBox", "x");
  ASSERT_NE(channel, nullptr);
  ASSERT_FALSE(channel->keyframes.empty());
  EXPECT_FALSE(channel->keyframes.front().spring.isValid());
  EXPECT_NEAR(pagx::EvaluateKeyframeSequence<float>(channel->keyframes, 30.0, false, 60.0f), 50.0f,
              1.0e-4f);

  auto html = ConvertSpringDocToHTML(doc);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("spring easing sampled into linear stops"), std::string::npos) << html;
  EXPECT_NE(html.find("@property --pagx_badTrackBox_0-x"), std::string::npos) << html;
  auto rule = KeyframeRuleOfTag(html, "id=\"badTrackBox\"");
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_NE(rule.find("--pagx_badTrackBox_0-x: 0px"), std::string::npos) << rule;
  EXPECT_NE(rule.find("--pagx_badTrackBox_0-x: 100px"), std::string::npos) << rule;
  EXPECT_EQ(rule.find("animation-timing-function"), std::string::npos) << rule;
  EXPECT_EQ(rule.find("spring"), std::string::npos) << rule;
  EXPECT_EQ(ParseKeyframeStops(rule).size(), 2u) << rule;
}

}  // namespace pag
