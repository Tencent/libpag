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

#include "pagx/svg/SVGNativeTrim.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "pagx/PAGXChannelTable.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Element.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Keyframe.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/LayerTransformUtils.h"
#include "pagx/utils/StringParser.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/PathGeometry.h"
#include "tgfx/core/PathMeasure.h"
#include "tgfx/core/Point.h"
#include "tgfx/core/Rect.h"
#include "tgfx/core/Size.h"

namespace pagx {

namespace {

// The runtime clamps rectangle sides below this extent before building its outline.
constexpr float MIN_RECTANGLE_EXTENT = 5e-3f;
constexpr size_t PATH_SERIALIZATION_MAX_SEGMENTS = 16;
constexpr float PATH_SERIALIZATION_TOLERANCE = 0.01f;
constexpr size_t GENERATED_REVEAL_ELEMENTS = 4;
constexpr float TRIM_CLOSE_TOLERANCE = 1.0f / 4096.0f;
constexpr int64_t MAX_EXACT_DOUBLE_INTEGER = 9007199254740992LL;
constexpr const char* REASON_INVALID_INPUT = "invalid-input";
constexpr const char* REASON_BUDGET_EXCEEDED = "budget-exceeded";
constexpr const char* REASON_GEOMETRY_FAILED = "native-trim-geometry-failed";
constexpr const char* CHANNEL_GEOMETRY = "geometry";

enum class TrimClosureState {
  Open,
  Closed,
  Unknown,
};

std::string LayerInstancePath(size_t layerIndex) {
  return "root/layer[" + std::to_string(layerIndex) + "]";
}

void ReportFailure(const SVGExportOptions& options, std::vector<std::string>* warnings,
                   const std::string& instancePath, const Node* source, const char* reasonCode,
                   const char* channelOrOutput, const std::string& message) {
  if (warnings != nullptr) {
    warnings->push_back(instancePath + ": " + message);
  }
  if (options.diagnostics == nullptr) {
    return;
  }
  SVGDiagnostic diagnostic = {};
  diagnostic.reasonCode = reasonCode;
  diagnostic.instancePath = instancePath;
  diagnostic.nodeId = source == nullptr ? std::string{} : source->id;
  diagnostic.sourceLine = source == nullptr ? -1 : source->sourceLine;
  diagnostic.channelOrOutput = channelOrOutput;
  diagnostic.outputClass = "none";
  diagnostic.stateSource = "template-static";
  diagnostic.message = message;
  diagnostic.action = SVGDiagnosticAction::Rejected;
  options.diagnostics->push_back(std::move(diagnostic));
}

void ReportBudgetFailure(const SVGExportOptions& options, std::vector<std::string>* warnings,
                         const SVGExportBudget& budget, const std::string& instancePath,
                         const Node* source, const char* channelOrOutput,
                         const char* fallbackReason) {
  std::string reason = budget.failureReason();
  if (reason.empty()) {
    reason = fallbackReason;
  }
  const std::string message = "native trim reveal exceeded the shared quota (" + reason + ").";
  const std::string failurePath =
      budget.failureInstancePath().empty() ? instancePath : budget.failureInstancePath();
  const Node* failureSource = budget.failureNode() != nullptr ? budget.failureNode() : source;
  ReportFailure(options, warnings, failurePath, failureSource, REASON_BUDGET_EXCEEDED,
                channelOrOutput, message);
}

bool EnsureRevealBudgetReserved(const std::shared_ptr<SVGExportBudget>& budget, SVGBudgetKind kind,
                                size_t amount, const std::string& instancePath, const Node* source,
                                const char* channelOrOutput, const char* limitReason,
                                const SVGExportOptions& options,
                                std::vector<std::string>* warnings) {
  if (budget == nullptr) {
    return false;
  }
  if (budget->remaining(kind) >= amount) {
    return true;
  }
  budget->consume(kind, amount, instancePath, source);
  ReportBudgetFailure(options, warnings, *budget, instancePath, source, channelOrOutput,
                      limitReason);
  return false;
}

bool SamePoint(const tgfx::Point& point, const tgfx::Point& other) {
  return point.x == other.x && point.y == other.y;
}

bool SamePoint(const tgfx::Point& point, float x, float y) {
  return point.x == x && point.y == y;
}

bool IsFiniteTGFXPoint(const tgfx::Point& point) {
  return std::isfinite(point.x) && std::isfinite(point.y);
}

bool IsSupportedAnimationSelection(const SVGAnimationOptions& options, const Animation* animation) {
  switch (options.selection) {
    case SVGAnimationSelection::Default:
      return true;
    case SVGAnimationSelection::Named:
      return animation != nullptr && animation->id == options.animationId;
    case SVGAnimationSelection::All:
      return false;
  }
  return false;
}

bool IsSupportedLayer(const Layer* layer) {
  if (layer == nullptr || !layer->visible || layer->alpha != 1.0f ||
      layer->blendMode != BlendMode::Normal || !layer->antiAlias || !layer->passThroughBackground ||
      !layer->groupOpacity) {
    return false;
  }
  if (!layer->children.empty() || layer->composition != nullptr || layer->externalDoc != nullptr ||
      !layer->compositionFilePath.empty() || !layer->styles.empty() || !layer->filters.empty() ||
      layer->mask != nullptr || layer->hasScrollRect || layer->clipToBounds || layer->preserve3D ||
      !layer->timelines.empty() || layer->layout != LayoutMode::None) {
    return false;
  }
  if (HasLayer3DTransform(layer) || HasLayerTransformComponents(layer) ||
      HasPerspective(layer->matrix3D)) {
    return false;
  }
  if (layer->x != 0.0f || layer->y != 0.0f || layer->z != 0.0f || !layer->matrix.isIdentity() ||
      !layer->matrix3D.isIdentity() || layer->anchor.x != 0.0f || layer->anchor.y != 0.0f ||
      layer->anchorZ != 0.0f) {
    return false;
  }
  const Matrix matrix = BuildLayerMatrix(layer);
  return IsFiniteMatrix(matrix) && matrix.isIdentity();
}

bool ContainsNativeTrimElement(const std::vector<Element*>& elements, const Element* rectangle,
                               const Element* trimPath, const Element* stroke) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element == rectangle || element == trimPath || element == stroke) {
      return true;
    }
  }
  return false;
}

