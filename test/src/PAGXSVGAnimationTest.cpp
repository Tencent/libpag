/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//  http://www.apache.org/licenses/LICENSE-2.0
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/SVGExporter.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/runtime/BezierEasing.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "pagx/runtime/MatrixDecompose.h"
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGCoverageLedger.h"
#include "pagx/svg/SVGDocumentSceneRuntime.h"
#include "pagx/svg/SVGTrackCompiler.h"
#include "pagx/utils/ColorSpaceUtils.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/xml/XMLBuilder.h"
#include "tgfx/layers/vectors/Repeater.h"
#include "tgfx/layers/vectors/VectorGroup.h"
#include "utils/TestUtils.h"

namespace pag {
namespace {

template <typename T>
pagx::TypedChannel<T>* MakeTestChannel(pagx::PAGXDocument* document) {
  auto* channel = document->makeNode<pagx::TypedChannel<T>>();
  channel->name = "value";
  return channel;
}

float CompiledFloatAt(const pagx::SVGCompiledTrack& track, double frame) {
  for (const auto& event : track.events) {
    if (event.frame == frame) {
      return std::get<float>(event.value);
    }
  }
  for (const auto& segment : track.segments) {
    if (frame >= segment.startFrame && frame < segment.endFrame) {
      float start = std::get<float>(segment.startValue);
      if (segment.kind == pagx::SVGCompiledSegmentKind::Hold) {
        return start;
      }
      double progress = (frame - segment.startFrame) / (segment.endFrame - segment.startFrame);
      if (segment.kind == pagx::SVGCompiledSegmentKind::Bezier) {
        progress = pagx::SolveBezierEasing(segment.spline[0], segment.spline[1], segment.spline[2],
                                           segment.spline[3], progress);
      }
      return static_cast<float>(start + (std::get<float>(segment.endValue) - start) * progress);
    }
  }
  return std::get<float>(track.events.back().value);
}

double CompiledNumericAt(const pagx::SVGCompiledNumericTrack& track, double frame,
                         size_t component = 0) {
  for (const auto& segment : track.segments) {
    if (frame >= segment.startFrame && frame < segment.endFrame) {
      double progress = (frame - segment.startFrame) / (segment.endFrame - segment.startFrame);
      return segment.startValue[component] +
             (segment.endValue[component] - segment.startValue[component]) * progress;
    }
  }
  return track.finalValue[component];
}

bool SerializeNumbers(const std::vector<double>& values, std::string* result, void*) {
  *result = {};
  for (size_t i = 0; i < values.size(); ++i) {
    if (i > 0) {
      *result += " ";
    }
    char buffer[32] = {};
    snprintf(buffer, sizeof(buffer), "%.17g", values[i]);
    *result += buffer;
  }
  return true;
}

bool ParseNumbers(const std::string& value, std::vector<double>* result, void*) {
  result->clear();
  const char* cursor = value.c_str();
  while (*cursor != 0) {
    if (*cursor == ' ') {
      ++cursor;
      continue;
    }
    char* end = nullptr;
    double number = std::strtod(cursor, &end);
    if (end == cursor || !std::isfinite(number)) {
      return false;
    }
    result->push_back(number);
    cursor = end;
  }
  return true;
}

bool SerializeWrongNumbers(const std::vector<double>& values, std::string* result, void* context) {
  auto wrong = values;
  for (auto& value : wrong) {
    value += 1;
  }
  return SerializeNumbers(wrong, result, context);
}

struct SMILTestElement {
  std::string tag = {};
  std::string attributes = {};
};

std::string SMILAttribute(const SMILTestElement& element, const char* name) {
  auto prefix = std::string(name) + "=\"";
  auto start = element.attributes.find(prefix);
  if (start == std::string::npos) {
    return {};
  }
  start += prefix.size();
  auto end = element.attributes.find('"', start);
  return end == std::string::npos ? std::string() : element.attributes.substr(start, end - start);
}

std::vector<std::string> SMILSplit(const std::string& value, char separator) {
  std::vector<std::string> result;
  size_t start = 0;
  while (start <= value.size()) {
    auto end = value.find(separator, start);
    result.push_back(
        value.substr(start, end == std::string::npos ? value.size() - start : end - start));
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  return result;
}

const SMILTestElement* FindSMILClockById(const std::vector<SMILTestElement>& clocks,
                                         const std::string& id) {
  for (const auto& clock : clocks) {
    if (SMILAttribute(clock, "id") == id) {
      return &clock;
    }
  }
  return nullptr;
}

bool SMILHasCustomMetadata(const SMILTestElement& element) {
  return element.attributes.find("data-pagx") != std::string::npos;
}

std::vector<SMILTestElement> SMILElements(const std::string& xml) {
  std::vector<SMILTestElement> result;
  size_t cursor = 0;
  while ((cursor = xml.find('<', cursor)) != std::string::npos) {
    auto end = xml.find('>', cursor);
    if (end == std::string::npos) {
      break;
    }
    auto split = xml.find(' ', cursor);
    auto tag = xml.substr(cursor + 1, std::min(split, end) - cursor - 1);
    if (tag == "animate" || tag == "animateTransform" || tag == "set") {
      result.push_back({tag, xml.substr(cursor, end - cursor + 1)});
    }
    cursor = end + 1;
  }
  return result;
}

double SMILSeconds(const std::string& value) {
  return std::strtod(value.c_str(), nullptr);
}

double SMILBeginSeconds(const SMILTestElement& element,
                        const std::vector<SMILTestElement>& elements, double elapsedSeconds,
                        size_t depth) {
  if (depth > 16) {
    return INT64_MAX;
  }
  auto begin = SMILAttribute(element, "begin");
  auto first = SMILSplit(begin, ';').front();
  auto dot = first.find('.');
  double result = 0;
  if (dot != std::string::npos && first.find(".begin") != std::string::npos) {
    auto identity = first.substr(0, dot);
    bool found = false;
    for (const auto& clock : elements) {
      if (SMILAttribute(clock, "id") == identity) {
        result = SMILBeginSeconds(clock, elements, elapsedSeconds, depth + 1);
        found = true;
        break;
      }
    }
    if (!found) {
      return INT64_MAX;
    }
    auto plus = first.find('+', dot);
    if (plus != std::string::npos) {
      result += SMILSeconds(first.substr(plus + 1));
    }
  } else if (dot != std::string::npos && first.find(".end") != std::string::npos) {
    auto identity = first.substr(0, dot);
    bool found = false;
    for (const auto& clock : elements) {
      if (SMILAttribute(clock, "id") == identity) {
        result = SMILBeginSeconds(clock, elements, elapsedSeconds, depth + 1) +
                 SMILSeconds(SMILAttribute(clock, "dur"));
        found = true;
        break;
      }
    }
    if (!found) {
      return INT64_MAX;
    }
  } else if (!first.empty()) {
    result = SMILSeconds(first);
  }
  auto identity = SMILAttribute(element, "id");
  auto duration = SMILSeconds(SMILAttribute(element, "dur"));
  if (!identity.empty() && begin.find(identity + ".end") != std::string::npos && duration > 0 &&
      elapsedSeconds >= result) {
    result += std::floor((elapsedSeconds - result) / duration) * duration;
  }
  return result;
}

double SMILCubic(double first, double second, double parameter) {
  auto inverse = 1 - parameter;
  return 3 * inverse * inverse * parameter * first + 3 * inverse * parameter * parameter * second +
         parameter * parameter * parameter;
}

double SMILEasing(const std::string& value, double progress) {
  std::vector<double> controls;
  if (!ParseNumbers(value, &controls, nullptr) || controls.size() != 4) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  double low = 0;
  double high = 1;
  for (size_t i = 0; i < 64; ++i) {
    auto middle = low + (high - low) / 2;
    if (SMILCubic(controls[0], controls[2], middle) < progress) {
      low = middle;
    } else {
      high = middle;
    }
  }
  return SMILCubic(controls[1], controls[3], low + (high - low) / 2);
}

bool SMILValueAt(const SMILTestElement& element, const std::vector<SMILTestElement>& elements,
                 int64_t elapsedUs, std::string* value) {
  auto elapsedSeconds = static_cast<double>(elapsedUs) / 1000000;
  auto start = SMILBeginSeconds(element, elements, elapsedSeconds, 0);
  if (elapsedSeconds < start) {
    return false;
  }
  auto durationText = SMILAttribute(element, "dur");
  auto duration =
      durationText == "indefinite" || durationText.empty() ? INT64_MAX : SMILSeconds(durationText);
  auto relative = elapsedSeconds - start;
  if (duration <= 0) {
    return false;
  }
  bool repeating = SMILAttribute(element, "repeatCount") == "indefinite";
  auto endTime = start + duration;
  if (elapsedSeconds >= endTime && !repeating && SMILAttribute(element, "fill") != "freeze") {
    return false;
  }
  if (element.tag == "set") {
    *value = SMILAttribute(element, "to");
    return true;
  }
  auto valuesText = SMILAttribute(element, "values");
  auto values = SMILSplit(valuesText, ';');
  if (valuesText.empty()) {
    auto from = SMILAttribute(element, "from");
    auto to = SMILAttribute(element, "to");
    if (!from.empty() && !to.empty()) {
      values = {from, to};
    }
  }
  if (values.empty()) {
    return false;
  }
  double progress =
      duration == INT64_MAX
          ? 0
          : (repeating ? std::fmod(relative, duration)
                       : (elapsedSeconds >= endTime ? duration : std::min(relative, duration))) /
                duration;
  std::vector<double> times;
  auto timeValues = SMILSplit(SMILAttribute(element, "keyTimes"), ';');
  if (timeValues.size() == values.size()) {
    for (const auto& time : timeValues) {
      times.push_back(std::strtod(time.c_str(), nullptr));
    }
  } else {
    for (size_t i = 0; i < values.size(); ++i) {
      times.push_back(values.size() == 1 ? 0 : static_cast<double>(i) / (values.size() - 1));
    }
  }
  size_t index = 0;
  // Exact microsecond boundaries are compared in seconds, so absorb binary rounding at keyTimes.
  while (index + 1 < times.size() && progress + 1e-12 >= times[index + 1]) {
    ++index;
  }
  if (index + 1 >= values.size() || SMILAttribute(element, "calcMode") == "discrete" ||
      values[index] == values[index + 1]) {
    *value = values[index];
    return true;
  }
  std::vector<double> a;
  std::vector<double> b;
  if (!ParseNumbers(values[index], &a, nullptr) || !ParseNumbers(values[index + 1], &b, nullptr) ||
      a.size() != b.size()) {
    return false;
  }
  auto fraction = (progress - times[index]) / (times[index + 1] - times[index]);
  if (SMILAttribute(element, "calcMode") == "spline") {
    auto splines = SMILSplit(SMILAttribute(element, "keySplines"), ';');
    if (index >= splines.size()) {
      return false;
    }
    fraction = SMILEasing(splines[index], fraction);
  }
  for (size_t i = 0; i < a.size(); ++i) {
    a[i] += (b[i] - a[i]) * fraction;
  }
  return SerializeNumbers(a, value, nullptr);
}

pagx::Matrix ReconstructedTransformAt(const std::string& xml, int64_t elapsedUs,
                                      const pagx::Matrix& initial = {}) {
  auto elements = SMILElements(xml);
  pagx::Matrix result = initial;
  for (const auto& element : elements) {
    if (element.tag != "animateTransform") {
      continue;
    }
    std::string value;
    std::vector<double> components;
    if (!SMILValueAt(element, elements, elapsedUs, &value) ||
        !ParseNumbers(value, &components, nullptr) || components.empty()) {
      continue;
    }
    auto type = SMILAttribute(element, "type");
    pagx::Matrix operation;
    if (type == "translate") {
      operation =
          pagx::Matrix::Translate(static_cast<float>(components[0]),
                                  components.size() > 1 ? static_cast<float>(components[1]) : 0);
    } else if (type == "rotate") {
      operation = pagx::Matrix::Rotate(static_cast<float>(components[0]));
    } else if (type == "scale") {
      operation = pagx::Matrix::Scale(static_cast<float>(components[0]),
                                      components.size() > 1 ? static_cast<float>(components[1])
                                                            : static_cast<float>(components[0]));
    } else if (type == "skewX") {
      operation.c = static_cast<float>(std::tan(components[0] * 0.017453292519943295769));
    } else if (type == "skewY") {
      operation.b = static_cast<float>(std::tan(components[0] * 0.017453292519943295769));
    } else {
      continue;
    }
    result = SMILAttribute(element, "additive") == "sum" ? result * operation : operation;
  }
  return result;
}

std::string ReconstructedAttributeAt(const std::string& xml, const char* attribute,
                                     int64_t elapsedUs, const std::string& initial) {
  auto elements = SMILElements(xml);
  std::string result = initial;
  for (const auto& element : elements) {
    std::string value;
    if (SMILAttribute(element, "attributeName") == attribute &&
        SMILValueAt(element, elements, elapsedUs, &value)) {
      result = std::move(value);
    }
  }
  return result;
}

pagx::Animation* MakeSceneAnimation(pagx::PAGXDocument* document, const std::string& id,
                                    const std::string& target,
                                    const std::vector<pagx::Channel*>& channels,
                                    pagx::Frame duration = 10, float frameRate = 10) {
  auto* animation = document->makeNode<pagx::Animation>(id);
  animation->duration = duration;
  animation->frameRate = frameRate;
  auto* object = document->makeNode<pagx::AnimationObject>();
  object->target = target;
  object->channels = channels;
  animation->objects = {object};
  return animation;
}

pagx::Matrix RotationMatrix(float degrees) {
  pagx::DecomposedMatrix value = {};
  value.rotation = degrees * 0.017453292519943295769f;
  pagx::Matrix matrix = {};
  pagx::RecomposeAffine(value, &matrix.a, &matrix.b, &matrix.c, &matrix.d, &matrix.tx, &matrix.ty);
  return matrix;
}

pagx::TypedChannel<float>* MakeConstantTestChannel(pagx::PAGXDocument* document, const char* name,
                                                   float value, pagx::Frame duration) {
  auto* channel = MakeTestChannel<float>(document);
  channel->name = name;
  channel->keyframes = {{0, value, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {duration / 2, value, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {duration, value, pagx::KeyframeInterpolationType::Hold, {}, {}}};
  return channel;
}

void AttachLayerAnimation(pagx::PAGXDocument* document, pagx::Layer* layer,
                          const std::vector<pagx::Channel*>& channels) {
  auto* animation = MakeSceneAnimation(document, "move", layer->id, channels, 360, 60);
  animation->loop = pagx::LoopMode::Loop;
  document->layers = {layer};
  document->animations = {animation};
  document->applyLayout();
}

std::string ExportLayerTransformAnimates(pagx::PAGXDocument* document, const pagx::Layer* layer,
                                         std::string* failure) {
  pagx::SVGExportOptions options = {};
  options.animation.selection = pagx::SVGAnimationSelection::All;
  auto session = pagx::SVGDocumentSceneRuntime::Make(document, options);
  if (session == nullptr) {
    *failure = "SVG export session creation failed";
    return {};
  }
  pagx::SVGAnimationWriter writer(session->animationPlan());
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  if (!writer.WriteLayerTransformAnimates(output, layer) || writer.failed()) {
    *failure = writer.failureReason();
    return {};
  }
  output.closeElement();
  return output.release();
}

class QuadraticEvaluator : public pagx::SVGNumericTrackEvaluator {
 public:
  bool evaluate(double frame, std::vector<double>* values) const override {
    *values = {frame * frame};
    return true;
  }

  double residualBound(double start, double end, const std::vector<double>&,
                       const std::vector<double>&) const override {
    return std::nextafter((end - start) * (end - start) / 4,
                          std::numeric_limits<double>::infinity());
  }
};

std::vector<std::string> CollectRectElements(const std::string& svg) {
  std::vector<std::string> result = {};
  size_t pos = 0;
  while ((pos = svg.find("<rect", pos)) != std::string::npos) {
    auto openEnd = svg.find('>', pos);
    if (openEnd == std::string::npos) {
      break;
    }
    if (svg[openEnd - 1] == '/') {
      pos = openEnd + 1;
      continue;
    }
    auto close = svg.find("</rect>", openEnd);
    if (close == std::string::npos) {
      break;
    }
    result.push_back(svg.substr(pos, close - pos + 7));
    pos = close + 7;
  }
  return result;
}

std::vector<SMILTestElement> OpacityElements(const std::string& elementXml) {
  std::vector<SMILTestElement> result = {};
  for (const auto& element : SMILElements(elementXml)) {
    if (SMILAttribute(element, "attributeName") == "fill-opacity") {
      result.push_back(element);
    }
  }
  return result;
}

double OpacityValueInElement(const std::string& elementXml, int64_t elapsedUs) {
  auto elements = SMILElements(elementXml);
  std::string result = "1";
  for (const auto& element : elements) {
    if (SMILAttribute(element, "attributeName") != "fill-opacity") {
      continue;
    }
    std::string value;
    if (SMILValueAt(element, elements, elapsedUs, &value)) {
      result = value;
    }
  }
  return std::strtod(result.c_str(), nullptr);
}

}  // namespace

TEST(PAGXSVGAnimationTest, HoldLinearBezierHalfOpenEvents) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, 10, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {10, 20, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {20, 30, pagx::KeyframeInterpolationType::Bezier, {0, 0}, {}},
                        {30, 40, pagx::KeyframeInterpolationType::Linear, {}, {1, 1}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 30;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  ASSERT_EQ(track.segments.size(), 3u);
  EXPECT_EQ(track.segments[0].kind, pagx::SVGCompiledSegmentKind::Hold);
  EXPECT_FLOAT_EQ(CompiledFloatAt(track, std::nextafter(10.0, 0.0)), 10);
  EXPECT_FLOAT_EQ(CompiledFloatAt(track, 10), 20);
  EXPECT_FLOAT_EQ(CompiledFloatAt(track, 15), 25);
  EXPECT_FLOAT_EQ(CompiledFloatAt(track, 30), 40);
  EXPECT_EQ(track.events.size(), 4u);
}

TEST(PAGXSVGAnimationTest, BoundaryBezierIsPreciselyCropped) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{-30, 0, pagx::KeyframeInterpolationType::Bezier, {0, 0}, {}},
                        {90, 120, pagx::KeyframeInterpolationType::Linear, {}, {1, 0}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  ASSERT_EQ(track.segments.size(), 1u);
  EXPECT_EQ(track.segments.front().kind, pagx::SVGCompiledSegmentKind::Bezier);
  for (int frame = 0; frame <= 60; ++frame) {
    EXPECT_NEAR(CompiledFloatAt(track, frame), std::get<float>(channel->evaluateAt(frame)), 0.001);
  }
  EXPECT_NE(track.segments.front().spline[1], 0);
}

TEST(PAGXSVGAnimationTest, PausedAndOffsetUseContentClock) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 60, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  clock.playing = false;
  clock.evaluationOffset = -20;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  EXPECT_FLOAT_EQ(std::get<float>(track.initialValue), static_cast<float>(333333 * 60 / 1000000.0));
  EXPECT_DOUBLE_EQ(clock.contentFrame(40), 333333 * 60 / 1000000.0);
  clock.loop = pagx::LoopMode::Loop;
  clock.evaluationOffset = 10;
  EXPECT_DOUBLE_EQ(clock.contentFrame(0), 833334 * 60 / 1000000.0);
  clock.loop = pagx::LoopMode::PingPong;
  EXPECT_DOUBLE_EQ(clock.contentFrame(0), 166666 * 60 / 1000000.0);
}

TEST(PAGXSVGAnimationTest, OvershootHasContinuousResidualCertificates) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Bezier, {0, 2}, {}},
                        {60, 100, pagx::KeyframeInterpolationType::Linear, {}, {1, -1}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  budget.tolerance = 0.01;
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  ASSERT_EQ(track.segments.size(), 1u);
  EXPECT_EQ(track.segments.front().kind, pagx::SVGCompiledSegmentKind::Bezier);
  EXPECT_DOUBLE_EQ(track.segments.front().spline[0], 0);
  EXPECT_DOUBLE_EQ(track.segments.front().spline[1], 2);
  EXPECT_DOUBLE_EQ(track.segments.front().spline[2], 1);
  EXPECT_DOUBLE_EQ(track.segments.front().spline[3], -1);
  ASSERT_EQ(track.certificates.size(), 1u);
  EXPECT_LE(
      track.certificates.front().approximationError + track.certificates.front().quantizationError,
      budget.tolerance);
  EXPECT_DOUBLE_EQ(track.certificates.front().approximationError, 0);
  EXPECT_GT(track.certificates.front().quantizationError, 0);
  for (int frame = 0; frame <= 600; ++frame) {
    double position = frame / 10.0;
    auto expected = pagx::SVGTrackCompiler::Evaluate(channel, position);
    EXPECT_NEAR(CompiledFloatAt(track, position), std::get<float>(expected), 0.02);
  }
}

TEST(PAGXSVGAnimationTest, StationaryTimeDerivativeIsNotRejected) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Bezier, {1, 0}, {}},
                        {60, 10, pagx::KeyframeInterpolationType::Linear, {}, {0, 1}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  EXPECT_FALSE(budget.failed);
  EXPECT_NEAR(CompiledFloatAt(track, 30), 5, 0.001);
}

TEST(PAGXSVGAnimationTest, SmallSampleBudgetFailsInsteadOfDeletingBoundaries) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 1, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  budget.maxSamplesPerTrack = 1;
  pagx::SVGCompiledTrack track = {};
  EXPECT_FALSE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  EXPECT_TRUE(budget.failed);
  EXPECT_TRUE(track.segments.empty());
  budget = {};
  budget.maxSamplesPerTrack = 2;
  EXPECT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  EXPECT_EQ(budget.totalSamples, 2u);
}

TEST(PAGXSVGAnimationTest, ProofIncludesValueAndTimeQuantization) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 1, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  ASSERT_EQ(track.certificates.size(), 1u);
  EXPECT_GT(track.certificates[0].quantizationError, 0);
  budget = {};
  budget.tolerance = 0.000000001;
  budget.maxDepth = 2;
  EXPECT_FALSE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  EXPECT_TRUE(budget.failed);
}

