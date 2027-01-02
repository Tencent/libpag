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

#include "pagx/PAGXExporter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <vector>
#include "base/utils/Log.h"
#include "pagx/PAGXChannelValidation.h"
#include "pagx/PAGXDefaults.h"
#include "pagx/PAGXDocument.h"
#include "pagx/SpringEasingRawMetadata.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/ColorMatrixFilter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/DataBind.h"
#include "pagx/nodes/DataConverter.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/State.h"
#include "pagx/nodes/StateMachine.h"
#include "pagx/nodes/StateMachineInput.h"
#include "pagx/nodes/StateMachineTimeline.h"
#include "pagx/nodes/StateRegion.h"
#include "pagx/nodes/StateTransition.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/nodes/TransitionCondition.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/nodes/ViewModel.h"
#include "pagx/nodes/ViewModelProperty.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/types/Data.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ImageMime.h"
#include "pagx/utils/ImportFormat.h"
#include "pagx/utils/OutputView.h"
#include "pagx/utils/PAGXArchiveWriter.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/TextureFilterUtils.h"
#include "pagx/xml/XMLBuilder.h"

namespace pagx {

// Serializes a document into XML while handing image payloads to the archive. The builder,
// options and archive live on the object, so the write functions that only forward to one
// another do not have to carry them through every signature.
class PAGXSerializer {
 public:
  PAGXSerializer(const PAGXExporter::Options& options, PAGXArchiveWriter* archive);

  std::string serialize(const PAGXDocument& doc);

 private:
  void writeLayer(const Layer* node);
  void writeVectorElement(const Element* node);
  void writeResource(const Node* node);
  void writeColorSource(const ColorSource* node);
  void writeImageReference(const Image* image);

  XMLBuilder _xml;
  const PAGXExporter::Options& _options;
  PAGXArchiveWriter* _archive = nullptr;
  const PAGXDocument* _doc = nullptr;
};

//==============================================================================
// Helper functions for converting types to strings
//==============================================================================

//==============================================================================
// Image references
//==============================================================================

// Resolves the `image` attribute value. Without an archive the image keeps its external source;
// with one the image is replaced by the entry path the archive assigned, so its payload is stored
// in the archive instead of being inlined. Shared by the Image resource `source` and by inline
// `image` references; the `@id` form is the caller's decision.
static std::string ImageSourceForXML(const Image* image, PAGXArchiveWriter* archive) {
  if (archive != nullptr) {
    return archive->AddImage(image);
  }
  if (!image->filePath.empty()) {
    return image->filePath;
  }
  return image->data != nullptr ? ImageDataUri(image->data->bytes(), image->data->size())
                                : std::string();
}

// Writes an `image` attribute for ImagePattern / Glyph references. A referenced resource keeps its
// `@id` form in both export modes; only anonymous images resolve to an inline source.
void PAGXSerializer::writeImageReference(const Image* image) {
  auto& xml = _xml;
  if (image == nullptr) {
    return;
  }
  if (!image->id.empty()) {
    xml.addAttribute("image", "@" + image->id);
    return;
  }
  auto source = ImageSourceForXML(image, _archive);
  if (!source.empty()) {
    xml.addAttribute("image", source);
  }
}

static std::string PointToString(const Point& p) {
  return FloatToString(p.x) + "," + FloatToString(p.y);
}

static std::string SizeToString(const Size& s) {
  return FloatToString(s.width) + "," + FloatToString(s.height);
}

static std::string RectToString(const Rect& r) {
  return FloatToString(r.x) + "," + FloatToString(r.y) + "," + FloatToString(r.width) + "," +
         FloatToString(r.height);
}

static std::string FloatListToString(const float* values, size_t count) {
  std::string result;
  result.reserve(count * 8);
  for (size_t i = 0; i < count; i++) {
    if (i > 0) {
      result += ",";
    }
    result += FloatToString(values[i]);
  }
  return result;
}

static std::string FloatListToString(const std::vector<float>& values) {
  return FloatListToString(values.data(), values.size());
}

static std::string Uint32ListToString(const std::vector<uint32_t>& values) {
  std::string result;
  result.reserve(values.size() * 4);
  for (size_t i = 0; i < values.size(); i++) {
    if (i > 0) {
      result += ",";
    }
    result += std::to_string(values[i]);
  }
  return result;
}

static std::string Base64StringListToString(const std::vector<std::string>& values) {
  std::string result;
  for (size_t i = 0; i < values.size(); i++) {
    if (i > 0) {
      result += ",";
    }
    if (!values[i].empty()) {
      result += Base64Encode(reinterpret_cast<const uint8_t*>(values[i].data()), values[i].size());
    }
  }
  return result;
}
static std::string ViewModelPropertyTypeToString(ViewModelPropertyType t) {
  switch (t) {
    case ViewModelPropertyType::Number:
      return "Number";
    case ViewModelPropertyType::String:
      return "String";
    case ViewModelPropertyType::Boolean:
      return "Boolean";
    case ViewModelPropertyType::Color:
      return "Color";
    case ViewModelPropertyType::Image:
      return "Image";
    case ViewModelPropertyType::ViewModel:
      return "ViewModel";
    case ViewModelPropertyType::Enum:
      return "Enum";
    case ViewModelPropertyType::Trigger:
      return "Trigger";
  }
  return "Number";
}

static std::string DataBindDirectionToString(DataBindDirection f) {
  switch (f) {
    case DataBindDirection::ToTarget:
      return "ToTarget";
    case DataBindDirection::ToSource:
      return "ToSource";
    case DataBindDirection::TwoWay:
      return "TwoWay";
    case DataBindDirection::Once:
      return "Once";
  }
  return "ToTarget";
}

static std::string PointListToString(const std::vector<Point>& points) {
  std::string result = {};
  result.reserve(points.size() * 12);
  for (size_t i = 0; i < points.size(); i++) {
    if (i > 0) {
      result += ";";
    }
    result += FloatToString(points[i].x) + "," + FloatToString(points[i].y);
  }
  return result;
}

static bool ShouldSkipPosition(const Point& position, const Point& defaultPos, float left,
                               float top, float right, float bottom, float centerX, float centerY) {
  bool hasH = !std::isnan(left) || !std::isnan(right) || !std::isnan(centerX);
  bool hasV = !std::isnan(top) || !std::isnan(bottom) || !std::isnan(centerY);
  bool xIsDefault =
      (std::isnan(defaultPos.x) && std::isnan(position.x)) || position.x == defaultPos.x;
  bool yIsDefault =
      (std::isnan(defaultPos.y) && std::isnan(position.y)) || position.y == defaultPos.y;
  return (hasH && hasV) || (xIsDefault && yIsDefault);
}

//==============================================================================
// Forward declarations
//==============================================================================

using Options = PAGXExporter::Options;

static void WriteLayerStyle(XMLBuilder& xml, const LayerStyle* node);
static void WriteLayerFilter(XMLBuilder& xml, const LayerFilter* node);
static void WriteAnimation(XMLBuilder& xml, const PAGXDocument* doc, const Animation* animation);

static void WriteCustomData(XMLBuilder& xml, const Node* node) {
  for (const auto& [key, value] : node->customData) {
    if (IsValidCustomDataKey(key)) {
      xml.addAttribute(("data-" + key).c_str(), value);
    }
  }
}

static std::string LoopModeToString(LoopMode loop) {
  switch (loop) {
    case LoopMode::Loop:
      return "loop";
    case LoopMode::PingPong:
      return "pingPong";
    case LoopMode::Once:
      return "once";
  }
  return "once";
}

static std::string KeyframeInterpolationToString(KeyframeInterpolationType interpolation) {
  switch (interpolation) {
    case KeyframeInterpolationType::None:
      return "none";
    case KeyframeInterpolationType::Bezier:
      return "bezier";
    case KeyframeInterpolationType::Hold:
      return "hold";
    case KeyframeInterpolationType::Spring:
      return "spring";
    case KeyframeInterpolationType::Linear:
      return "linear";
  }
  return "none";
}

static std::string SpringEasingModelToString(SpringEasingModel model) {
  switch (model) {
    case SpringEasingModel::NormalizedV1:
      return "normalized-v1";
    case SpringEasingModel::PhysicalV1:
      return "physical-v1";
  }
  return {};
}

static KeyframeInterpolationType ResolveExportInterpolation(
    KeyframeInterpolationType interpolation, const SpringEasing& spring,
    const SpringEasingRawDeclaration* rawSpring) {
  if (interpolation != KeyframeInterpolationType::Spring || rawSpring != nullptr) {
    return interpolation;
  }
  if (SpringEasingModelToString(spring.model).empty()) {
    return KeyframeInterpolationType::Linear;
  }
  return interpolation;
}

static void WriteSpringEasing(XMLBuilder& xml, const SpringEasing& spring,
                              const SpringEasingRawDeclaration* rawSpring) {
  if (!spring.isValid() && rawSpring != nullptr) {
    for (const auto& [name, value] : rawSpring->attributes) {
      xml.addRequiredAttribute(name.c_str(), value);
    }
    return;
  }
  const std::string model = SpringEasingModelToString(spring.model);
  if (model.empty()) {
    return;
  }
  if (spring.model == SpringEasingModel::PhysicalV1) {
    if (std::isfinite(spring.stiffness)) {
      xml.addAttribute("springStiffness", FloatToString(spring.stiffness));
    }
    if (std::isfinite(spring.damping)) {
      xml.addAttribute("springDamping", FloatToString(spring.damping));
    }
    if (std::isfinite(spring.mass)) {
      xml.addAttribute("springMass", FloatToString(spring.mass));
    }
  } else if (std::isfinite(spring.bounce)) {
    xml.addAttribute("springBounce", FloatToString(spring.bounce));
  }
  xml.addAttribute("springModel", model);
}

template <typename T>
static std::string KeyframeValueToString(const T& value) {
  return std::to_string(value);
}

template <>
std::string KeyframeValueToString<float>(const float& value) {
  return FloatToString(value);
}

template <>
std::string KeyframeValueToString<bool>(const bool& value) {
  return value ? "true" : "false";
}

template <>
std::string KeyframeValueToString<std::string>(const std::string& value) {
  return value;
}

template <>
std::string KeyframeValueToString<ImageRef>(const ImageRef& value) {
  return "@" + value.id;
}

template <>
std::string KeyframeValueToString<Color>(const Color& value) {
  return ColorToHexString(value, value.alpha < 1.0f);
}

template <>
std::string KeyframeValueToString<Matrix>(const Matrix& value) {
  return MatrixToString(value);
}

template <>
std::string KeyframeValueToString<Matrix3D>(const Matrix3D& value) {
  std::string result;
  result.reserve(16 * 16);
  char buffer[32] = {};
  for (size_t i = 0; i < 16; ++i) {
    if (i > 0) {
      result += ",";
    }
    if (std::isfinite(value.values[i])) {
      std::snprintf(buffer, sizeof(buffer), "%.9g", value.values[i]);
      result += buffer;
    } else {
      result += "0";
    }
  }
  return result;
}

template <typename T>
static void WriteTypedChannel(XMLBuilder& xml, const PAGXDocument* doc,
                              const TypedChannel<T>* channel, const char* typeName) {
  xml.openElement("Channel");
  xml.addAttribute("id", channel->id);
  xml.addRequiredAttribute("name", channel->name);
  xml.addAttribute("type", typeName);
  xml.addAttribute("pivotInterpolation", channel->pivotInterpolation, false);
  xml.closeElementStart();
  for (size_t keyIndex = 0; keyIndex < channel->keyframes.size(); ++keyIndex) {
    const auto& key = channel->keyframes[keyIndex];
    size_t occurrence = 0;
    for (size_t previousIndex = 0; previousIndex < keyIndex; ++previousIndex) {
      const auto& previous = channel->keyframes[previousIndex];
      if (previous.time == key.time &&
          detail::SpringRawMetadataAccess::IsSameSpring(previous.spring, key.spring)) {
        ++occurrence;
      }
    }
    const auto* rawSpring = detail::SpringRawMetadataAccess::GetKeyframeRaw(doc, channel, key.time,
                                                                            key.spring, occurrence);
    xml.openElement("Key");
    xml.addRequiredAttribute("time", key.time);
    xml.addRequiredAttribute("value", KeyframeValueToString<T>(key.value));
    const auto interpolation = ResolveExportInterpolation(key.interpolation, key.spring, rawSpring);
    if (interpolation != KeyframeInterpolationType::Linear) {
      xml.addAttribute("interpolation", KeyframeInterpolationToString(interpolation));
    }
    if (key.bezierOut != Point{}) {
      xml.addAttribute("bezierOut", PointToString(key.bezierOut));
    }
    if (key.bezierIn != Point{}) {
      xml.addAttribute("bezierIn", PointToString(key.bezierIn));
    }
    if (interpolation == KeyframeInterpolationType::Spring) {
      WriteSpringEasing(xml, key.spring, rawSpring);
    }
    xml.closeElementSelfClosing();
  }
  xml.closeElement();
}

static void WriteChannel(XMLBuilder& xml, const PAGXDocument* doc, const Channel* channel) {
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      WriteTypedChannel(xml, doc, static_cast<const TypedChannel<float>*>(channel), "float");
      break;
    case ChannelValueType::Bool:
      WriteTypedChannel(xml, doc, static_cast<const TypedChannel<bool>*>(channel), "bool");
      break;
    case ChannelValueType::Int:
      WriteTypedChannel(xml, doc, static_cast<const TypedChannel<int>*>(channel), "int");
      break;
    case ChannelValueType::String:
      WriteTypedChannel(xml, doc, static_cast<const TypedChannel<std::string>*>(channel), "string");
      break;
    case ChannelValueType::ImageRef:
      WriteTypedChannel(xml, doc, static_cast<const TypedChannel<ImageRef>*>(channel), "image");
      break;
    case ChannelValueType::Color:
      WriteTypedChannel(xml, doc, static_cast<const TypedChannel<Color>*>(channel), "color");
      break;
    case ChannelValueType::Matrix:
      WriteTypedChannel(xml, doc, static_cast<const TypedChannel<Matrix>*>(channel), "matrix");
      break;
    case ChannelValueType::Matrix3D:
      WriteTypedChannel(xml, doc, static_cast<const TypedChannel<Matrix3D>*>(channel), "matrix3D");
      break;
    case ChannelValueType::PAGImage:
      // PAGImage channels carry a runtime-only decoded bitmap with no serializable form, so they
      // are intentionally not written; there is no matching import path in ParseChannel.
      break;
  }
}