bool HasReusedNativeTrimNodes(const PAGXDocument* document, const Layer* layer,
                              const Element* rectangle, const Element* trimPath,
                              const Element* stroke) {
  for (const auto& nodePtr : document->nodes) {
    const Node* node = nodePtr.get();
    if (node == nullptr) {
      continue;
    }
    switch (node->nodeType()) {
      case NodeType::Layer: {
        const auto* other = static_cast<const Layer*>(node);
        if (other == layer) {
          break;
        }
        if (other->mask == layer ||
            ContainsNativeTrimElement(other->contents, rectangle, trimPath, stroke)) {
          return true;
        }
        for (const auto* child : other->children) {
          if (child == layer) {
            return true;
          }
        }
        break;
      }
      case NodeType::Group:
      case NodeType::TextBox: {
        const auto* group = static_cast<const Group*>(node);
        if (ContainsNativeTrimElement(group->elements, rectangle, trimPath, stroke)) {
          return true;
        }
        break;
      }
      case NodeType::Composition: {
        const auto* composition = static_cast<const Composition*>(node);
        for (const auto* member : composition->layers) {
          if (member == layer) {
            return true;
          }
        }
        break;
      }
      default:
        break;
    }
  }
  return false;
}

bool IsSupportedTrimPath(const TrimPath* trimPath) {
  return trimPath != nullptr && trimPath->start == 0.0f && trimPath->end == 0.0f &&
         trimPath->offset == 0.0f && trimPath->type == TrimType::Separate;
}

bool IsSupportedSolidColor(const Color& color) {
  if (!std::isfinite(color.red) || !std::isfinite(color.green) || !std::isfinite(color.blue) ||
      !std::isfinite(color.alpha)) {
    return false;
  }
  if (color.colorSpace != ColorSpace::SRGB || color.alpha != 1.0f) {
    return false;
  }
  return color.red >= 0.0f && color.red <= 1.0f && color.green >= 0.0f && color.green <= 1.0f &&
         color.blue >= 0.0f && color.blue <= 1.0f;
}

bool IsSupportedStroke(const Stroke* stroke) {
  if (stroke == nullptr || stroke->color == nullptr ||
      stroke->color->nodeType() != NodeType::SolidColor) {
    return false;
  }
  if (!std::isfinite(stroke->width) || stroke->width <= 0.0f || stroke->alpha != 1.0f ||
      stroke->blendMode != BlendMode::Normal || stroke->cap != LineCap::Butt ||
      stroke->join != LineJoin::Miter || stroke->miterLimit != 4.0f || stroke->dashes.size() != 0 ||
      stroke->dashOffset != 0.0f || stroke->dashAdaptive || stroke->align != StrokeAlign::Center ||
      stroke->placement != LayerPlacement::Background) {
    return false;
  }
  const auto* solidColor = static_cast<const SolidColor*>(stroke->color);
  return IsSupportedSolidColor(solidColor->color);
}

bool IsSupportedRectangle(const Rectangle* rectangle, Point* outCenter, Size* outSize) {
  if (rectangle == nullptr || rectangle->roundness != 0.0f || rectangle->reversed) {
    return false;
  }
  const Point center = rectangle->renderPosition();
  const Size size = rectangle->renderSize();
  if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(size.width) ||
      !std::isfinite(size.height)) {
    return false;
  }
  if (size.width < MIN_RECTANGLE_EXTENT || size.height < MIN_RECTANGLE_EXTENT) {
    return false;
  }
  *outCenter = center;
  *outSize = size;
  return true;
}

bool DecomposePositiveFloat(float value, uint64_t* outSignificand, int* outExponent) {
  if (outSignificand == nullptr || outExponent == nullptr || !std::isfinite(value) ||
      value <= 0.0f) {
    return false;
  }
  uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  const uint32_t exponentBits = (bits >> 23) & 0xFFu;
  const uint32_t fractionBits = bits & 0x7FFFFFu;
  if ((bits & 0x80000000u) != 0u || exponentBits == 0xFFu ||
      (exponentBits == 0u && fractionBits == 0u)) {
    return false;
  }
  if (exponentBits == 0u) {
    *outSignificand = fractionBits;
    *outExponent = -149;
    return true;
  }
  *outSignificand = (uint32_t{1} << 23) | fractionBits;
  *outExponent = static_cast<int>(exponentBits) - 127 - 23;
  return true;
}

int CountTrailingZeroBits(uint64_t value) {
  int count = 0;
  while (value != 0 && (value & 1u) == 0u) {
    value >>= 1;
    ++count;
  }
  return count;
}

uint64_t GreatestCommonDivisor(uint64_t left, uint64_t right) {
  while (right != 0) {
    const uint64_t remainder = left % right;
    left = right;
    right = remainder;
  }
  return left;
}

void CancelSharedFactor(uint64_t* left, uint64_t* right) {
  const uint64_t divisor = GreatestCommonDivisor(*left, *right);
  if (divisor > 1) {
    *left /= divisor;
    *right /= divisor;
  }
}