TEST(PAGXSVGAnimationTest, DerivedTrackUsesContinuousBoundAndDepthBudget) {
  QuadraticEvaluator evaluator = {};
  pagx::SVGTrackClock clock = {};
  clock.duration = 10;
  pagx::SVGTrackBudget budget = {};
  budget.tolerance = 0.01;
  pagx::SVGCompiledNumericTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileLinear(evaluator, {}, clock, &budget, &track));
  ASSERT_GT(track.segments.size(), 8u);
  for (const auto& certificate : track.certificates) {
    EXPECT_LE(certificate.approximationError + certificate.quantizationError, budget.tolerance);
  }
  budget = {};
  budget.maxDepth = 1;
  EXPECT_FALSE(pagx::SVGTrackCompiler::CompileLinear(evaluator, {}, clock, &budget, &track));
  EXPECT_TRUE(budget.failed);
}

TEST(PAGXSVGAnimationTest, ColorAndEnumRemainTyped) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* color = MakeTestChannel<pagx::Color>(document.get());
  pagx::Color start = {1, 0, 0, 1};
  pagx::Color end = {0, 1, 0, 1};
  color->keyframes = {{0, start, pagx::KeyframeInterpolationType::Hold, {}, {}},
                      {60, end, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* enumeration = MakeTestChannel<int>(document.get());
  enumeration->keyframes = {{0, 1, pagx::KeyframeInterpolationType::Linear, {}, {}},
                            {60, 2, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(color, clock, &budget, &track));
  EXPECT_TRUE(std::holds_alternative<pagx::Color>(track.initialValue));
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(enumeration, clock, &budget, &track));
  EXPECT_TRUE(std::holds_alternative<int>(track.initialValue));
  EXPECT_EQ(track.segments.front().kind, pagx::SVGCompiledSegmentKind::Hold);
}

TEST(PAGXSVGAnimationTest, DisplayP3InitialValueIsConverted) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<pagx::Color>(document.get());
  pagx::Color source = {1, 0, 0, 1};
  source.colorSpace = pagx::ColorSpace::DisplayP3;
  channel->keyframes = {{0, source, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {60, source, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  auto value = std::get<pagx::Color>(track.initialValue);
  auto expected = pagx::ConvertColorSpace(source, pagx::ColorSpace::SRGB);
  EXPECT_EQ(value.colorSpace, pagx::ColorSpace::SRGB);
  EXPECT_FLOAT_EQ(value.red, expected.red);
  EXPECT_FLOAT_EQ(value.green, expected.green);
  EXPECT_FLOAT_EQ(value.blue, expected.blue);
}

TEST(PAGXSVGAnimationTest, MatrixCrossingPiMatchesRuntimeShortestArc) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<pagx::Matrix>(document.get());
  channel->keyframes = {
      {0, RotationMatrix(170), pagx::KeyframeInterpolationType::Linear, {}, {}},
      {60, RotationMatrix(-170), pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto midpoint = std::get<pagx::Matrix>(pagx::SVGTrackCompiler::Evaluate(channel, 30));
  EXPECT_NEAR(midpoint.a, -1, 0.001);
  EXPECT_NEAR(midpoint.b, 0, 0.001);
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  EXPECT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
}

TEST(PAGXSVGAnimationTest, FullTurnScalarWindingSurvivesOtherComponents) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* rotation = MakeTestChannel<float>(document.get());
  rotation->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                         {60, 720, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* scale = MakeTestChannel<float>(document.get());
  scale->keyframes = {{0, 1, pagx::KeyframeInterpolationType::Linear, {}, {}},
                      {60, 2, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(rotation, clock, &budget, &track));
  EXPECT_FLOAT_EQ(CompiledFloatAt(track, 30), 360);
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(scale, clock, &budget, &track));
  EXPECT_FLOAT_EQ(CompiledFloatAt(track, 30), 1.5);
}

TEST(PAGXSVGAnimationTest, RuntimeStationaryDerivativeKeepsParameterAccuracy) {
  double parameter = 0.501;
  double inverse = 1 - parameter;
  double time = 3 * inverse * inverse * parameter + parameter * parameter * parameter;
  double expected = 3 * inverse * parameter * parameter + parameter * parameter * parameter;
  EXPECT_NEAR(pagx::SolveBezierEasing(1, 0, 0, 1, time), expected, 0.000001);
}

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXSVGAnimationTest, WriterPreservesFullTurnWithTranslationAndScale) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>();
  auto* animation = document->makeNode<pagx::Animation>();
  animation->duration = 60;
  auto* rotation = MakeTestChannel<float>(document.get());
  rotation->name = "rotation.z";
  rotation->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                         {60, 720, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* translation = MakeTestChannel<float>(document.get());
  translation->name = "x";
  translation->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                            {60, 100, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* scale = MakeTestChannel<float>(document.get());
  scale->name = "scale.x";
  scale->keyframes = {{0, 1, pagx::KeyframeInterpolationType::Linear, {}, {}},
                      {60, 2, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGAnimationPlan plan = {};
  for (const auto* channel : {rotation, translation, scale}) {
    pagx::SVGAnimationBinding binding = {};
    binding.channel = channel;
    binding.animation = animation;
    plan._instanceBindings["root"][layer].push_back(binding);
  }
  pagx::SVGAnimationWriter writer(&plan);
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  ASSERT_TRUE(writer.WriteLayerTransformAnimates(output, layer));
  output.closeElement();
  auto xml = output.release();
  EXPECT_NE(xml.find("values=\"0;720\""), std::string::npos);
  EXPECT_NE(xml.find("values=\"0 0;100 0\""), std::string::npos);
  EXPECT_FALSE(writer.failed());
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXSVGAnimationTest, WriterMatrixShortestArcCrossingPi) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>();
  auto* animation = document->makeNode<pagx::Animation>();
  animation->duration = 60;
  auto* channel = MakeTestChannel<pagx::Matrix>(document.get());
  channel->name = "matrix";
  channel->keyframes = {
      {0, RotationMatrix(170), pagx::KeyframeInterpolationType::Linear, {}, {}},
      {60, RotationMatrix(-170), pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGAnimationPlan plan = {};
  pagx::SVGAnimationBinding binding = {};
  binding.channel = channel;
  binding.animation = animation;
  plan._instanceBindings["root"][layer].push_back(binding);
  pagx::SVGAnimationWriter writer(&plan);
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  ASSERT_TRUE(writer.WriteLayerTransformAnimates(output, layer));
  output.closeElement();
  auto xml = output.release();
  size_t cursor = 0;
  bool found = false;
  while ((cursor = xml.find("type=\"rotate\"", cursor)) != std::string::npos) {
    auto begin = xml.find("values=\"", cursor);
    ASSERT_NE(begin, std::string::npos);
    begin += 8;
    auto separator = xml.find(';', begin);
    ASSERT_NE(separator, std::string::npos);
    double a = std::strtod(xml.c_str() + begin, nullptr);
    double b = std::strtod(xml.c_str() + separator + 1, nullptr);
    if (a != b) {
      EXPECT_NEAR(b - a, 20, 0.001);
      found = true;
    }
    cursor += 13;
  }
  EXPECT_TRUE(found);
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXSVGAnimationTest, WriterPausedOffsetFreezesPoseUntilHostStarts) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>();
  auto* animation = document->makeNode<pagx::Animation>();
  animation->duration = 60;
  auto* channel = MakeTestChannel<float>(document.get());
  channel->name = "alpha";
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 1, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::AnimationTimeline timeline = {};
  timeline.playing = false;
  timeline.evaluationOffset = -30;
  pagx::SVGAnimationPlan plan = {};
  pagx::SVGAnimationBinding binding = {};
  binding.channel = channel;
  binding.animation = animation;
  binding.timeline = &timeline;
  binding.playing = false;
  binding.offsetUs = -500000;
  plan._instanceBindings["root"][layer].push_back(binding);
  pagx::SVGAnimationWriter writer(&plan);
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  ASSERT_TRUE(writer.WriteLayerOuterAnimates(output, layer));
  output.closeElement();
  auto xml = output.release();
  EXPECT_NE(xml.find("to=\"0.5\""), std::string::npos);
  // A paused track still applies its t=0 pose and simply never advances, so it starts at 0s
  // instead of being gated behind an indefinite begin.
  EXPECT_NE(xml.find("begin=\"0s\""), std::string::npos);
  EXPECT_EQ(xml.find("begin=\"indefinite\""), std::string::npos);
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXSVGAnimationTest, WriterSmallBudgetPropagatesFailure) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>();
  auto* animation = document->makeNode<pagx::Animation>();
  animation->duration = 60;
  auto* channel = MakeTestChannel<float>(document.get());
  channel->name = "alpha";
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 1, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGAnimationPlan plan = {};
  pagx::SVGAnimationBinding binding = {};
  binding.channel = channel;
  binding.animation = animation;
  plan._instanceBindings["root"][layer].push_back(binding);
  pagx::SVGAnimationWriter writer(&plan, nullptr, 1);
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  EXPECT_FALSE(writer.WriteLayerOuterAnimates(output, layer));
  EXPECT_TRUE(writer.failed());
  EXPECT_FALSE(writer.failureReason().empty());
}
#endif

TEST(PAGXSVGAnimationTest, EmptySingleAndDuplicateKeysCompileWithoutDroppingEvents) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  EXPECT_FLOAT_EQ(std::get<float>(track.initialValue), 0);
  EXPECT_FLOAT_EQ(CompiledFloatAt(track, 20), 0);
  channel->keyframes = {{20, 30, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  EXPECT_FLOAT_EQ(CompiledFloatAt(track, 0), 30);
  EXPECT_FLOAT_EQ(CompiledFloatAt(track, 50), 30);
  channel->keyframes = {{-10, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {10, 100, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {10, 200, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 300, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  EXPECT_FLOAT_EQ(std::get<float>(track.initialValue), 50);
  EXPECT_FLOAT_EQ(CompiledFloatAt(track, 10), 200);
  EXPECT_FLOAT_EQ(CompiledFloatAt(track, 35), 250);
  ASSERT_GT(track.events.size(), 1u);
  EXPECT_NEAR(std::get<float>(track.events[1].leftValue), 100, 0.001);
}

TEST(PAGXSVGAnimationTest, ClockUsesCheckedRuntimeMicroseconds) {
  pagx::SVGTrackClock clock = {};
  clock.duration = 1;
  clock.loop = pagx::LoopMode::Loop;
  int64_t duration = 0;
  int64_t offset = 0;
  ASSERT_TRUE(clock.resolve(&duration, &offset));
  EXPECT_EQ(duration, 16666);
  EXPECT_NEAR(clock.endFrame(), 0.99996, 0.000001);
  double frame = 1;
  ASSERT_TRUE(clock.contentFrameAtUs(duration, &frame));
  EXPECT_DOUBLE_EQ(frame, 0);
  clock.evaluationOffset = std::numeric_limits<pagx::Frame>::max();
  EXPECT_FALSE(clock.resolve(&duration, &offset));
}

TEST(PAGXSVGAnimationTest, ExpressionProofCoversSinCosPowerAndProducts) {
  pagx::SVGExpressionEvaluator expression = {};
  auto time = expression.Time();
  auto duration = expression.Constant(60);
  auto phase = expression.Binary(pagx::SVGExpressionOperator::Divide, time, duration);
  auto sine = expression.Unary(pagx::SVGExpressionOperator::Sin, phase);
  auto cosine = expression.Unary(pagx::SVGExpressionOperator::Cos, phase);
  auto base = expression.Constant(2);
  auto power = expression.Binary(pagx::SVGExpressionOperator::PositivePower, base, phase);
  auto result = expression.Binary(pagx::SVGExpressionOperator::Multiply, sine, power);
  expression.Outputs({result, cosine});
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  budget.tolerance = 0.01;
  pagx::SVGCompiledNumericTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileLinear(expression, expression.channels(), clock,
                                                    &budget, &track));
  for (int i = 0; i <= 600; ++i) {
    double frame = i / 10.0;
    std::vector<double> expected;
    ASSERT_TRUE(expression.evaluate(frame, &expected));
    EXPECT_NEAR(CompiledNumericAt(track, frame, 0), expected[0], budget.tolerance);
    EXPECT_NEAR(CompiledNumericAt(track, frame, 1), expected[1], budget.tolerance);
  }
  for (const auto& certificate : track.certificates) {
    EXPECT_LE(certificate.approximationError + certificate.quantizationError, budget.tolerance);
  }
}

TEST(PAGXSVGAnimationTest, ExpressionBranchesAndStationaryBezierUseIntervalProof) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, -1, pagx::KeyframeInterpolationType::Bezier, {1, 0}, {}},
                        {60, 1, pagx::KeyframeInterpolationType::Linear, {}, {0, 1}}};
  pagx::SVGExpressionEvaluator expression = {};
  auto value = expression.Keyframe(channel);
  auto absolute = expression.Unary(pagx::SVGExpressionOperator::Abs, value);
  auto clamped = expression.Unary(pagx::SVGExpressionOperator::Clamp, absolute, 0, 0.5);
  auto limit = expression.Constant(0.25);
  auto minimum = expression.Binary(pagx::SVGExpressionOperator::Min, clamped, limit);
  auto maximum = expression.Binary(pagx::SVGExpressionOperator::Max, minimum, value);
  expression.Outputs({maximum});
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  budget.tolerance = 0.01;
  pagx::SVGCompiledNumericTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileLinear(expression, expression.channels(), clock,
                                                    &budget, &track));
  for (int i = 0; i <= 600; ++i) {
    double frame = i / 10.0;
    std::vector<double> expected;
    ASSERT_TRUE(expression.evaluate(frame, &expected));
    EXPECT_NEAR(CompiledNumericAt(track, frame), expected[0], budget.tolerance);
  }
}

TEST(PAGXSVGAnimationTest, ExpressionInvalidPowerAndDivisorFailWithSharedBudget) {
  pagx::SVGExpressionEvaluator expression = {};
  auto negative = expression.Constant(-1);
  auto exponent = expression.Constant(0.5);
  auto result = expression.Binary(pagx::SVGExpressionOperator::PositivePower, negative, exponent);
  expression.Outputs({result});
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  budget.shared = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  pagx::SVGCompiledNumericTrack track = {};
  EXPECT_FALSE(pagx::SVGTrackCompiler::CompileLinear(expression, {}, clock, &budget, &track));
  EXPECT_TRUE(budget.shared->failed());
  expression = {};
  auto one = expression.Constant(1);
  auto zero = expression.Constant(0);
  result = expression.Binary(pagx::SVGExpressionOperator::Divide, one, zero);
  expression.Outputs({result});
  budget = {};
  EXPECT_FALSE(pagx::SVGTrackCompiler::CompileLinear(expression, {}, clock, &budget, &track));
  EXPECT_TRUE(budget.failed);
}

TEST(PAGXSVGAnimationTest, WrongSerializedEndpointsCannotUseZeroSecondDerivativeProof) {
  pagx::SVGExpressionEvaluator expression = {};
  auto time = expression.Time();
  expression.Outputs({time});
  EXPECT_GE(expression.residualBound(0, 1, {10}, {10}), 9);
}

TEST(PAGXSVGAnimationTest, WritersShareTheTotalSampleQuota) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 1, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGBudget limits = {};
  limits.maxTotalSamples = 3;
  auto shared = std::make_shared<pagx::SVGExportBudget>(limits);
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget first = {};
  first.shared = shared;
  pagx::SVGTrackBudget second = {};
  second.shared = shared;
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &first, &track));
  EXPECT_FALSE(pagx::SVGTrackCompiler::Compile(channel, clock, &second, &track));
  EXPECT_TRUE(shared->failed());
}

TEST(PAGXSVGAnimationTest, CompiledTrackTargetsClosedLeafByHref) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {30, 1, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 0, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  pagx::SVGAnimationWriter writer(nullptr);
  pagx::XMLBuilder output;
  output.openElement("svg").closeElementStart();
  output.openElement("rect").addAttribute("id", "leaf").closeElementSelfClosing();
  ASSERT_TRUE(writer.WriteCompiledTrack(output, track, "opacity", "leaf"));
  output.closeElement();
  auto xml = output.release();
  EXPECT_NE(xml.find("href=\"#leaf\""), std::string::npos);
  EXPECT_NE(xml.find("<set"), std::string::npos);
  EXPECT_NE(xml.find("<animate"), std::string::npos);
}

TEST(PAGXSVGAnimationTest, NumericCompiledTrackUsesActualTopologySerializer) {
  pagx::SVGExpressionEvaluator expression = {};
  expression.Outputs({expression.Time(), expression.Constant(0)});
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledNumericTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileLinear(expression, {}, clock, &budget, &track));
  pagx::SVGAnimationWriter writer(nullptr);
  pagx::XMLBuilder output;
  output.openElement("svg").closeElementStart();
  ASSERT_TRUE(writer.WriteCompiledNumericTrack(output, track, "transform", "leaf", SerializeNumbers,
                                               ParseNumbers, nullptr, "translate"));
  output.closeElement();
  auto xml = output.release();
  EXPECT_NE(xml.find("href=\"#leaf\""), std::string::npos);
  EXPECT_NE(xml.find("type=\"translate\""), std::string::npos);
  EXPECT_NEAR(CompiledNumericAt(track, 30, 0), 30, 0.001);
}

TEST(PAGXSVGAnimationTest, NumericSerializerReconstructionRejectsCorruptedValues) {
  pagx::SVGExpressionEvaluator expression = {};
  expression.Outputs({expression.Time()});
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledNumericTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileLinear(expression, {}, clock, &budget, &track));
  pagx::SVGAnimationWriter writer(nullptr);
  pagx::XMLBuilder output;
  output.openElement("svg").closeElementStart();
  EXPECT_FALSE(writer.WriteCompiledNumericTrack(output, track, "x", "leaf", SerializeWrongNumbers,
                                                ParseNumbers, nullptr));
  EXPECT_TRUE(writer.failed());
}

