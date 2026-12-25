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

#include "pagx/html/animation/HTMLAnimationChannelRoles.h"
#include <cstdlib>

namespace pagx {
namespace html_animation {

// ============================================================================
// Centralized NodeType + Channel Name -> Semantic Role Mapping Table
// ============================================================================
// To support a new PAGX animated property in HTML export:
//   1. Add a semantic role in `TargetChannelRole` (if not already covered).
//   2. Register `{NodeType::..., "channelName", TargetChannelRole::..., ChannelFamily::...}` in
//      `CHANNEL_BINDING_TABLE`. The family decides which binder routes the channel.
//   3. Handle the role in that family's `Bind*Channel` helper and the corresponding `Emit*Css`
//      helper. No dispatch switch needs a new case.

constexpr ChannelBindingRule CHANNEL_BINDING_TABLE[] = {
    // Layer channels
    {NodeType::Layer, "alpha", TargetChannelRole::Opacity, ChannelFamily::Transform},
    {NodeType::Layer, "x", TargetChannelRole::LayerX, ChannelFamily::Transform},
    {NodeType::Layer, "y", TargetChannelRole::LayerY, ChannelFamily::Transform},
    {NodeType::Layer, "matrix", TargetChannelRole::LayerMatrix, ChannelFamily::Transform},
    {NodeType::Layer, "visible", TargetChannelRole::LayerVisibility, ChannelFamily::Transform},
    {NodeType::Layer, "blendMode", TargetChannelRole::LayerBlendMode, ChannelFamily::Transform},
    // The Layer spin is "rotation.z" in PAGX; a bare "rotation" never matches a Layer channel.
    {NodeType::Layer, "rotation.z", TargetChannelRole::Rotation, ChannelFamily::Transform},
    {NodeType::Layer, "skew.x", TargetChannelRole::LayerSkewX, ChannelFamily::Transform},
    {NodeType::Layer, "skew.y", TargetChannelRole::LayerSkewY, ChannelFamily::Transform},
    {NodeType::Layer, "rotation.x", TargetChannelRole::LayerRotationX, ChannelFamily::Transform3D},
    {NodeType::Layer, "rotation.y", TargetChannelRole::LayerRotationY, ChannelFamily::Transform3D},
    {NodeType::Layer, "z", TargetChannelRole::LayerZ, ChannelFamily::Transform3D},
    {NodeType::Layer, "perspective", TargetChannelRole::LayerPerspective,
     ChannelFamily::Transform3D},
    {NodeType::Layer, "anchor.x", TargetChannelRole::AnchorX, ChannelFamily::Transform},
    {NodeType::Layer, "anchor.y", TargetChannelRole::AnchorY, ChannelFamily::Transform},
    {NodeType::Layer, "anchor.z", TargetChannelRole::AnchorZ, ChannelFamily::Transform3D},
    {NodeType::Layer, "matrix3D", TargetChannelRole::LayerMatrix3D, ChannelFamily::Transform3D},
    {NodeType::Layer, "scale.x", TargetChannelRole::ScaleX, ChannelFamily::Transform},
    {NodeType::Layer, "scale.y", TargetChannelRole::ScaleY, ChannelFamily::Transform},

    // Shape geometry channels
    {NodeType::Polystar, "pointCount", TargetChannelRole::PolystarPointCount,
     ChannelFamily::Geometry},
    {NodeType::Polystar, "outerRadius", TargetChannelRole::PolystarOuterRadius,
     ChannelFamily::Geometry},
    {NodeType::Polystar, "innerRadius", TargetChannelRole::PolystarInnerRadius,
     ChannelFamily::Geometry},
    {NodeType::Polystar, "outerRoundness", TargetChannelRole::PolystarOuterRoundness,
     ChannelFamily::Geometry},
    {NodeType::Polystar, "innerRoundness", TargetChannelRole::PolystarInnerRoundness,
     ChannelFamily::Geometry},
    {NodeType::Polystar, "rotation", TargetChannelRole::PolystarRotation, ChannelFamily::Geometry},
    {NodeType::Polystar, "position.x", TargetChannelRole::PolystarPositionX,
     ChannelFamily::Geometry},
    {NodeType::Polystar, "position.y", TargetChannelRole::PolystarPositionY,
     ChannelFamily::Geometry},
    {NodeType::Rectangle, "size.width", TargetChannelRole::GeometryWidth, ChannelFamily::Geometry},
    {NodeType::Rectangle, "size.height", TargetChannelRole::GeometryHeight,
     ChannelFamily::Geometry},
    {NodeType::Rectangle, "position.x", TargetChannelRole::GeometryPosX, ChannelFamily::Geometry},
    {NodeType::Rectangle, "position.y", TargetChannelRole::GeometryPosY, ChannelFamily::Geometry},
    {NodeType::Ellipse, "size.height", TargetChannelRole::GeometryHeight, ChannelFamily::Geometry},
    {NodeType::Ellipse, "position.x", TargetChannelRole::GeometryPosX, ChannelFamily::Geometry},
    {NodeType::Ellipse, "position.y", TargetChannelRole::GeometryPosY, ChannelFamily::Geometry},
    {NodeType::Rectangle, "roundness", TargetChannelRole::RectangleRoundness,
     ChannelFamily::Geometry},
    {NodeType::Rectangle, "topLeftRadius", TargetChannelRole::RectangleTopLeftRadius,
     ChannelFamily::Geometry},
    {NodeType::Rectangle, "topRightRadius", TargetChannelRole::RectangleTopRightRadius,
     ChannelFamily::Geometry},
    {NodeType::Rectangle, "bottomRightRadius", TargetChannelRole::RectangleBottomRightRadius,
     ChannelFamily::Geometry},
    {NodeType::Rectangle, "bottomLeftRadius", TargetChannelRole::RectangleBottomLeftRadius,
     ChannelFamily::Geometry},
    {NodeType::Ellipse, "size.width", TargetChannelRole::GeometryWidth, ChannelFamily::Geometry},
    {NodeType::TrimPath, "end", TargetChannelRole::TrimEnd, ChannelFamily::Trim},
    {NodeType::TrimPath, "start", TargetChannelRole::TrimStart, ChannelFamily::Trim},
    {NodeType::TrimPath, "offset", TargetChannelRole::TrimOffset, ChannelFamily::Trim},
    {NodeType::LinearGradient, "startPoint.x", TargetChannelRole::GradientStartX,
     ChannelFamily::Gradient},
    {NodeType::LinearGradient, "startPoint.y", TargetChannelRole::GradientStartY,
     ChannelFamily::Gradient},
    {NodeType::LinearGradient, "endPoint.x", TargetChannelRole::GradientEndX,
     ChannelFamily::Gradient},
    {NodeType::LinearGradient, "endPoint.y", TargetChannelRole::GradientEndY,
     ChannelFamily::Gradient},
    {NodeType::RadialGradient, "center.x", TargetChannelRole::GradientCenterX,
     ChannelFamily::Gradient},
    {NodeType::RadialGradient, "center.y", TargetChannelRole::GradientCenterY,
     ChannelFamily::Gradient},
    {NodeType::RadialGradient, "radius", TargetChannelRole::GradientRadius,
     ChannelFamily::Gradient},
    {NodeType::ColorStop, "color", TargetChannelRole::StopColor, ChannelFamily::Gradient},
    {NodeType::TextModifier, "position.x", TargetChannelRole::ModifierPosX,
     ChannelFamily::Modifier},
    {NodeType::TextModifier, "position.y", TargetChannelRole::ModifierPosY,
     ChannelFamily::Modifier},
    {NodeType::TextModifier, "rotation", TargetChannelRole::ModifierRotation,
     ChannelFamily::Modifier},
    {NodeType::TextModifier, "scale.x", TargetChannelRole::ModifierScaleX, ChannelFamily::Modifier},
    {NodeType::TextModifier, "scale.y", TargetChannelRole::ModifierScaleY, ChannelFamily::Modifier},
    {NodeType::TextModifier, "skew", TargetChannelRole::ModifierSkew, ChannelFamily::Modifier},
    {NodeType::TextModifier, "skewAxis", TargetChannelRole::ModifierSkewAxis,
     ChannelFamily::Modifier},
    {NodeType::TextModifier, "anchor.x", TargetChannelRole::ModifierAnchorX,
     ChannelFamily::Modifier},
    {NodeType::TextModifier, "anchor.y", TargetChannelRole::ModifierAnchorY,
     ChannelFamily::Modifier},
    {NodeType::TextModifier, "alpha", TargetChannelRole::ModifierAlpha, ChannelFamily::Modifier},
    {NodeType::TextModifier, "fillColor", TargetChannelRole::ModifierFillColor,
     ChannelFamily::Modifier},
    {NodeType::TextModifier, "strokeColor", TargetChannelRole::ModifierStrokeColor,
     ChannelFamily::Modifier},
    {NodeType::TextModifier, "strokeWidth", TargetChannelRole::ModifierStrokeWidth,
     ChannelFamily::Modifier},
    {NodeType::DropShadowStyle, "offsetX", TargetChannelRole::ShadowOffsetX, ChannelFamily::Filter},
    {NodeType::DropShadowStyle, "offsetY", TargetChannelRole::ShadowOffsetY, ChannelFamily::Filter},
    {NodeType::DropShadowStyle, "color", TargetChannelRole::ShadowColor, ChannelFamily::Filter},
    {NodeType::DropShadowStyle, "spread", TargetChannelRole::ShadowSpread, ChannelFamily::Filter},
    {NodeType::InnerShadowStyle, "color", TargetChannelRole::FilterFloodColor,
     ChannelFamily::Filter},
    {NodeType::Repeater, "rotation", TargetChannelRole::RepeaterRotation, ChannelFamily::Repeater},
    {NodeType::Repeater, "copies", TargetChannelRole::RepeaterCopies, ChannelFamily::Repeater},
    {NodeType::Repeater, "startAlpha", TargetChannelRole::RepeaterStartAlpha,
     ChannelFamily::Repeater},
    {NodeType::Repeater, "position.x", TargetChannelRole::RepeaterPositionX,
     ChannelFamily::Repeater},
    {NodeType::Repeater, "position.y", TargetChannelRole::RepeaterPositionY,
     ChannelFamily::Repeater},
    {NodeType::Repeater, "scale.x", TargetChannelRole::RepeaterScaleX, ChannelFamily::Repeater},
    {NodeType::Repeater, "scale.y", TargetChannelRole::RepeaterScaleY, ChannelFamily::Repeater},
    {NodeType::Repeater, "anchor.x", TargetChannelRole::RepeaterAnchorX, ChannelFamily::Repeater},
    {NodeType::Repeater, "anchor.y", TargetChannelRole::RepeaterAnchorY, ChannelFamily::Repeater},
    {NodeType::Repeater, "endAlpha", TargetChannelRole::RepeaterEndAlpha, ChannelFamily::Repeater},
    {NodeType::Repeater, "offset", TargetChannelRole::RepeaterOffset, ChannelFamily::Repeater},
    {NodeType::RangeSelector, "start", TargetChannelRole::RangeSelectorStart,
     ChannelFamily::RangeSelector},
    {NodeType::RangeSelector, "end", TargetChannelRole::RangeSelectorEnd,
     ChannelFamily::RangeSelector},
    {NodeType::RangeSelector, "offset", TargetChannelRole::RangeSelectorOffset,
     ChannelFamily::RangeSelector},
    {NodeType::RangeSelector, "easeIn", TargetChannelRole::RangeEaseIn,
     ChannelFamily::RangeSelector},
    {NodeType::RangeSelector, "easeOut", TargetChannelRole::RangeEaseOut,
     ChannelFamily::RangeSelector},
    {NodeType::RangeSelector, "weight", TargetChannelRole::RangeWeight,
     ChannelFamily::RangeSelector},
    {NodeType::RoundCorner, "radius", TargetChannelRole::RoundCornerRadius,
     ChannelFamily::Geometry},

    // Group & TextBox channels
    {NodeType::Group, "alpha", TargetChannelRole::Opacity, ChannelFamily::Transform},
    {NodeType::Group, "position.x", TargetChannelRole::GroupPosX, ChannelFamily::Transform},
    {NodeType::Group, "position.y", TargetChannelRole::GroupPosY, ChannelFamily::Transform},
    {NodeType::Group, "rotation", TargetChannelRole::Rotation, ChannelFamily::Transform},
    {NodeType::Group, "scale.x", TargetChannelRole::ScaleX, ChannelFamily::Transform},
    {NodeType::Group, "scale.y", TargetChannelRole::ScaleY, ChannelFamily::Transform},
    {NodeType::Group, "anchor.x", TargetChannelRole::AnchorX, ChannelFamily::Transform},
    {NodeType::Group, "anchor.y", TargetChannelRole::AnchorY, ChannelFamily::Transform},
    {NodeType::Group, "skew", TargetChannelRole::Skew, ChannelFamily::Transform},
    {NodeType::Group, "skewAxis", TargetChannelRole::SkewAxis, ChannelFamily::Transform},
    {NodeType::Text, "fontSize", TargetChannelRole::FontSize, ChannelFamily::Text},
    {NodeType::Text, "letterSpacing", TargetChannelRole::LetterSpacing, ChannelFamily::Text},
    {NodeType::Text, "x", TargetChannelRole::TextAnchorX, ChannelFamily::Text},
    {NodeType::Text, "y", TargetChannelRole::TextAnchorY, ChannelFamily::Text},
    {NodeType::Text, "fauxBold", TargetChannelRole::TextFauxBold, ChannelFamily::Text},
    {NodeType::Text, "fauxItalic", TargetChannelRole::TextFauxItalic, ChannelFamily::Text},
    {NodeType::Text, "fontFamily", TargetChannelRole::TextFontFamily, ChannelFamily::Text},
    {NodeType::Text, "fontStyle", TargetChannelRole::TextFontStyle, ChannelFamily::Text},
    {NodeType::TextBox, "alpha", TargetChannelRole::Opacity, ChannelFamily::Transform},
    {NodeType::TextBox, "position.x", TargetChannelRole::GroupPosX, ChannelFamily::Transform},
    {NodeType::TextBox, "position.y", TargetChannelRole::GroupPosY, ChannelFamily::Transform},
    {NodeType::TextBox, "rotation", TargetChannelRole::Rotation, ChannelFamily::Transform},
    {NodeType::TextBox, "scale.x", TargetChannelRole::ScaleX, ChannelFamily::Transform},
    {NodeType::TextBox, "scale.y", TargetChannelRole::ScaleY, ChannelFamily::Transform},
    {NodeType::TextBox, "anchor.x", TargetChannelRole::AnchorX, ChannelFamily::Transform},
    {NodeType::TextBox, "anchor.y", TargetChannelRole::AnchorY, ChannelFamily::Transform},
    {NodeType::TextBox, "skew", TargetChannelRole::Skew, ChannelFamily::Transform},
    {NodeType::TextBox, "skewAxis", TargetChannelRole::SkewAxis, ChannelFamily::Transform},

    // Painter & ColorResource channels
    {NodeType::Fill, "color", TargetChannelRole::FillColor, ChannelFamily::Paint},
    {NodeType::Fill, "alpha", TargetChannelRole::FillAlpha, ChannelFamily::Paint},
    {NodeType::Stroke, "color", TargetChannelRole::StrokeColor, ChannelFamily::Paint},
    {NodeType::Stroke, "alpha", TargetChannelRole::StrokeAlpha, ChannelFamily::Paint},
    {NodeType::Stroke, "width", TargetChannelRole::StrokeWidth, ChannelFamily::Paint},
    {NodeType::Stroke, "dashOffset", TargetChannelRole::StrokeDashOffset, ChannelFamily::Paint},
    {NodeType::Stroke, "miterLimit", TargetChannelRole::StrokeMiterLimit, ChannelFamily::Paint},
    {NodeType::SolidColor, "color", TargetChannelRole::SolidColorValue, ChannelFamily::Paint},

    // LayerFilter channels
    {NodeType::BlurFilter, "blurX", TargetChannelRole::FilterBlurX, ChannelFamily::Filter},
    {NodeType::BlurFilter, "blurY", TargetChannelRole::FilterBlurY, ChannelFamily::Filter},
    {NodeType::DropShadowFilter, "blurX", TargetChannelRole::FilterBlurX, ChannelFamily::Filter},
    {NodeType::DropShadowFilter, "blurY", TargetChannelRole::FilterBlurY, ChannelFamily::Filter},
    {NodeType::DropShadowFilter, "offsetX", TargetChannelRole::FilterOffsetX,
     ChannelFamily::Filter},
    {NodeType::DropShadowFilter, "offsetY", TargetChannelRole::FilterOffsetY,
     ChannelFamily::Filter},
    {NodeType::DropShadowFilter, "color", TargetChannelRole::FilterColor, ChannelFamily::Filter},
    {NodeType::InnerShadowFilter, "color", TargetChannelRole::FilterFloodColor,
     ChannelFamily::Filter},
    {NodeType::BlendFilter, "color", TargetChannelRole::FilterFloodColor, ChannelFamily::Filter},
};

bool IsPoseComponentRole(TargetChannelRole role) {
  switch (role) {
    case TargetChannelRole::LayerX:
    case TargetChannelRole::LayerY:
    case TargetChannelRole::GroupPosX:
    case TargetChannelRole::GroupPosY:
    case TargetChannelRole::Rotation:
    case TargetChannelRole::ScaleX:
    case TargetChannelRole::ScaleY:
    case TargetChannelRole::AnchorX:
    case TargetChannelRole::AnchorY:
    case TargetChannelRole::Skew:
    case TargetChannelRole::SkewAxis:
    case TargetChannelRole::LayerSkewX:
    case TargetChannelRole::LayerSkewY:
    case TargetChannelRole::AnchorZ:
    case TargetChannelRole::LayerRotationX:
    case TargetChannelRole::LayerRotationY:
    case TargetChannelRole::LayerZ:
    case TargetChannelRole::LayerPerspective:
      return true;
    default:
      return false;
  }
}

bool IsRepeaterRole(TargetChannelRole role) {
  switch (role) {
    case TargetChannelRole::RepeaterCopies:
    case TargetChannelRole::RepeaterRotation:
    case TargetChannelRole::RepeaterStartAlpha:
    case TargetChannelRole::RepeaterEndAlpha:
    case TargetChannelRole::RepeaterOffset:
    case TargetChannelRole::RepeaterPositionX:
    case TargetChannelRole::RepeaterPositionY:
    case TargetChannelRole::RepeaterScaleX:
    case TargetChannelRole::RepeaterScaleY:
    case TargetChannelRole::RepeaterAnchorX:
    case TargetChannelRole::RepeaterAnchorY:
      return true;
    default:
      return false;
  }
}

bool ParsePathPointChannel(const std::string& channelName, size_t& outIndex, bool& outIsX) {
  if (channelName.rfind("point", 0) != 0) {
    return false;
  }
  size_t dotPos = channelName.find('.', 5);
  if (dotPos == std::string::npos || dotPos == 5) {
    return false;
  }
  std::string idxStr = channelName.substr(5, dotPos - 5);
  for (char c : idxStr) {
    if (c < '0' || c > '9') {
      return false;
    }
  }
  std::string axis = channelName.substr(dotPos + 1);
  if (axis == "x") {
    outIsX = true;
  } else if (axis == "y") {
    outIsX = false;
  } else {
    return false;
  }
  outIndex = static_cast<size_t>(std::strtoul(idxStr.c_str(), nullptr, 10));
  return true;
}

const ChannelBindingRule* LookupChannelBinding(NodeType nodeType, const std::string& channelName) {
  for (const auto& rule : CHANNEL_BINDING_TABLE) {
    if (rule.nodeType == nodeType && channelName == rule.channelName) {
      return &rule;
    }
  }
  return nullptr;
}

TargetChannelRole LookupChannelRole(NodeType nodeType, const std::string& channelName) {
  const ChannelBindingRule* rule = LookupChannelBinding(nodeType, channelName);
  return rule != nullptr ? rule->role : TargetChannelRole::Unknown;
}

const ChannelBindingRule* ChannelBindingRules(size_t* count) {
  if (count != nullptr) {
    *count = sizeof(CHANNEL_BINDING_TABLE) / sizeof(CHANNEL_BINDING_TABLE[0]);
  }
  return CHANNEL_BINDING_TABLE;
}

}  // namespace html_animation
}  // namespace pagx
