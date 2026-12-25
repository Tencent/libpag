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
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGExportBudget.h"

namespace pagx {

struct SVGTrackClock {
  Frame duration = 0;
  float frameRate = 60;
  LoopMode loop = LoopMode::Once;
  Frame evaluationOffset = 0;
  int64_t resolvedOffsetUs = 0;
  bool hasResolvedOffset = false;
  bool playing = true;
  int64_t repeatStartUs = 0;

  /** Resolves author frame counts through the same checked microsecond conversion as runtime. */
  bool resolve(int64_t* durationUs, int64_t* offsetUs) const;

  /** Returns the last content frame reachable before the runtime microsecond clock folds. */
  double endFrame() const;

  /** Maps document time to the content clock, including the initial paused pose. */
  double contentFrame(double elapsedFrame) const;

  /** Maps an integer document clock through the runtime's shared offset and loop mapper. */
  bool contentFrameAtUs(int64_t elapsedUs, double* frame) const;

  /** Returns the first nonnegative content tick whose source frame is at least the given position. */
  bool firstUsAtFrame(double frame, int64_t* microseconds) const;
};

struct SVGTrackBudget {
  size_t maxSamplesPerTrack = 4096;
  size_t maxTotalSamples = 1048576;
  size_t totalSamples = 0;
  size_t nextTrackId = 0;
  size_t nextSourceKeyClockId = 0;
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

struct SVGExpressionBounds {
  SVGInterval value = {};
  SVGInterval firstDerivative = {};
  SVGInterval secondDerivative = {};
  double roundoff = 0;
  bool smooth = true;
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

enum class SVGErrorMetric { Scalar, Position, Alpha, Color };

struct SVGCompiledTransformPart {
  std::string type = {};
  size_t first = 0;
  size_t count = 0;
};

struct SVGTransformConstantError {
  size_t startOperation = 0;
  size_t endOperation = 0;
  double normalizedError = 0;
};

struct SVGCompiledTrack {
  SVGTrackClock clock = {};
  SVGErrorMetric metric = SVGErrorMetric::Scalar;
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
  SVGErrorMetric metric = SVGErrorMetric::Scalar;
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
  /** Declares the units of the complete output residual and its serialization bound. */
  virtual SVGErrorMetric errorMetric() const {
    return SVGErrorMetric::Scalar;
  }
  virtual bool evaluate(double frame, std::vector<double>* values) const = 0;
  virtual double residualBound(double start, double end, const std::vector<double>& startValue,
                               const std::vector<double>& endValue) const = 0;
  /** Bounds output quantization in the same units as residualBound, including actual serialization. */
  virtual double quantizationBound(double start, double end, const std::vector<double>& startValue,
                                   const std::vector<double>& endValue) const;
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
  PositivePower,
  Sqrt,
  Atan,
  Atan2,
  Tan,
  Asin,
  Select,
  Ceil,
  Floor,
  IntegerPower,
  Square
};

struct SVGExpressionNode {
  SVGExpressionOperator operation = SVGExpressionOperator::Constant;
  size_t left = 0;
  size_t right = 0;
  const Channel* channel = nullptr;
  SVGTrackClock sourceClock = {};
  bool documentClock = false;
  size_t component = 0;
  double value = 0;
  double minimum = 0;
  double maximum = 1;
};

/** Owns a topologically ordered dependency expression with outward-rounded continuous bounds. */
class SVGExpressionEvaluator : public SVGNumericTrackEvaluator {
 public:
  /** Selects units only after all dependency and document-space propagation is present. */
  void setErrorMetric(SVGErrorMetric value) {
    metric = value;
  }
  SVGErrorMetric errorMetric() const override {
    return metric;
  }
  size_t Constant(double value);
  size_t Time();
  size_t Keyframe(const Channel* channel, size_t component = 0);
  /** Binds a keyframe to its actual source clock; expression time is document microseconds. */
  size_t Keyframe(const SVGAnimationBinding& binding, size_t component = 0);
  /** Retains a source clock used by an owned geometry/layout enclosure rather than a scalar root. */
  void DependOn(const SVGAnimationBinding& binding);
  size_t Unary(SVGExpressionOperator operation, size_t source, double minimum = 0,
               double maximum = 1);
  size_t Binary(SVGExpressionOperator operation, size_t left, size_t right);
  /** Selects a branch by the sign of a proved condition, retaining unsplit crossing bounds. */
  size_t Select(size_t condition, size_t nonnegative, size_t negative);
  void Outputs(const std::vector<size_t>& roots);
  std::vector<const Channel*> channels() const;
  bool evaluate(double frame, std::vector<double>* values) const override;
  double residualBound(double start, double end, const std::vector<double>& startValue,
                       const std::vector<double>& endValue) const override;
  /** Returns one independent whole-interval residual certificate for each output root. */
  bool residualBounds(double start, double end, const std::vector<double>& startValue,
                      const std::vector<double>& endValue, std::vector<double>* errors) const;
  /** Returns continuous outward value and derivative bounds for the selected output roots. */
  bool bounds(double start, double end, std::vector<SVGExpressionBounds>* result) const;
  /** Builds a finite prefix and checked common period from actual document-clock dependencies. */
  bool resolveClock(SVGTrackBudget* budget, SVGTrackClock* clock,
                    std::vector<double>* boundaries) const;
  /** Isolates floor and ceil changes with interval proof and exact source integer-microsecond ticks. */
  bool collectIntegerEvents(const SVGTrackClock& clock, SVGTrackBudget* budget,
                            std::vector<double>* boundaries) const;