static std::string TransitionConditionOpToString(TransitionConditionOp op) {
  switch (op) {
    case TransitionConditionOp::Equal:
      return "equal";
    case TransitionConditionOp::NotEqual:
      return "notEqual";
    case TransitionConditionOp::LessThan:
      return "lessThan";
    case TransitionConditionOp::LessThanOrEqual:
      return "lessThanOrEqual";
    case TransitionConditionOp::GreaterThan:
      return "greaterThan";
    case TransitionConditionOp::GreaterThanOrEqual:
      return "greaterThanOrEqual";
    case TransitionConditionOp::Trigger:
      return "trigger";
  }
  return "equal";
}

static void WriteCondition(XMLBuilder& xml, const TransitionCondition* condition,
                           const std::vector<StateMachineInput*>& inputs) {
  xml.openElement("Condition");
  xml.addAttribute("id", condition->id);
  xml.addRequiredAttribute("input", condition->inputName);
  xml.addRequiredAttribute("op", TransitionConditionOpToString(condition->op));
  if (condition->op != TransitionConditionOp::Trigger) {
    if (condition->op == TransitionConditionOp::Equal ||
        condition->op == TransitionConditionOp::NotEqual) {
      // Equal/NotEqual apply to both Bool and Number inputs. Look up the referenced input's type
      // so the matching value field is serialized. Fall back to Bool serialization when the input
      // is not found in sm->inputs (e.g. broken reference), which loses valueNumber for Number
      // conditions but keeps the document exportable.
      auto inputType = StateMachineInputType::Bool;
      for (const auto* input : inputs) {
        if (input != nullptr && input->name == condition->inputName) {
          inputType = input->type;
          break;
        }
      }
      if (inputType == StateMachineInputType::Number) {
        xml.addAttribute("value", FloatToString(condition->valueNumber));
      } else {
        xml.addAttribute("value", condition->valueBool ? "true" : "false");
      }
    } else {
      xml.addAttribute("value", FloatToString(condition->valueNumber));
    }
  }
  WriteCustomData(xml, condition);
  xml.closeElementSelfClosing();
}

static void WriteTransition(XMLBuilder& xml, const PAGXDocument* doc,
                            const StateTransition* transition,
                            const std::vector<StateMachineInput*>& inputs) {
  xml.openElement("Transition");
  xml.addAttribute("id", transition->id);
  xml.addRequiredAttribute("from", transition->from);
  xml.addRequiredAttribute("to", transition->to);
  xml.addRequiredAttribute("duration", transition->duration);
  xml.addAttribute("frameRate", transition->frameRate, 60.0f);
  const auto* rawSpring =
      detail::SpringRawMetadataAccess::GetTransitionRaw(doc, transition, transition->spring);
  const auto interpolation =
      ResolveExportInterpolation(transition->interpolation, transition->spring, rawSpring);
  if (interpolation != KeyframeInterpolationType::Linear) {
    xml.addAttribute("interpolation", KeyframeInterpolationToString(interpolation));
    if (interpolation == KeyframeInterpolationType::Bezier) {
      if (transition->bezierOut != Point{}) {
        xml.addAttribute("bezierOut", PointToString(transition->bezierOut));
      }
      if (transition->bezierIn != Point{}) {
        xml.addAttribute("bezierIn", PointToString(transition->bezierIn));
      }
    }
  }
  if (interpolation == KeyframeInterpolationType::Spring) {
    WriteSpringEasing(xml, transition->spring, rawSpring);
  }
  if (transition->enableEarlyExit) {
    xml.addAttribute("earlyExit", "true");
  }
  if (transition->pauseOnExit) {
    xml.addAttribute("pauseOnExit", "true");
  }
  WriteCustomData(xml, transition);
  xml.closeElementStart();
  for (const auto* condition : transition->conditions) {
    if (condition != nullptr) {
      WriteCondition(xml, condition, inputs);
    }
  }
  xml.closeElement();
}

static void WriteStateRegion(XMLBuilder& xml, const PAGXDocument* doc, const StateRegion* region,
                             const std::vector<StateMachineInput*>& inputs) {
  xml.openElement("StateRegion");
  xml.addAttribute("id", region->id);
  xml.addRequiredAttribute("name", region->name);
  xml.addRequiredAttribute("initialState", region->initialState);
  WriteCustomData(xml, region);
  xml.closeElementStart();

  xml.openElement("States");
  xml.closeElementStart();
  for (const auto* state : region->states) {
    if (state == nullptr) continue;
    xml.openElement("State");
    xml.addAttribute("id", state->id);
    xml.addRequiredAttribute("name", state->name);
    if (state->stateType() == StateType::Animation) {
      auto* animState = static_cast<const AnimationState*>(state);
      if (!animState->animationId.empty()) {
        xml.addAttribute("animation", "@" + animState->animationId);
      }
    }
    xml.closeElementSelfClosing();
  }
  xml.closeElement();

  xml.openElement("Transitions");
  xml.closeElementStart();
  for (const auto* transition : region->transitions) {
    if (transition != nullptr) {
      WriteTransition(xml, doc, transition, inputs);
    }
  }
  xml.closeElement();

  xml.closeElement();
}

static void WriteStateMachine(XMLBuilder& xml, const PAGXDocument* doc, const StateMachine* sm) {
  if (sm == nullptr) {
    return;
  }
  xml.openElement("StateMachine");
  xml.addAttribute("id", sm->id);
  WriteCustomData(xml, sm);
  xml.closeElementStart();

  if (!sm->inputs.empty()) {
    xml.openElement("Inputs");
    xml.closeElementStart();
    for (const auto* input : sm->inputs) {
      if (input == nullptr) continue;
      xml.openElement("Input");
      xml.addAttribute("id", input->id);
      xml.addRequiredAttribute("name", input->name);
      std::string typeStr;
      switch (input->type) {
        case StateMachineInputType::Bool:
          typeStr = "bool";
          if (input->defaultBool) xml.addAttribute("default", "true");
          break;
        case StateMachineInputType::Number:
          typeStr = "number";
          if (input->defaultNumber != 0.0f)
            xml.addAttribute("default", FloatToString(input->defaultNumber));
          break;
        case StateMachineInputType::Trigger:
          typeStr = "trigger";
          break;
      }
      xml.addRequiredAttribute("type", typeStr);
      xml.closeElementSelfClosing();
    }
    xml.closeElement();
  }

  for (const auto* region : sm->regions) {
    if (region != nullptr) {
      WriteStateRegion(xml, doc, region, sm->inputs);
    }
  }

  xml.closeElement();
}

static void WriteAnimation(XMLBuilder& xml, const PAGXDocument* doc, const Animation* animation) {
  if (animation == nullptr) {
    return;
  }
  xml.openElement("Animation");
  xml.addAttribute("id", animation->id);
  xml.addRequiredAttribute("duration", animation->duration);
  xml.addAttribute("frameRate", animation->frameRate, 60.0f);
  xml.addAttribute("loop", LoopModeToString(animation->loop));
  xml.closeElementStart();
  for (const auto* object : animation->objects) {
    xml.openElement("Object");
    xml.addAttribute("id", object->id);
    xml.addRequiredAttribute("target", object->target);
    xml.closeElementStart();
    for (const auto* ch : object->channels) {
      WriteChannel(xml, doc, ch);
    }
    xml.closeElement();
  }
  xml.closeElement();
}

