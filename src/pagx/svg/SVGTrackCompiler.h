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
//  license is distributed on an "AS IS" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <array>
#include <string>
#include <vector>
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/Channel.h"
#include "pagx/svg/SVGExportBudget.h"

namespace pagx {

struct SVGAnimationBinding;

struct SVGTrackClock {
  Frame duration = 0;
  float frameRate = 60;
  LoopMode loop = LoopMode::Once;
  Frame evaluationOffset = 0;
  int64_t resolvedOffsetUs = 0;
  bool hasResolvedOffset = false;
  bool playing = true;

  /** Resolves author frame counts through the same checked microsecond conversion as runtime. */
  bool resolve(int64_t* durationUs, int64_t* offsetUs) const;

  /** Returns the last content frame reachable before the runtime microsecond clock folds. */
  double endFrame() const;

  /** Maps document time to the content clock, including the initial paused pose. */
  double contentFrame(double elapsedFrame) const;

  /** Maps an integer document clock through the runtime's shared offset and loop mapper. */
  bool contentFrameAtUs(int64_t elapsedUs, double* frame) const;
};

struct SVGTrackBudget {
  size_t maxSamplesPerTrack = 4096;
  size_t maxTotalSamples = 1048576;
  size_t totalSamples = 0;
  size_t nextTrackId = 0;
  size_t maxDepth = 32;
  double tolerance = 0.001;
  double colorTolerance = 1.0 / 255;
  double alphaTolerance = 1.0 / 255;
  bool failed = false;
  // True when an unrepresentable but effective dependency must fail the whole export.
  bool strict = true;
  std::string failureReason = {};
  std::shared_ptr<SVGExportBudget> shared = nullptr;
  std::string instancePath = "root";

  /** Locks compilation failure into both the track and shared export session. */
  void reject(const std::string& reason);

  /** Reserves output samples without dropping mandatory boundaries or certificate intervals. */
  bool reserve(size_t count, size_t trackSamples);
};

enum class SVGCompiledSegmentKind { Hold, Linear, Bezier };

struct SVGInterval {
  double low = 0;
  double high = 0;
};

struct SVGErrorCertificate {
  double startFrame = 0;
  double endFrame = 0;
  double approximationError = 0;
  double quantizationError = 0;
  size_t depth = 0;
};

struct SVGCompiledSegment {
  double startFrame = 0;
  double endFrame = 0;
  KeyValue startValue = 0.0f;
  KeyValue endValue = 0.0f;
  SVGCompiledSegmentKind kind = SVGCompiledSegmentKind::Linear;
  std::array<double, 4> spline = {0, 0, 1, 1};
};

struct SVGTrackEvent {
  double frame = 0;
  KeyValue value = 0.0f;
  KeyValue leftValue = 0.0f;
};

struct SVGCompiledTrack {
  SVGTrackClock clock = {};
  KeyValue initialValue = 0.0f;
  std::vector<SVGCompiledSegment> segments = {};
  std::vector<SVGErrorCertificate> certificates = {};
  std::vector<SVGTrackEvent> events = {};
};

struct SVGNumericSegment {
  double startFrame = 0;
  double endFrame = 0;
  std::vector<double> startValue = {};
  std::vector<double> endValue = {};
};

struct SVGNumericTrackEvent {
  double frame = 0;
  std::vector<double> value = {};
  std::vector<double> leftValue = {};
};

struct SVGCompiledNumericTrack {
  SVGTrackClock clock = {};
  std::vector<double> initialValue = {};
  std::vector<SVGNumericSegment> segments = {};
  std::vector<SVGErrorCertificate> certificates = {};
  std::vector<double> finalValue = {};
  std::vector<SVGNumericTrackEvent> events = {};
};

/** Supplies evaluated values and a continuous residual bound for a derived numeric attribute. */
class SVGNumericTrackEvaluator {
 public:
  virtual ~SVGNumericTrackEvaluator() = default;
  virtual bool evaluate(double frame, std::vector<double>* values) const = 0;
  virtual double residualBound(double start, double end, const std::vector<double>& startValue,
                               const std::vector<double>& endValue) const = 0;
};

enum class SVGExpressionOperator {
  Constant,
  Time,
  Keyframe,
  Add,
  Subtract,
  Multiply,
  Divide,
  Clamp,
  Abs,
  Min,
  Max,
  Sin,
  Cos,
  PositivePower
};

struct SVGExpressionNode {
  SVGExpressionOperator operation = SVGExpressionOperator::Constant;
  size_t left = 0;
  size_t right = 0;
  const Channel* channel = nullptr;
  size_t component = 0;
  double value = 0;
  double minimum = 0;
  double maximum = 1;
};

/** Owns a topologically ordered dependency expression with outward-rounded continuous bounds. */
class SVGExpressionEvaluator : public SVGNumericTrackEvaluator {
 public:
  size_t Constant(double value);
  size_t Time();
  size_t Keyframe(const Channel* channel, size_t component = 0);
  size_t Unary(SVGExpressionOperator operation, size_t source, double minimum = 0,
               double maximum = 1);
  size_t Binary(SVGExpressionOperator operation, size_t left, size_t right);
  void Outputs(const std::vector<size_t>& roots);
  std::vector<const Channel*> channels() const;
  bool evaluate(double frame, std::vector<double>* values) const override;
  double residualBound(double start, double end, const std::vector<double>& startValue,
                       const std::vector<double>& endValue) const override;

 private:
  std::vector<SVGExpressionNode> nodes = {};
  std::vector<size_t> roots = {};
};

/** Compiles typed author channels into exact gates or continuously certified linear intervals. */
class SVGTrackCompiler {
 public:
  static SVGTrackClock Clock(const Animation* animation, const AnimationTimeline* timeline);

  static SVGTrackClock Clock(const SVGAnimationBinding& binding);

  static KeyValue Evaluate(const Channel* channel, double frame);

  static std::vector<double> MatrixComponents(const Channel* channel, double frame);

  static bool Compile(const Channel* channel, const SVGTrackClock& clock, SVGTrackBudget* budget,
                      SVGCompiledTrack* track, float scale = 1, float minValue = -3.402823466e+38F,
                      float maxValue = 3.402823466e+38F);

  static bool CompileForTarget(const Node* target, const Channel* channel,
                               const SVGTrackClock& clock, SVGTrackBudget* budget,
                               SVGCompiledTrack* track);

  static bool Range(const Channel* channel, double startFrame, double endFrame,
                    std::vector<SVGInterval>* ranges);

  static double LinearResidual(const Channel* channel, double startFrame, double endFrame,
                               size_t component = 0);

  static bool CollectFrames(const Channel* channel, double duration, std::vector<double>* frames);

  static bool CompileLinear(const SVGNumericTrackEvaluator& evaluator,
                            const std::vector<const Channel*>& channels, const SVGTrackClock& clock,
                            SVGTrackBudget* budget, SVGCompiledNumericTrack* track);
};

}  // namespace pagx