bool IsExactlyRepresentableMicrosecondClock(int64_t durationFrames, float frameRate,
                                            int64_t durationUs) {
  if (durationFrames <= 0 || durationUs <= 0) {
    return false;
  }
  uint64_t significand = 0;
  int exponent = 0;
  if (!DecomposePositiveFloat(frameRate, &significand, &exponent)) {
    return false;
  }
  uint64_t frames = static_cast<uint64_t>(durationFrames);
  uint64_t microseconds = static_cast<uint64_t>(durationUs);
  const int frameTwos = CountTrailingZeroBits(frames);
  const int microsecondTwos = CountTrailingZeroBits(microseconds);
  const int rateTwos = CountTrailingZeroBits(significand);
  frames >>= frameTwos;
  microseconds >>= microsecondTwos;
  significand >>= rateTwos;
  // frameRate = significand * 2^exponent, and 1e6 = 5^6 * 2^6. The mathematical
  // duration * 1e6 / frameRate equals durationUs only when both the power of two and the odd
  // factor products match exactly.
  if (frameTwos + 6 != rateTwos + exponent + microsecondTwos) {
    return false;
  }
  uint64_t fiveSixths = 15625;
  CancelSharedFactor(&frames, &microseconds);
  CancelSharedFactor(&frames, &significand);
  CancelSharedFactor(&fiveSixths, &microseconds);
  CancelSharedFactor(&fiveSixths, &significand);
  return frames == 1 && fiveSixths == 1 && microseconds == 1 && significand == 1;
}

bool IsExactMicrosecondDuration(const Animation* animation, int64_t durationUs) {
  if (animation == nullptr || animation->duration <= 0 || durationUs <= 0 ||
      !std::isfinite(animation->frameRate) || animation->frameRate <= 0.0f) {
    return false;
  }
  if (animation->duration > MAX_EXACT_DOUBLE_INTEGER || durationUs > MAX_EXACT_DOUBLE_INTEGER) {
    return false;
  }
  int64_t runtimeDurationUs = 0;
  if (!AnimationDurationUs(animation, &runtimeDurationUs) || runtimeDurationUs != durationUs) {
    return false;
  }
  return IsExactlyRepresentableMicrosecondClock(animation->duration, animation->frameRate,
                                                durationUs);
}

bool EvaluateChannelFloat(const Channel* channel, int64_t microseconds, float frameRate,
                          float* outValue) {
  if (channel == nullptr || outValue == nullptr) {
    return false;
  }
  const KeyValue value = channel->evaluateAt(microseconds, frameRate);
  const auto* number = std::get_if<float>(&value);
  if (number == nullptr || !std::isfinite(*number)) {
    return false;
  }
  *outValue = *number;
  return true;
}

bool ValidateRuntimeReveal(const Animation* animation, const Channel* channel, int64_t durationUs) {
  const float frameRate = animation->frameRate;
  float startValue = 0.0f;
  if (!EvaluateChannelFloat(channel, 0, frameRate, &startValue) || startValue != 0.0f) {
    return false;
  }
  float endValue = 0.0f;
  if (!EvaluateChannelFloat(channel, durationUs, frameRate, &endValue) || endValue != 1.0f) {
    return false;
  }
  int64_t contentUs = 0;
  if (!ResolveContentTime(0, 0, durationUs, LoopMode::Once, &contentUs) || contentUs != 0) {
    return false;
  }
  return ResolveContentTime(durationUs, 0, durationUs, LoopMode::Once, &contentUs) &&
         contentUs == durationUs;
}

bool ValidateRevealAnimation(PAGXDocument* document, const Animation* animation,
                             const TrimPath* trimPath, int64_t* outDurationUs,
                             const Channel** outChannel) {
  if (document == nullptr || animation == nullptr || trimPath == nullptr ||
      outDurationUs == nullptr || outChannel == nullptr) {
    return false;
  }
  if (animation->loop != LoopMode::Once || !std::isfinite(animation->frameRate) ||
      animation->frameRate <= 0.0f || animation->duration <= 0) {
    return false;
  }
  int64_t durationUs = 0;
  if (!AnimationDurationUs(animation, &durationUs) || durationUs <= 0 ||
      !IsExactMicrosecondDuration(animation, durationUs)) {
    return false;
  }
  if (animation->objects.size() != 1 || animation->objects[0] == nullptr) {
    return false;
  }
  const AnimationObject* object = animation->objects[0];
  if (object->nodeType() != NodeType::AnimationObject || object->channels.size() != 1 ||
      object->channels[0] == nullptr) {
    return false;
  }
  const Channel* channel = object->channels[0];
  const Node* target = document->findNode(object->target);
  if (target == nullptr || target != static_cast<const Node*>(trimPath)) {
    return false;
  }
  if (channel->name != "end" || channel->valueType() != ChannelValueType::Float) {
    return false;
  }
  std::string reason = {};
  if (!ValidateAnimationChannel(trimPath, channel, &reason)) {
    return false;
  }
  const auto* typed = static_cast<const TypedChannel<float>*>(channel);
  if (typed->keyframes.size() != 2) {
    return false;
  }
  const Keyframe<float>& first = typed->keyframes[0];
  const Keyframe<float>& second = typed->keyframes[1];
  if (first.time != ZeroFrame || !std::isfinite(first.value) || first.value != 0.0f ||
      first.interpolation != KeyframeInterpolationType::Linear ||
      second.time != animation->duration || !std::isfinite(second.value) || second.value != 1.0f ||
      second.interpolation != KeyframeInterpolationType::Linear) {
    return false;
  }
  if (!ValidateRuntimeReveal(animation, channel, durationUs)) {
    return false;
  }
  *outDurationUs = durationUs;
  *outChannel = channel;
  return true;
}