//==============================================================================
// ColorStop and ColorSource writing
//==============================================================================

static bool WriteColorAttribute(XMLBuilder& xml, const ColorSource* color) {
  if (!color) {
    return false;
  }
  if (!color->id.empty()) {
    xml.addAttribute("color", "@" + color->id);
    return false;
  }
  if (color->nodeType() == NodeType::SolidColor) {
    auto solid = static_cast<const SolidColor*>(color);
    xml.addAttribute("color", ColorToHexString(solid->color, solid->color.alpha < 1.0f));
    return false;
  }
  return true;
}

static void WriteColorStops(XMLBuilder& xml, const std::vector<ColorStop*>& stops) {
  for (const auto* stop : stops) {
    xml.openElement("ColorStop");
    xml.addAttribute("id", stop->id);
    xml.addRequiredAttribute("offset", stop->offset);
    xml.addRequiredAttribute("color", ColorToHexString(stop->color, stop->color.alpha < 1.0f));
    WriteCustomData(xml, stop);
    xml.closeElementSelfClosing();
  }
}

static void WriteGradientCommon(XMLBuilder& xml, const Gradient* gradient) {
  xml.addAttribute("fitsToGeometry", gradient->fitsToGeometry,
                   Default<LinearGradient>().fitsToGeometry);
  if (!gradient->matrix.isIdentity()) {
    xml.addAttribute("matrix", MatrixToString(gradient->matrix));
  }
  if (gradient->colorStops.empty()) {
    xml.closeElementSelfClosing();
  } else {
    xml.closeElementStart();
    WriteColorStops(xml, gradient->colorStops);
    xml.closeElement();
  }
}

