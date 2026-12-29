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
#include <cmath>
#include <set>
#include "pagx/PAGXDefaults.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/BrightnessContrastFilter.h"
#include "pagx/nodes/BulgeFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/ColorMatrixFilter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/CornerPinFilter.h"
#include "pagx/nodes/DataBind.h"
#include "pagx/nodes/DataConverter.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/DisplacementMapFilter.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/GlowFilter.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/HueSaturationFilter.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/LevelsIndividualFilter.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/MaskPath.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/MosaicFilter.h"
#include "pagx/nodes/MotionTileFilter.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialBlurFilter.h"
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
#include "pagx/nodes/StrokeLayerStyle.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TransitionCondition.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/nodes/ViewModel.h"
#include "pagx/nodes/ViewModelProperty.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/types/Matrix3D.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ImageMime.h"
#include "pagx/utils/StringParser.h"
#include "pagx/xml/XMLBuilder.h"

namespace pagx {

//==============================================================================
// Helper functions for converting types to strings
//==============================================================================

// MIME label for the payload of a `data:` URI. The format is sniffed from the payload rather than
// guessed: bytes whose format cannot be identified are labelled `application/octet-stream` instead
// of being passed off as a PNG, so a serializer never invents a format that consumers would then
// fail to decode silently. A payload that is identified but sits outside the `<Image>` supported
// set (AVIF, HEIC, SVG, …) keeps its real label so `pagx verify` can report it by name.
static std::string ImageDataMimeLabel(const uint8_t* bytes, size_t size) {
  const char* mime = DetectImageMime(bytes, size);
  return mime != nullptr ? mime : "application/octet-stream";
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

static void WriteColorSource(XMLBuilder& xml, const ColorSource* node);
static void WriteVectorElement(XMLBuilder& xml, const Element* node, const Options& options);
static void WriteLayerStyle(XMLBuilder& xml, const LayerStyle* node);
static void WriteLayerFilter(XMLBuilder& xml, const LayerFilter* node);
static void WriteResource(XMLBuilder& xml, const Node* node, const Options& options);
static void WriteLayer(XMLBuilder& xml, const Layer* node, const Options& options);
static void WriteAnimation(XMLBuilder& xml, const Animation* animation);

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
    case KeyframeInterpolationType::Linear:
      return "linear";
  }
  return "none";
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
std::string KeyframeValueToString<PathData*>(PathData* const& value) {
  return value != nullptr ? "@" + value->id : std::string();
}

template <>
std::string KeyframeValueToString<Matrix3D>(const Matrix3D& value) {
  return Matrix3DToString(value);
}

template <>
std::string KeyframeValueToString<Color>(const Color& value) {
  return ColorToHexString(value, value.alpha < 1.0f);
}

template <>
std::string KeyframeValueToString<Matrix>(const Matrix& value) {
  return MatrixToString(value);
}

template <typename T>
static void WriteTypedChannel(XMLBuilder& xml, const TypedChannel<T>* channel,
                              const char* typeName) {
  xml.openElement("Channel");
  xml.addAttribute("id", channel->id);
  xml.addRequiredAttribute("name", channel->name);
  xml.addAttribute("type", typeName);
  xml.closeElementStart();
  for (const auto& key : channel->keyframes) {
    xml.openElement("Key");
    xml.addRequiredAttribute("time", key.time);
    xml.addRequiredAttribute("value", KeyframeValueToString<T>(key.value));
    if (key.interpolation != KeyframeInterpolationType::Linear) {
      xml.addAttribute("interpolation", KeyframeInterpolationToString(key.interpolation));
    }
    if (key.bezierOut != Point{}) {
      xml.addAttribute("bezierOut", PointToString(key.bezierOut));
    }
    if (key.bezierIn != Point{}) {
      xml.addAttribute("bezierIn", PointToString(key.bezierIn));
    }
    xml.closeElementSelfClosing();
  }
  xml.closeElement();
}

static void WriteChannel(XMLBuilder& xml, const Channel* channel) {
  switch (channel->valueType()) {
    case ChannelValueType::Float:
      WriteTypedChannel(xml, static_cast<const TypedChannel<float>*>(channel), "float");
      break;
    case ChannelValueType::Bool:
      WriteTypedChannel(xml, static_cast<const TypedChannel<bool>*>(channel), "bool");
      break;
    case ChannelValueType::Int:
      WriteTypedChannel(xml, static_cast<const TypedChannel<int>*>(channel), "int");
      break;
    case ChannelValueType::String:
      WriteTypedChannel(xml, static_cast<const TypedChannel<std::string>*>(channel), "string");
      break;
    case ChannelValueType::ImageRef:
      WriteTypedChannel(xml, static_cast<const TypedChannel<ImageRef>*>(channel), "image");
      break;
    case ChannelValueType::Color:
      WriteTypedChannel(xml, static_cast<const TypedChannel<Color>*>(channel), "color");
      break;
    case ChannelValueType::Matrix:
      WriteTypedChannel(xml, static_cast<const TypedChannel<Matrix>*>(channel), "matrix");
      break;
    case ChannelValueType::PAGImage:
      // PAGImage channels carry a runtime-only decoded bitmap with no serializable form, so they
      // are intentionally not written; there is no matching import path in ParseChannel.
      break;
    case ChannelValueType::Path:
      WriteTypedChannel(xml, static_cast<const TypedChannel<PathData*>*>(channel), "path");
      break;
    case ChannelValueType::Matrix3D:
      WriteTypedChannel(xml, static_cast<const TypedChannel<Matrix3D>*>(channel), "matrix3D");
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

static void WriteTransition(XMLBuilder& xml, const StateTransition* transition,
                            const std::vector<StateMachineInput*>& inputs) {
  xml.openElement("Transition");
  xml.addAttribute("id", transition->id);
  xml.addRequiredAttribute("from", transition->from);
  xml.addRequiredAttribute("to", transition->to);
  xml.addRequiredAttribute("duration", transition->duration);
  xml.addAttribute("frameRate", transition->frameRate, 60.0f);
  if (transition->interpolation != KeyframeInterpolationType::Linear) {
    xml.addAttribute("interpolation", KeyframeInterpolationToString(transition->interpolation));
    if (transition->interpolation == KeyframeInterpolationType::Bezier) {
      if (transition->bezierOut != Point{}) {
        xml.addAttribute("bezierOut", PointToString(transition->bezierOut));
      }
      if (transition->bezierIn != Point{}) {
        xml.addAttribute("bezierIn", PointToString(transition->bezierIn));
      }
    }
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

static void WriteStateRegion(XMLBuilder& xml, const StateRegion* region,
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
      WriteTransition(xml, transition, inputs);
    }
  }
  xml.closeElement();

  xml.closeElement();
}

static void WriteStateMachine(XMLBuilder& xml, const StateMachine* sm) {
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
      WriteStateRegion(xml, region, sm->inputs);
    }
  }

  xml.closeElement();
}

static void WriteAnimation(XMLBuilder& xml, const Animation* animation) {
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
      WriteChannel(xml, ch);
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

static void WriteColorSource(XMLBuilder& xml, const ColorSource* node) {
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
      if (pattern->image != nullptr) {
        if (!pattern->image->id.empty()) {
          xml.addAttribute("image", "@" + pattern->image->id);
        } else if (!pattern->image->filePath.empty()) {
          xml.addAttribute("image", pattern->image->filePath);
        } else if (!pattern->image->filePath.empty()) {
          xml.addAttribute("image", pattern->image->filePath);
        } else if (pattern->image->data) {
          const auto* bytes = pattern->image->data->bytes();
          auto size = pattern->image->data->size();
          xml.addAttribute("image", std::string("data:") + ImageDataMimeLabel(bytes, size) +
                                        ";base64," + Base64Encode(bytes, size));
        }
      }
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

static void WriteVectorElement(XMLBuilder& xml, const Element* node, const Options& options) {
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
      xml.addAttribute("tracking", text->tracking, Default<Text>().tracking);
      xml.addAttribute("baselineShift", text->baselineShift, Default<Text>().baselineShift);
      xml.addOptionalAttribute("firstBaseLine", text->firstBaseLine);
      if (text->backgroundAlpha > 0.0f) {
        xml.addAttribute("backgroundColor", ColorToHexString(text->backgroundColor,
                                                             text->backgroundColor.alpha < 1.0f));
        xml.addAttribute("backgroundAlpha", text->backgroundAlpha);
      }
      xml.addAttribute("fauxBold", text->fauxBold, Default<Text>().fauxBold);
      xml.addAttribute("fauxItalic", text->fauxItalic, Default<Text>().fauxItalic);
      if (text->textAnchor != Default<Text>().textAnchor) {
        xml.addAttribute("textAnchor", TextAnchorToString(text->textAnchor));
      }
      if (text->baseline != Default<Text>().baseline) {
        xml.addAttribute("baseline", TextBaselineToString(text->baseline));
      }
      xml.addOptionalAttribute("left", text->left);
      xml.addOptionalAttribute("right", text->right);
      xml.addOptionalAttribute("top", text->top);
      xml.addOptionalAttribute("bottom", text->bottom);
      xml.addOptionalAttribute("centerX", text->centerX);
      xml.addOptionalAttribute("centerY", text->centerY);
      xml.addDimensionAttribute("width", text->width, text->percentWidth);
      xml.addDimensionAttribute("height", text->height, text->percentHeight);
      WriteCustomData(xml, node);
      if (options.skipGlyphData || text->glyphRuns.empty()) {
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
        WriteColorSource(xml, fill->color);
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
        WriteColorSource(xml, stroke->color);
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
      xml.addAttribute("trackingBefore", modifier->trackingBefore,
                       Default<TextModifier>().trackingBefore);
      xml.addAttribute("trackingAfter", modifier->trackingAfter,
                       Default<TextModifier>().trackingAfter);
      xml.addAttribute("trackingJustify", modifier->trackingJustify,
                       Default<TextModifier>().trackingJustify);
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
      if (textBox->textAlignLast != Default<TextBox>().textAlignLast) {
        xml.addAttribute("textAlignLast", TextAlignLastToString(textBox->textAlignLast));
      }
      if (textBox->paragraphAlign != Default<TextBox>().paragraphAlign) {
        xml.addAttribute("paragraphAlign", ParagraphAlignToString(textBox->paragraphAlign));
      }
      if (textBox->writingMode != Default<TextBox>().writingMode) {
        xml.addAttribute("writingMode", WritingModeToString(textBox->writingMode));
      }
      if (textBox->typesetting != Default<TextBox>().typesetting) {
        xml.addAttribute("typesetting", TypesettingToString(textBox->typesetting));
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
          WriteVectorElement(xml, element, options);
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
          WriteVectorElement(xml, element, options);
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

static void WriteShadowAttributes(XMLBuilder& xml, float offsetX, float offsetY, float blurX,
                                  float blurY, const Color& color) {
  xml.addAttribute("offsetX", offsetX);
  xml.addAttribute("offsetY", offsetY);
  xml.addAttribute("blurX", blurX);
  xml.addAttribute("blurY", blurY);
  xml.addAttribute("color", ColorToHexString(color, color.alpha < 1.0f));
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
      WriteShadowAttributes(xml, style->offsetX, style->offsetY, style->blurX, style->blurY,
                            style->color);
      xml.addAttribute("spread", style->spread, Default<DropShadowStyle>().spread);
      xml.addAttribute("showBehindLayer", style->showBehindLayer,
                       Default<DropShadowStyle>().showBehindLayer);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::StrokeLayerStyle: {
      auto style = static_cast<const StrokeLayerStyle*>(node);
      xml.openElement("StrokeLayerStyle");
      xml.addAttribute("id", style->id);
      if (style->blendMode != Default<StrokeLayerStyle>().blendMode) {
        xml.addAttribute("blendMode", BlendModeToString(style->blendMode));
      }
      xml.addAttribute("excludeChildEffects", style->excludeChildEffects,
                       Default<StrokeLayerStyle>().excludeChildEffects);
      xml.addAttribute("color", ColorToHexString(style->color, style->color.alpha < 1.0f));
      xml.addAttribute("size", style->size, Default<StrokeLayerStyle>().size);
      xml.addAttribute("alpha", style->alpha, Default<StrokeLayerStyle>().alpha);
      if (style->position != Default<StrokeLayerStyle>().position) {
        xml.addAttribute("position",
                         style->position == StrokePosition::Inside ? "inside" : "center");
      }
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::GradientOverlayStyle: {
      auto style = static_cast<const GradientOverlayStyle*>(node);
      xml.openElement("GradientOverlayStyle");
      xml.addAttribute("id", style->id);
      if (style->blendMode != Default<GradientOverlayStyle>().blendMode) {
        xml.addAttribute("blendMode", BlendModeToString(style->blendMode));
      }
      xml.addAttribute("excludeChildEffects", style->excludeChildEffects,
                       Default<GradientOverlayStyle>().excludeChildEffects);
      xml.addAttribute("alpha", style->alpha, Default<GradientOverlayStyle>().alpha);
      xml.addAttribute("angle", style->angle, Default<GradientOverlayStyle>().angle);
      if (style->overlayType != Default<GradientOverlayStyle>().overlayType) {
        switch (style->overlayType) {
          case GradientOverlayType::Radial:
            xml.addAttribute("overlayType", "radial");
            break;
          case GradientOverlayType::Reflected:
            xml.addAttribute("overlayType", "reflected");
            break;
          case GradientOverlayType::Angle:
            xml.addAttribute("overlayType", "angle");
            break;
          case GradientOverlayType::Linear:
            break;
        }
      }
      xml.addAttribute("reverse", style->reverse, Default<GradientOverlayStyle>().reverse);
      xml.addAttribute("alignWithLayer", style->alignWithLayer,
                       Default<GradientOverlayStyle>().alignWithLayer);
      xml.addAttribute("scale", style->scale, Default<GradientOverlayStyle>().scale);
      xml.addAttribute("offsetX", style->offsetX);
      xml.addAttribute("offsetY", style->offsetY);
      xml.closeElementStart();
      if (style->gradient != nullptr) {
        WriteColorSource(xml, style->gradient);
      }
      WriteCustomData(xml, node);
      xml.closeElement();
      break;
    }
    case NodeType::OuterGlowStyle: {
      auto style = static_cast<const OuterGlowStyle*>(node);
      xml.openElement("OuterGlowStyle");
      xml.addAttribute("id", style->id);
      if (style->blendMode != Default<OuterGlowStyle>().blendMode) {
        xml.addAttribute("blendMode", BlendModeToString(style->blendMode));
      }
      xml.addAttribute("excludeChildEffects", style->excludeChildEffects,
                       Default<OuterGlowStyle>().excludeChildEffects);
      xml.addAttribute("color", ColorToHexString(style->color, style->color.alpha < 1.0f));
      xml.addAttribute("size", style->size, Default<OuterGlowStyle>().size);
      xml.addAttribute("alpha", style->alpha, Default<OuterGlowStyle>().alpha);
      xml.addAttribute("spread", style->spread, Default<OuterGlowStyle>().spread);
      xml.addAttribute("range", style->range, Default<OuterGlowStyle>().range);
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
      WriteShadowAttributes(xml, style->offsetX, style->offsetY, style->blurX, style->blurY,
                            style->color);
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

static void WriteMaskPath(XMLBuilder& xml, const MaskPath* node) {
  xml.openElement("MaskPath");
  xml.addAttribute("id", node->id);
  if (node->path != nullptr) {
    xml.addAttribute("path", "@" + node->path->id);
  }
  if (node->maskMode != Default<MaskPath>().maskMode) {
    xml.addAttribute("maskMode", MaskModeToString(node->maskMode));
  }
  xml.addAttribute("inverted", node->inverted, Default<MaskPath>().inverted);
  if (node->feather != Default<MaskPath>().feather) {
    xml.addAttribute("feather", PointToString(node->feather));
  }
  xml.addAttribute("opacity", node->opacity, Default<MaskPath>().opacity);
  xml.addAttribute("expansion", node->expansion, Default<MaskPath>().expansion);
  WriteCustomData(xml, node);
  xml.closeElementSelfClosing();
}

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
      WriteShadowAttributes(xml, filter->offsetX, filter->offsetY, filter->blurX, filter->blurY,
                            filter->color);
      xml.addAttribute("shadowOnly", filter->shadowOnly, Default<DropShadowFilter>().shadowOnly);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::InnerShadowFilter: {
      auto filter = static_cast<const InnerShadowFilter*>(node);
      xml.openElement("InnerShadowFilter");
      xml.addAttribute("id", filter->id);
      WriteShadowAttributes(xml, filter->offsetX, filter->offsetY, filter->blurX, filter->blurY,
                            filter->color);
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
    case NodeType::MotionTileFilter: {
      auto filter = static_cast<const MotionTileFilter*>(node);
      xml.openElement("MotionTileFilter");
      xml.addAttribute("id", filter->id);
      if (filter->tileCenter != Default<MotionTileFilter>().tileCenter) {
        xml.addAttribute("tileCenter", PointToString(filter->tileCenter));
      }
      xml.addAttribute("tileWidth", filter->tileWidth, Default<MotionTileFilter>().tileWidth);
      xml.addAttribute("tileHeight", filter->tileHeight, Default<MotionTileFilter>().tileHeight);
      xml.addAttribute("outputWidth", filter->outputWidth, Default<MotionTileFilter>().outputWidth);
      xml.addAttribute("outputHeight", filter->outputHeight,
                       Default<MotionTileFilter>().outputHeight);
      xml.addAttribute("mirrorEdges", filter->mirrorEdges, Default<MotionTileFilter>().mirrorEdges);
      xml.addAttribute("phase", filter->phase, Default<MotionTileFilter>().phase);
      xml.addAttribute("horizontalPhaseShift", filter->horizontalPhaseShift,
                       Default<MotionTileFilter>().horizontalPhaseShift);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::LevelsIndividualFilter: {
      auto filter = static_cast<const LevelsIndividualFilter*>(node);
      xml.openElement("LevelsIndividualFilter");
      xml.addAttribute("id", filter->id);
      auto defaults = Default<LevelsIndividualFilter>();
      xml.addAttribute("inputBlack", filter->inputBlack, defaults.inputBlack);
      xml.addAttribute("inputWhite", filter->inputWhite, defaults.inputWhite);
      xml.addAttribute("gamma", filter->gamma, defaults.gamma);
      xml.addAttribute("outputBlack", filter->outputBlack, defaults.outputBlack);
      xml.addAttribute("outputWhite", filter->outputWhite, defaults.outputWhite);
      xml.addAttribute("redInputBlack", filter->redInputBlack, defaults.redInputBlack);
      xml.addAttribute("redInputWhite", filter->redInputWhite, defaults.redInputWhite);
      xml.addAttribute("redGamma", filter->redGamma, defaults.redGamma);
      xml.addAttribute("redOutputBlack", filter->redOutputBlack, defaults.redOutputBlack);
      xml.addAttribute("redOutputWhite", filter->redOutputWhite, defaults.redOutputWhite);
      xml.addAttribute("greenInputBlack", filter->greenInputBlack, defaults.greenInputBlack);
      xml.addAttribute("greenInputWhite", filter->greenInputWhite, defaults.greenInputWhite);
      xml.addAttribute("greenGamma", filter->greenGamma, defaults.greenGamma);
      xml.addAttribute("greenOutputBlack", filter->greenOutputBlack, defaults.greenOutputBlack);
      xml.addAttribute("greenOutputWhite", filter->greenOutputWhite, defaults.greenOutputWhite);
      xml.addAttribute("blueInputBlack", filter->blueInputBlack, defaults.blueInputBlack);
      xml.addAttribute("blueInputWhite", filter->blueInputWhite, defaults.blueInputWhite);
      xml.addAttribute("blueGamma", filter->blueGamma, defaults.blueGamma);
      xml.addAttribute("blueOutputBlack", filter->blueOutputBlack, defaults.blueOutputBlack);
      xml.addAttribute("blueOutputWhite", filter->blueOutputWhite, defaults.blueOutputWhite);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::CornerPinFilter: {
      auto filter = static_cast<const CornerPinFilter*>(node);
      xml.openElement("CornerPinFilter");
      xml.addAttribute("id", filter->id);
      if (filter->upperLeft != Default<CornerPinFilter>().upperLeft) {
        xml.addAttribute("upperLeft", PointToString(filter->upperLeft));
      }
      if (filter->upperRight != Default<CornerPinFilter>().upperRight) {
        xml.addAttribute("upperRight", PointToString(filter->upperRight));
      }
      if (filter->lowerLeft != Default<CornerPinFilter>().lowerLeft) {
        xml.addAttribute("lowerLeft", PointToString(filter->lowerLeft));
      }
      if (filter->lowerRight != Default<CornerPinFilter>().lowerRight) {
        xml.addAttribute("lowerRight", PointToString(filter->lowerRight));
      }
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::BulgeFilter: {
      auto filter = static_cast<const BulgeFilter*>(node);
      xml.openElement("BulgeFilter");
      xml.addAttribute("id", filter->id);
      xml.addAttribute("horizontalRadius", filter->horizontalRadius,
                       Default<BulgeFilter>().horizontalRadius);
      xml.addAttribute("verticalRadius", filter->verticalRadius,
                       Default<BulgeFilter>().verticalRadius);
      if (filter->bulgeCenter != Default<BulgeFilter>().bulgeCenter) {
        xml.addAttribute("bulgeCenter", PointToString(filter->bulgeCenter));
      }
      xml.addAttribute("bulgeHeight", filter->bulgeHeight, Default<BulgeFilter>().bulgeHeight);
      xml.addAttribute("taperRadius", filter->taperRadius, Default<BulgeFilter>().taperRadius);
      xml.addAttribute("pinning", filter->pinning, Default<BulgeFilter>().pinning);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::GlowFilter: {
      auto filter = static_cast<const GlowFilter*>(node);
      xml.openElement("GlowFilter");
      xml.addAttribute("id", filter->id);
      xml.addAttribute("glowThreshold", filter->glowThreshold, Default<GlowFilter>().glowThreshold);
      xml.addAttribute("glowRadius", filter->glowRadius, Default<GlowFilter>().glowRadius);
      xml.addAttribute("glowIntensity", filter->glowIntensity, Default<GlowFilter>().glowIntensity);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::DisplacementMapFilter: {
      auto filter = static_cast<const DisplacementMapFilter*>(node);
      xml.openElement("DisplacementMapFilter");
      xml.addAttribute("id", filter->id);
      if (filter->useForHorizontalDisplacement !=
          Default<DisplacementMapFilter>().useForHorizontalDisplacement) {
        xml.addAttribute("useForHorizontalDisplacement",
                         DisplacementMapSourceToString(filter->useForHorizontalDisplacement));
      }
      xml.addAttribute("maxHorizontalDisplacement", filter->maxHorizontalDisplacement,
                       Default<DisplacementMapFilter>().maxHorizontalDisplacement);
      if (filter->useForVerticalDisplacement !=
          Default<DisplacementMapFilter>().useForVerticalDisplacement) {
        xml.addAttribute("useForVerticalDisplacement",
                         DisplacementMapSourceToString(filter->useForVerticalDisplacement));
      }
      xml.addAttribute("maxVerticalDisplacement", filter->maxVerticalDisplacement,
                       Default<DisplacementMapFilter>().maxVerticalDisplacement);
      if (filter->displacementMapBehavior !=
          Default<DisplacementMapFilter>().displacementMapBehavior) {
        xml.addAttribute("displacementMapBehavior",
                         DisplacementMapBehaviorToString(filter->displacementMapBehavior));
      }
      xml.addAttribute("edgeBehavior", filter->edgeBehavior,
                       Default<DisplacementMapFilter>().edgeBehavior);
      xml.addAttribute("expandOutput", filter->expandOutput,
                       Default<DisplacementMapFilter>().expandOutput);
      if (filter->displacementMapLayer != nullptr) {
        xml.addAttribute("map", "@" + filter->displacementMapLayer->id);
      }
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::RadialBlurFilter: {
      auto filter = static_cast<const RadialBlurFilter*>(node);
      xml.openElement("RadialBlurFilter");
      xml.addAttribute("id", filter->id);
      xml.addAttribute("amount", filter->amount, Default<RadialBlurFilter>().amount);
      if (filter->center != Default<RadialBlurFilter>().center) {
        xml.addAttribute("center", PointToString(filter->center));
      }
      if (filter->mode != Default<RadialBlurFilter>().mode) {
        xml.addAttribute("mode", RadialBlurModeToString(filter->mode));
      }
      if (filter->antialias != Default<RadialBlurFilter>().antialias) {
        xml.addAttribute("antialias", RadialBlurAntialiasToString(filter->antialias));
      }
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::BrightnessContrastFilter: {
      auto filter = static_cast<const BrightnessContrastFilter*>(node);
      xml.openElement("BrightnessContrastFilter");
      xml.addAttribute("id", filter->id);
      xml.addAttribute("brightness", filter->brightness,
                       Default<BrightnessContrastFilter>().brightness);
      xml.addAttribute("contrast", filter->contrast, Default<BrightnessContrastFilter>().contrast);
      xml.addAttribute("useOldVersion", filter->useOldVersion,
                       Default<BrightnessContrastFilter>().useOldVersion);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::HueSaturationFilter: {
      auto filter = static_cast<const HueSaturationFilter*>(node);
      xml.openElement("HueSaturationFilter");
      xml.addAttribute("id", filter->id);
      xml.addAttribute("hue", filter->hue, Default<HueSaturationFilter>().hue);
      xml.addAttribute("saturation", filter->saturation, Default<HueSaturationFilter>().saturation);
      xml.addAttribute("lightness", filter->lightness, Default<HueSaturationFilter>().lightness);
      xml.addAttribute("colorize", filter->colorize, Default<HueSaturationFilter>().colorize);
      xml.addAttribute("colorizeHue", filter->colorizeHue,
                       Default<HueSaturationFilter>().colorizeHue);
      xml.addAttribute("colorizeSaturation", filter->colorizeSaturation,
                       Default<HueSaturationFilter>().colorizeSaturation);
      xml.addAttribute("colorizeLightness", filter->colorizeLightness,
                       Default<HueSaturationFilter>().colorizeLightness);
      WriteCustomData(xml, node);
      xml.closeElementSelfClosing();
      break;
    }
    case NodeType::MosaicFilter: {
      auto filter = static_cast<const MosaicFilter*>(node);
      xml.openElement("MosaicFilter");
      xml.addAttribute("id", filter->id);
      xml.addAttribute("horizontalBlocks", filter->horizontalBlocks,
                       Default<MosaicFilter>().horizontalBlocks);
      xml.addAttribute("verticalBlocks", filter->verticalBlocks,
                       Default<MosaicFilter>().verticalBlocks);
      xml.addAttribute("sharpColors", filter->sharpColors, Default<MosaicFilter>().sharpColors);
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

static void WriteResource(XMLBuilder& xml, const Node* node, const Options& options) {
  switch (node->nodeType()) {
    case NodeType::Image: {
      auto image = static_cast<const Image*>(node);
      xml.openElement("Image");
      xml.addAttribute("id", image->id);
      if (image->isSequence) {
        // Sequence structure attributes (spec 6.6.1): the frame container travels the binary
        // ImageTable (design decision 5); the data-URI source below keeps the internal hop lossless.
        xml.addAttribute("sequence", image->sequenceMediaType == 3 ? "bitmap" : "video");
        xml.addAttribute("frameRate", image->sequenceFrameRate);
        xml.addAttribute("frames", static_cast<int64_t>(image->sequenceFrameCount));
      }
      if (!image->filePath.empty()) {
        xml.addAttribute("source", image->filePath);
      } else if (image->data) {
        const auto* bytes = image->data->bytes();
        auto size = image->data->size();
        xml.addAttribute("source", std::string("data:") + ImageDataMimeLabel(bytes, size) +
                                       ";base64," + Base64Encode(bytes, size));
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
      if (comp->audioData != nullptr && !comp->audioData->empty()) {
        // The audio track rides the binary ImageTable; the data URI keeps the internal XML hop
        // lossless (spec 3.4).
        const auto* audioBytes = comp->audioData->bytes();
        auto audioSize = comp->audioData->size();
        xml.addAttribute(
            "audio", std::string("data:audio/mp4;base64,") + Base64Encode(audioBytes, audioSize));
        xml.addAttribute("audioStartTime", comp->audioStartTime);
      }
      if (comp->viewModel != nullptr) xml.addAttribute("viewModel", "@" + comp->viewModel->id);
      WriteCustomData(xml, node);
      if (comp->layers.empty() && comp->animations.empty() && comp->dataBinds.empty()) {
        xml.closeElementSelfClosing();
      } else {
        xml.closeElementStart();
        for (const auto& layer : comp->layers) {
          WriteLayer(xml, layer, options);
        }
        if (!comp->animations.empty()) {
          xml.openElement("Animations");
          xml.closeElementStart();
          for (const auto* animChild : comp->animations) {
            if (animChild == nullptr) {
              continue;
            }
            if (animChild->nodeType() == NodeType::Animation) {
              WriteAnimation(xml, static_cast<const Animation*>(animChild));
            } else if (animChild->nodeType() == NodeType::StateMachine) {
              WriteStateMachine(xml, static_cast<const StateMachine*>(animChild));
            }
          }
          xml.closeElement();
        }
        for (const auto& bind : comp->dataBinds) {
          WriteResource(xml, bind, options);
        }
        xml.closeElement();
      }
      break;
    }
    case NodeType::Font: {
      // Skip Font resources if skipGlyphData is true
      if (options.skipGlyphData) {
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
            if (!glyph->image->id.empty()) {
              xml.addAttribute("image", "@" + glyph->image->id);
            } else if (!glyph->image->filePath.empty()) {
              xml.addAttribute("image", glyph->image->filePath);
            } else if (glyph->image->data) {
              const auto* bytes = glyph->image->data->bytes();
              auto size = glyph->image->data->size();
              xml.addAttribute("image", std::string("data:") + ImageDataMimeLabel(bytes, size) +
                                            ";base64," + Base64Encode(bytes, size));
            }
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
      WriteColorSource(xml, static_cast<const ColorSource*>(node));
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

static void WriteLayer(XMLBuilder& xml, const Layer* node, const Options& options) {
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
  // Decomposed transform (spec 6.2): only written when set; ignored at render time when
  // matrix3D or matrix is present.
  if (node->anchor != Default<Layer>().anchor) {
    xml.addAttribute("anchor", PointToString(node->anchor));
  }
  xml.addAttribute("rotation", node->rotation, Default<Layer>().rotation);
  if (node->scale != Default<Layer>().scale) {
    xml.addAttribute("scale", PointToString(node->scale));
  }
  xml.addAttribute("skew", node->skew, Default<Layer>().skew);
  xml.addAttribute("skewAxis", node->skewAxis, Default<Layer>().skewAxis);
  // Time-lock mount (spec 6.3): any non-default value puts the composition instance in
  // time-locked mode.
  xml.addAttribute("startTime", node->startTime, Default<Layer>().startTime);
  xml.addAttribute("timeScale", node->timeScale, Default<Layer>().timeScale);
  xml.addAttribute("preserve3D", node->preserve3D, Default<Layer>().preserve3D);
  xml.addAttribute("antiAlias", node->antiAlias, Default<Layer>().antiAlias);
  xml.addAttribute("groupOpacity", node->groupOpacity, Default<Layer>().groupOpacity);
  xml.addAttribute("passThroughBackground", node->passThroughBackground,
                   Default<Layer>().passThroughBackground);
  xml.addAttribute("motionBlur", node->motionBlur, Default<Layer>().motionBlur);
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
  if (node->composition != nullptr && !node->composition->id.empty()) {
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
                     !node->maskPaths.empty() || !node->children.empty() ||
                     !node->timelines.empty() || !node->importDirective.content.empty() ||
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
    WriteVectorElement(xml, element, options);
  }

  // Write LayerStyle (styles) directly without container node.
  for (const auto& style : node->styles) {
    WriteLayerStyle(xml, style);
  }

  // Write LayerFilter (filters) directly without container node.
  for (const auto& filter : node->filters) {
    WriteLayerFilter(xml, filter);
  }

  // Write MaskPath (maskPaths) directly without container node.
  for (const auto& maskPath : node->maskPaths) {
    WriteMaskPath(xml, maskPath);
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
    WriteLayer(xml, child, options);
  }

  xml.closeElement();
}

//==============================================================================
// Main Export function
//==============================================================================

std::string PAGXExporter::ToXML(const PAGXDocument& doc, const Options& options) {
  XMLBuilder xml(true);
  xml.setFloatFormatter(FloatToString);
  xml.appendDeclaration();

  xml.openElement("pagx");
  xml.addAttribute("width", doc.width);
  xml.addAttribute("height", doc.height);
  if (doc.viewModel != nullptr) xml.addAttribute("viewModel", "@" + doc.viewModel->id);
  WriteCustomData(xml, &doc);
  xml.closeElementStart();

  // Write Layers first (for better readability)
  for (const auto& layer : doc.layers) {
    WriteLayer(xml, layer, options);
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
    // Object-less Animations still carry the duration semantics of the default timeline
    // (spec 3.4 / P3-12), so a live entry of doc->animations is exportable.
    return node->nodeType() == NodeType::Animation;
  };
  // Orphan Animations (present in doc->nodes but cleared from doc->animations, e.g. an HTML
  // coalescing leftover) stay dropped: resurrecting them would duplicate their timeline.
  auto isExportableOrphanNode = [](const Node* node) {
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
      if (isExportableOrphanNode(node.get()) && written.find(node.get()) == written.end()) {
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
        WriteAnimation(xml, static_cast<const Animation*>(node));
      } else if (node->nodeType() == NodeType::StateMachine) {
        WriteStateMachine(xml, static_cast<const StateMachine*>(node));
      }
    }
    for (const auto& node : doc.nodes) {
      if (!isExportableOrphanNode(node.get()) || written.find(node.get()) != written.end()) {
        continue;
      }
      if (node->nodeType() == NodeType::Animation) {
        WriteAnimation(xml, static_cast<const Animation*>(node.get()));
      } else {
        WriteStateMachine(xml, static_cast<const StateMachine*>(node.get()));
      }
    }
    xml.closeElement();
  }
  for (const auto& bind : doc.dataBinds) {
    WriteResource(xml, bind, options);
  }

  // Write Resources section at the end (only if there are exportable resources)
  bool hasResources = false;
  for (const auto& resource : doc.nodes) {
    if (resource->id.empty() || !IsExportableResource(resource.get())) {
      continue;
    }
    if (options.skipGlyphData && resource->nodeType() == NodeType::Font) {
      continue;
    }
    hasResources = true;
    break;
  }
  if (hasResources) {
    xml.openElement("Resources");
    xml.closeElementStart();

    for (const auto& resource : doc.nodes) {
      if (!resource->id.empty() && IsExportableResource(resource.get())) {
        WriteResource(xml, resource.get(), options);
      }
    }

    xml.closeElement();
  }

  xml.closeElement();

  return xml.release();
}

}  // namespace pagx