TEST(PAGXSVGAnimationTest, AuthorEnumUsesSharedRuntimeConverter) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>();
  auto* channel = MakeTestChannel<std::string>(document.get());
  channel->name = "blendMode";
  channel->keyframes = {{0, "normal", pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {60, "screen", pagx::KeyframeInterpolationType::Hold, {}, {}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileForTarget(layer, channel, clock, &budget, &track));
  EXPECT_TRUE(std::holds_alternative<int>(track.initialValue));
  EXPECT_EQ(std::get<int>(track.initialValue), static_cast<int>(pagx::BlendMode::Normal));
  EXPECT_EQ(std::get<int>(track.events.back().value), static_cast<int>(pagx::BlendMode::Screen));
  channel->keyframes.back().value = "invalid";
  EXPECT_FALSE(pagx::SVGTrackCompiler::CompileForTarget(layer, channel, clock, &budget, &track));
  EXPECT_TRUE(budget.failed);
}

TEST(PAGXSVGAnimationTest, RuntimeFloatDifferenceUsesDoubleBeforeInterpolation) {
  float maximum = std::numeric_limits<float>::max();
  EXPECT_FLOAT_EQ(pagx::LerpKeyframeValue<float>(-maximum, maximum, 0.5), 0);
}

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXSVGAnimationTest, PolystarPointCountIsCheckedBeforeSampling) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* star = document->makeNode<pagx::Polystar>();
  star->pointCount = std::numeric_limits<float>::max();
  auto* animation = document->makeNode<pagx::Animation>();
  animation->duration = 60;
  auto* channel = MakeTestChannel<float>(document.get());
  channel->name = "outerRoundness";
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 1, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGAnimationPlan plan = {};
  pagx::SVGAnimationBinding binding = {};
  binding.channel = channel;
  binding.animation = animation;
  plan._instanceBindings["root"][star].push_back(binding);
  pagx::SVGAnimationWriter writer(&plan);
  pagx::XMLBuilder output;
  output.openElement("path").closeElementStart();
  EXPECT_FALSE(writer.WritePolystarDataAnimates(output, star));
  EXPECT_TRUE(writer.failed());
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXSVGAnimationTest, ThreeGroupAlphaFactorsRecoverFromZeroWithoutRatio) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* animation = document->makeNode<pagx::Animation>();
  animation->duration = 60;
  pagx::SVGAnimationPlan plan = {};
  std::vector<pagx::SVGGroupTransformStep> steps;
  for (int i = 0; i < 3; ++i) {
    auto* group = document->makeNode<pagx::Group>();
    group->alpha = 0;
    auto* channel = MakeTestChannel<float>(document.get());
    channel->name = "alpha";
    channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                          {60, 1, pagx::KeyframeInterpolationType::Linear, {}, {}}};
    pagx::SVGAnimationBinding binding = {};
    binding.channel = channel;
    binding.animation = animation;
    plan._instanceBindings["root"][group].push_back(binding);
    steps.push_back({group, {}});
  }
  pagx::SVGAnimationWriter writer(&plan);
  pagx::XMLBuilder output;
  output.openElement("path").closeElementStart();
  ASSERT_TRUE(
      writer.WriteElementOpacityAnimates(output, steps.data(), steps.size(), 1, "fill-opacity"));
  output.closeElement();
  auto xml = output.release();
  EXPECT_NE(xml.find("attributeName=\"fill-opacity\""), std::string::npos);
  auto valuesPos = xml.find("values=\"");
  ASSERT_NE(valuesPos, std::string::npos) << xml;
  valuesPos += 8;
  auto valuesEnd = xml.find('"', valuesPos);
  ASSERT_NE(valuesEnd, std::string::npos) << xml;
  auto values = xml.substr(valuesPos, valuesEnd - valuesPos);
  // The three zero-alphas multiply up to the full value at the end of the track.
  ASSERT_GE(values.size(), 2u) << xml;
  EXPECT_EQ(values.compare(values.size() - 2, 2, ";1"), 0) << xml;
  EXPECT_FALSE(writer.failed());
}
#endif

TEST(PAGXSVGAnimationTest, RepeatingGatesUseRestartedClockWithoutUnsupportedRepeatEvent) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {30, 1, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 0, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  clock.loop = pagx::LoopMode::Loop;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  pagx::SVGAnimationWriter writer(nullptr);
  pagx::XMLBuilder output;
  output.openElement("svg").closeElementStart();
  ASSERT_TRUE(writer.WriteCompiledTrack(output, track, "opacity", "leaf"));
  output.closeElement();
  auto xml = output.release();
  EXPECT_NE(xml.find("begin=\"0s;pagx_clock_6c656166_0.end\""), std::string::npos);
  EXPECT_NE(xml.find("begin=\"pagx_clock_6c656166_0.begin+0.5s\""), std::string::npos);
  EXPECT_EQ(xml.find(".repeat"), std::string::npos);
  EXPECT_EQ(xml.find("begin=\"pagx_clock_6c656166_0.end\""), std::string::npos);
}

TEST(PAGXSVGAnimationTest, CroppedBezierKeepsExactAuthoredGateBoundaries) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{-17, 0, pagx::KeyframeInterpolationType::Bezier, {0, 0}, {}},
                        {101, 100, pagx::KeyframeInterpolationType::Linear, {}, {1, 0}}};
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track));
  EXPECT_DOUBLE_EQ(track.segments.front().startFrame, 0);
  EXPECT_DOUBLE_EQ(track.segments.back().endFrame, clock.endFrame());
  pagx::SVGAnimationWriter writer(nullptr);
  pagx::XMLBuilder output;
  output.openElement("svg").closeElementStart();
  EXPECT_TRUE(writer.WriteCompiledTrack(output, track, "x", "leaf"));
}

TEST(PAGXSVGAnimationTest, NumericTrackRetainsBothSidesOfAnActualJump) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {30, 1, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 2, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGExpressionEvaluator expression = {};
  auto source = expression.Keyframe(channel);
  auto multiplier = expression.Constant(2);
  expression.Outputs(
      {expression.Binary(pagx::SVGExpressionOperator::Multiply, source, multiplier)});
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledNumericTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileLinear(expression, expression.channels(), clock,
                                                    &budget, &track));
  ASSERT_EQ(track.events.size(), 3u);
  EXPECT_DOUBLE_EQ(track.events[1].leftValue[0], 0);
  EXPECT_DOUBLE_EQ(track.events[1].value[0], 2);
}

TEST(PAGXSVGAnimationTest, MismatchedCertificateIntervalIsRejectedBeforeEmission) {
  pagx::SVGExpressionEvaluator expression = {};
  expression.Outputs({expression.Time()});
  pagx::SVGTrackClock clock = {};
  clock.duration = 60;
  pagx::SVGTrackBudget budget = {};
  pagx::SVGCompiledNumericTrack track = {};
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileLinear(expression, {}, clock, &budget, &track));
  track.certificates.front().endFrame = 30;
  pagx::SVGAnimationWriter writer(nullptr);
  pagx::XMLBuilder output;
  output.openElement("svg").closeElementStart();
  EXPECT_FALSE(writer.WriteCompiledNumericTrack(output, track, "x", "leaf", SerializeNumbers,
                                                ParseNumbers, nullptr));
  EXPECT_TRUE(writer.failed());
}

// Source root selection ignores ordinary Layer timelines; only mounted slots carry nested clocks.
// Admission retains real generated pose channels and rejects channels without a runtime writer.
TEST(PAGXSVGAnimationTest, PlanBuildBindsSupportedRootChannelAndRejectsUnsupported) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  document->layers.push_back(layer);

  auto timeline = std::make_unique<pagx::AnimationTimeline>();
  timeline->animationId = "anim";
  timeline->evaluationOffset = 12;
  timeline->playing = false;
  layer->timelines.push_back(std::move(timeline));

  auto* animation = document->makeNode<pagx::Animation>("anim");
  animation->duration = 60;
  animation->frameRate = 60;
  document->animations.push_back(animation);

  auto* object = document->makeNode<pagx::AnimationObject>();
  object->target = "layer";
  animation->objects.push_back(object);

  auto* channel = MakeTestChannel<float>(document.get());
  channel->name = "alpha";
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 1, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  object->channels.push_back(channel);

  document->applyLayout();

  auto plan = pagx::SVGAnimationPlan::Build(document.get(), nullptr);
  ASSERT_NE(plan, nullptr);
  EXPECT_FALSE(plan->rejected());
  auto* bindings = plan->BindingsFor(layer);
  ASSERT_NE(bindings, nullptr);
  ASSERT_EQ(bindings->size(), 1u);
  EXPECT_EQ(bindings->front().channel, channel);
  EXPECT_EQ(bindings->front().animation, animation);
  EXPECT_EQ(bindings->front().instancePath, "root");
  EXPECT_EQ(bindings->front().offsetUs, 0);
  EXPECT_EQ(bindings->front().timeline, nullptr);
  EXPECT_TRUE(bindings->front().playing);
  EXPECT_NE(plan->Find(layer, "alpha"), nullptr);

  channel->name = "rotation.x";
  auto generated = pagx::SVGAnimationPlan::Build(document.get(), nullptr);
  ASSERT_NE(generated, nullptr);
  EXPECT_FALSE(generated->rejected());
  pagx::SVGAnimationWriter writer(generated.get());
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  EXPECT_TRUE(writer.WriteLayerTransformAnimates(output, layer));
  EXPECT_FALSE(writer.failed());
  channel->name = "unregistered";
  auto rejected = pagx::SVGAnimationPlan::Build(document.get(), nullptr);
  ASSERT_NE(rejected, nullptr);
  EXPECT_TRUE(rejected->rejected());
  EXPECT_EQ(rejected->BindingsFor(layer), nullptr);
}

