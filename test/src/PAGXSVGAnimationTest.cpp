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

#include <cmath>
#include <cstdlib>
#include <limits>
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/runtime/BezierEasing.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "pagx/runtime/MatrixDecompose.h"
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGTrackCompiler.h"
#include "pagx/utils/ColorSpaceUtils.h"
#include "pagx/xml/XMLBuilder.h"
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

pagx::Matrix RotationMatrix(float degrees) {
  pagx::DecomposedMatrix value = {};
  value.rotation = degrees * 0.017453292519943295769f;
  pagx::Matrix matrix = {};
  pagx::RecomposeAffine(value, &matrix.a, &matrix.b, &matrix.c, &matrix.d, &matrix.tx, &matrix.ty);
  return matrix;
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
  ASSERT_GT(track.segments.size(), 8u);
  ASSERT_EQ(track.certificates.size(), track.segments.size());
  for (const auto& certificate : track.certificates) {
    EXPECT_LE(certificate.approximationError + certificate.quantizationError, budget.tolerance);
    EXPECT_GT(certificate.quantizationError, 0);
  }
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

// The writer tests above inject bindings directly, so they never exercise the plan's admission
// path. This one builds the plan from the document: a supported root channel must produce one
// ordered binding with the timeline's resolved clock, and an unsupported channel must latch
// rejection without adding a binding.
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
  EXPECT_EQ(bindings->front().offsetUs, 200000);
  EXPECT_FALSE(bindings->front().playing);
  EXPECT_NE(plan->Find(layer, "alpha"), nullptr);

  channel->name = "rotation.x";
  auto rejected = pagx::SVGAnimationPlan::Build(document.get(), nullptr);
  ASSERT_NE(rejected, nullptr);
  EXPECT_TRUE(rejected->rejected());
  EXPECT_EQ(rejected->BindingsFor(layer), nullptr);
}

}  // namespace pag