TrimClosureState TrimClosureAt(const Channel* channel, int64_t microseconds, float frameRate,
                               float totalLength) {
  float end = 0.0f;
  if (!EvaluateChannelFloat(channel, microseconds, frameRate, &end)) {
    return TrimClosureState::Unknown;
  }
  if (end <= 0.0f) {
    return TrimClosureState::Open;
  }
  if (end >= 1.0f) {
    return TrimClosureState::Closed;
  }
  // Matches TrimPathEffect::filterPath for start = 0 and one closed contour: only a nearly full
  // local range is closed explicitly.
  const float segmentStart = 0.0f * totalLength;
  const float segmentEnd = end * totalLength;
  const float contourStart = 0.0f;
  const float contourLength = totalLength;
  if (!(segmentStart < contourLength && segmentEnd > contourStart)) {
    return TrimClosureState::Open;
  }
  const float localStart = std::max(0.0f, segmentStart - contourStart);
  const float localEnd = std::min(contourLength, segmentEnd - contourStart);
  if (std::fabs(localStart) <= TRIM_CLOSE_TOLERANCE &&
      std::fabs(localEnd - contourLength) <= TRIM_CLOSE_TOLERANCE) {
    return TrimClosureState::Closed;
  }
  return TrimClosureState::Open;
}

bool ComputeCloseAtUs(const Channel* channel, float frameRate, int64_t durationUs,
                      float totalLength, int64_t* outCloseAtUs) {
  if (outCloseAtUs == nullptr) {
    return false;
  }
  const TrimClosureState atOne = TrimClosureAt(channel, 1, frameRate, totalLength);
  if (atOne == TrimClosureState::Unknown) {
    return false;
  }
  if (atOne == TrimClosureState::Closed) {
    *outCloseAtUs = 1;
    return true;
  }
  const TrimClosureState atEnd = TrimClosureAt(channel, durationUs, frameRate, totalLength);
  if (atEnd != TrimClosureState::Closed) {
    return false;
  }
  // Linear 0 -> 1 keyframes make the closure predicate monotone in microseconds, so binary search
  // finds the first tick where the old Separate trim already produces a closed contour.
  int64_t low = 1;
  int64_t high = durationUs;
  while (low + 1 < high) {
    const int64_t mid = low + (high - low) / 2;
    const TrimClosureState state = TrimClosureAt(channel, mid, frameRate, totalLength);
    if (state == TrimClosureState::Unknown) {
      return false;
    }
    if (state == TrimClosureState::Closed) {
      high = mid;
    } else {
      low = mid;
    }
  }
  *outCloseAtUs = high;
  return *outCloseAtUs > 0 && *outCloseAtUs <= durationUs;
}

struct RectangleOutlineInfo {
  tgfx::Point start = {};
  std::array<tgfx::Point, 4> lineEnds = {};
  size_t lineCount = 0;
  float left = 0.0f;
  float top = 0.0f;
  float right = 0.0f;
  float bottom = 0.0f;
};

enum class RectangleOutlineValidation {
  Valid,
  NumericDegeneration,
  InvalidStructure,
};

// Mirrors the rectangle bounds arithmetic only to attribute a backend false to legal-input
// numeric overflow/collapse rather than a backend failure.
bool IsRectangleRangeDegenerate(const Point& center, const Size& size) {
  const float width = std::max(size.width, MIN_RECTANGLE_EXTENT);
  const float height = std::max(size.height, MIN_RECTANGLE_EXTENT);
  const float halfWidth = width * 0.5f;
  const float halfHeight = height * 0.5f;
  const float left = center.x - halfWidth;
  const float top = center.y - halfHeight;
  const float right = left + width;
  const float bottom = top + height;
  if (!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(right) ||
      !std::isfinite(bottom)) {
    return true;
  }
  return !(left < right) || !(top < bottom);
}

// Matches the shared measure kernel's coordinate/length numeric limits so only an out-of-range
// rectangle falls back; a normal rectangle's measure failure stays a backend failure.
bool IsRectangleMeasureNumericLimit(const RectangleOutlineInfo& info) {
  const double width = static_cast<double>(info.right) - static_cast<double>(info.left);
  const double height = static_cast<double>(info.bottom) - static_cast<double>(info.top);
  if (!std::isfinite(width) || !std::isfinite(height) || !(width > 0.0) || !(height > 0.0)) {
    return true;
  }
  const double maxCoordinate = std::max(std::max(std::fabs(static_cast<double>(info.left)),
                                                 std::fabs(static_cast<double>(info.right))),
                                        std::max(std::fabs(static_cast<double>(info.top)),
                                                 std::fabs(static_cast<double>(info.bottom))));
  const double floatMax = static_cast<double>(std::numeric_limits<float>::max());
  return maxCoordinate > floatMax / 64.0 || 2.0 * (width + height) > floatMax / 8.0;
}