TEST(PAGXSVGAnimationTest, VisibilityOffsetAndPingPongMatchActualIntegerClock) {
  const pagx::LoopMode modes[] = {pagx::LoopMode::Once, pagx::LoopMode::Loop,
                                  pagx::LoopMode::PingPong};
  const int offsets[] = {-4, 4};
  const int64_t times[] = {0,       1,       299999,  300000,  300001,  699999,  700000,
                           700001,  999999,  1000000, 1000001, 1999999, 2000000, 2000001,
                           2999999, 3000000, 3000001, 3999999, 4000000, 4000001};
  for (auto mode : modes) {
    for (auto offset : offsets) {
      for (bool playing : {false, true}) {
        auto document = pagx::PAGXDocument::Make(100, 100);
        auto* layer = document->makeNode<pagx::Layer>("layer");
        auto* visible = MakeTestChannel<bool>(document.get());
        visible->name = "visible";
        visible->keyframes = {{0, true, pagx::KeyframeInterpolationType::Hold, {}, {}},
                              {3, false, pagx::KeyframeInterpolationType::Hold, {}, {}},
                              {7, true, pagx::KeyframeInterpolationType::Hold, {}, {}},
                              {10, false, pagx::KeyframeInterpolationType::Hold, {}, {}}};
        auto* animation = MakeSceneAnimation(document.get(), "visibility", "layer", {visible});
        animation->loop = mode;
        auto timeline = std::make_unique<pagx::AnimationTimeline>();
        timeline->animationId = animation->id;
        timeline->evaluationOffset = offset;
        timeline->playing = playing;
        auto* composition = document->makeNode<pagx::Composition>("composition");
        composition->layers = {layer};
        composition->animations = {animation};
        auto* slot = document->makeNode<pagx::Layer>("slot");
        slot->composition = composition;
        slot->timelines.push_back(std::move(timeline));
        document->layers = {slot};
        const auto instancePath = std::string("root/layer[0]/composition");
        document->applyLayout();
        auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
        ASSERT_NE(session, nullptr);
        auto initial = session->PrepareFrame(0);
        ASSERT_NE(initial, nullptr);
        auto initialValue = initial->LookupLayer(instancePath, layer)->runtimeLayer->visible()
                                ? "visible"
                                : "hidden";
        pagx::SVGAnimationWriter writer(session->animationPlan());
        writer.BeginInstance(instancePath);
        pagx::XMLBuilder output;
        output.openElement("g").closeElementStart();
        ASSERT_TRUE(writer.WriteLayerOuterAnimates(output, layer));
        output.closeElement();
        auto xml = output.release();
        for (auto elapsedUs : times) {
          auto frame = session->PrepareFrame(elapsedUs);
          ASSERT_NE(frame, nullptr);
          auto expected = frame->LookupLayer(instancePath, layer)->runtimeLayer->visible()
                              ? "visible"
                              : "hidden";
          EXPECT_EQ(ReconstructedAttributeAt(xml, "visibility", elapsedUs, initialValue), expected)
              << xml << " at " << elapsedUs << " offset " << offset;
        }
        EXPECT_FALSE(writer.failed());
      }
    }
  }
}

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXSVGAnimationTest, RepeaterMaximumUsesSignedRightBezierHandle) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* repeater = document->makeNode<pagx::Repeater>();
  repeater->copies = 1;
  auto* channel = MakeTestChannel<float>(document.get());
  channel->name = "copies";
  auto* animation = document->makeNode<pagx::Animation>();
  animation->duration = 100;
  pagx::SVGAnimationPlan plan;
  pagx::SVGAnimationBinding binding;
  binding.animation = animation;
  binding.channel = channel;
  plan._instanceBindings["root"][repeater] = {binding};
  channel->keyframes = {{0, 2, pagx::KeyframeInterpolationType::Bezier, {0, 0}, {0, 0}},
                        {100, 4, pagx::KeyframeInterpolationType::Linear, {}, {1, 5}}};
  EXPECT_GE(plan.MaxRepeaterCopies("root", repeater), 12);
  channel->keyframes = {{0, 6, pagx::KeyframeInterpolationType::Bezier, {0, 0}, {0, 0}},
                        {100, 2, pagx::KeyframeInterpolationType::Linear, {}, {1, -3}}};
  auto maximum = plan.MaxRepeaterCopies("root", repeater);
  EXPECT_GE(maximum, 18);
  for (int64_t time = 0; time <= 1000000; time += 1000) {
    EXPECT_LE(std::get<float>(channel->evaluateAt(time, 100)), maximum);
  }
}
#endif

TEST(PAGXSVGAnimationTest, StaticPositiveBaseAndDynamicOffsetHavePowerCertificate) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* offset = MakeTestChannel<float>(document.get());
  offset->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                       {10, 2, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* animation = MakeSceneAnimation(document.get(), "offset", "repeater", {offset});
  pagx::SVGAnimationBinding binding;
  binding.animation = animation;
  binding.channel = offset;
  pagx::SVGExpressionEvaluator expression;
  auto power = expression.Binary(pagx::SVGExpressionOperator::PositivePower, expression.Constant(2),
                                 expression.Keyframe(binding));
  expression.Outputs({power});
  EXPECT_GT(expression.residualBound(0, 1000000, {1}, {4}), 0.1);
  pagx::SVGTrackBudget budget;
  budget.tolerance = 0.01;
  pagx::SVGCompiledNumericTrack track;
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileExpression(expression, &budget, &track))
      << budget.failureReason;
  EXPECT_GT(track.segments.size(), 2u);
  for (const auto& certificate : track.certificates) {
    EXPECT_LE(certificate.approximationError + certificate.quantizationError, budget.tolerance);
  }
  for (int64_t time = 0; time <= 1000000; time += 1000) {
    auto exponent = std::get<float>(offset->evaluateAt(time, 10));
    EXPECT_NEAR(CompiledNumericAt(track, static_cast<double>(time)), std::pow(2, exponent),
                budget.tolerance);
  }
}

TEST(PAGXSVGAnimationTest, DocumentExpressionRetainsFinitePrefixAndLoopTail) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* x = MakeTestChannel<float>(document.get());
  x->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                  {20, 2, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* y = MakeTestChannel<float>(document.get());
  y->keyframes = {{0, 1, pagx::KeyframeInterpolationType::Linear, {}, {}},
                  {6, 3, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* finite = MakeSceneAnimation(document.get(), "finite", "layer", {x}, 20, 20);
  auto* loop = MakeSceneAnimation(document.get(), "loop", "layer", {y}, 6, 12);
  loop->loop = pagx::LoopMode::Loop;
  pagx::SVGAnimationBinding a;
  a.channel = x;
  a.animation = finite;
  a.offsetUs = 250000;
  pagx::SVGAnimationBinding b;
  b.channel = y;
  b.animation = loop;
  b.offsetUs = -250000;
  pagx::SVGExpressionEvaluator expression;
  expression.Outputs({expression.Binary(pagx::SVGExpressionOperator::Multiply,
                                        expression.Keyframe(a), expression.Keyframe(b))});
  pagx::SVGTrackBudget budget;
  pagx::SVGCompiledNumericTrack track;
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileExpression(expression, &budget, &track))
      << budget.failureReason;
  EXPECT_EQ(track.clock.duration, 1750000);
  EXPECT_EQ(track.clock.repeatStartUs, 1250000);
  pagx::SVGAnimationWriter writer(nullptr);
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  ASSERT_TRUE(writer.WriteCompiledNumericTrack(output, track, "x", "leaf", SerializeNumbers,
                                               ParseNumbers, nullptr));
  output.closeElement();
  auto xml = output.release();
  EXPECT_NE(xml.find("_prefix"), std::string::npos);
  EXPECT_NE(xml.find("_tail"), std::string::npos);
  const int64_t times[] = {0,       250000,  500000,  749999,  750000,  1000000, 1249999, 1250000,
                           1499999, 1500000, 1749999, 1750000, 2000000, 2250000, 2500000};
  for (auto time : times) {
    std::vector<double> expected;
    ASSERT_TRUE(expression.evaluate(static_cast<double>(time), &expected));
    auto actual = ReconstructedAttributeAt(xml, "x", time, "0");
    EXPECT_NEAR(std::strtod(actual.c_str(), nullptr), expected[0], budget.tolerance) << time << xml;
  }
}

TEST(PAGXSVGAnimationTest, OrderedMatrixComponentsAndAnchorsReconstructPreparedPose) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  layer->anchor = {5, 10};
  auto* matrix = MakeTestChannel<pagx::Matrix>(document.get());
  matrix->name = "matrix";
  matrix->keyframes = {
      {0,
       pagx::Matrix::Translate(10, 20) * RotationMatrix(20) * pagx::Matrix::Scale(2, 3),
       pagx::KeyframeInterpolationType::Linear,
       {},
       {}},
      {10,
       pagx::Matrix::Translate(30, 40) * RotationMatrix(40) * pagx::Matrix::Scale(3, 4),
       pagx::KeyframeInterpolationType::Linear,
       {},
       {}}};
  auto* x = MakeTestChannel<float>(document.get());
  x->name = "x";
  x->keyframes = {{0, 10, pagx::KeyframeInterpolationType::Linear, {}, {}},
                  {20, 40, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* scale = MakeTestChannel<float>(document.get());
  scale->name = "scale.y";
  scale->keyframes = {{0, 2, pagx::KeyframeInterpolationType::Linear, {}, {}},
                      {20, 5, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* skew = MakeTestChannel<float>(document.get());
  skew->name = "skew.y";
  skew->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                     {20, 20, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* anchor = MakeTestChannel<float>(document.get());
  anchor->name = "anchor.x";
  anchor->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                       {10, 20, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  document->layers = {layer};
  document->animations = {
      MakeSceneAnimation(document.get(), "matrix", "layer", {matrix}),
      MakeSceneAnimation(document.get(), "components", "layer", {x, scale, skew}, 20, 10),
      MakeSceneAnimation(document.get(), "anchor", "layer", {anchor}, 10, 20)};
  document->applyLayout();
  pagx::SVGExportOptions options;
  options.animation.selection = pagx::SVGAnimationSelection::All;
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  ASSERT_FALSE(session->animationPlan()->rejected());
  pagx::SVGAnimationWriter writer(session->animationPlan());
  writer.SetTransformExtent(1000);
  auto initial = writer.LayerTransformBaseMatrix(layer);
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  ASSERT_TRUE(writer.WriteLayerTransformAnimates(output, layer)) << writer.failureReason();
  output.closeElement();
  auto xml = output.release();
  const int64_t times[] = {0,      1,       125000,  249999,  250000,  499999, 500000,
                           999999, 1000000, 1500000, 1999999, 2000000, 2000001};
  const pagx::Point points[] = {{0, 0}, {20, 20}, {-20, 20}, {1000, 1000}};
  for (auto elapsedUs : times) {
    auto frame = session->PrepareFrame(elapsedUs);
    ASSERT_NE(frame, nullptr);
    const auto* snapshot = frame->LookupLayer("root", layer);
    ASSERT_NE(snapshot, nullptr);
    auto actual = ReconstructedTransformAt(xml, elapsedUs, initial);
    auto expectedMatrix = snapshot->runtimeLayer->matrix3D();
    auto w = expectedMatrix.getRowColumn(3, 3);
    for (const auto& point : points) {
      auto mapped = actual.mapPoint(point);
      auto expectedX =
          (expectedMatrix.getRowColumn(0, 0) * point.x +
           expectedMatrix.getRowColumn(0, 1) * point.y + expectedMatrix.getRowColumn(0, 3)) /
          w;
      auto expectedY =
          (expectedMatrix.getRowColumn(1, 0) * point.x +
           expectedMatrix.getRowColumn(1, 1) * point.y + expectedMatrix.getRowColumn(1, 3)) /
          w;
      EXPECT_NEAR(mapped.x, expectedX, 0.25) << elapsedUs << xml;
      EXPECT_NEAR(mapped.y, expectedY, 0.25) << elapsedUs << xml;
    }
  }
  EXPECT_EQ(layer->anchor.x, 5);
  EXPECT_FALSE(writer.failed());
}

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXSVGAnimationTest, MatrixAndAnchorFromDistinctAnimationsShareEquivalentClock) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>();
  auto* matrix = MakeTestChannel<pagx::Matrix>(document.get());
  matrix->name = "matrix";
  matrix->keyframes = {
      {0, pagx::Matrix::Scale(2, 2), pagx::KeyframeInterpolationType::Linear, {}, {}},
      {10, pagx::Matrix::Scale(4, 4), pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* anchor = MakeTestChannel<float>(document.get());
  anchor->name = "anchor.x";
  anchor->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                       {10, 10, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* first = MakeSceneAnimation(document.get(), "matrix", "layer", {matrix});
  auto* second = MakeSceneAnimation(document.get(), "anchor", "layer", {anchor});
  pagx::SVGAnimationBinding a;
  a.animation = first;
  a.channel = matrix;
  pagx::SVGAnimationBinding b;
  b.animation = second;
  b.channel = anchor;
  pagx::SVGAnimationPlan plan;
  plan._instanceBindings["root"][layer] = {a, b};
  pagx::SVGAnimationWriter writer(&plan);
  writer.SetTransformExtent(100);
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  ASSERT_TRUE(writer.WriteLayerTransformAnimates(output, layer)) << writer.failureReason();
  output.closeElement();
  auto actual = ReconstructedTransformAt(output.release(), 500000);
  EXPECT_NEAR(actual.a, 3, 0.001);
  EXPECT_NEAR(actual.tx, -10, 0.001);
  EXPECT_FALSE(writer.failed());
}
#endif

TEST(PAGXSVGAnimationTest, AffineMatrix3DWithHomogeneousScaleIsGeneratedNotFieldRejected) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  layer->anchor = {3, 4};
  auto* matrix = MakeTestChannel<pagx::Matrix3D>(document.get());
  matrix->name = "matrix3D";
  pagx::Matrix3D first;
  for (auto& value : first.values) {
    value *= 2;
  }
  first.setRowColumn(0, 3, 10);
  first.setRowColumn(1, 3, 20);
  auto last = first;
  last.setRowColumn(0, 3, 30);
  last.setRowColumn(1, 3, 40);
  matrix->keyframes = {{0, first, pagx::KeyframeInterpolationType::Linear, {}, {}},
                       {10, last, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  document->layers = {layer};
  document->animations = {MakeSceneAnimation(document.get(), "affine", "layer", {matrix})};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  pagx::SVGAnimationWriter writer(session->animationPlan());
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  ASSERT_TRUE(writer.WriteLayerTransformAnimates(output, layer)) << writer.failureReason();
  output.closeElement();
  auto xml = output.release();
  for (int64_t time : {0LL, 1LL, 250000LL, 999999LL, 1000000LL, 1000001LL}) {
    auto frame = session->PrepareFrame(time);
    ASSERT_NE(frame, nullptr);
    const auto expected = frame->LookupLayer("root", layer)->runtimeLayer->matrix3D();
    auto actual = ReconstructedTransformAt(xml, time);
    EXPECT_NEAR(actual.tx, expected.getRowColumn(0, 3) / expected.getRowColumn(3, 3), 0.25)
        << time << xml;
    EXPECT_NEAR(actual.ty, expected.getRowColumn(1, 3) / expected.getRowColumn(3, 3), 0.25)
        << time << xml;
  }
  auto descriptor = pagx::DescribeSVGChannel(pagx::NodeType::Layer, "matrix3D");
  EXPECT_EQ(descriptor.capability, pagx::SVGCapabilityClass::Generated);
  EXPECT_TRUE(
      pagx::HasCondition(descriptor.conditions, pagx::SVGChannelCondition::AffineProjection));
}

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXSVGAnimationTest, ActiveNoiseFailsAtActualWriterDescriptor) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* noise = document->makeNode<pagx::NoiseFilter>();
  noise->density = 1;
  auto* size = MakeTestChannel<float>(document.get());
  size->name = "size";
  size->keyframes = {{0, 2, pagx::KeyframeInterpolationType::Linear, {}, {}},
                     {10, 4, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* animation = MakeSceneAnimation(document.get(), "noise", "noise", {size});
  pagx::SVGAnimationBinding binding;
  binding.animation = animation;
  binding.channel = size;
  pagx::SVGAnimationPlan plan;
  plan._instanceBindings["root"][noise] = {binding};
  pagx::SVGAnimationWriter writer(&plan);
  pagx::XMLBuilder output;
  EXPECT_FALSE(writer.WriteNoiseSizeAnimates(output, noise));
  EXPECT_TRUE(writer.failed());
  EXPECT_TRUE(output.release().empty());
  auto descriptor = pagx::DescribeSVGChannel(pagx::NodeType::NoiseFilter, "size");
  EXPECT_EQ(descriptor.capability, pagx::SVGCapabilityClass::Baked);
  EXPECT_EQ(descriptor.consumer, pagx::SVGChannelConsumer::Filter);
}
#endif

TEST(PAGXSVGAnimationTest, WrappedOperationChainRebuildsPreparedDocumentGeometry) {
  auto document = pagx::PAGXDocument::Make(400, 400);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* group = document->makeNode<pagx::Group>("group");
  group->position = {10, 15};
  group->anchor = {5, 0};
  group->scale = {2, 1};
  group->skew = 20;
  group->skewAxis = 30;
  auto* rectangle = document->makeNode<pagx::Rectangle>();
  rectangle->size = {20, 20};
  auto* color = document->makeNode<pagx::SolidColor>();
  color->color = {1, 0, 0, 1};
  auto* fill = document->makeNode<pagx::Fill>();
  fill->color = color;
  group->elements = {rectangle, fill};
  layer->contents = {group};
  auto parent =
      pagx::Matrix::Translate(30, 10) * pagx::Matrix::Rotate(30) * pagx::Matrix::Scale(4, 2);
  layer->matrix = parent;
  auto* rotation = MakeTestChannel<float>(document.get());
  rotation->name = "rotation";
  rotation->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Bezier, {0.3f, 0}, {}},
                         {10, 270, pagx::KeyframeInterpolationType::Linear, {}, {0.7f, 1}}};
  document->layers = {layer};
  document->animations = {MakeSceneAnimation(document.get(), "rotation", "group", {rotation})};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  pagx::SVGAnimationWriter writer(session->animationPlan());
  writer.SetTransformExtent(100);
  auto flattened = parent * pagx::BuildGroupMatrix(group);
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  ASSERT_TRUE(writer.WriteWrapTransformAnimates(output, group, parent, flattened))
      << writer.failureReason();
  output.closeElement();
  auto xml = output.release();
  const pagx::Point points[] = {{0, 0}, {10, 10}, {-10, 10}, {100, 100}};
  const int64_t times[] = {0, 1, 125000, 250000, 500000, 750000, 999999, 1000000};
  for (auto time : times) {
    auto frame = session->PrepareFrame(time);
    ASSERT_NE(frame, nullptr);
    const auto* snapshot = frame->LookupLayer("root", layer);
    ASSERT_NE(snapshot, nullptr);
    auto runtimeGroup = frame->instances.front()->actors.binding.get<tgfx::VectorGroup>(group);
    ASSERT_NE(runtimeGroup, nullptr);
    auto wrapper = ReconstructedTransformAt(xml, time);
    auto groupMatrix = runtimeGroup->getMatrix();
    for (const auto& point : points) {
      auto actual = wrapper.mapPoint(flattened.mapPoint(point));
      auto geometry = groupMatrix.mapXY(point.x, point.y);
      auto expected = parent.mapPoint({geometry.x, geometry.y});
      EXPECT_NEAR(actual.x, expected.x, 0.25) << time << xml;
      EXPECT_NEAR(actual.y, expected.y, 0.25) << time << xml;
    }
  }
  EXPECT_EQ(group->rotation, 0);
  EXPECT_FALSE(writer.failed());
}

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXSVGAnimationTest, NonReachableReverseKeyDoesNotOwnExtraClockTick) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>();
  auto* visible = MakeTestChannel<bool>(document.get());
  visible->name = "visible";
  visible->keyframes = {{0, true, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {1, false, pagx::KeyframeInterpolationType::Hold, {}, {}}};
  auto* animation = MakeSceneAnimation(document.get(), "visibility", "layer", {visible}, 2, 60);
  animation->loop = pagx::LoopMode::PingPong;
  pagx::SVGAnimationBinding binding;
  binding.channel = visible;
  binding.animation = animation;
  pagx::SVGAnimationPlan plan;
  plan._instanceBindings["root"][layer] = {binding};
  pagx::SVGAnimationWriter writer(&plan);
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  ASSERT_TRUE(writer.WriteLayerOuterAnimates(output, layer));
  output.closeElement();
  auto xml = output.release();
  auto clock = pagx::SVGTrackCompiler::Clock(binding);
  const int64_t times[] = {16665, 16666, 16667, 33332, 33333, 33334, 49998,
                           49999, 50000, 50001, 66665, 66666, 66667};
  for (auto time : times) {
    double frame = 0;
    ASSERT_TRUE(clock.contentFrameAtUs(time, &frame));
    auto expected =
        std::get<bool>(pagx::SVGTrackCompiler::Evaluate(visible, frame)) ? "visible" : "hidden";
    EXPECT_EQ(ReconstructedAttributeAt(xml, "visibility", time, "visible"), expected)
        << time << xml;
  }
}
#endif

TEST(PAGXSVGAnimationTest, DiagonalSourceShortcutAndIllegalNativeHandleRetainProvedOutput) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Bezier, {-1, -1}, {}},
                        {60, 100, pagx::KeyframeInterpolationType::Linear, {}, {2, 2}}};
  pagx::SVGTrackClock clock;
  clock.duration = 60;
  pagx::SVGTrackBudget budget;
  pagx::SVGCompiledTrack track;
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track))
      << budget.failureReason;
  for (int frame = 0; frame <= 60; ++frame) {
    EXPECT_NEAR(CompiledFloatAt(track, frame), std::get<float>(channel->evaluateAt(frame)),
                budget.tolerance);
  }
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Bezier, {1.05f, 0}, {}},
                        {60, 100, pagx::KeyframeInterpolationType::Linear, {}, {0.99f, 1}}};
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track))
      << budget.failureReason;
  for (int64_t time = 0; time <= 1000000; time += 1000) {
    auto frame = static_cast<double>(time) * clock.frameRate / 1000000;
    EXPECT_NEAR(CompiledFloatAt(track, frame),
                std::get<float>(channel->evaluateAt(time, clock.frameRate)), budget.tolerance);
  }
}