void PAGXSerializer::writeColorSource(const ColorSource* node) {
  auto& xml = _xml;
  switch (node->nodeType()) {
    case NodeType::SolidColor: {
      auto solid = static_cast<const SolidColor*>(node);
      xml.openElement("SolidColor");
      xml.addAttribute("id", solid->id);
      xml.addAttribute("color", ColorToHexString(solid->color, solid->color.alpha < 1.0f));
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::LinearGradient: {
      auto grad = static_cast<const LinearGradient*>(node);
      xml.openElement("LinearGradient");
      xml.addAttribute("id", grad->id);
      if (grad->startPoint != Default<LinearGradient>().startPoint) {
        xml.addAttribute("startPoint", PointToString(grad->startPoint));
      }
      if (grad->endPoint != Default<LinearGradient>().endPoint) {
        xml.addAttribute("endPoint", PointToString(grad->endPoint));
      }
      WriteCustomData(xml, node);
      WriteGradientCommon(xml, grad);
      break;
    }
    case NodeType::RadialGradient: {
      auto grad = static_cast<const RadialGradient*>(node);
      xml.openElement("RadialGradient");
      xml.addAttribute("id", grad->id);
      if (grad->center != Default<RadialGradient>().center) {
        xml.addAttribute("center", PointToString(grad->center));
      }
      xml.addAttribute("radius", grad->radius, Default<RadialGradient>().radius);
      WriteCustomData(xml, node);
      WriteGradientCommon(xml, grad);
      break;
    }
    case NodeType::ConicGradient: {
      auto grad = static_cast<const ConicGradient*>(node);
      xml.openElement("ConicGradient");
      xml.addAttribute("id", grad->id);
      if (grad->center != Default<ConicGradient>().center) {
        xml.addAttribute("center", PointToString(grad->center));
      }
      xml.addAttribute("startAngle", grad->startAngle, Default<ConicGradient>().startAngle);
      xml.addAttribute("endAngle", grad->endAngle, Default<ConicGradient>().endAngle);
      WriteCustomData(xml, node);
      WriteGradientCommon(xml, grad);
      break;
    }
    case NodeType::DiamondGradient: {
      auto grad = static_cast<const DiamondGradient*>(node);
      xml.openElement("DiamondGradient");
      xml.addAttribute("id", grad->id);
      if (grad->center != Default<DiamondGradient>().center) {
        xml.addAttribute("center", PointToString(grad->center));
      }
      xml.addAttribute("radius", grad->radius, Default<DiamondGradient>().radius);
      WriteCustomData(xml, node);
      WriteGradientCommon(xml, grad);
      break;
    }
    case NodeType::ImagePattern: {
      auto pattern = static_cast<const ImagePattern*>(node);
      xml.openElement("ImagePattern");
      xml.addAttribute("id", pattern->id);
      writeImageReference(pattern->image);
      if (pattern->tileModeX != Default<ImagePattern>().tileModeX) {
        xml.addAttribute("tileModeX", TileModeToString(pattern->tileModeX));
      }
      if (pattern->tileModeY != Default<ImagePattern>().tileModeY) {
        xml.addAttribute("tileModeY", TileModeToString(pattern->tileModeY));
      }
      if (pattern->filterMode != Default<ImagePattern>().filterMode) {
        xml.addAttribute("filterMode", FilterModeToString(pattern->filterMode));
      }
      if (pattern->mipmapMode != Default<ImagePattern>().mipmapMode) {
        xml.addAttribute("mipmapMode", MipmapModeToString(pattern->mipmapMode));
      }
      if (pattern->scaleMode != Default<ImagePattern>().scaleMode) {
        xml.addAttribute("scaleMode", ScaleModeToString(pattern->scaleMode));
      }
      if (!pattern->matrix.isIdentity()) {
        xml.addAttribute("matrix", MatrixToString(pattern->matrix));
      }
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    default:
      break;
  }
}

//==============================================================================
// VectorElement writing
//==============================================================================

void PAGXSerializer::writeVectorElement(const Element* node) {
  auto& xml = _xml;
  switch (node->nodeType()) {
    case NodeType::Rectangle: {
      auto rect = static_cast<const Rectangle*>(node);
      xml.openElement("Rectangle");
      xml.addAttribute("id", rect->id);
      if (!ShouldSkipPosition(rect->position, Default<Rectangle>().position, rect->left, rect->top,
                              rect->right, rect->bottom, rect->centerX, rect->centerY)) {
        xml.addAttribute("position", PointToString(rect->position));
      }
      if (rect->size.width != 0 || rect->size.height != 0) {
        xml.addAttribute("size", SizeToString(rect->size));
      }
      xml.addAttribute("roundness", rect->roundness, Default<Rectangle>().roundness);
      xml.addOptionalAttribute("topLeftRadius", rect->topLeftRadius);
      xml.addOptionalAttribute("topRightRadius", rect->topRightRadius);
      xml.addOptionalAttribute("bottomRightRadius", rect->bottomRightRadius);
      xml.addOptionalAttribute("bottomLeftRadius", rect->bottomLeftRadius);
      xml.addAttribute("smoothness", rect->resolvedSmoothness(), Default<Rectangle>().smoothness);
      xml.addAttribute("reversed", rect->reversed, Default<Rectangle>().reversed);
      xml.addOptionalAttribute("left", rect->left);
      xml.addOptionalAttribute("right", rect->right);
      xml.addOptionalAttribute("top", rect->top);
      xml.addOptionalAttribute("bottom", rect->bottom);
      xml.addOptionalAttribute("centerX", rect->centerX);
      xml.addOptionalAttribute("centerY", rect->centerY);
      xml.addDimensionAttribute("width", rect->width, rect->percentWidth);
      xml.addDimensionAttribute("height", rect->height, rect->percentHeight);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::Ellipse: {
      auto ellipse = static_cast<const Ellipse*>(node);
      xml.openElement("Ellipse");
      xml.addAttribute("id", ellipse->id);
      if (!ShouldSkipPosition(ellipse->position, Default<Ellipse>().position, ellipse->left,
                              ellipse->top, ellipse->right, ellipse->bottom, ellipse->centerX,
                              ellipse->centerY)) {
        xml.addAttribute("position", PointToString(ellipse->position));
      }
      if (ellipse->size.width != 0 || ellipse->size.height != 0) {
        xml.addAttribute("size", SizeToString(ellipse->size));
      }
      xml.addAttribute("reversed", ellipse->reversed, Default<Ellipse>().reversed);
      xml.addOptionalAttribute("left", ellipse->left);
      xml.addOptionalAttribute("right", ellipse->right);
      xml.addOptionalAttribute("top", ellipse->top);
      xml.addOptionalAttribute("bottom", ellipse->bottom);
      xml.addOptionalAttribute("centerX", ellipse->centerX);
      xml.addOptionalAttribute("centerY", ellipse->centerY);
      xml.addDimensionAttribute("width", ellipse->width, ellipse->percentWidth);
      xml.addDimensionAttribute("height", ellipse->height, ellipse->percentHeight);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::Polystar: {
      auto polystar = static_cast<const Polystar*>(node);
      xml.openElement("Polystar");
      xml.addAttribute("id", polystar->id);
      if (!ShouldSkipPosition(polystar->position, Default<Polystar>().position, polystar->left,
                              polystar->top, polystar->right, polystar->bottom, polystar->centerX,
                              polystar->centerY)) {
        xml.addAttribute("position", PointToString(polystar->position));
      }
      xml.addAttribute("type", PolystarTypeToString(polystar->type));
      xml.addAttribute("pointCount", polystar->pointCount, Default<Polystar>().pointCount);
      xml.addAttribute("outerRadius", polystar->outerRadius, Default<Polystar>().outerRadius);
      xml.addAttribute("innerRadius", polystar->innerRadius, Default<Polystar>().innerRadius);
      xml.addAttribute("rotation", polystar->rotation, Default<Polystar>().rotation);
      xml.addAttribute("outerRoundness", polystar->outerRoundness,
                       Default<Polystar>().outerRoundness);
      xml.addAttribute("innerRoundness", polystar->innerRoundness,
                       Default<Polystar>().innerRoundness);
      xml.addAttribute("reversed", polystar->reversed, Default<Polystar>().reversed);
      xml.addOptionalAttribute("left", polystar->left);
      xml.addOptionalAttribute("right", polystar->right);
      xml.addOptionalAttribute("top", polystar->top);
      xml.addOptionalAttribute("bottom", polystar->bottom);
      xml.addOptionalAttribute("centerX", polystar->centerX);
      xml.addOptionalAttribute("centerY", polystar->centerY);
      xml.addDimensionAttribute("width", polystar->width, polystar->percentWidth);
      xml.addDimensionAttribute("height", polystar->height, polystar->percentHeight);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::Path: {
      auto path = static_cast<const Path*>(node);
      xml.openElement("Path");
      xml.addAttribute("id", path->id);
      if (path->data != nullptr && !path->data->id.empty()) {
        // Use the reference to PathData resource.
        xml.addAttribute("data", "@" + path->data->id);
      } else if (path->data != nullptr && !path->data->isEmpty()) {
        // Inline the path data.
        xml.addAttribute("data", PathDataToSVGString(*path->data));
      }
      xml.addAttribute("reversed", path->reversed, Default<Path>().reversed);
      if (!ShouldSkipPosition(path->position, {0, 0}, path->left, path->top, path->right,
                              path->bottom, path->centerX, path->centerY)) {
        xml.addAttribute("position", PointToString(path->position));
      }
      xml.addOptionalAttribute("left", path->left);
      xml.addOptionalAttribute("right", path->right);
      xml.addOptionalAttribute("top", path->top);
      xml.addOptionalAttribute("bottom", path->bottom);
      xml.addOptionalAttribute("centerX", path->centerX);
      xml.addOptionalAttribute("centerY", path->centerY);
      xml.addDimensionAttribute("width", path->width, path->percentWidth);
      xml.addDimensionAttribute("height", path->height, path->percentHeight);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::Text: {
      auto text = static_cast<const Text*>(node);
      xml.openElement("Text");
      xml.addAttribute("id", text->id);
      if (!text->text.empty()) {
        xml.addAttribute("text", text->text);
      }
      if (!ShouldSkipPosition(text->position, {0, 0}, text->left, text->top, text->right,
                              text->bottom, text->centerX, text->centerY)) {
        xml.addAttribute("position", PointToString(text->position));
      }
      xml.addAttribute("fontFamily", text->fontFamily);
      if (!text->fontStyle.empty()) {
        xml.addAttribute("fontStyle", text->fontStyle);
      }
      xml.addAttribute("fontSize", text->fontSize, Default<Text>().fontSize);
      xml.addAttribute("letterSpacing", text->letterSpacing, Default<Text>().letterSpacing);
      xml.addAttribute("fauxBold", text->fauxBold, Default<Text>().fauxBold);
      xml.addAttribute("fauxItalic", text->fauxItalic, Default<Text>().fauxItalic);
      if (text->textAnchor != Default<Text>().textAnchor) {
        xml.addAttribute("textAnchor", TextAnchorToString(text->textAnchor));
      }
      if (text->baseline != Default<Text>().baseline) {
        xml.addAttribute("baseline", TextBaselineToString(text->baseline));
      }
      xml.addAttribute("emitPdfText", text->emitPdfText, Default<Text>().emitPdfText);
      xml.addOptionalAttribute("left", text->left);
      xml.addOptionalAttribute("right", text->right);
      xml.addOptionalAttribute("top", text->top);
      xml.addOptionalAttribute("bottom", text->bottom);
      xml.addOptionalAttribute("centerX", text->centerX);
      xml.addOptionalAttribute("centerY", text->centerY);
      xml.addDimensionAttribute("width", text->width, text->percentWidth);
      xml.addDimensionAttribute("height", text->height, text->percentHeight);
      WriteCustomData(xml, node);
      if (_options.skipGlyphData || text->glyphRuns.empty()) {
        xml.closeElementSelfClosing();
      } else {
        xml.closeElementStart();
        for (const auto& run : text->glyphRuns) {
          xml.openElement("GlyphRun");
          xml.addAttribute("id", run->id);
          if (run->font != nullptr && !run->font->id.empty()) {
            xml.addAttribute("font", "@" + run->font->id);
          }
          xml.addAttribute("fontSize", run->fontSize, Default<GlyphRun>().fontSize);

          // Write glyphs as comma-separated integers
          if (!run->glyphs.empty()) {
            std::string glyphsStr = {};
            glyphsStr.reserve(run->glyphs.size() * 6);
            for (size_t i = 0; i < run->glyphs.size(); i++) {
              if (i > 0) {
                glyphsStr += ",";
              }
              glyphsStr += std::to_string(run->glyphs[i]);
            }
            xml.addRequiredAttribute("glyphs", glyphsStr);
          }

          // Write x/y overall offsets (only if non-zero)
          xml.addAttribute("x", run->x, Default<GlyphRun>().x);
          xml.addAttribute("y", run->y, Default<GlyphRun>().y);

          // Write xOffsets (comma-separated)
          if (!run->xOffsets.empty()) {
            xml.addRequiredAttribute("xOffsets", FloatListToString(run->xOffsets));
          }

          // Write positions (semicolon-separated x,y pairs)
          if (!run->positions.empty()) {
            xml.addRequiredAttribute("positions", PointListToString(run->positions));
          }

          // Write anchors (semicolon-separated x,y pairs)
          if (!run->anchors.empty()) {
            xml.addRequiredAttribute("anchors", PointListToString(run->anchors));
          }

          // Write scales (semicolon-separated sx,sy pairs)
          if (!run->scales.empty()) {
            xml.addRequiredAttribute("scales", PointListToString(run->scales));
          }

          // Write rotations (comma-separated angles in degrees)
          if (!run->rotations.empty()) {
            xml.addRequiredAttribute("rotations", FloatListToString(run->rotations));
          }

          // Write skews (comma-separated angles in degrees)
          if (!run->skews.empty()) {
            xml.addRequiredAttribute("skews", FloatListToString(run->skews));
          }

          // Write linebox bounds (x,y,w,h)
          if (run->bounds.width > 0 || run->bounds.height > 0) {
            float boundsValues[] = {run->bounds.x, run->bounds.y, run->bounds.width,
                                    run->bounds.height};
            xml.addRequiredAttribute("bounds", FloatListToString(boundsValues, 4));
          }

          if (!run->clusterText.empty()) {
            xml.addRequiredAttribute(
                "clusterText",
                Base64Encode(reinterpret_cast<const uint8_t*>(run->clusterText.data()),
                             run->clusterText.size()));
          }

          if (!run->clusterOffsets.empty()) {
            xml.addRequiredAttribute("clusterOffsets", Uint32ListToString(run->clusterOffsets));
          }

          // Empty slots remain empty comma-separated tokens so indexes stay aligned with glyphs.
          if (!run->glyphUnicodeSequences.empty()) {
            xml.addAttribute("glyphUnicodeSequences",
                             Base64StringListToString(run->glyphUnicodeSequences));
          }

          WriteCustomData(xml, run);
          xml.closeElementSelfClosing();
        }
        xml.closeElement();
      }
      break;
    }
    case NodeType::Fill: {
      auto fill = static_cast<const Fill*>(node);
      xml.openElement("Fill");
      xml.addAttribute("id", fill->id);
      bool needsInlineColorSource = WriteColorAttribute(xml, fill->color);
      xml.addAttribute("alpha", fill->alpha, Default<Fill>().alpha);
      if (fill->blendMode != Default<Fill>().blendMode) {
        xml.addAttribute("blendMode", BlendModeToString(fill->blendMode));
      }
      if (fill->fillRule != Default<Fill>().fillRule) {
        xml.addAttribute("fillRule", FillRuleToString(fill->fillRule));
      }
      if (fill->placement != Default<Fill>().placement) {
        xml.addAttribute("placement", LayerPlacementToString(fill->placement));
      }
      WriteCustomData(xml, node);
      if (needsInlineColorSource) {
        xml.closeElementStart();
        writeColorSource(fill->color);
        xml.closeElement();
      } else {
        xml.closeElementSelfClosing();
      }
      break;
    }
    case NodeType::Stroke: {
      auto stroke = static_cast<const Stroke*>(node);
      xml.openElement("Stroke");
      xml.addAttribute("id", stroke->id);
      bool needsInlineColorSource = WriteColorAttribute(xml, stroke->color);
      xml.addAttribute("width", stroke->width, Default<Stroke>().width);
      xml.addAttribute("alpha", stroke->alpha, Default<Stroke>().alpha);
      if (stroke->blendMode != Default<Stroke>().blendMode) {
        xml.addAttribute("blendMode", BlendModeToString(stroke->blendMode));
      }
      if (stroke->cap != Default<Stroke>().cap) {
        xml.addAttribute("cap", LineCapToString(stroke->cap));
      }
      if (stroke->join != Default<Stroke>().join) {
        xml.addAttribute("join", LineJoinToString(stroke->join));
      }
      xml.addAttribute("miterLimit", stroke->miterLimit, Default<Stroke>().miterLimit);
      if (!stroke->dashes.empty()) {
        xml.addAttribute("dashes", FloatListToString(stroke->dashes));
      }
      xml.addAttribute("dashOffset", stroke->dashOffset, Default<Stroke>().dashOffset);
      xml.addAttribute("dashAdaptive", stroke->dashAdaptive, Default<Stroke>().dashAdaptive);
      if (stroke->align != Default<Stroke>().align) {
        xml.addAttribute("align", StrokeAlignToString(stroke->align));
      }
      if (stroke->placement != Default<Stroke>().placement) {
        xml.addAttribute("placement", LayerPlacementToString(stroke->placement));
      }
      WriteCustomData(xml, node);
      if (needsInlineColorSource) {
        xml.closeElementStart();
        writeColorSource(stroke->color);
        xml.closeElement();
      } else {
        xml.closeElementSelfClosing();
      }
      break;
    }
    case NodeType::TrimPath: {
      auto trim = static_cast<const TrimPath*>(node);
      xml.openElement("TrimPath");
      xml.addAttribute("id", trim->id);
      xml.addAttribute("start", trim->start, Default<TrimPath>().start);
      xml.addAttribute("end", trim->end, Default<TrimPath>().end);
      xml.addAttribute("offset", trim->offset, Default<TrimPath>().offset);
      if (trim->type != Default<TrimPath>().type) {
        xml.addAttribute("type", TrimTypeToString(trim->type));
      }
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::RoundCorner: {
      auto round = static_cast<const RoundCorner*>(node);
      xml.openElement("RoundCorner");
      xml.addAttribute("id", round->id);
      xml.addAttribute("radius", round->radius, Default<RoundCorner>().radius);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::MergePath: {
      auto merge = static_cast<const MergePath*>(node);
      xml.openElement("MergePath");
      xml.addAttribute("id", merge->id);
      if (merge->mode != Default<MergePath>().mode) {
        xml.addAttribute("mode", MergePathModeToString(merge->mode));
      }
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::TextModifier: {
      auto modifier = static_cast<const TextModifier*>(node);
      xml.openElement("TextModifier");
      xml.addAttribute("id", modifier->id);
      if (modifier->anchor != Default<TextModifier>().anchor) {
        xml.addAttribute("anchor", PointToString(modifier->anchor));
      }
      if (modifier->position != Default<TextModifier>().position) {
        xml.addAttribute("position", PointToString(modifier->position));
      }
      xml.addAttribute("rotation", modifier->rotation, Default<TextModifier>().rotation);
      if (modifier->scale != Default<TextModifier>().scale) {
        xml.addAttribute("scale", PointToString(modifier->scale));
      }
      xml.addAttribute("skew", modifier->skew, Default<TextModifier>().skew);
      xml.addAttribute("skewAxis", modifier->skewAxis, Default<TextModifier>().skewAxis);
      xml.addAttribute("alpha", modifier->alpha, Default<TextModifier>().alpha);
      if (modifier->fillColor.has_value()) {
        xml.addAttribute("fillColor", ColorToHexString(modifier->fillColor.value()));
      }
      if (modifier->strokeColor.has_value()) {
        xml.addAttribute("strokeColor", ColorToHexString(modifier->strokeColor.value()));
      }
      if (modifier->strokeWidth.has_value()) {
        xml.addAttribute("strokeWidth", modifier->strokeWidth.value());
      }
      WriteCustomData(xml, node);
      if (modifier->selectors.empty()) {
        xml.closeElementSelfClosing();
      } else {
        xml.closeElementStart();
        for (const auto& selector : modifier->selectors) {
          if (selector->nodeType() != NodeType::RangeSelector) {
            continue;
          }
          auto rangeSelector = static_cast<const RangeSelector*>(selector);
          xml.openElement("RangeSelector");
          xml.addAttribute("id", rangeSelector->id);
          xml.addAttribute("start", rangeSelector->start, Default<RangeSelector>().start);
          xml.addAttribute("end", rangeSelector->end, Default<RangeSelector>().end);
          xml.addAttribute("offset", rangeSelector->offset, Default<RangeSelector>().offset);
          if (rangeSelector->unit != Default<RangeSelector>().unit) {
            xml.addAttribute("unit", SelectorUnitToString(rangeSelector->unit));
          }
          if (rangeSelector->shape != Default<RangeSelector>().shape) {
            xml.addAttribute("shape", SelectorShapeToString(rangeSelector->shape));
          }
          xml.addAttribute("easeIn", rangeSelector->easeIn, Default<RangeSelector>().easeIn);
          xml.addAttribute("easeOut", rangeSelector->easeOut, Default<RangeSelector>().easeOut);
          if (rangeSelector->mode != Default<RangeSelector>().mode) {
            xml.addAttribute("mode", SelectorModeToString(rangeSelector->mode));
          }
          xml.addAttribute("weight", rangeSelector->weight, Default<RangeSelector>().weight);
          xml.addAttribute("randomOrder", rangeSelector->randomOrder,
                           Default<RangeSelector>().randomOrder);
          xml.addAttribute("randomSeed", rangeSelector->randomSeed,
                           Default<RangeSelector>().randomSeed);
          WriteCustomData(xml, rangeSelector);
          xml.closeElementSelfClosing();
        }
        xml.closeElement();
      }
      break;
    }
    case NodeType::TextPath: {
      auto textPath = static_cast<const TextPath*>(node);
      xml.openElement("TextPath");
      xml.addAttribute("id", textPath->id);
      if (textPath->path != nullptr && !textPath->path->id.empty()) {
        // Use the reference to PathData resource.
        xml.addAttribute("path", "@" + textPath->path->id);
      } else if (textPath->path != nullptr && !textPath->path->isEmpty()) {
        // Inline the path data.
        xml.addAttribute("path", PathDataToSVGString(*textPath->path));
      }
      if (textPath->baselineOrigin != Default<TextPath>().baselineOrigin) {
        xml.addAttribute("baselineOrigin", PointToString(textPath->baselineOrigin));
      }
      xml.addAttribute("baselineAngle", textPath->baselineAngle, Default<TextPath>().baselineAngle);
      xml.addAttribute("firstMargin", textPath->firstMargin, Default<TextPath>().firstMargin);
      xml.addAttribute("lastMargin", textPath->lastMargin, Default<TextPath>().lastMargin);
      xml.addAttribute("perpendicular", textPath->perpendicular, Default<TextPath>().perpendicular);
      xml.addAttribute("reversed", textPath->reversed, Default<TextPath>().reversed);
      xml.addAttribute("forceAlignment", textPath->forceAlignment,
                       Default<TextPath>().forceAlignment);
      xml.addOptionalAttribute("left", textPath->left);
      xml.addOptionalAttribute("right", textPath->right);
      xml.addOptionalAttribute("top", textPath->top);
      xml.addOptionalAttribute("bottom", textPath->bottom);
      xml.addOptionalAttribute("centerX", textPath->centerX);
      xml.addOptionalAttribute("centerY", textPath->centerY);
      xml.addDimensionAttribute("width", textPath->width, textPath->percentWidth);
      xml.addDimensionAttribute("height", textPath->height, textPath->percentHeight);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::TextBox: {
      auto textBox = static_cast<const TextBox*>(node);
      xml.openElement("TextBox");
      xml.addAttribute("id", textBox->id);
      // Group properties
      if (textBox->anchor != Default<TextBox>().anchor) {
        xml.addAttribute("anchor", PointToString(textBox->anchor));
      }
      if (!ShouldSkipPosition(textBox->position, {0, 0}, textBox->left, textBox->top,
                              textBox->right, textBox->bottom, textBox->centerX,
                              textBox->centerY)) {
        xml.addAttribute("position", PointToString(textBox->position));
      }
      xml.addAttribute("rotation", textBox->rotation, Default<TextBox>().rotation);
      if (textBox->scale != Default<TextBox>().scale) {
        xml.addAttribute("scale", PointToString(textBox->scale));
      }
      xml.addAttribute("skew", textBox->skew, Default<TextBox>().skew);
      xml.addAttribute("skewAxis", textBox->skewAxis, Default<TextBox>().skewAxis);
      xml.addAttribute("alpha", textBox->alpha, Default<TextBox>().alpha);
      // Layout dimensions
      xml.addDimensionAttribute("width", textBox->width, textBox->percentWidth);
      xml.addDimensionAttribute("height", textBox->height, textBox->percentHeight);
      if (!textBox->padding.isZero()) {
        xml.addAttribute("padding", PaddingToString(textBox->padding));
      }
      // TextBox typography properties
      if (textBox->textAlign != Default<TextBox>().textAlign) {
        xml.addAttribute("textAlign", TextAlignToString(textBox->textAlign));
      }
      if (textBox->paragraphAlign != Default<TextBox>().paragraphAlign) {
        xml.addAttribute("paragraphAlign", ParagraphAlignToString(textBox->paragraphAlign));
      }
      if (textBox->writingMode != Default<TextBox>().writingMode) {
        xml.addAttribute("writingMode", WritingModeToString(textBox->writingMode));
      }
      xml.addAttribute("lineHeight", textBox->lineHeight, Default<TextBox>().lineHeight);
      xml.addAttribute("wordWrap", textBox->wordWrap, Default<TextBox>().wordWrap);
      if (textBox->overflow != Default<TextBox>().overflow) {
        xml.addAttribute("overflow", OverflowToString(textBox->overflow));
      }
      // Constraint properties
      xml.addOptionalAttribute("left", textBox->left);
      xml.addOptionalAttribute("right", textBox->right);
      xml.addOptionalAttribute("top", textBox->top);
      xml.addOptionalAttribute("bottom", textBox->bottom);
      xml.addOptionalAttribute("centerX", textBox->centerX);
      xml.addOptionalAttribute("centerY", textBox->centerY);
      WriteCustomData(xml, node);
      // Child elements
      if (textBox->elements.empty()) {
        xml.closeElementSelfClosing();
      } else {
        xml.closeElementStart();
        for (const auto& element : textBox->elements) {
          writeVectorElement(element);
        }
        xml.closeElement();
      }
      break;
    }
    case NodeType::Repeater: {
      auto repeater = static_cast<const Repeater*>(node);
      xml.openElement("Repeater");
      xml.addAttribute("id", repeater->id);
      xml.addAttribute("copies", repeater->copies, Default<Repeater>().copies);
      xml.addAttribute("offset", repeater->offset, Default<Repeater>().offset);
      if (repeater->order != Default<Repeater>().order) {
        xml.addAttribute("order", RepeaterOrderToString(repeater->order));
      }
      if (repeater->anchor != Default<Repeater>().anchor) {
        xml.addAttribute("anchor", PointToString(repeater->anchor));
      }
      if (repeater->position != Default<Repeater>().position) {
        xml.addAttribute("position", PointToString(repeater->position));
      }
      xml.addAttribute("rotation", repeater->rotation, Default<Repeater>().rotation);
      if (repeater->scale != Default<Repeater>().scale) {
        xml.addAttribute("scale", PointToString(repeater->scale));
      }
      xml.addAttribute("startAlpha", repeater->startAlpha, Default<Repeater>().startAlpha);
      xml.addAttribute("endAlpha", repeater->endAlpha, Default<Repeater>().endAlpha);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::Group: {
      auto group = static_cast<const Group*>(node);
      xml.openElement("Group");
      xml.addAttribute("id", group->id);
      if (group->anchor != Default<Group>().anchor) {
        xml.addAttribute("anchor", PointToString(group->anchor));
      }
      if (!ShouldSkipPosition(group->position, {0, 0}, group->left, group->top, group->right,
                              group->bottom, group->centerX, group->centerY)) {
        xml.addAttribute("position", PointToString(group->position));
      }
      xml.addAttribute("rotation", group->rotation, Default<Group>().rotation);
      if (group->scale != Default<Group>().scale) {
        xml.addAttribute("scale", PointToString(group->scale));
      }
      xml.addAttribute("skew", group->skew, Default<Group>().skew);
      xml.addAttribute("skewAxis", group->skewAxis, Default<Group>().skewAxis);
      xml.addAttribute("alpha", group->alpha, Default<Group>().alpha);
      xml.addDimensionAttribute("width", group->width, group->percentWidth);
      xml.addDimensionAttribute("height", group->height, group->percentHeight);
      if (!group->padding.isZero()) {
        xml.addAttribute("padding", PaddingToString(group->padding));
      }
      xml.addOptionalAttribute("left", group->left);
      xml.addOptionalAttribute("right", group->right);
      xml.addOptionalAttribute("top", group->top);
      xml.addOptionalAttribute("bottom", group->bottom);
      xml.addOptionalAttribute("centerX", group->centerX);
      xml.addOptionalAttribute("centerY", group->centerY);
      WriteCustomData(xml, node);
      if (group->elements.empty()) {
        xml.closeElementSelfClosing();
      } else {
        xml.closeElementStart();
        for (const auto& element : group->elements) {
          writeVectorElement(element);
        }
        xml.closeElement();
      }
      break;
    }
    default:
      break;
  }
}

//==============================================================================
// LayerStyle writing
//==============================================================================

static void WriteShadowGeometryAttributes(XMLBuilder& xml, float offsetX, float offsetY,
                                          float blurX, float blurY) {
  xml.addAttribute("offsetX", offsetX);
  xml.addAttribute("offsetY", offsetY);
  xml.addAttribute("blurX", blurX);
  xml.addAttribute("blurY", blurY);
}

// NoiseStyle and NoiseFilter share the same noise parameters, so these two helpers serve both.
// They are split because the two nodes place blendMode differently: NoiseStyle writes it up front
// with the other LayerStyle attributes, while NoiseFilter writes it between the grain and color
// parameters. Both orders mirror the importer and the XSD attribute declarations.
template <typename T>
static void WriteNoiseGrainAttributes(XMLBuilder& xml, const T* node) {
  if (node->mode != Default<T>().mode) {
    xml.addAttribute("mode", NoiseModeToString(node->mode));
  }
  xml.addAttribute("size", node->size, Default<T>().size);
  xml.addAttribute("density", node->density, Default<T>().density);
  xml.addAttribute("seed", node->seed, Default<T>().seed);
}

// Writes every non-default color and the opacity regardless of the active mode: the inactive
// mode's fields must survive a round-trip so that changing mode later does not surface lost data.
template <typename T>
static void WriteNoiseColorAttributes(XMLBuilder& xml, const T* node) {
  if (node->color != Default<T>().color) {
    xml.addAttribute("color", ColorToHexString(node->color, node->color.alpha < 1.0f));
  }
  if (node->firstColor != Default<T>().firstColor) {
    xml.addAttribute("firstColor",
                     ColorToHexString(node->firstColor, node->firstColor.alpha < 1.0f));
  }
  if (node->secondColor != Default<T>().secondColor) {
    xml.addAttribute("secondColor",
                     ColorToHexString(node->secondColor, node->secondColor.alpha < 1.0f));
  }
  xml.addAttribute("opacity", node->opacity, Default<T>().opacity);
}

static void WriteLayerStyle(XMLBuilder& xml, const LayerStyle* node) {
  switch (node->nodeType()) {
    case NodeType::DropShadowStyle: {
      auto style = static_cast<const DropShadowStyle*>(node);
      xml.openElement("DropShadowStyle");
      xml.addAttribute("id", style->id);
      if (style->blendMode != Default<DropShadowStyle>().blendMode) {
        xml.addAttribute("blendMode", BlendModeToString(style->blendMode));
      }
      xml.addAttribute("excludeChildEffects", style->excludeChildEffects,
                       Default<DropShadowStyle>().excludeChildEffects);
      WriteShadowGeometryAttributes(xml, style->offsetX, style->offsetY, style->blurX,
                                    style->blurY);
      xml.addAttribute("spread", style->spread, Default<DropShadowStyle>().spread);
      xml.addAttribute("color", ColorToHexString(style->color, style->color.alpha < 1.0f));
      xml.addAttribute("showBehindLayer", style->showBehindLayer,
                       Default<DropShadowStyle>().showBehindLayer);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::InnerShadowStyle: {
      auto style = static_cast<const InnerShadowStyle*>(node);
      xml.openElement("InnerShadowStyle");
      xml.addAttribute("id", style->id);
      if (style->blendMode != Default<InnerShadowStyle>().blendMode) {
        xml.addAttribute("blendMode", BlendModeToString(style->blendMode));
      }
      xml.addAttribute("excludeChildEffects", style->excludeChildEffects,
                       Default<InnerShadowStyle>().excludeChildEffects);
      WriteShadowGeometryAttributes(xml, style->offsetX, style->offsetY, style->blurX,
                                    style->blurY);
      xml.addAttribute("spread", style->spread, Default<InnerShadowStyle>().spread);
      xml.addAttribute("color", ColorToHexString(style->color, style->color.alpha < 1.0f));
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::BackgroundBlurStyle: {
      auto style = static_cast<const BackgroundBlurStyle*>(node);
      xml.openElement("BackgroundBlurStyle");
      xml.addAttribute("id", style->id);
      if (style->blendMode != Default<BackgroundBlurStyle>().blendMode) {
        xml.addAttribute("blendMode", BlendModeToString(style->blendMode));
      }
      xml.addAttribute("excludeChildEffects", style->excludeChildEffects,
                       Default<BackgroundBlurStyle>().excludeChildEffects);
      xml.addAttribute("blurX", style->blurX, Default<BackgroundBlurStyle>().blurX);
      xml.addAttribute("blurY", style->blurY, Default<BackgroundBlurStyle>().blurY);
      if (style->tileMode != Default<BackgroundBlurStyle>().tileMode) {
        xml.addAttribute("tileMode", TileModeToString(style->tileMode));
      }
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::GlassStyle: {
      auto style = static_cast<const GlassStyle*>(node);
      xml.openElement("GlassStyle");
      xml.addAttribute("id", style->id);
      if (style->blendMode != Default<GlassStyle>().blendMode) {
        xml.addAttribute("blendMode", BlendModeToString(style->blendMode));
      }
      xml.addAttribute("excludeChildEffects", style->excludeChildEffects,
                       Default<GlassStyle>().excludeChildEffects);
      xml.addAttribute("refraction", style->refraction, Default<GlassStyle>().refraction);
      xml.addAttribute("depth", style->depth, Default<GlassStyle>().depth);
      xml.addAttribute("frost", style->frost, Default<GlassStyle>().frost);
      xml.addAttribute("dispersion", style->dispersion, Default<GlassStyle>().dispersion);
      xml.addAttribute("splay", style->splay, Default<GlassStyle>().splay);
      xml.addAttribute("lightAngle", style->lightAngle, Default<GlassStyle>().lightAngle);
      xml.addAttribute("lightIntensity", style->lightIntensity,
                       Default<GlassStyle>().lightIntensity);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::NoiseStyle: {
      auto style = static_cast<const NoiseStyle*>(node);
      xml.openElement("NoiseStyle");
      xml.addAttribute("id", style->id);
      if (style->blendMode != Default<NoiseStyle>().blendMode) {
        xml.addAttribute("blendMode", BlendModeToString(style->blendMode));
      }
      xml.addAttribute("excludeChildEffects", style->excludeChildEffects,
                       Default<NoiseStyle>().excludeChildEffects);
      WriteNoiseGrainAttributes(xml, style);
      WriteNoiseColorAttributes(xml, style);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    default:
      break;
  }
}

//==============================================================================
// LayerFilter writing
//==============================================================================

static void WriteLayerFilter(XMLBuilder& xml, const LayerFilter* node) {
  switch (node->nodeType()) {
    case NodeType::BlurFilter: {
      auto filter = static_cast<const BlurFilter*>(node);
      xml.openElement("BlurFilter");
      xml.addAttribute("id", filter->id);
      xml.addRequiredAttribute("blurX", filter->blurX);
      xml.addRequiredAttribute("blurY", filter->blurY);
      if (filter->tileMode != Default<BlurFilter>().tileMode) {
        xml.addAttribute("tileMode", TileModeToString(filter->tileMode));
      }
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::DropShadowFilter: {
      auto filter = static_cast<const DropShadowFilter*>(node);
      xml.openElement("DropShadowFilter");
      xml.addAttribute("id", filter->id);
      WriteShadowGeometryAttributes(xml, filter->offsetX, filter->offsetY, filter->blurX,
                                    filter->blurY);
      xml.addAttribute("color", ColorToHexString(filter->color, filter->color.alpha < 1.0f));
      xml.addAttribute("shadowOnly", filter->shadowOnly, Default<DropShadowFilter>().shadowOnly);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::InnerShadowFilter: {
      auto filter = static_cast<const InnerShadowFilter*>(node);
      xml.openElement("InnerShadowFilter");
      xml.addAttribute("id", filter->id);
      WriteShadowGeometryAttributes(xml, filter->offsetX, filter->offsetY, filter->blurX,
                                    filter->blurY);
      xml.addAttribute("color", ColorToHexString(filter->color, filter->color.alpha < 1.0f));
      xml.addAttribute("shadowOnly", filter->shadowOnly, Default<InnerShadowFilter>().shadowOnly);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::BlendFilter: {
      auto filter = static_cast<const BlendFilter*>(node);
      xml.openElement("BlendFilter");
      xml.addAttribute("id", filter->id);
      xml.addAttribute("color", ColorToHexString(filter->color, filter->color.alpha < 1.0f));
      if (filter->blendMode != Default<BlendFilter>().blendMode) {
        xml.addAttribute("blendMode", BlendModeToString(filter->blendMode));
      }
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::ColorMatrixFilter: {
      auto filter = static_cast<const ColorMatrixFilter*>(node);
      xml.openElement("ColorMatrixFilter");
      xml.addAttribute("id", filter->id);
      xml.addAttribute("matrix", FloatListToString(filter->matrix.data(), filter->matrix.size()));
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::NoiseFilter: {
      auto filter = static_cast<const NoiseFilter*>(node);
      xml.openElement("NoiseFilter");
      xml.addAttribute("id", filter->id);
      WriteNoiseGrainAttributes(xml, filter);
      if (filter->blendMode != Default<NoiseFilter>().blendMode) {
        xml.addAttribute("blendMode", BlendModeToString(filter->blendMode));
      }
      WriteNoiseColorAttributes(xml, filter);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::TextureFilter: {
      auto filter = static_cast<const TextureFilter*>(node);
      auto normalized = NormalizeTextureFilterParams(filter->sizeX, filter->sizeY, filter->radius);
      xml.openElement("TextureFilter");
      xml.addAttribute("id", filter->id);
      xml.addAttribute("sizeX", normalized.sizeX, Default<TextureFilter>().sizeX);
      xml.addAttribute("sizeY", normalized.sizeY, Default<TextureFilter>().sizeY);
      xml.addAttribute("radius", normalized.radius, Default<TextureFilter>().radius);
      xml.addAttribute("seed", static_cast<int64_t>(filter->seed),
                       static_cast<int64_t>(Default<TextureFilter>().seed));
      xml.addAttribute("clipToShape", filter->clipToShape, Default<TextureFilter>().clipToShape);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    default:
      break;
  }
}

//==============================================================================
// Resource writing
//==============================================================================

// Mirrors the node types handled by WriteResource. Nodes outside this set (e.g. Animation,
// AnimationObject, Channel) produce no output and must not trigger a Resources block.
static bool IsExportableResource(const Node* node) {
  switch (node->nodeType()) {
    case NodeType::Image:
    case NodeType::PathData:
    case NodeType::Composition:
    case NodeType::Font:
    case NodeType::SolidColor:
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient:
    case NodeType::ImagePattern:
    case NodeType::ViewModel:
    case NodeType::DataConverter:
      return true;
    default:
      return false;
  }
}

// Escapes backslash and comma in an enum option value so the comma-joined "options" attribute can
// be split unambiguously on import. Backslash becomes "\\" and comma becomes "\,".
static std::string EscapeEnumOption(const std::string& option) {
  std::string escaped;
  escaped.reserve(option.size());
  for (char c : option) {
    if (c == '\\' || c == ',') {
      escaped += '\\';
    }
    escaped += c;
  }
  return escaped;
}

void PAGXSerializer::writeResource(const Node* node) {
  auto& xml = _xml;
  switch (node->nodeType()) {
    case NodeType::Image: {
      auto image = static_cast<const Image*>(node);
      xml.openElement("Image");
      xml.addAttribute("id", image->id);
      auto source = ImageSourceForXML(image, _archive);
      if (!source.empty()) {
        xml.addAttribute("source", source);
      } else {
        // `source` is a required attribute (see pagx.xsd). An unresolved image — e.g. an `<img>`
        // whose `src` was missing/invalid at HTML import time, preserved so the element is not
        // dropped — carries neither a file path nor inline data. `addAttribute` skips empty
        // values, so emit the empty source explicitly to keep the document schema-valid (and to
        // round-trip back to the same unresolved Image).
        xml.addRequiredAttribute("source", "");
      }
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::PathData: {
      auto pathData = static_cast<const PathData*>(node);
      xml.openElement("PathData");
      xml.addAttribute("id", pathData->id);
      xml.addAttribute("data", PathDataToSVGString(*pathData));
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::Composition: {
      auto comp = static_cast<const Composition*>(node);
      xml.openElement("Composition");
      xml.addAttribute("id", comp->id);
      xml.addRequiredAttribute("width", comp->width);
      xml.addRequiredAttribute("height", comp->height);
      if (comp->viewModel != nullptr) xml.addAttribute("viewModel", "@" + comp->viewModel->id);
      WriteCustomData(xml, node);
      if (comp->layers.empty() && comp->animations.empty() && comp->dataBinds.empty()) {
        xml.closeElementSelfClosing();
      } else {
        xml.closeElementStart();
        for (const auto& layer : comp->layers) {
          writeLayer(layer);
        }
        if (!comp->animations.empty()) {
          xml.openElement("Animations");
          xml.closeElementStart();
          for (const auto* animChild : comp->animations) {
            if (animChild == nullptr) {
              continue;
            }
            if (animChild->nodeType() == NodeType::Animation) {
              WriteAnimation(xml, _doc, static_cast<const Animation*>(animChild));
            } else if (animChild->nodeType() == NodeType::StateMachine) {
              WriteStateMachine(xml, _doc, static_cast<const StateMachine*>(animChild));
            }
          }
          xml.closeElement();
        }
        for (const auto& bind : comp->dataBinds) {
          writeResource(bind);
        }
        xml.closeElement();
      }
      break;
    }
    case NodeType::Font: {
      // Skip Font resources if skipGlyphData is true
      if (_options.skipGlyphData) {
        break;
      }
      auto font = static_cast<const Font*>(node);
      xml.openElement("Font");
      xml.addAttribute("id", font->id);
      xml.addAttribute("unitsPerEm", font->unitsPerEm, Default<Font>().unitsPerEm);
      if (!font->file.empty()) {
        const std::string& fileAttr = !font->fileOriginal.empty() ? font->fileOriginal : font->file;
        xml.addAttribute("file", fileAttr);
      }
      WriteCustomData(xml, node);
      if (font->glyphs.empty()) {
        xml.closeElementSelfClosing();
      } else {
        xml.closeElementStart();
        for (const auto& glyph : font->glyphs) {
          xml.openElement("Glyph");
          xml.addAttribute("id", glyph->id);
          if (glyph->path != nullptr && !glyph->path->id.empty()) {
            xml.addAttribute("path", "@" + glyph->path->id);
          } else if (glyph->path != nullptr && !glyph->path->isEmpty()) {
            xml.addAttribute("path", PathDataToSVGString(*glyph->path));
          }
          if (glyph->image != nullptr) {
            writeImageReference(glyph->image);
          }
          if (glyph->offset != Default<Glyph>().offset) {
            xml.addAttribute("offset", PointToString(glyph->offset));
          }
          xml.addRequiredAttribute("advance", glyph->advance);
          WriteCustomData(xml, glyph);
          xml.closeElementSelfClosing();
        }
        xml.closeElement();
      }
      break;
    }
    case NodeType::SolidColor:
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient:
    case NodeType::ImagePattern: {
      writeColorSource(static_cast<const ColorSource*>(node));
      break;
    }
    case NodeType::ViewModel: {
      auto vm = static_cast<const ViewModel*>(node);
      xml.openElement("ViewModel");
      xml.addAttribute("id", vm->id);
      WriteCustomData(xml, node);
      if (vm->properties.empty()) {
        xml.closeElementSelfClosing();
      } else {
        xml.closeElementStart();
        for (const auto& prop : vm->properties) {
          xml.openElement("Property");
          xml.addAttribute("id", prop->id);
          xml.addAttribute("name", prop->name);
          xml.addAttribute("type", ViewModelPropertyTypeToString(prop->propertyType));
          switch (prop->propertyType) {
            case ViewModelPropertyType::Number:
              xml.addAttribute("default", prop->defaultNumber);
              break;
            case ViewModelPropertyType::String:
              xml.addAttribute("default", prop->defaultString);
              break;
            case ViewModelPropertyType::Boolean:
              xml.addAttribute("default", prop->defaultBoolean);
              break;
            case ViewModelPropertyType::Color:
              xml.addAttribute(
                  "default", ColorToHexString(prop->defaultColor, prop->defaultColor.alpha < 1.0f));
              break;
            case ViewModelPropertyType::Image:
              if (prop->defaultImage) {
                xml.addAttribute("default", "@" + prop->defaultImage->id);
              }
              break;
            case ViewModelPropertyType::ViewModel:
              if (prop->viewModelRef)
                xml.addAttribute("viewModelRef", "@" + prop->viewModelRef->id);
              break;
            case ViewModelPropertyType::Enum:
              xml.addAttribute("default", prop->defaultEnum);
              break;
            case ViewModelPropertyType::Trigger:
              break;
          }
          if (prop->propertyType == ViewModelPropertyType::Number) {
            if (prop->minValue.has_value()) xml.addRequiredAttribute("min", *prop->minValue);
            if (prop->maxValue.has_value()) xml.addRequiredAttribute("max", *prop->maxValue);
          }
          if (!prop->enumOptions.empty()) {
            std::string opts;
            for (size_t i = 0; i < prop->enumOptions.size(); i++) {
              if (i > 0) opts += ",";
              opts += EscapeEnumOption(prop->enumOptions[i]);
            }
            xml.addAttribute("options", opts);
          }
          if (prop->dataConverter) xml.addAttribute("dataConverter", "@" + prop->dataConverter->id);
          WriteCustomData(xml, prop);
          xml.closeElementSelfClosing();
        }
        xml.closeElement();
      }
      break;
    }
    case NodeType::DataBind: {
      auto bind = static_cast<const DataBind*>(node);
      xml.openElement("DataBind");
      xml.addAttribute("id", bind->id);
      xml.addAttribute("source", bind->source);
      xml.addAttribute("target", bind->target);
      xml.addAttribute("channel", bind->channel);
      if (bind->direction != DataBindDirection::ToTarget) {
        xml.addAttribute("direction", DataBindDirectionToString(bind->direction));
      }
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::DataConverter: {
      auto conv = static_cast<const DataConverter*>(node);
      xml.openElement("DataConverter");
      xml.addAttribute("id", conv->id);
      xml.addAttribute("type", conv->converterType);
      WriteCustomData(xml, node);
      if (conv->params.empty()) {
        xml.closeElementSelfClosing();
      } else {
        xml.closeElementStart();
        for (const auto& [k, v] : conv->params) {
          xml.openElement("Param");
          xml.addAttribute("name", k);
          xml.addAttribute("value", v);
          xml.closeElementSelfClosing();
        }
        xml.closeElement();
      }
      break;
    }
    default:
      break;
  }
}

//==============================================================================
// Layer writing
//==============================================================================

void PAGXSerializer::writeLayer(const Layer* node) {
  auto& xml = _xml;
  xml.openElement("Layer");
  xml.addAttribute("id", node->id);
  xml.addAttribute("name", node->name);
  xml.addAttribute("visible", node->visible, Default<Layer>().visible);
  xml.addAttribute("alpha", node->alpha, Default<Layer>().alpha);
  if (node->blendMode != Default<Layer>().blendMode) {
    xml.addAttribute("blendMode", BlendModeToString(node->blendMode));
  }
  xml.addAttribute("x", node->x, Default<Layer>().x);
  xml.addAttribute("y", node->y, Default<Layer>().y);
  xml.addAttribute("z", node->z, Default<Layer>().z);
  xml.addAttribute("rotationX", node->rotationX, Default<Layer>().rotationX);
  xml.addAttribute("rotationY", node->rotationY, Default<Layer>().rotationY);
  xml.addAttribute("rotationZ", node->rotationZ, Default<Layer>().rotationZ);
  xml.addAttribute("scaleX", node->scaleX, Default<Layer>().scaleX);
  xml.addAttribute("scaleY", node->scaleY, Default<Layer>().scaleY);
  xml.addAttribute("scaleZ", node->scaleZ, Default<Layer>().scaleZ);
  xml.addAttribute("skewX", node->skewX, Default<Layer>().skewX);
  xml.addAttribute("skewY", node->skewY, Default<Layer>().skewY);
  xml.addAttribute("perspective", node->perspective, Default<Layer>().perspective);
  xml.addDimensionAttribute("width", node->width, node->percentWidth);
  xml.addDimensionAttribute("height", node->height, node->percentHeight);
  if (node->layout != Default<Layer>().layout) {
    xml.addAttribute("layout", LayoutModeToString(node->layout));
  }
  xml.addAttribute("gap", node->gap, Default<Layer>().gap);
  xml.addAttribute("flex", node->flex, Default<Layer>().flex);
  if (!node->padding.isZero()) {
    xml.addAttribute("padding", PaddingToString(node->padding));
  }
  if (node->alignment != Default<Layer>().alignment) {
    xml.addAttribute("alignment", AlignmentToString(node->alignment));
  }
  if (node->arrangement != Default<Layer>().arrangement) {
    xml.addAttribute("arrangement", ArrangementToString(node->arrangement));
  }
  xml.addAttribute("includeInLayout", node->includeInLayout, Default<Layer>().includeInLayout);
  xml.addOptionalAttribute("left", node->left);
  xml.addOptionalAttribute("right", node->right);
  xml.addOptionalAttribute("top", node->top);
  xml.addOptionalAttribute("bottom", node->bottom);
  xml.addOptionalAttribute("centerX", node->centerX);
  xml.addOptionalAttribute("centerY", node->centerY);
  if (!node->matrix.isIdentity()) {
    xml.addAttribute("matrix", MatrixToString(node->matrix));
  }
  if (!node->matrix3D.isIdentity()) {
    xml.addAttribute("matrix3D", FloatListToString(node->matrix3D.values, 16));
  }
  if (node->anchor.x != 0.0f || node->anchor.y != 0.0f || node->anchorZ != 0.0f) {
    std::string anchor = PointToString(node->anchor);
    if (node->anchorZ != 0.0f) {
      anchor += "," + FloatToString(node->anchorZ);
    }
    xml.addAttribute("anchor", anchor);
  }
  xml.addAttribute("preserve3D", node->preserve3D, Default<Layer>().preserve3D);
  xml.addAttribute("antiAlias", node->antiAlias, Default<Layer>().antiAlias);
  xml.addAttribute("groupOpacity", node->groupOpacity, Default<Layer>().groupOpacity);
  xml.addAttribute("passThroughBackground", node->passThroughBackground,
                   Default<Layer>().passThroughBackground);
  // Skip scrollRect when it was generated by clipToBounds during layout.
  // On re-import, clipToBounds will regenerate the correct scrollRect based on the new layout size.
  if (node->hasScrollRect && !node->clipToBounds) {
    xml.addAttribute("scrollRect", RectToString(node->scrollRect));
  }
  xml.addAttribute("clipToBounds", node->clipToBounds, Default<Layer>().clipToBounds);
  if (node->mask != nullptr && !node->mask->id.empty()) {
    xml.addAttribute("mask", "@" + node->mask->id);
  }
  if (node->maskType != Default<Layer>().maskType) {
    xml.addAttribute("maskType", MaskTypeToString(node->maskType));
  }
  if (node->composition != nullptr && !_doc->isMountedComposition(node->composition) &&
      !node->composition->id.empty()) {
    xml.addAttribute("composition", "@" + node->composition->id);
  } else if (!node->compositionFilePath.empty()) {
    xml.addAttribute("composition", node->compositionFilePath);
  }
  xml.addAttribute("vmContext", node->vmContext);

  // Build directive attributes.
  xml.addAttribute("import", node->importDirective.source);
  xml.addAttribute("importFormat", node->importDirective.format);

  // Write custom data as data-* attributes.
  WriteCustomData(xml, node);

  bool hasChildren = !node->contents.empty() || !node->styles.empty() || !node->filters.empty() ||
                     !node->children.empty() || !node->timelines.empty() ||
                     !node->importDirective.content.empty() ||
                     !node->importDirective.resolvedFrom.empty();
  if (!hasChildren) {
    xml.closeElementSelfClosing();
    return;
  }

  xml.closeElementStart();

  // Write resolved-from comment if present.
  if (!node->importDirective.resolvedFrom.empty()) {
    xml.writeComment("Resolved from: " + node->importDirective.resolvedFrom);
  }

  // Write inline import content (e.g., <svg>...</svg>) if present.
  if (!node->importDirective.content.empty()) {
    xml.writeRawLine(node->importDirective.content);
  }

  // Write VectorElement (contents) directly without container node.
  for (const auto& element : node->contents) {
    writeVectorElement(element);
  }

  // Write LayerStyle (styles) directly without container node.
  for (const auto& style : node->styles) {
    WriteLayerStyle(xml, style);
  }

  // Write LayerFilter (filters) directly without container node.
  for (const auto& filter : node->filters) {
    WriteLayerFilter(xml, filter);
  }

  // Write Timelines container with one child per Timeline driver.
  if (!node->timelines.empty()) {
    xml.openElement("Timelines");
    xml.closeElementStart();
    for (const auto& timeline : node->timelines) {
      switch (timeline->timelineType()) {
        case TimelineType::Animation: {
          auto* anim = static_cast<const AnimationTimeline*>(timeline.get());
          xml.openElement("Animation");
          xml.addRequiredAttribute("ref", "@" + anim->animationId);
          xml.addAttribute("playing", anim->playing, true);
          xml.addAttribute("evaluationOffset", anim->evaluationOffset, static_cast<int64_t>(0));
          xml.closeElementSelfClosing();
          break;
        }
        case TimelineType::StateMachine: {
          auto* sm = static_cast<const StateMachineTimeline*>(timeline.get());
          xml.openElement("StateMachine");
          xml.addRequiredAttribute("ref", "@" + sm->stateMachineId);
          xml.closeElementSelfClosing();
          break;
        }
      }
    }
    xml.closeElement();
  }

  // Write child Layers.
  for (const auto& child : node->children) {
    writeLayer(child);
  }

  xml.closeElement();
}

//==============================================================================
// Main Export function
//==============================================================================

static std::string FirstExporterChannelError(const PAGXDocument& doc) {
  std::vector<std::string> errors = {};
  if (!ValidateNodeChannels(doc, &errors, nullptr) && !errors.empty()) {
    return errors.front();
  }
  return {};
}

std::string PAGXExporter::ToXML(const PAGXDocument& doc, const Options& options) {
  if (DocumentHasConflictingImportSources(&doc)) {
    LOGE("Layer cannot declare both 'composition' and 'import' sources.");
    return {};
  }
  const auto channelError = FirstExporterChannelError(doc);
  if (!channelError.empty()) {
    LOGE("%s", channelError.c_str());
    return {};
  }
  PAGXSerializer serializer(options, nullptr);
  return serializer.serialize(doc);
}

std::shared_ptr<Data> PAGXExporter::ToData(const PAGXDocument& doc, const Options& options,
                                           std::string* errorMsg,
                                           std::vector<std::string>* warnings) {
  // Both outputs are replaced on every call: a caller that reuses the same buffers must not read
  // a failure left over from a previous export as the result of this one.
  if (errorMsg != nullptr) {
    errorMsg->clear();
  }
  if (warnings != nullptr) {
    warnings->clear();
  }
  if (DocumentHasConflictingImportSources(&doc)) {
    if (errorMsg != nullptr) {
      *errorMsg = "Layer cannot declare both 'composition' and 'import' sources.";
    }
    return nullptr;
  }
  const auto channelError = FirstExporterChannelError(doc);
  if (!channelError.empty()) {
    if (errorMsg != nullptr) {
      *errorMsg = channelError;
    }
    return nullptr;
  }
  PAGXArchiveWriter archive(doc);
  PAGXSerializer serializer(options, &archive);
  auto xml = serializer.serialize(doc);
  auto data = archive.Finish(xml, errorMsg);
  if (data != nullptr && warnings != nullptr) {
    archive.CollectWarnings(warnings);
  }
  return data;
}

PAGXSerializer::PAGXSerializer(const Options& options, PAGXArchiveWriter* archive)
    : _xml(true), _options(options), _archive(archive) {
}

std::string PAGXSerializer::serialize(const PAGXDocument& doc) {
  auto& xml = _xml;
  _doc = &doc;
  xml.appendDeclaration();

  xml.openElement("pagx");
  xml.addAttribute("width", doc.width);
  xml.addAttribute("height", doc.height);
  if (doc.viewModel != nullptr) xml.addAttribute("viewModel", "@" + doc.viewModel->id);
  // Replay attributes that failed to parse so an invalid declaration still fails validation on
  // reload instead of becoming a whole-canvas document.
  auto declaredTargetLayer = OutputViewDeclarationAccess::DeclaredTargetLayer(doc);
  auto declaredOutputBounds = OutputViewDeclarationAccess::DeclaredBounds(doc);
  if (!doc.targetLayerId.empty()) {
    xml.addAttribute("targetLayer", "@" + doc.targetLayerId);
  } else if (declaredTargetLayer.has_value()) {
    xml.addRequiredAttribute("targetLayer", *declaredTargetLayer);
  }
  if (doc.outputBounds.has_value()) {
    xml.addAttribute("outputBounds", RectToString(*doc.outputBounds));
  } else if (declaredOutputBounds.has_value()) {
    xml.addRequiredAttribute("outputBounds", *declaredOutputBounds);
  }
  WriteCustomData(xml, &doc);
  xml.closeElementStart();

  // Write Layers first (for better readability)
  for (const auto& layer : doc.layers) {
    writeLayer(layer);
  }
  // Write the document-level <Animations> block. doc.animations holds Animation and StateMachine
  // definitions parsed from the document's <Animations> block (in declaration order). Animation and
  // StateMachine nodes created programmatically only live in doc.nodes, so also scan doc.nodes for
  // any of them not already written (either in doc.animations or nested inside a Composition).
  std::set<const Node*> written;
  for (const auto* node : doc.animations) {
    written.insert(node);
  }
  // Composition-owned Animation and StateMachine nodes live in doc.nodes but are written nested
  // inside their Composition (see WriteResource). Record them here so the orphan scan below does
  // not emit them a second time at document root.
  for (const auto& node : doc.nodes) {
    if (node == nullptr || node->nodeType() != NodeType::Composition) {
      continue;
    }
    for (const auto* animChild : static_cast<const Composition*>(node.get())->animations) {
      if (animChild != nullptr) {
        written.insert(animChild);
      }
    }
  }
  auto isExportableTimelineNode = [](const Node* node) {
    if (node == nullptr) return false;
    if (node->nodeType() == NodeType::StateMachine) return true;
    return node->nodeType() == NodeType::Animation &&
           !static_cast<const Animation*>(node)->objects.empty();
  };
  bool hasAnimOrSM = false;
  for (const auto* node : doc.animations) {
    if (isExportableTimelineNode(node)) {
      hasAnimOrSM = true;
      break;
    }
  }
  if (!hasAnimOrSM) {
    for (const auto& node : doc.nodes) {
      if (isExportableTimelineNode(node.get()) && written.find(node.get()) == written.end()) {
        hasAnimOrSM = true;
        break;
      }
    }
  }
  if (hasAnimOrSM) {
    xml.openElement("Animations");
    xml.closeElementStart();
    for (const auto* node : doc.animations) {
      if (node == nullptr) {
        continue;
      }
      if (node->nodeType() == NodeType::Animation) {
        auto* animation = static_cast<const Animation*>(node);
        if (!animation->objects.empty()) WriteAnimation(xml, &doc, animation);
      } else if (node->nodeType() == NodeType::StateMachine) {
        WriteStateMachine(xml, &doc, static_cast<const StateMachine*>(node));
      }
    }
    for (const auto& node : doc.nodes) {
      if (node == nullptr ||
          (node->nodeType() != NodeType::Animation && node->nodeType() != NodeType::StateMachine) ||
          written.find(node.get()) != written.end()) {
        continue;
      }
      if (node->nodeType() == NodeType::Animation) {
        auto* animation = static_cast<const Animation*>(node.get());
        if (!animation->objects.empty()) WriteAnimation(xml, &doc, animation);
      } else {
        WriteStateMachine(xml, &doc, static_cast<const StateMachine*>(node.get()));
      }
    }
    xml.closeElement();
  }
  for (const auto& bind : doc.dataBinds) {
    writeResource(bind);
  }

  // Write Resources section at the end (only if there are exportable resources)
  bool hasResources = false;
  for (const auto& resource : doc.nodes) {
    if (doc.isMountedComposition(resource.get()) || resource->id.empty() ||
        !IsExportableResource(resource.get())) {
      continue;
    }
    if (_options.skipGlyphData && resource->nodeType() == NodeType::Font) {
      continue;
    }
    hasResources = true;
    break;
  }
  if (hasResources) {
    xml.openElement("Resources");
    xml.closeElementStart();

    for (const auto& resource : doc.nodes) {
      if (!doc.isMountedComposition(resource.get()) && !resource->id.empty() &&
          IsExportableResource(resource.get())) {
        writeResource(resource.get());
      }
    }

    xml.closeElement();
  }

  xml.closeElement();

  return xml.release();
}

}  // namespace pagx