RectangleOutlineValidation ValidateRectangleOutline(const tgfx::Path& path,
                                                    RectangleOutlineInfo* outInfo) {
  if (path.isInverseFillType()) {
    return RectangleOutlineValidation::InvalidStructure;
  }
  if (path.isEmpty()) {
    return RectangleOutlineValidation::NumericDegeneration;
  }
  const tgfx::Rect rawBounds = path.getBounds();
  if (!std::isfinite(rawBounds.left) || !std::isfinite(rawBounds.top) ||
      !std::isfinite(rawBounds.right) || !std::isfinite(rawBounds.bottom) ||
      !(rawBounds.width() > 0.0f) || !(rawBounds.height() > 0.0f)) {
    return RectangleOutlineValidation::NumericDegeneration;
  }
  tgfx::Rect bounds = {};
  bool closed = false;
  bool reversed = false;
  if (!path.isRect(&bounds, &closed, &reversed)) {
    return RectangleOutlineValidation::InvalidStructure;
  }
  if (!std::isfinite(bounds.left) || !std::isfinite(bounds.top) || !std::isfinite(bounds.right) ||
      !std::isfinite(bounds.bottom) || !(bounds.width() > 0.0f) || !(bounds.height() > 0.0f)) {
    return RectangleOutlineValidation::NumericDegeneration;
  }
  if (!closed || reversed) {
    return RectangleOutlineValidation::InvalidStructure;
  }
  size_t segmentIndex = 0;
  size_t moveCount = 0;
  size_t lineCount = 0;
  size_t closeCount = 0;
  bool sawClose = false;
  tgfx::Point start = {};
  tgfx::Point last = {};
  std::array<tgfx::Point, 4> lineEnds = {};
  for (const auto& segment : path) {
    if (sawClose) {
      return RectangleOutlineValidation::InvalidStructure;
    }
    switch (segment.verb) {
      case tgfx::PathVerb::Move: {
        if (segmentIndex != 0 || moveCount != 0 || !IsFiniteTGFXPoint(segment.points[0])) {
          return RectangleOutlineValidation::InvalidStructure;
        }
        start = segment.points[0];
        last = start;
        moveCount++;
        break;
      }
      case tgfx::PathVerb::Line: {
        if (moveCount != 1 || lineCount >= lineEnds.size() ||
            !IsFiniteTGFXPoint(segment.points[0]) || !IsFiniteTGFXPoint(segment.points[1]) ||
            !SamePoint(segment.points[0], last)) {
          return RectangleOutlineValidation::InvalidStructure;
        }
        lineEnds[lineCount] = segment.points[1];
        lineCount++;
        last = segment.points[1];
        break;
      }
      case tgfx::PathVerb::Close:
        if (moveCount != 1 || closeCount != 0) {
          return RectangleOutlineValidation::InvalidStructure;
        }
        closeCount++;
        sawClose = true;
        break;
      default:
        return RectangleOutlineValidation::InvalidStructure;
    }
    segmentIndex++;
  }
  if (moveCount != 1 || closeCount != 1 || lineCount < 3 || lineCount > 4) {
    return RectangleOutlineValidation::InvalidStructure;
  }
  if (lineCount == 4 && !SamePoint(lineEnds[3], start)) {
    return RectangleOutlineValidation::InvalidStructure;
  }
  const tgfx::Point& p1 = lineEnds[0];
  const tgfx::Point& p2 = lineEnds[1];
  const tgfx::Point& p3 = lineEnds[2];
  if (SamePoint(start, p1) || SamePoint(start, p2) || SamePoint(start, p3) || SamePoint(p1, p2) ||
      SamePoint(p1, p3) || SamePoint(p2, p3)) {
    return RectangleOutlineValidation::InvalidStructure;
  }
  if (!SamePoint(start, bounds.right, bounds.top) || !SamePoint(p1, bounds.right, bounds.bottom) ||
      !SamePoint(p2, bounds.left, bounds.bottom) || !SamePoint(p3, bounds.left, bounds.top)) {
    return RectangleOutlineValidation::InvalidStructure;
  }
  if (outInfo != nullptr) {
    outInfo->start = start;
    outInfo->lineEnds = lineEnds;
    outInfo->lineCount = lineCount;
    outInfo->left = bounds.left;
    outInfo->top = bounds.top;
    outInfo->right = bounds.right;
    outInfo->bottom = bounds.bottom;
  }
  return RectangleOutlineValidation::Valid;
}

enum class OutlineMeasureStatus {
  Ok,
  NumericLimit,
  BackendFailure,
};

OutlineMeasureStatus MeasureOutlineLength(const tgfx::Path& path, float* outLength) {
  if (outLength == nullptr) {
    return OutlineMeasureStatus::BackendFailure;
  }
  auto measure = tgfx::PathMeasure::MakeFrom(path);
  if (measure == nullptr) {
    return OutlineMeasureStatus::BackendFailure;
  }
  float length = 0.0f;
  do {
    const float contourLength = measure->getLength();
    if (!std::isfinite(contourLength)) {
      return OutlineMeasureStatus::NumericLimit;
    }
    if (contourLength < 0.0f) {
      return OutlineMeasureStatus::BackendFailure;
    }
    length += contourLength;
    if (!std::isfinite(length)) {
      return OutlineMeasureStatus::NumericLimit;
    }
  } while (measure->nextContour());
  if (length <= 0.0f) {
    return OutlineMeasureStatus::BackendFailure;
  }
  *outLength = length;
  return OutlineMeasureStatus::Ok;
}

bool IsSafeSerializedPathData(const std::string& pathData) {
  if (pathData.empty() || pathData.front() != 'M' || pathData.back() != 'Z') {
    return false;
  }
  for (char character : pathData) {
    const bool allowed = (character >= '0' && character <= '9') || character == 'M' ||
                         character == 'L' || character == 'Z' || character == '.' ||
                         character == '-' || character == ' ';
    if (!allowed) {
      return false;
    }
  }
  return true;
}

bool SamePathPoint(const pagx::Point& left, const tgfx::Point& right) {
  return left.x == right.x && left.y == right.y;
}

bool IsSafeSerializedFloatLiteral(const std::string& literal) {
  if (literal.empty()) {
    return false;
  }
  for (char character : literal) {
    const bool allowed =
        (character >= '0' && character <= '9') || character == '.' || character == '-';
    if (!allowed) {
      return false;
    }
  }
  return true;
}

// The exporter writes coordinate and dash values with FloatToString; reading them back as both
// float and double proves standard SVG number parsers see the exact serialized float value.
bool MatchSerializedFloatLiteral(const std::string& literal, float value, double* outDouble) {
  if (!std::isfinite(value) || literal.empty()) {
    return false;
  }
  char* floatEnd = nullptr;
  const float parsedFloat = std::strtof(literal.c_str(), &floatEnd);
  if (floatEnd != literal.c_str() + literal.size() || parsedFloat != value) {
    return false;
  }
  char* doubleEnd = nullptr;
  const double parsedDouble = std::strtod(literal.c_str(), &doubleEnd);
  if (doubleEnd != literal.c_str() + literal.size() || !std::isfinite(parsedDouble) ||
      parsedDouble != static_cast<double>(value)) {
    return false;
  }
  if (outDouble != nullptr) {
    *outDouble = parsedDouble;
  }
  return true;
}