TEST(PAGXSVGAnimationTest, CompiledMetricsUseActualOutputToleranceWithoutScalarDowngrade) {
  QuadraticEvaluator evaluator;
  pagx::SVGTrackClock clock;
  clock.duration = 1;
  clock.frameRate = 1;
  pagx::SVGTrackBudget budget;
  budget.tolerance = 0.25;
  pagx::SVGCompiledNumericTrack track;
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileLinear(evaluator, {}, clock, &budget, &track));
  track.metric = pagx::SVGErrorMetric::Position;
  pagx::SVGAnimationWriter writer(nullptr);
  pagx::XMLBuilder output;
  ASSERT_TRUE(writer.WriteCompiledNumericTrack(output, track, "x", "leaf", SerializeNumbers,
                                               ParseNumbers, nullptr));
  auto xml = output.release();
  EXPECT_FALSE(xml.empty());
  track.metric = pagx::SVGErrorMetric::Scalar;
  pagx::SVGAnimationWriter scalarWriter(nullptr);
  pagx::XMLBuilder rejected;
  EXPECT_FALSE(scalarWriter.WriteCompiledNumericTrack(rejected, track, "x", "leaf",
                                                      SerializeNumbers, ParseNumbers, nullptr));
  EXPECT_TRUE(scalarWriter.failed());
}

TEST(PAGXSVGAnimationTest, CopyAlphaSupremumAndCeilEventsMatchActualPrepare) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* rectangle = document->makeNode<pagx::Rectangle>();
  rectangle->size = {20, 20};
  auto* color = document->makeNode<pagx::SolidColor>();
  color->color = {1, 0, 0, 1};
  auto* fill = document->makeNode<pagx::Fill>();
  fill->color = color;
  auto* repeater = document->makeNode<pagx::Repeater>("repeater");
  repeater->copies = 3;
  repeater->startAlpha = 1;
  repeater->endAlpha = 0;
  layer->contents = {rectangle, fill, repeater};
  auto* copies = MakeTestChannel<float>(document.get());
  copies->name = "copies";
  copies->keyframes = {{0, 3, pagx::KeyframeInterpolationType::Bezier, {0.3f, 4}, {}},
                       {100, 4, pagx::KeyframeInterpolationType::Linear, {}, {0.7f, -3}}};
  auto* offset = MakeTestChannel<float>(document.get());
  offset->name = "offset";
  offset->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                       {50, 1, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  document->layers = {layer};
  document->animations = {
      MakeSceneAnimation(document.get(), "copies", "repeater", {copies}, 100, 100),
      MakeSceneAnimation(document.get(), "offset", "repeater", {offset}, 50, 100)};
  document->applyLayout();
  pagx::SVGExportOptions options;
  options.animation.selection = pagx::SVGAnimationSelection::All;
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  pagx::SVGAnimationWriter writer(session->animationPlan());
  pagx::SVGExpressionEvaluator expression;
  size_t alpha = 0;
  ASSERT_TRUE(writer.BuildRepeaterAlphaExpression(repeater, 2, &expression, &alpha));
  expression.Outputs({alpha});
  expression.setErrorMetric(pagx::SVGErrorMetric::Alpha);
  pagx::SVGTrackBudget budget;
  budget.tolerance = 1.0 / 255;
  pagx::SVGCompiledNumericTrack track;
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileExpression(expression, &budget, &track))
      << budget.failureReason;
  auto previousCount = std::ceil(std::get<float>(copies->evaluateAt(0)));
  size_t crossings = 0;
  for (int64_t time = 1000; time <= 1000000; time += 1000) {
    auto count = std::ceil(std::get<float>(copies->evaluateAt(time, 100)));
    if (count != previousCount) {
      int64_t low = time - 1000;
      int64_t high = time;
      while (high - low > 1) {
        auto middle = low + (high - low) / 2;
        if (std::ceil(std::get<float>(copies->evaluateAt(middle, 100))) == previousCount) {
          low = middle;
        } else {
          high = middle;
        }
      }
      bool found = false;
      for (const auto& event : track.events) {
        found = found || event.frame == static_cast<double>(high);
      }
      EXPECT_TRUE(found) << "missing actual ceil event at " << high;
      ++crossings;
    }
    previousCount = count;
  }
  EXPECT_GT(crossings, 2u);
  for (int64_t time = 0; time <= 1000000; time += 10000) {
    auto frame = session->PrepareFrame(time);
    ASSERT_NE(frame, nullptr);
    auto runtime = frame->instances.front()->actors.binding.get<tgfx::Repeater>(repeater);
    ASSERT_NE(runtime, nullptr);
    auto count = std::ceil(runtime->copies());
    auto progress = 2.0f + runtime->offset();
    auto expected =
        runtime->startAlpha() + (runtime->endAlpha() - runtime->startAlpha()) * (progress / count);
    if (count == 3) {
      expected *= runtime->copies() - 2;
    }
    EXPECT_NEAR(CompiledNumericAt(track, static_cast<double>(time)), expected, budget.tolerance)
        << time;
    ASSERT_NE(frame->LookupLayer("root", layer), nullptr);
  }
}

TEST(PAGXSVGAnimationTest, ImageRefCompilationKeepsFiniteAuthorDictionaryAndClock) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* pattern = document->makeNode<pagx::ImagePattern>();
  auto* channel = MakeTestChannel<pagx::ImageRef>(document.get());
  channel->name = "image";
  channel->keyframes = {{0, {"first"}, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {10, {"last"}, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  pagx::SVGTrackClock clock;
  clock.duration = 10;
  clock.frameRate = 10;
  clock.loop = pagx::LoopMode::PingPong;
  clock.hasResolvedOffset = true;
  clock.resolvedOffsetUs = -250000;
  pagx::SVGTrackBudget budget;
  pagx::SVGCompiledTrack track;
  ASSERT_TRUE(pagx::SVGTrackCompiler::CompileForTarget(pattern, channel, clock, &budget, &track))
      << budget.failureReason;
  ASSERT_TRUE(std::holds_alternative<pagx::ImageRef>(track.initialValue));
  EXPECT_EQ(std::get<pagx::ImageRef>(track.initialValue).id, "first");
  EXPECT_EQ(std::get<pagx::ImageRef>(track.events.back().value).id, "last");
  EXPECT_EQ(track.clock.resolvedOffsetUs, -250000);
  auto descriptor = pagx::DescribeSVGChannel(pagx::NodeType::ImagePattern, "image");
  EXPECT_EQ(descriptor.authorType, pagx::ChannelValueType::ImageRef);
  EXPECT_EQ(descriptor.runtimeType, pagx::ChannelValueType::PAGImage);
  EXPECT_EQ(descriptor.consumer, pagx::SVGChannelConsumer::ImageDictionary);
  EXPECT_TRUE(
      pagx::HasCondition(descriptor.conditions, pagx::SVGChannelCondition::FiniteDictionary));
  std::string reason;
  EXPECT_TRUE(pagx::ValidateSVGChannelOutput(descriptor, pagx::SVGChannelConsumer::ImageDictionary,
                                             pagx::SVGChannelRepresentation::SampledData,
                                             pagx::ChannelValueType::ImageRef, &reason));
  EXPECT_FALSE(pagx::ValidateSVGChannelOutput(descriptor, pagx::SVGChannelConsumer::ImageDictionary,
                                              pagx::SVGChannelRepresentation::Attribute,
                                              pagx::ChannelValueType::Float, &reason));
}

TEST(PAGXSVGAnimationTest, FirstContentTickMatchesSourceDoubleFrameThreshold) {
  pagx::SVGTrackClock clock;
  clock.duration = 2;
  clock.frameRate = 60;
  int64_t tick = 0;
  ASSERT_TRUE(clock.firstUsAtFrame(1, &tick));
  EXPECT_EQ(tick, 16667);
  EXPECT_LT(static_cast<double>(tick - 1) * clock.frameRate / 1000000, 1);
  EXPECT_GE(static_cast<double>(tick) * clock.frameRate / 1000000, 1);
  clock.frameRate = 24;
  ASSERT_TRUE(clock.firstUsAtFrame(1, &tick));
  EXPECT_EQ(tick, 41667);
  clock.frameRate = 10000000;
  ASSERT_TRUE(clock.firstUsAtFrame(5, &tick));
  EXPECT_EQ(tick, 1);
  EXPECT_GE(static_cast<double>(tick) * clock.frameRate / 1000000, 5);
}

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXSVGAnimationTest, ActualWriterRejectsInvalidPrimitivePayloadInEveryPolicy) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* rectangle = document->makeNode<pagx::Rectangle>();
  auto* channel = MakeTestChannel<bool>(document.get());
  channel->name = "size.width";
  channel->keyframes = {{0, false, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {10, true, pagx::KeyframeInterpolationType::Hold, {}, {}}};
  auto* animation = MakeSceneAnimation(document.get(), "width", "rectangle", {channel});
  pagx::SVGAnimationBinding binding;
  binding.animation = animation;
  binding.channel = channel;
  pagx::SVGAnimationPlan plan;
  plan._instanceBindings["root"][rectangle] = {binding};
  for (bool strict : {false, true}) {
    pagx::SVGAnimationWriter writer(&plan);
    writer.SetStrictPolicy(strict);
    pagx::XMLBuilder output;
    EXPECT_FALSE(writer.WriteShapeGeometryAnimates(output, rectangle, nullptr));
    EXPECT_TRUE(writer.failed());
    EXPECT_TRUE(output.release().empty());
  }
}

TEST(PAGXSVGAnimationTest, WriterFastPathSingleGeometryKeepsSourceSplineKeys) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* rectangle = document->makeNode<pagx::Rectangle>();
  rectangle->position = {100, 80};
  rectangle->size = {100, 40};
  auto* layer = document->makeNode<pagx::Layer>("layer");
  layer->contents = {rectangle};
  document->layers = {layer};
  document->applyLayout();
  auto* width = MakeTestChannel<float>(document.get());
  width->name = "size.width";
  width->keyframes = {{0, 100, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0}, {}},
                      {30, 120, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0}, {0.2f, 1}},
                      {60, 100, pagx::KeyframeInterpolationType::Linear, {}, {0.2f, 1}}};
  auto* animation = MakeSceneAnimation(document.get(), "width", "rect", {width}, 60, 60);
  pagx::SVGAnimationBinding binding;
  binding.animation = animation;
  binding.channel = width;
  pagx::SVGAnimationPlan plan;
  plan._instanceBindings["root"][rectangle] = {binding};
  pagx::SVGAnimationWriter writer(&plan);
  pagx::XMLBuilder output;
  output.openElement("rect").closeElementStart();
  ASSERT_TRUE(writer.WriteShapeGeometryAnimates(output, rectangle, nullptr))
      << writer.failureReason();
  output.closeElement();
  auto xml = output.release();
  auto elements = SMILElements(xml);
  ASSERT_EQ(elements.size(), 2u) << xml;
  const SMILTestElement* widthElement = nullptr;
  const SMILTestElement* xElement = nullptr;
  for (const auto& element : elements) {
    if (SMILAttribute(element, "attributeName") == "width") {
      widthElement = &element;
    } else if (SMILAttribute(element, "attributeName") == "x") {
      xElement = &element;
    }
  }
  ASSERT_NE(widthElement, nullptr) << xml;
  ASSERT_NE(xElement, nullptr) << xml;
  EXPECT_EQ(SMILAttribute(*widthElement, "values"), "100;120;100");
  EXPECT_EQ(SMILAttribute(*widthElement, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SMILAttribute(*widthElement, "calcMode"), "spline");
  EXPECT_EQ(SMILAttribute(*widthElement, "keySplines"), "0.4 0 0.2 1;0.4 0 0.2 1");
  EXPECT_EQ(SMILAttribute(*xElement, "values"), "50;40;50");
  EXPECT_EQ(SMILAttribute(*xElement, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SMILAttribute(*xElement, "calcMode"), "spline");
  EXPECT_EQ(SMILAttribute(*xElement, "keySplines"), "0.4 0 0.2 1;0.4 0 0.2 1");
}
#endif

TEST(PAGXSVGAnimationTest, DiscreteBoundariesAndLeftValuesUseActualContentTicks) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<bool>(document.get());
  channel->keyframes = {{0, true, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {1, false, pagx::KeyframeInterpolationType::Hold, {}, {}}};
  pagx::SVGTrackClock clock;
  clock.duration = 2;
  clock.frameRate = 60;
  pagx::SVGTrackBudget budget;
  pagx::SVGCompiledTrack track;
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track))
      << budget.failureReason;
  ASSERT_GT(track.events.size(), 1u);
  EXPECT_DOUBLE_EQ(track.events[1].frame, 16667 * 60.0 / 1000000);
  EXPECT_FALSE(std::get<bool>(track.events[1].value));
  EXPECT_TRUE(std::get<bool>(track.events[1].leftValue));
}