 private:
  std::vector<SVGExpressionNode> nodes = {};
  std::vector<size_t> roots = {};
  SVGErrorMetric metric = SVGErrorMetric::Scalar;
  std::vector<SVGAnimationBinding> clockDependencies = {};

  bool reachableNodes(std::vector<bool>* reachable) const;
};

/** Compiles typed author channels into exact gates or continuously certified linear intervals. */
class SVGTrackCompiler {
 public:
  static SVGTrackClock Clock(const Animation* animation, const AnimationTimeline* timeline);

  static SVGTrackClock Clock(const SVGAnimationBinding& binding);

  static KeyValue Evaluate(const Channel* channel, double frame);

  /** Reports whether source solver uncertainty requires document-clock cells for exact events. */
  static bool RequiresDocumentClock(const Channel* channel);

  /** Propagates parameter residuals through the emitted SVG operation chain in document pixels. */
  static double TransformError(const std::vector<SVGCompiledTransformPart>& parts,
                               const std::vector<SVGExpressionBounds>& bounds,
                               const std::vector<double>& errors, double extent,
                               const std::vector<SVGTransformConstantError>& constants = {});

  static std::vector<double> MatrixComponents(const Channel* channel, double frame);

  static bool Compile(const Channel* channel, const SVGTrackClock& clock, SVGTrackBudget* budget,
                      SVGCompiledTrack* track, float scale = 1, float minValue = -3.402823466e+38F,
                      float maxValue = 3.402823466e+38F, float offset = 0.0f);

  static bool CompileForTarget(const Node* target, const Channel* channel,
                               const SVGTrackClock& clock, SVGTrackBudget* budget,
                               SVGCompiledTrack* track);

  static bool Range(const Channel* channel, double startFrame, double endFrame,
                    std::vector<SVGInterval>* ranges);

  static double LinearResidual(const Channel* channel, double startFrame, double endFrame,
                               size_t component = 0);

  static bool CollectFrames(const Channel* channel, double duration, std::vector<double>* frames);

  /** Collects actual initial and reachable source ticks without activating unplayed author keys. */
  static bool CollectReachableFrames(const Channel* channel, const SVGTrackClock& clock,
                                     std::vector<double>* frames);

  /** Crops a native easing interval at a real clock event without changing its parameter curve. */
  static bool ClipSpline(const std::array<double, 4>& source, double start,
                         std::array<double, 4>* clipped, double* progress);

  /** Collects exact integer-us folds and typed key boundaries over one finite document window. */
  static bool CollectClockFrames(const Channel* channel, const SVGTrackClock& sourceClock,
                                 int64_t endUs, SVGTrackBudget* budget,
                                 std::vector<double>* frames);

  /** Compiles document-clock expressions with all source folds and their finite repeated tail. */
  static bool CompileExpression(const SVGExpressionEvaluator& evaluator, SVGTrackBudget* budget,
                                SVGCompiledNumericTrack* track);

  static bool CompileLinear(const SVGNumericTrackEvaluator& evaluator,
                            const std::vector<const Channel*>& channels, const SVGTrackClock& clock,
                            SVGTrackBudget* budget, SVGCompiledNumericTrack* track,
                            const std::vector<double>& additionalFrames = {});
};

}  // namespace pagx