// Knuth's error-free sum certifies that no rounding or swallowing happened in the double sum.
bool ExactDoubleSum(double left, double right, double* outValue) {
  if (outValue == nullptr) {
    return false;
  }
  const double sum = left + right;
  const double rightVirtual = sum - left;
  const double leftVirtual = sum - rightVirtual;
  const double error = (left - leftVirtual) + (right - rightVirtual);
  if (!std::isfinite(sum) || error != 0.0) {
    return false;
  }
  *outValue = sum;
  return true;
}

bool ExactDoubleDifference(double left, double right, double* outValue) {
  return ExactDoubleSum(left, -right, outValue);
}

bool ExactAxisAlignedSegmentLength(float x0, float y0, float x1, float y1, double* outLength) {
  if (outLength == nullptr) {
    return false;
  }
  double dx = 0.0;
  double dy = 0.0;
  if (!ExactDoubleDifference(static_cast<double>(x0), static_cast<double>(x1), &dx) ||
      !ExactDoubleDifference(static_cast<double>(y0), static_cast<double>(y1), &dy)) {
    return false;
  }
  if (dx != 0.0 && dy != 0.0) {
    return false;
  }
  double length = 0.0;
  if (!ExactDoubleSum(std::fabs(dx), std::fabs(dy), &length) || !std::isfinite(length) ||
      length < 0.0) {
    return false;
  }
  *outLength = length;
  return true;
}

bool IsExactlyRepresentableAsFloat(double value, float* outValue) {
  if (!std::isfinite(value)) {
    return false;
  }
  const double magnitude = std::fabs(value);
  const double floatMax = static_cast<double>(std::numeric_limits<float>::max());
  const double floatMin = static_cast<double>(std::numeric_limits<float>::denorm_min());
  if (magnitude > floatMax || (magnitude != 0.0 && magnitude < floatMin)) {
    return false;
  }
  const float converted = static_cast<float>(value);
  if (!std::isfinite(converted) || static_cast<double>(converted) != value) {
    return false;
  }
  if (outValue != nullptr) {
    *outValue = converted;
  }
  return true;
}

// Mirrors SkPoint::Length for one axis-aligned edge and requires its float result, exact delta,
// and exact length to agree so nonzero min edges cannot round or underflow away.
bool ProveAxisAlignedEdgeLength(const pagx::Point& from, const pagx::Point& to, bool allowZero,
                                double* outExactLength) {
  if (outExactLength == nullptr || !std::isfinite(from.x) || !std::isfinite(from.y) ||
      !std::isfinite(to.x) || !std::isfinite(to.y)) {
    return false;
  }
  double dx = 0.0;
  double dy = 0.0;
  if (!ExactDoubleDifference(static_cast<double>(to.x), static_cast<double>(from.x), &dx) ||
      !ExactDoubleDifference(static_cast<double>(to.y), static_cast<double>(from.y), &dy)) {
    return false;
  }
  if (dx != 0.0 && dy != 0.0) {
    return false;
  }
  if (dx == 0.0 && dy == 0.0) {
    if (!allowZero) {
      return false;
    }
    *outExactLength = 0.0;
    return true;
  }
  const float floatDx = to.x - from.x;
  const float floatDy = to.y - from.y;
  if (!std::isfinite(floatDx) || !std::isfinite(floatDy) || static_cast<double>(floatDx) != dx ||
      static_cast<double>(floatDy) != dy) {
    return false;
  }
  const double exactLength = std::fabs(dx) + std::fabs(dy);
  if (!std::isfinite(exactLength) || !(exactLength > 0.0) ||
      !IsExactlyRepresentableAsFloat(exactLength, nullptr)) {
    return false;
  }
  const float mag2 = floatDx * floatDx + floatDy * floatDy;
  float backendLength = 0.0f;
  if (std::isfinite(mag2)) {
    backendLength = std::sqrt(mag2);
  } else {
    const double xx = static_cast<double>(floatDx);
    const double yy = static_cast<double>(floatDy);
    backendLength = static_cast<float>(std::sqrt(xx * xx + yy * yy));
  }
  if (!std::isfinite(backendLength) || static_cast<double>(backendLength) != exactLength) {
    return false;
  }
  *outExactLength = exactLength;
  return true;
}

enum class SerializedRectangleStatus {
  Ok,
  NoEquivalenceProof,
  InvalidSerialization,
};