TEST(PAGXSVGAnimationTest,
     EffectiveExpressionIgnoresOverwrittenClockButKeepsDeclaredEnclosureInputs) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  channel->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {100, 1, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* animation = MakeSceneAnimation(document.get(), "earlier", "layer", {channel}, 100, 1);
  animation->loop = pagx::LoopMode::Loop;
  pagx::SVGAnimationBinding binding;
  binding.animation = animation;
  binding.channel = channel;
  pagx::SVGExpressionEvaluator expression;
  expression.Keyframe(binding);
  expression.Outputs({expression.Constant(1)});
  EXPECT_TRUE(expression.channels().empty());
  pagx::SVGTrackBudget budget;
  pagx::SVGTrackClock clock;
  std::vector<double> frames;
  ASSERT_TRUE(expression.resolveClock(&budget, &clock, &frames));
  EXPECT_EQ(clock.duration, 1);
  expression.DependOn(binding);
  ASSERT_TRUE(expression.resolveClock(&budget, &clock, &frames));
  EXPECT_EQ(clock.duration, 100000000);
  EXPECT_EQ(clock.loop, pagx::LoopMode::Loop);
  EXPECT_EQ(expression.channels().size(), 1u);
}

TEST(PAGXSVGAnimationTest, PausedTrackDoesNotSpendBudgetOnUnreachableFutureKeys) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<float>(document.get());
  for (int frame = 0; frame <= 100; ++frame) {
    channel->keyframes.push_back(
        {frame, static_cast<float>(frame), pagx::KeyframeInterpolationType::Hold, {}, {}});
  }
  pagx::SVGTrackClock clock;
  clock.duration = 100;
  clock.frameRate = 100;
  clock.playing = false;
  clock.hasResolvedOffset = true;
  clock.resolvedOffsetUs = -500000;
  pagx::SVGTrackBudget budget;
  budget.maxSamplesPerTrack = 2;
  pagx::SVGCompiledTrack track;
  ASSERT_TRUE(pagx::SVGTrackCompiler::Compile(channel, clock, &budget, &track))
      << budget.failureReason;
  ASSERT_EQ(track.segments.size(), 1u);
  EXPECT_EQ(track.segments.front().kind, pagx::SVGCompiledSegmentKind::Hold);
  EXPECT_FLOAT_EQ(std::get<float>(track.initialValue), 50);
  EXPECT_EQ(budget.totalSamples, 2u);
}

TEST(PAGXSVGAnimationTest, LayerContextKeepsAnimationOnOnlyActualBindingCopy) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* x = MakeTestChannel<float>(document.get());
  x->name = "x";
  x->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Linear, {}, {}},
                  {10, 100, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  document->layers = {layer, layer};
  document->animations = {MakeSceneAnimation(document.get(), "move", "layer", {x})};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(500000);
  ASSERT_NE(frame, nullptr);
  ASSERT_EQ(frame->layers.size(), 2u);
  ASSERT_FALSE(frame->layers[0].isBindingTarget);
  ASSERT_TRUE(frame->layers[1].isBindingTarget);
  pagx::SVGAnimationWriter writer(session->animationPlan());
  pagx::SVGDocumentLayerContext firstContext = {};
  firstContext.source = frame->layers[0].source;
  firstContext.instancePath = frame->layers[0].instancePath;
  firstContext.layerPath = frame->layers[0].layerPath;
  firstContext.isBindingTarget = frame->layers[0].isBindingTarget;
  writer.SetLayerContext(&firstContext);
  EXPECT_FALSE(writer.HasTransformAnimation(layer));
  EXPECT_EQ(writer.FindBinding(layer, "x"), nullptr);
  EXPECT_EQ(writer.LayerTransformBaseMatrix(layer).tx, 0);
  pagx::XMLBuilder first;
  EXPECT_FALSE(writer.WriteLayerTransformAnimates(first, layer));
  EXPECT_TRUE(first.release().empty());
  pagx::SVGDocumentLayerContext secondContext = {};
  secondContext.source = frame->layers[1].source;
  secondContext.instancePath = frame->layers[1].instancePath;
  secondContext.layerPath = frame->layers[1].layerPath;
  secondContext.isBindingTarget = frame->layers[1].isBindingTarget;
  writer.SetLayerContext(&secondContext);
  EXPECT_TRUE(writer.HasTransformAnimation(layer));
  EXPECT_NE(writer.FindBinding(layer, "x"), nullptr);
  pagx::XMLBuilder second;
  EXPECT_TRUE(writer.WriteLayerTransformAnimates(second, layer)) << writer.failureReason();
  auto xml = second.release();
  EXPECT_NEAR(ReconstructedTransformAt(xml, 500000).tx, 50, 0.25);
  EXPECT_FALSE(writer.failed());
}