SerializedRectangleStatus ValidateSerializedRectangle(const RectangleOutlineInfo& info,
                                                      const std::string& pathData,
                                                      float measuredLength) {
  if (!IsSafeSerializedPathData(pathData)) {
    return SerializedRectangleStatus::InvalidSerialization;
  }
  // PathDataFromSVGString parses with strtof like the SVG path reader, so exact point equality
  // proves every serialized edge reads back as the original float corner.
  const pagx::PathData parsed = pagx::PathDataFromSVGString(pathData);
  const auto& verbs = parsed.verbs();
  const auto& points = parsed.points();
  if (verbs.size() != info.lineCount + 2 || points.size() != info.lineCount + 1) {
    return SerializedRectangleStatus::InvalidSerialization;
  }
  if (verbs.front() != pagx::PathVerb::Move || verbs.back() != pagx::PathVerb::Close) {
    return SerializedRectangleStatus::InvalidSerialization;
  }
  for (size_t index = 1; index + 1 < verbs.size(); index++) {
    if (verbs[index] != pagx::PathVerb::Line) {
      return SerializedRectangleStatus::InvalidSerialization;
    }
  }
  if (!SamePathPoint(points[0], info.start)) {
    return SerializedRectangleStatus::NoEquivalenceProof;
  }
  for (size_t index = 0; index < info.lineCount; index++) {
    if (!SamePathPoint(points[index + 1], info.lineEnds[index])) {
      return SerializedRectangleStatus::NoEquivalenceProof;
    }
  }
  if (pagx::PathDataToSVGString(parsed) != pathData) {
    return SerializedRectangleStatus::InvalidSerialization;
  }
  // Standard SVG number readers in both float and double must read exact serialized values.
  for (const auto& point : points) {
    if (!MatchSerializedFloatLiteral(FloatToString(point.x), point.x, nullptr) ||
        !MatchSerializedFloatLiteral(FloatToString(point.y), point.y, nullptr)) {
      return SerializedRectangleStatus::NoEquivalenceProof;
    }
  }
  const std::string dashLiteral = FloatToString(measuredLength);
  if (!IsSafeSerializedFloatLiteral(dashLiteral)) {
    return SerializedRectangleStatus::InvalidSerialization;
  }
  double dashLengthDouble = 0.0;
  if (!(measuredLength > 0.0f) ||
      !MatchSerializedFloatLiteral(dashLiteral, measuredLength, &dashLengthDouble)) {
    return SerializedRectangleStatus::NoEquivalenceProof;
  }
  double runningSum = 0.0;
  float runningSumFloat = 0.0f;
  size_t positiveEdgeCount = 0;
  // Each edge delta, SkPoint::Length result, and running sum must be exact floats so PathKit
  // corner distances match without intermediate rounding or edge swallowing.
  for (size_t edgeIndex = 0; edgeIndex <= info.lineCount; edgeIndex++) {
    const bool closing = edgeIndex == info.lineCount;
    const pagx::Point& from = closing ? points[info.lineCount] : points[edgeIndex];
    const pagx::Point& to = closing ? points[0] : points[edgeIndex + 1];
    const bool allowZero = closing && info.lineCount == 4;
    double edgeLength = 0.0;
    if (!ProveAxisAlignedEdgeLength(from, to, allowZero, &edgeLength) ||
        (allowZero && edgeLength != 0.0)) {
      return SerializedRectangleStatus::NoEquivalenceProof;
    }
    if (edgeLength > 0.0) {
      positiveEdgeCount++;
    }
    if (!ExactDoubleSum(runningSum, edgeLength, &runningSum) ||
        !IsExactlyRepresentableAsFloat(runningSum, &runningSumFloat)) {
      return SerializedRectangleStatus::NoEquivalenceProof;
    }
  }
  if (positiveEdgeCount != 4 || runningSumFloat != measuredLength ||
      runningSum != static_cast<double>(measuredLength) || runningSum > dashLengthDouble) {
    return SerializedRectangleStatus::NoEquivalenceProof;
  }
  return SerializedRectangleStatus::Ok;
}

}  // namespace