TEST(PAGXSVGAnimationTest, ReachableSourceFramesExcludeUnplayedAndSkippedImageStates) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* channel = MakeTestChannel<pagx::ImageRef>(document.get());
  channel->keyframes = {{0, {"first"}, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {10, {"last"}, pagx::KeyframeInterpolationType::Hold, {}, {}}};
  pagx::SVGTrackClock clock;
  clock.duration = 10;
  clock.frameRate = 10;
  clock.loop = pagx::LoopMode::Loop;
  std::vector<double> frames;
  ASSERT_TRUE(pagx::SVGTrackCompiler::CollectReachableFrames(channel, clock, &frames));
  for (auto frame : frames) {
    EXPECT_EQ(std::get<pagx::ImageRef>(pagx::SVGTrackCompiler::Evaluate(channel, frame)).id,
              "first");
  }
  clock.loop = pagx::LoopMode::PingPong;
  ASSERT_TRUE(pagx::SVGTrackCompiler::CollectReachableFrames(channel, clock, &frames));
  EXPECT_EQ(frames.back(), 10);
  clock.playing = false;
  clock.hasResolvedOffset = true;
  clock.resolvedOffsetUs = -1000000;
  ASSERT_TRUE(pagx::SVGTrackCompiler::CollectReachableFrames(channel, clock, &frames));
  ASSERT_EQ(frames.size(), 1u);
  EXPECT_EQ(std::get<pagx::ImageRef>(pagx::SVGTrackCompiler::Evaluate(channel, frames.front())).id,
            "last");
  clock.playing = true;
  clock.loop = pagx::LoopMode::Once;
  clock.resolvedOffsetUs = INT64_MAX - 100;
  ASSERT_TRUE(pagx::SVGTrackCompiler::CollectReachableFrames(channel, clock, &frames));
  EXPECT_LE(frames.back(), 0.001);
  channel->keyframes = {{0, {"first"}, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {1, {"unreachable"}, pagx::KeyframeInterpolationType::Hold, {}, {}},
                        {5, {"reachable"}, pagx::KeyframeInterpolationType::Hold, {}, {}}};
  clock.frameRate = 10000000;
  clock.duration = 20;
  clock.resolvedOffsetUs = 0;
  clock.loop = pagx::LoopMode::Loop;
  ASSERT_TRUE(pagx::SVGTrackCompiler::CollectReachableFrames(channel, clock, &frames));
  ASSERT_EQ(frames.size(), 2u);
  EXPECT_EQ(std::get<pagx::ImageRef>(pagx::SVGTrackCompiler::Evaluate(channel, frames.back())).id,
            "reachable");
}

TEST(PAGXSVGAnimationTest, AffineMatrix3DZeroAxesHaveRealGeneratedRepresentation) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* channel = MakeTestChannel<pagx::Matrix3D>(document.get());
  channel->name = "matrix3D";
  pagx::Matrix3D first;
  first.setRowColumn(0, 0, 0);
  first.setRowColumn(2, 2, 0);
  auto last = first;
  last.setRowColumn(0, 0, 2);
  channel->keyframes = {{0, first, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {10, last, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  document->layers = {layer};
  document->animations = {MakeSceneAnimation(document.get(), "scale", "layer", {channel})};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  pagx::SVGAnimationWriter writer(session->animationPlan());
  writer.SetTransformExtent(1000);
  pagx::XMLBuilder output;
  ASSERT_TRUE(writer.WriteLayerTransformAnimates(output, layer)) << writer.failureReason();
  auto xml = output.release();
  for (int64_t time : {0LL, 1LL, 10LL, 500000LL, 999999LL, 1000000LL}) {
    auto frame = session->PrepareFrame(time);
    ASSERT_NE(frame, nullptr);
    const auto expected = frame->LookupLayer("root", layer)->runtimeLayer->matrix3D();
    auto actual = ReconstructedTransformAt(xml, time);
    EXPECT_NEAR(actual.a * 1000, expected.getRowColumn(0, 0) * 1000, 0.25) << time;
    EXPECT_NEAR(actual.d * 1000, expected.getRowColumn(1, 1) * 1000, 0.25) << time;
  }
  EXPECT_FALSE(writer.failed());
}

TEST(PAGXSVGAnimationTest, ExactLayerTranslateAndOpacityUseCompactLocalClocks) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  layer->anchor = {179.5f, 22.0f};
  layer->x = 10;
  auto* y = MakeTestChannel<float>(document.get());
  y->name = "y";
  y->keyframes = {{38, 14, pagx::KeyframeInterpolationType::Hold, {}, {}},
                  {106, 14, pagx::KeyframeInterpolationType::Bezier, {0, 0}, {}},
                  {258, 0, pagx::KeyframeInterpolationType::Hold, {}, {0.58f, 1}},
                  {300, 0, pagx::KeyframeInterpolationType::Hold, {}, {}},
                  {398, 0, pagx::KeyframeInterpolationType::Hold, {}, {}}};
  auto* alpha = MakeTestChannel<float>(document.get());
  alpha->name = "alpha";
  alpha->keyframes = {{38, 0, pagx::KeyframeInterpolationType::Hold, {}, {}},
                      {106, 0, pagx::KeyframeInterpolationType::Bezier, {0, 0}, {}},
                      {258, 1, pagx::KeyframeInterpolationType::Bezier, {0, 0}, {0.58f, 1}},
                      {300, 0, pagx::KeyframeInterpolationType::Hold, {}, {0.58f, 1}},
                      {398, 0, pagx::KeyframeInterpolationType::Hold, {}, {}}};
  auto* animation = MakeSceneAnimation(document.get(), "move", "layer", {y, alpha}, 441, 60);
  animation->loop = pagx::LoopMode::Loop;
  document->layers = {layer};
  document->animations = {animation};
  document->applyLayout();
  pagx::SVGExportOptions options = {};
  options.animation.selection = pagx::SVGAnimationSelection::All;
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  pagx::SVGAnimationWriter writer(session->animationPlan());
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  ASSERT_TRUE(writer.WriteLayerOuterAnimates(output, layer));
  ASSERT_TRUE(writer.WriteLayerTransformAnimates(output, layer)) << writer.failureReason();
  output.closeElement();
  auto xml = output.release();
  ASSERT_FALSE(xml.empty());
  EXPECT_FALSE(writer.failed());
  EXPECT_EQ(xml.find("pagx_key_"), std::string::npos) << xml;
  EXPECT_EQ(xml.find("id=\"pagx_clock_"), std::string::npos) << xml;
  EXPECT_EQ(xml.find("data-pagx"), std::string::npos) << xml;
  EXPECT_EQ(xml.find("additive=\"sum\""), std::string::npos) << xml;

  auto elements = SMILElements(xml);
  std::vector<SMILTestElement> clocks = {};
  std::vector<SMILTestElement> transforms = {};
  std::vector<SMILTestElement> transformPreludes = {};
  std::vector<SMILTestElement> opacities = {};
  std::vector<SMILTestElement> opacityPreludes = {};
  for (const auto& element : elements) {
    auto attributeName = SMILAttribute(element, "attributeName");
    if (!SMILAttribute(element, "id").empty()) {
      clocks.push_back(element);
    } else if (SMILAttribute(element, "fill") == "remove") {
      if (attributeName == "transform") {
        transformPreludes.push_back(element);
      } else if (attributeName == "opacity") {
        opacityPreludes.push_back(element);
      }
    } else if (attributeName == "transform") {
      transforms.push_back(element);
    } else if (attributeName == "opacity") {
      opacities.push_back(element);
    }
  }
  ASSERT_EQ(clocks.size(), 2u) << xml;
  for (const auto& clock : clocks) {
    auto clockId = SMILAttribute(clock, "id");
    ASSERT_GT(clockId.size(), 1u) << xml;
    EXPECT_EQ(clockId.front(), 'k') << clockId;
    EXPECT_EQ(clockId.find_first_not_of("0123456789", 1), std::string::npos) << clockId;
  }
  ASSERT_EQ(transforms.size(), 1u) << xml;
  ASSERT_EQ(transformPreludes.size(), 1u) << xml;
  ASSERT_EQ(opacities.size(), 1u) << xml;
  ASSERT_EQ(opacityPreludes.size(), 1u) << xml;

  const auto& transform = transforms.front();
  EXPECT_EQ(transform.tag, "animateTransform");
  EXPECT_EQ(SMILAttribute(transform, "id"), "") << xml;
  EXPECT_EQ(SMILAttribute(transform, "attributeName"), "transform");
  EXPECT_EQ(SMILAttribute(transform, "type"), "translate");
  EXPECT_EQ(SMILAttribute(transform, "additive"), "replace");
  EXPECT_EQ(SMILAttribute(transform, "values"), "10 14;10 14;10 0;10 0;10 0");
  EXPECT_EQ(SMILAttribute(transform, "calcMode"), "spline");
  EXPECT_EQ(SMILAttribute(transform, "dur"), "6s");
  EXPECT_EQ(SMILAttribute(transform, "fill"), "freeze");
  EXPECT_FALSE(SMILHasCustomMetadata(transform)) << xml;
  EXPECT_EQ(SMILAttribute(transform, "keySplines"), "0 0 1 1;0 0 0.58 1;0 0 1 1;0 0 1 1");
  EXPECT_EQ(SMILSplit(SMILAttribute(transform, "values"), ';').size(), 5u);
  EXPECT_EQ(SMILSplit(SMILAttribute(transform, "keySplines"), ';').size(), 4u);

  const auto& opacity = opacities.front();
  EXPECT_EQ(opacity.tag, "animate");
  EXPECT_EQ(SMILAttribute(opacity, "id"), "") << xml;
  EXPECT_EQ(SMILAttribute(opacity, "attributeName"), "opacity");
  EXPECT_EQ(SMILAttribute(opacity, "values"), "0;0;1;0;0");
  EXPECT_EQ(SMILAttribute(opacity, "calcMode"), "spline");
  EXPECT_EQ(SMILAttribute(opacity, "dur"), "6s");
  EXPECT_EQ(SMILAttribute(opacity, "fill"), "freeze");
  EXPECT_FALSE(SMILHasCustomMetadata(opacity)) << xml;
  EXPECT_EQ(SMILAttribute(opacity, "keySplines"), "0 0 1 1;0 0 0.58 1;0 0 0.58 1;0 0 1 1");
  EXPECT_EQ(SMILSplit(SMILAttribute(opacity, "values"), ';').size(), 5u);
  EXPECT_EQ(SMILSplit(SMILAttribute(opacity, "keySplines"), ';').size(), 4u);
  EXPECT_EQ(SMILAttribute(transform, "repeatCount"), "");
  EXPECT_EQ(SMILAttribute(opacity, "repeatCount"), "");

  auto transformBegin = SMILAttribute(transform, "begin");
  auto transformDot = transformBegin.find(".begin");
  ASSERT_NE(transformDot, std::string::npos) << transformBegin;
  auto transformClockId = transformBegin.substr(0, transformDot);
  EXPECT_EQ(transformBegin.substr(transformDot), ".begin+0.633333s");
  EXPECT_GT(transformClockId.size(), 1u) << transformClockId;
  EXPECT_EQ(transformClockId.front(), 'k') << transformClockId;
  EXPECT_EQ(transformClockId.find_first_not_of("0123456789", 1), std::string::npos)
      << transformClockId;
  const auto* transformClock = FindSMILClockById(clocks, transformClockId);
  ASSERT_NE(transformClock, nullptr) << xml;
  EXPECT_EQ(transformClock->tag, "animate");
  EXPECT_EQ(SMILAttribute(*transformClock, "attributeName"), "visibility");
  EXPECT_EQ(SMILAttribute(*transformClock, "href"), "#" + transformClockId);
  EXPECT_EQ(SMILAttribute(*transformClock, "values"), "visible;visible");
  EXPECT_EQ(SMILAttribute(*transformClock, "from"), "");
  EXPECT_EQ(SMILAttribute(*transformClock, "to"), "");
  EXPECT_EQ(SMILAttribute(*transformClock, "begin"), "0s;" + transformClockId + ".end");
  EXPECT_EQ(SMILAttribute(*transformClock, "dur"), "7.35s");
  EXPECT_EQ(SMILAttribute(*transformClock, "fill"), "freeze");
  EXPECT_EQ(SMILAttribute(*transformClock, "keyTimes"), "");
  EXPECT_EQ(SMILAttribute(*transformClock, "repeatCount"), "");
  EXPECT_FALSE(SMILHasCustomMetadata(*transformClock)) << xml;

  auto opacityBegin = SMILAttribute(opacity, "begin");
  auto opacityDot = opacityBegin.find(".begin");
  ASSERT_NE(opacityDot, std::string::npos) << opacityBegin;
  auto opacityClockId = opacityBegin.substr(0, opacityDot);
  EXPECT_EQ(opacityBegin.substr(opacityDot), ".begin+0.633333s");
  EXPECT_GT(opacityClockId.size(), 1u) << opacityClockId;
  EXPECT_EQ(opacityClockId.front(), 'k') << opacityClockId;
  EXPECT_EQ(opacityClockId.find_first_not_of("0123456789", 1), std::string::npos) << opacityClockId;
  EXPECT_NE(transformClockId, opacityClockId);
  const auto* opacityClock = FindSMILClockById(clocks, opacityClockId);
  ASSERT_NE(opacityClock, nullptr) << xml;
  EXPECT_EQ(opacityClock->tag, "animate");
  EXPECT_EQ(SMILAttribute(*opacityClock, "attributeName"), "visibility");
  EXPECT_EQ(SMILAttribute(*opacityClock, "href"), "#" + opacityClockId);
  EXPECT_EQ(SMILAttribute(*opacityClock, "values"), "visible;visible");
  EXPECT_EQ(SMILAttribute(*opacityClock, "from"), "");
  EXPECT_EQ(SMILAttribute(*opacityClock, "to"), "");
  EXPECT_EQ(SMILAttribute(*opacityClock, "begin"), "0s;" + opacityClockId + ".end");
  EXPECT_EQ(SMILAttribute(*opacityClock, "dur"), "7.35s");
  EXPECT_EQ(SMILAttribute(*opacityClock, "fill"), "freeze");
  EXPECT_EQ(SMILAttribute(*opacityClock, "keyTimes"), "");
  EXPECT_EQ(SMILAttribute(*opacityClock, "repeatCount"), "");
  EXPECT_FALSE(SMILHasCustomMetadata(*opacityClock)) << xml;

  const auto& transformPrelude = transformPreludes.front();
  EXPECT_EQ(transformPrelude.tag, "animateTransform");
  EXPECT_EQ(SMILAttribute(transformPrelude, "id"), "") << xml;
  EXPECT_EQ(SMILAttribute(transformPrelude, "attributeName"), "transform");
  EXPECT_EQ(SMILAttribute(transformPrelude, "type"), "translate");
  EXPECT_EQ(SMILAttribute(transformPrelude, "additive"), "replace");
  EXPECT_EQ(SMILAttribute(transformPrelude, "from"), "10 14");
  EXPECT_EQ(SMILAttribute(transformPrelude, "to"), "10 14");
  EXPECT_EQ(SMILAttribute(transformPrelude, "begin"), transformClockId + ".begin");
  EXPECT_EQ(SMILAttribute(transformPrelude, "dur"), "0.633333s");
  EXPECT_EQ(SMILAttribute(transformPrelude, "fill"), "remove");
  EXPECT_EQ(SMILAttribute(transformPrelude, "repeatCount"), "");
  EXPECT_FALSE(SMILHasCustomMetadata(transformPrelude)) << xml;
  EXPECT_EQ(SMILAttribute(transformPrelude, "values"), "");
  EXPECT_EQ(SMILAttribute(transformPrelude, "keyTimes"), "");
  EXPECT_EQ(SMILAttribute(transform, "href"), SMILAttribute(transformPrelude, "href"));

  const auto& opacityPrelude = opacityPreludes.front();
  EXPECT_EQ(opacityPrelude.tag, "set");
  EXPECT_EQ(SMILAttribute(opacityPrelude, "id"), "") << xml;
  EXPECT_EQ(SMILAttribute(opacityPrelude, "attributeName"), "opacity");
  EXPECT_EQ(SMILAttribute(opacityPrelude, "from"), "");
  EXPECT_EQ(SMILAttribute(opacityPrelude, "to"), "0");
  EXPECT_EQ(SMILAttribute(opacityPrelude, "begin"), opacityClockId + ".begin");
  EXPECT_EQ(SMILAttribute(opacityPrelude, "dur"), "0.633333s");
  EXPECT_EQ(SMILAttribute(opacityPrelude, "fill"), "remove");
  EXPECT_EQ(SMILAttribute(opacityPrelude, "repeatCount"), "");
  EXPECT_FALSE(SMILHasCustomMetadata(opacityPrelude)) << xml;
  EXPECT_EQ(SMILAttribute(opacityPrelude, "values"), "");
  EXPECT_EQ(SMILAttribute(opacityPrelude, "keyTimes"), "");
  EXPECT_EQ(SMILAttribute(opacity, "href"), SMILAttribute(opacityPrelude, "href"));

  // Short k<num> references resolve through the same id lookup as the legacy clock names.
  EXPECT_NEAR(SMILBeginSeconds(transform, elements, 0, 0), 0.633333, 1e-9);
  EXPECT_NEAR(SMILBeginSeconds(opacity, elements, 0, 0), 0.633333, 1e-9);
  EXPECT_NEAR(SMILBeginSeconds(transformPrelude, elements, 0, 0), 0.0, 1e-9);
  EXPECT_NEAR(SMILBeginSeconds(opacityPrelude, elements, 0, 0), 0.0, 1e-9);

  const double frames[] = {38, 106, 258, 300, 398};
  const SMILTestElement* tracks[] = {&transform, &opacity};
  for (const auto* element : tracks) {
    auto keyTimes = SMILAttribute(*element, "keyTimes");
    EXPECT_EQ(keyTimes.find_first_of("eE"), std::string::npos) << keyTimes;
    auto split = SMILSplit(keyTimes, ';');
    ASSERT_EQ(split.size(), 5u) << keyTimes;
    EXPECT_EQ(split.front(), "0");
    EXPECT_EQ(split.back(), "1");
    for (size_t i = 0; i < split.size(); ++i) {
      EXPECT_EQ(split[i].find_first_of("eE"), std::string::npos) << split[i];
      EXPECT_NEAR(std::strtod(split[i].c_str(), nullptr),
                  (frames[i] - frames[0]) / (frames[4] - frames[0]), 1e-9)
          << keyTimes;
    }
    auto dur = SMILAttribute(*element, "dur");
    EXPECT_EQ(dur.find_first_of("eE"), std::string::npos) << dur;
    auto begin = SMILAttribute(*element, "begin");
    auto beginSuffix = begin.find(".begin+");
    if (beginSuffix == std::string::npos) {
      beginSuffix = begin.find(".begin");
    }
    if (beginSuffix != std::string::npos) {
      begin = begin.substr(beginSuffix + 6);
    }
    EXPECT_EQ(begin.find_first_of("eE"), std::string::npos) << begin;
  }

  const int64_t times[] = {0,       10000,   300000,  550000,  700000, 1800000,
                           5500000, 6000000, 6500000, 6900000, 7300000};
  for (auto elapsedUs : times) {
    auto actual = ReconstructedTransformAt(xml, elapsedUs);
    EXPECT_NEAR(actual.tx, 10, 0.001) << elapsedUs;
    EXPECT_NEAR(actual.ty, std::get<float>(y->evaluateAt(elapsedUs, 60)), 0.01) << elapsedUs;
    auto opacityText = ReconstructedAttributeAt(xml, "opacity", elapsedUs, "0");
    EXPECT_NEAR(std::strtod(opacityText.c_str(), nullptr),
                std::get<float>(alpha->evaluateAt(elapsedUs, 60)), 1e-3)
        << elapsedUs << opacityText;
  }
  EXPECT_EQ(ReconstructedAttributeAt(xml, "opacity", 5500000, "1"), "0");
}

TEST(PAGXSVGAnimationTest, MultiOperationLayerTransformUsesOrderedNestedHosts) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  layer->anchor = {5, 10};
  layer->y = 20;
  layer->rotationZ = 30;
  layer->scaleX = 2;
  layer->scaleY = 3;
  auto* x = MakeTestChannel<float>(document.get());
  x->name = "x";
  x->keyframes = {{0, 10, pagx::KeyframeInterpolationType::Linear, {}, {}},
                  {60, 40, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  auto* animation = MakeSceneAnimation(document.get(), "move", "layer", {x}, 60, 60);
  document->layers = {layer};
  document->animations = {animation};
  document->applyLayout();
  pagx::SVGExportOptions options = {};
  options.animation.selection = pagx::SVGAnimationSelection::All;
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  pagx::SVGAnimationWriter writer(session->animationPlan());
  bool hosted = false;
  ASSERT_TRUE(writer.PrepareLayerTransform(layer, &hosted)) << writer.failureReason();
  EXPECT_TRUE(hosted);
  auto initial = writer.LayerTransformBaseMatrix(layer);
  pagx::XMLBuilder output;
  output.openElement("g").closeElementStart();
  size_t hostCount = 0;
  ASSERT_TRUE(writer.WriteLayerTransformHosts(output, layer, &hostCount)) << writer.failureReason();
  EXPECT_EQ(hostCount, 4u);
  output.openElement("rect").addAttribute("width", "10").addAttribute("height", "10");
  output.closeElementSelfClosing();
  for (size_t i = 0; i < hostCount; ++i) {
    output.closeElement();
  }
  output.closeElement();
  auto xml = output.release();

  auto elements = SMILElements(xml);
  std::vector<SMILTestElement> transforms = {};
  for (const auto& element : elements) {
    if (element.tag == "animateTransform" &&
        SMILAttribute(element, "attributeName") == "transform") {
      transforms.push_back(element);
    }
  }
  ASSERT_EQ(transforms.size(), 1u) << xml;
  EXPECT_EQ(xml.find("/><animateTransform"), std::string::npos) << xml;
  EXPECT_EQ(SMILAttribute(transforms[0], "href"), "") << xml;
  EXPECT_EQ(SMILAttribute(transforms[0], "type"), "translate");
  EXPECT_EQ(SMILAttribute(transforms[0], "additive"), "replace");
  EXPECT_EQ(SMILAttribute(transforms[0], "values"), "15 30;45 30");
  EXPECT_NE(xml.find("transform=\"rotate(30)\""), std::string::npos) << xml;
  EXPECT_NE(xml.find("transform=\"scale(2 3)\""), std::string::npos) << xml;
  EXPECT_NE(xml.find("transform=\"translate(-5 -10)\""), std::string::npos) << xml;

  const int64_t times[] = {0, 1, 125000, 250000, 499999, 500000, 999999, 1000000};
  const pagx::Point points[] = {{0, 0}, {10, 10}, {-10, 10}, {100, 100}};
  for (auto elapsedUs : times) {
    auto frame = session->PrepareFrame(elapsedUs);
    ASSERT_NE(frame, nullptr);
    const auto* snapshot = frame->LookupLayer("root", layer);
    ASSERT_NE(snapshot, nullptr);
    auto animated = ReconstructedTransformAt(xml, elapsedUs);
    auto delta = pagx::Matrix::Translate(animated.tx - 15.0f, animated.ty - 30.0f);
    auto actual = delta * initial;
    auto expectedMatrix = snapshot->runtimeLayer->matrix3D();
    auto w = expectedMatrix.getRowColumn(3, 3);
    for (const auto& point : points) {
      auto mapped = actual.mapPoint(point);
      auto expectedX =
          (expectedMatrix.getRowColumn(0, 0) * point.x +
           expectedMatrix.getRowColumn(0, 1) * point.y + expectedMatrix.getRowColumn(0, 3)) /
          w;
      auto expectedY =
          (expectedMatrix.getRowColumn(1, 0) * point.x +
           expectedMatrix.getRowColumn(1, 1) * point.y + expectedMatrix.getRowColumn(1, 3)) /
          w;
      EXPECT_NEAR(mapped.x, expectedX, 0.25) << elapsedUs << xml;
      EXPECT_NEAR(mapped.y, expectedY, 0.25) << elapsedUs << xml;
    }
  }
  EXPECT_FALSE(writer.failed());
}

TEST(PAGXSVGAnimationTest, ConstantYAxisUsesNativeTranslateSplineKeys) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* x = MakeTestChannel<float>(document.get());
  x->name = "x";
  x->keyframes = {{0, 2, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0}, {}},
                  {180, 456, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0}, {0.2f, 1}},
                  {360, 2, pagx::KeyframeInterpolationType::Linear, {}, {0.2f, 1}}};
  auto* y = MakeConstantTestChannel(document.get(), "y", 40, 360);
  AttachLayerAnimation(document.get(), layer, {x, y});
  std::string failure;
  auto xml = ExportLayerTransformAnimates(document.get(), layer, &failure);
  ASSERT_FALSE(xml.empty()) << failure;
  auto elements = SMILElements(xml);
  ASSERT_EQ(elements.size(), 1u) << xml;
  const auto& transform = elements.front();
  EXPECT_EQ(transform.tag, "animateTransform");
  EXPECT_EQ(SMILAttribute(transform, "attributeName"), "transform");
  EXPECT_EQ(SMILAttribute(transform, "type"), "translate");
  EXPECT_EQ(SMILAttribute(transform, "additive"), "replace");
  EXPECT_EQ(SMILAttribute(transform, "values"), "2 40;456 40;2 40");
  EXPECT_EQ(SMILSplit(SMILAttribute(transform, "values"), ';').size(), 3u);
  EXPECT_EQ(SMILAttribute(transform, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SMILAttribute(transform, "calcMode"), "spline");
  EXPECT_EQ(SMILAttribute(transform, "keySplines"), "0.4 0 0.2 1;0.4 0 0.2 1");
  EXPECT_EQ(SMILSplit(SMILAttribute(transform, "keySplines"), ';').size(), 2u);
  EXPECT_EQ(SMILAttribute(transform, "dur"), "6s");
  EXPECT_EQ(SMILAttribute(transform, "repeatCount"), "indefinite");
  EXPECT_EQ(SMILAttribute(transform, "fill"), "freeze");
  EXPECT_EQ(xml.find("pagx_clock"), std::string::npos) << xml;
  EXPECT_EQ(xml.find("<set "), std::string::npos) << xml;
}

TEST(PAGXSVGAnimationTest, OvershootBezierKeepsNativeTranslateSplineKeys) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* x = MakeTestChannel<float>(document.get());
  x->name = "x";
  x->keyframes = {
      {0, 2, pagx::KeyframeInterpolationType::Bezier, {0.68f, -0.55f}, {}},
      {180, 456, pagx::KeyframeInterpolationType::Bezier, {0.68f, -0.55f}, {0.27f, 1.55f}},
      {360, 2, pagx::KeyframeInterpolationType::Linear, {}, {0.27f, 1.55f}}};
  auto* y = MakeConstantTestChannel(document.get(), "y", 40, 360);
  AttachLayerAnimation(document.get(), layer, {x, y});
  std::string failure;
  auto xml = ExportLayerTransformAnimates(document.get(), layer, &failure);
  ASSERT_FALSE(xml.empty()) << failure;
  auto elements = SMILElements(xml);
  ASSERT_EQ(elements.size(), 1u) << xml;
  const auto& transform = elements.front();
  EXPECT_EQ(transform.tag, "animateTransform");
  EXPECT_EQ(SMILAttribute(transform, "attributeName"), "transform");
  EXPECT_EQ(SMILAttribute(transform, "type"), "translate");
  EXPECT_EQ(SMILAttribute(transform, "additive"), "replace");
  EXPECT_EQ(SMILAttribute(transform, "values"), "2 40;456 40;2 40");
  EXPECT_EQ(SMILSplit(SMILAttribute(transform, "values"), ';').size(), 3u);
  EXPECT_EQ(SMILAttribute(transform, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SMILAttribute(transform, "calcMode"), "spline");
  EXPECT_EQ(SMILAttribute(transform, "keySplines"), "0.68 -0.55 0.27 1.55;0.68 -0.55 0.27 1.55");
  EXPECT_EQ(SMILSplit(SMILAttribute(transform, "keySplines"), ';').size(), 2u);
  EXPECT_EQ(SMILAttribute(transform, "dur"), "6s");
  EXPECT_EQ(SMILAttribute(transform, "repeatCount"), "indefinite");
  EXPECT_EQ(SMILAttribute(transform, "fill"), "freeze");
  EXPECT_EQ(xml.find("pagx_clock"), std::string::npos) << xml;
  EXPECT_EQ(xml.find("<set "), std::string::npos) << xml;
}

TEST(PAGXSVGAnimationTest, HoldStepsCollapseToDiscreteTranslateKeys) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* x = MakeTestChannel<float>(document.get());
  x->name = "x";
  x->keyframes = {{0, 2, pagx::KeyframeInterpolationType::Hold, {}, {}},
                  {180, 456, pagx::KeyframeInterpolationType::Hold, {}, {}},
                  {360, 2, pagx::KeyframeInterpolationType::Hold, {}, {}}};
  auto* y = MakeConstantTestChannel(document.get(), "y", 40, 360);
  AttachLayerAnimation(document.get(), layer, {x, y});
  std::string failure;
  auto xml = ExportLayerTransformAnimates(document.get(), layer, &failure);
  ASSERT_FALSE(xml.empty()) << failure;
  auto elements = SMILElements(xml);
  ASSERT_EQ(elements.size(), 1u) << xml;
  const auto& transform = elements.front();
  EXPECT_EQ(transform.tag, "animateTransform");
  EXPECT_EQ(SMILAttribute(transform, "attributeName"), "transform");
  EXPECT_EQ(SMILAttribute(transform, "type"), "translate");
  EXPECT_EQ(SMILAttribute(transform, "additive"), "replace");
  EXPECT_EQ(SMILAttribute(transform, "values"), "2 40;456 40;2 40");
  EXPECT_EQ(SMILSplit(SMILAttribute(transform, "values"), ';').size(), 3u);
  EXPECT_EQ(SMILAttribute(transform, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SMILAttribute(transform, "calcMode"), "discrete");
  EXPECT_EQ(SMILAttribute(transform, "keySplines"), "");
  EXPECT_EQ(SMILAttribute(transform, "dur"), "6s");
  EXPECT_EQ(SMILAttribute(transform, "repeatCount"), "indefinite");
  EXPECT_EQ(SMILAttribute(transform, "fill"), "freeze");
  EXPECT_EQ(xml.find("pagx_clock"), std::string::npos) << xml;
  EXPECT_EQ(xml.find("<set "), std::string::npos) << xml;
  EXPECT_EQ(xml.find("dur=\"3s\""), std::string::npos) << xml;
}

TEST(PAGXSVGAnimationTest, BothAnimatedAxesKeepGenericTransformPath) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* x = MakeTestChannel<float>(document.get());
  x->name = "x";
  x->keyframes = {{0, 10, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0}, {}},
                  {180, 50, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0}, {0.2f, 1}},
                  {360, 10, pagx::KeyframeInterpolationType::Bezier, {}, {0.2f, 1}}};
  auto* y = MakeTestChannel<float>(document.get());
  y->name = "y";
  y->keyframes = {{0, 40, pagx::KeyframeInterpolationType::Linear, {}, {}},
                  {180, 80, pagx::KeyframeInterpolationType::Linear, {}, {}},
                  {360, 40, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  AttachLayerAnimation(document.get(), layer, {x, y});
  std::string failure;
  auto xml = ExportLayerTransformAnimates(document.get(), layer, &failure);
  ASSERT_FALSE(xml.empty()) << failure;
  auto elements = SMILElements(xml);
  std::vector<SMILTestElement> transforms = {};
  for (const auto& element : elements) {
    if (element.tag == "animateTransform" &&
        SMILAttribute(element, "attributeName") == "transform") {
      transforms.push_back(element);
    }
  }
  ASSERT_EQ(transforms.size(), 2u) << xml;
  EXPECT_EQ(SMILAttribute(transforms[0], "type"), "translate");
  EXPECT_EQ(SMILAttribute(transforms[0], "values"), "10 0;50 0;10 0");
  EXPECT_EQ(SMILAttribute(transforms[0], "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SMILAttribute(transforms[0], "calcMode"), "spline");
  EXPECT_EQ(SMILAttribute(transforms[0], "keySplines"), "0.4 0 0.2 1;0.4 0 0.2 1");
  EXPECT_EQ(SMILAttribute(transforms[1], "type"), "translate");
  EXPECT_EQ(SMILAttribute(transforms[1], "values"), "0 40;0 80;0 40");
  EXPECT_EQ(SMILAttribute(transforms[1], "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SMILAttribute(transforms[1], "calcMode"), "linear");
  const int64_t times[] = {0, 1500000, 3000000, 4500000, 6000000};
  for (auto elapsedUs : times) {
    std::string xValue = {};
    std::string yValue = {};
    ASSERT_TRUE(SMILValueAt(transforms[0], elements, elapsedUs, &xValue)) << elapsedUs << xml;
    ASSERT_TRUE(SMILValueAt(transforms[1], elements, elapsedUs, &yValue)) << elapsedUs << xml;
    std::vector<double> xComponents = {};
    std::vector<double> yComponents = {};
    ASSERT_TRUE(ParseNumbers(xValue, &xComponents, nullptr)) << xValue;
    ASSERT_TRUE(ParseNumbers(yValue, &yComponents, nullptr)) << yValue;
    ASSERT_EQ(xComponents.size(), 2u) << xValue;
    ASSERT_EQ(yComponents.size(), 2u) << yValue;
    EXPECT_NEAR(xComponents[0], std::get<float>(x->evaluateAt(elapsedUs, 60)), 0.1)
        << elapsedUs << xml;
    EXPECT_NEAR(yComponents[1], std::get<float>(y->evaluateAt(elapsedUs, 60)), 0.1)
        << elapsedUs << xml;
  }
}

TEST(PAGXSVGAnimationTest, ContinuousRepeaterCopiesOpacityUsesSingleTrackPerCopy) {
  auto document = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/pagx_to_html/animations/single/04_repeater_from_zero.pagx"));
  ASSERT_NE(document, nullptr);
  pagx::SVGExportOptions options = {};
  options.animation.selection = pagx::SVGAnimationSelection::All;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty());
  EXPECT_EQ(svg.find("pagx_clock_"), std::string::npos) << svg;
  auto copies = CollectRectElements(svg);
  ASSERT_EQ(copies.size(), 4u) << svg;
  for (const auto& copy : copies) {
    auto opacityTracks = OpacityElements(copy);
    ASSERT_EQ(opacityTracks.size(), 1u) << copy;
    const auto& track = opacityTracks.front();
    EXPECT_EQ(track.tag, "animate");
    EXPECT_EQ(SMILAttribute(track, "calcMode"), "linear");
    EXPECT_EQ(SMILAttribute(track, "dur"), "1s");
    EXPECT_EQ(SMILAttribute(track, "fill"), "freeze");
    EXPECT_EQ(SMILAttribute(track, "repeatCount"), "");
    auto values = SMILSplit(SMILAttribute(track, "values"), ';');
    auto keyTimes = SMILSplit(SMILAttribute(track, "keyTimes"), ';');
    ASSERT_EQ(values.size(), keyTimes.size()) << track.attributes;
    ASSERT_GE(values.size(), 3u) << track.attributes;
    EXPECT_EQ(keyTimes.front(), "0");
    EXPECT_EQ(keyTimes.back(), "1");
    double previous = -1;
    for (const auto& keyTime : keyTimes) {
      double parsed = std::strtod(keyTime.c_str(), nullptr);
      EXPECT_GT(parsed, previous) << track.attributes;
      previous = parsed;
    }
  }
  struct OpacitySample {
    int64_t elapsedUs;
    std::vector<double> expected;
  };
  const OpacitySample samples[] = {
      {0, {0, 0, 0, 0}},        {125000, {0.5, 0, 0, 0}}, {250000, {1, 0, 0, 0}},
      {375000, {1, 0.5, 0, 0}}, {500000, {1, 1, 0, 0}},   {625000, {1, 1, 0.5, 0}},
      {750000, {1, 1, 1, 0}},   {875000, {1, 1, 1, 0.5}}, {1000000, {1, 1, 1, 1}},
  };
  for (const auto& sample : samples) {
    std::vector<double> actual = {};
    for (const auto& copy : copies) {
      actual.push_back(OpacityValueInElement(copy, sample.elapsedUs));
    }
    std::vector<double> expected = sample.expected;
    std::sort(actual.begin(), actual.end());
    std::sort(expected.begin(), expected.end());
    ASSERT_EQ(actual.size(), expected.size());
    for (size_t i = 0; i < actual.size(); ++i) {
      EXPECT_NEAR(actual[i], expected[i], 1e-4) << sample.elapsedUs << svg;
    }
  }
  size_t visibleAtHalf = 0;
  for (const auto& copy : copies) {
    double opacity = OpacityValueInElement(copy, 500000);
    if (opacity > 0.5) {
      ++visibleAtHalf;
    }
    EXPECT_TRUE(opacity < 1e-4 || opacity > 1.0 - 1e-4) << copy;
  }
  EXPECT_EQ(visibleAtHalf, 2u) << svg;
}

TEST(PAGXSVGAnimationTest, RepeaterCopyAlphaKeepsTrueCeilJumpGates) {
  auto document = pagx::PAGXDocument::Make(300, 100);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* group = document->makeNode<pagx::Group>("group");
  auto* rect = document->makeNode<pagx::Rectangle>("rect");
  rect->position = {30, 50};
  rect->size = {20, 20};
  rect->updateSize(nullptr);
  auto* fill = document->makeNode<pagx::Fill>("fill");
  auto* solid = document->makeNode<pagx::SolidColor>("color");
  solid->color = {0.2f, 0.4f, 1.0f, 1.0f};
  fill->color = solid;
  group->elements = {rect, fill};
  auto* repeater = document->makeNode<pagx::Repeater>("rep");
  repeater->copies = 1;
  repeater->offset = 0;
  repeater->position = {50, 0};
  repeater->startAlpha = 0;
  repeater->endAlpha = 1;
  repeater->order = pagx::RepeaterOrder::AboveOriginal;
  layer->contents = {group, repeater};
  document->layers = {layer};
  auto* channel = MakeTestChannel<float>(document.get());
  channel->name = "copies";
  channel->keyframes = {{0, 1, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {60, 3, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  document->animations = {MakeSceneAnimation(document.get(), "anim", "rep", {channel}, 60, 60)};
  document->applyLayout();
  pagx::SVGExportOptions options = {};
  options.animation.selection = pagx::SVGAnimationSelection::All;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty());
  auto copies = CollectRectElements(svg);
  ASSERT_EQ(copies.size(), 3u) << svg;
  EXPECT_NE(svg.find("pagx_clock_"), std::string::npos) << svg;
  EXPECT_GT(OpacityElements(copies[1]).size(), 1u) << copies[1];
  double before = OpacityValueInElement(copies[1], 499999);
  double after = OpacityValueInElement(copies[1], 500002);
  EXPECT_NEAR(before, 0.5, 1e-3) << copies[1];
  EXPECT_NEAR(after, 1.0 / 3.0, 1e-3) << copies[1];
  EXPECT_GT(before - after, 0.1) << copies[1];
}

TEST(PAGXSVGAnimationTest, AnimatedBindingKeepsLegacyTracksInSharedEligibleScope) {
  auto document = pagx::PAGXDocument::Make(160, 100);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* rect = document->makeNode<pagx::Rectangle>("rect");
  rect->position = {50, 50};
  rect->size = {20, 20};
  rect->updateSize(nullptr);
  auto* fill = document->makeNode<pagx::Fill>("fill");
  auto* solid = document->makeNode<pagx::SolidColor>("color");
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents = {rect, fill};
  document->layers = {layer};
  auto* x = MakeTestChannel<float>(document.get());
  x->name = "position.x";
  x->keyframes = {{0, 50, pagx::KeyframeInterpolationType::Linear, {}, {}},
                  {10, 90, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  document->animations = {MakeSceneAnimation(document.get(), "anim", "rect", {x})};
  document->applyLayout();
  pagx::SVGExportOptions options = {};
  options.animation.selection = pagx::SVGAnimationSelection::All;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<rect"), std::string::npos) << svg;
  EXPECT_NE(svg.find("fill=\"#FF0000\""), std::string::npos) << svg;
  const auto elements = SMILElements(svg);
  const SMILTestElement* xTrack = nullptr;
  for (const auto& element : elements) {
    if (element.tag == "animate" && SMILAttribute(element, "attributeName") == "x") {
      xTrack = &element;
      break;
    }
  }
  ASSERT_NE(xTrack, nullptr) << svg;
  EXPECT_EQ(SMILAttribute(*xTrack, "values"), "40;80");
}

}  // namespace pag