SVGNativeTrimStatus PlanNativeTrimReveal(PAGXDocument* document, const SVGExportOptions& options,
                                         const std::shared_ptr<SVGExportBudget>& budget,
                                         std::vector<std::string>* warnings,
                                         SVGNativeTrimPlan* plan) {
  if (document == nullptr || budget == nullptr || plan == nullptr) {
    ReportFailure(options, warnings, "root", nullptr, REASON_INVALID_INPUT, "input",
                  "native trim reveal requires a non-null document, budget and plan.");
    return SVGNativeTrimStatus::Failed;
  }
  if (!options.exportAnimation || !document->isLayoutApplied() ||
      document->hasUnresolvedImports()) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  if (!std::isfinite(document->width) || document->width <= 0.0f ||
      !std::isfinite(document->height) || document->height <= 0.0f) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  if (document->viewModel != nullptr || !document->dataBinds.empty() ||
      !document->targetLayerId.empty() || document->outputBounds.has_value()) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  if (document->animations.size() != 1 || document->animations[0] == nullptr ||
      document->animations[0]->nodeType() != NodeType::Animation) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  const auto* animation = static_cast<const Animation*>(document->animations[0]);
  if (!IsSupportedAnimationSelection(options.animation, animation)) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  Layer* layer = nullptr;
  size_t layerIndex = 0;
  size_t nonNullLayerCount = 0;
  for (size_t index = 0; index < document->layers.size(); index++) {
    if (document->layers[index] == nullptr) {
      continue;
    }
    layer = document->layers[index];
    layerIndex = index;
    nonNullLayerCount++;
  }
  if (nonNullLayerCount != 1 || layer == nullptr || !document->ownsNode(layer) ||
      !IsSupportedLayer(layer)) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  if (layer->contents.size() != 3 || layer->contents[0] == nullptr ||
      layer->contents[1] == nullptr || layer->contents[2] == nullptr ||
      layer->contents[0]->nodeType() != NodeType::Rectangle ||
      layer->contents[1]->nodeType() != NodeType::TrimPath ||
      layer->contents[2]->nodeType() != NodeType::Stroke) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  auto* rectangle = static_cast<Rectangle*>(layer->contents[0]);
  auto* trimPath = static_cast<TrimPath*>(layer->contents[1]);
  auto* stroke = static_cast<Stroke*>(layer->contents[2]);
  if (!document->ownsNode(rectangle) || !document->ownsNode(trimPath) ||
      !document->ownsNode(stroke) ||
      HasReusedNativeTrimNodes(document, layer, rectangle, trimPath, stroke)) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  if (!IsSupportedTrimPath(trimPath) || !IsSupportedStroke(stroke)) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  const auto* solidColor = static_cast<const SolidColor*>(stroke->color);
  if (!document->ownsNode(solidColor)) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  Point center = {};
  Size size = {};
  if (!IsSupportedRectangle(rectangle, &center, &size)) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  int64_t durationUs = 0;
  const Channel* channel = nullptr;
  if (!ValidateRevealAnimation(document, animation, trimPath, &durationUs, &channel)) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  const std::string instancePath = LayerInstancePath(layerIndex);
  const bool numericRangeDegenerate = IsRectangleRangeDegenerate(center, size);
  const std::array<float, 4> cornerRoundness = {0.0f, 0.0f, 0.0f, 0.0f};
  tgfx::Path outline = {};
  if (!tgfx::MakeRectangleOutline(tgfx::Point::Make(center.x, center.y),
                                  tgfx::Size::Make(size.width, size.height), cornerRoundness, false,
                                  &outline)) {
    if (numericRangeDegenerate) {
      return SVGNativeTrimStatus::NotApplicable;
    }
    ReportFailure(options, warnings, instancePath, rectangle, REASON_GEOMETRY_FAILED,
                  CHANNEL_GEOMETRY, "native trim reveal rectangle geometry generation failed.");
    return SVGNativeTrimStatus::Failed;
  }
  RectangleOutlineInfo outlineInfo = {};
  const RectangleOutlineValidation outlineValidation =
      ValidateRectangleOutline(outline, &outlineInfo);
  if (outlineValidation == RectangleOutlineValidation::NumericDegeneration &&
      numericRangeDegenerate) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  if (outlineValidation != RectangleOutlineValidation::Valid) {
    ReportFailure(options, warnings, instancePath, rectangle, REASON_GEOMETRY_FAILED,
                  CHANNEL_GEOMETRY, "native trim reveal rectangle outline failed validation.");
    return SVGNativeTrimStatus::Failed;
  }
  float measuredLength = 0.0f;
  const OutlineMeasureStatus measureStatus = MeasureOutlineLength(outline, &measuredLength);
  if (measureStatus != OutlineMeasureStatus::Ok) {
    if (measureStatus == OutlineMeasureStatus::NumericLimit &&
        IsRectangleMeasureNumericLimit(outlineInfo)) {
      return SVGNativeTrimStatus::NotApplicable;
    }
    ReportFailure(options, warnings, instancePath, rectangle, REASON_GEOMETRY_FAILED,
                  CHANNEL_GEOMETRY, "native trim reveal rectangle outline measurement failed.");
    return SVGNativeTrimStatus::Failed;
  }
  int64_t closeAtUs = 0;
  if (!ComputeCloseAtUs(channel, animation->frameRate, durationUs, measuredLength, &closeAtUs)) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  // A tolerance close joins the trim endpoint back to the start; the residual must stay inside the
  // last edge so that closing chord stays collinear instead of cutting across a corner.
  double closingEdgeLength = 0.0;
  if (!ExactAxisAlignedSegmentLength(outlineInfo.left, outlineInfo.top, outlineInfo.right,
                                     outlineInfo.top, &closingEdgeLength) ||
      !(closingEdgeLength > static_cast<double>(TRIM_CLOSE_TOLERANCE))) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  const int rawPointCount = outline.countPoints();
  if (rawPointCount <= 0) {
    ReportFailure(options, warnings, instancePath, rectangle, REASON_GEOMETRY_FAILED,
                  CHANNEL_GEOMETRY, "native trim reveal rectangle outline has no points.");
    return SVGNativeTrimStatus::Failed;
  }
  std::string pathData = {};
  if (!TGFXPathToSVGString(outline, &pathData, PATH_SERIALIZATION_MAX_SEGMENTS,
                           PATH_SERIALIZATION_TOLERANCE)) {
    ReportFailure(options, warnings, instancePath, rectangle, REASON_GEOMETRY_FAILED,
                  CHANNEL_GEOMETRY, "native trim reveal path serialization failed.");
    return SVGNativeTrimStatus::Failed;
  }
  const SerializedRectangleStatus serializedStatus =
      ValidateSerializedRectangle(outlineInfo, pathData, measuredLength);
  if (serializedStatus == SerializedRectangleStatus::NoEquivalenceProof) {
    return SVGNativeTrimStatus::NotApplicable;
  }
  if (serializedStatus != SerializedRectangleStatus::Ok) {
    ReportFailure(options, warnings, instancePath, rectangle, REASON_GEOMETRY_FAILED,
                  CHANNEL_GEOMETRY, "native trim reveal serialized rectangle failed validation.");
    return SVGNativeTrimStatus::Failed;
  }
  // Candidate validation above is bounded by the four-point rectangle outline. Charge the shared
  // quota only after every proof succeeds so a NotApplicable fallback sees it unchanged.
  const auto pointCount = static_cast<size_t>(rawPointCount);
  if (!EnsureRevealBudgetReserved(budget, SVGBudgetKind::GeometryPoints, pointCount, instancePath,
                                  rectangle, CHANNEL_GEOMETRY, "budget exceeded: maxGeometryPoints",
                                  options, warnings) ||
      !EnsureRevealBudgetReserved(
          budget, SVGBudgetKind::GeneratedElements, GENERATED_REVEAL_ELEMENTS, instancePath, layer,
          "generatedElements", "budget exceeded: maxGeneratedElements", options, warnings)) {
    return SVGNativeTrimStatus::Failed;
  }
  if (!budget->consume(SVGBudgetKind::GeometryPoints, pointCount, instancePath, rectangle) ||
      !budget->consume(SVGBudgetKind::GeneratedElements, GENERATED_REVEAL_ELEMENTS, instancePath,
                       layer)) {
    ReportBudgetFailure(options, warnings, *budget, instancePath, rectangle, CHANNEL_GEOMETRY,
                        "budget exceeded: maxGeometryPoints");
    return SVGNativeTrimStatus::Failed;
  }
  SVGNativeTrimPlan result = {};
  result.pathData = std::move(pathData);
  result.strokeWidth = stroke->width;
  result.measuredLength = measuredLength;
  result.strokeColor = solidColor->color;
  result.durationUs = durationUs;
  result.closeAtUs = closeAtUs;
  *plan = std::move(result);
  return SVGNativeTrimStatus::Ready;
}

}  // namespace pagx
