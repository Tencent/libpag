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

namespace pagx {
namespace html_animation {

// ============================================================================
// Centralized NodeType + Channel Name -> Semantic Role Mapping Table
// ============================================================================
// To support a new PAGX animated property in HTML export:
//   1. Add a semantic role in `TargetChannelRole` (if not already covered).
//   2. Register `{NodeType::..., "channelName", TargetChannelRole::...}` in `CHANNEL_BINDING_TABLE`.
//   3. Handle the role in `BindChannelToBundleSet` and the corresponding `Emit*Css` helper.

constexpr ChannelBindingRule CHANNEL_BINDING_TABLE[] = {
    // Layer channels
    {NodeType::Layer, "alpha", TargetChannelRole::Opacity},
    {NodeType::Layer, "x", TargetChannelRole::LayerX},
    {NodeType::Layer, "y", TargetChannelRole::LayerY},
    {NodeType::Layer, "matrix", TargetChannelRole::LayerMatrix},
    {NodeType::Layer, "visible", TargetChannelRole::LayerVisibility},
    {NodeType::Layer, "blendMode", TargetChannelRole::LayerBlendMode},
    // The Layer spin is "rotation.z" in PAGX; a bare "rotation" never matches a Layer channel.
    {NodeType::Layer, "rotation.z", TargetChannelRole::Rotation},
    {NodeType::Layer, "skew.x", TargetChannelRole::LayerSkewX},
    {NodeType::Layer, "skew.y", TargetChannelRole::LayerSkewY},
    {NodeType::Layer, "rotation.x", TargetChannelRole::LayerRotationX},
    {NodeType::Layer, "rotation.y", TargetChannelRole::LayerRotationY},
    {NodeType::Layer, "z", TargetChannelRole::LayerZ},
    {NodeType::Layer, "perspective", TargetChannelRole::LayerPerspective},
    {NodeType::Layer, "anchor.x", TargetChannelRole::AnchorX},
    {NodeType::Layer, "anchor.y", TargetChannelRole::AnchorY},
    {NodeType::Layer, "anchor.z", TargetChannelRole::AnchorZ},
    {NodeType::Layer, "matrix3D", TargetChannelRole::LayerMatrix3D},
    {NodeType::Layer, "scale.x", TargetChannelRole::ScaleX},
    {NodeType::Layer, "scale.y", TargetChannelRole::ScaleY},

    // Shape geometry channels
    {NodeType::Polystar, "pointCount", TargetChannelRole::PolystarPointCount},
    {NodeType::Polystar, "outerRadius", TargetChannelRole::PolystarOuterRadius},
    {NodeType::Polystar, "innerRadius", TargetChannelRole::PolystarInnerRadius},
    {NodeType::Polystar, "outerRoundness", TargetChannelRole::PolystarOuterRoundness},
    {NodeType::Polystar, "innerRoundness", TargetChannelRole::PolystarInnerRoundness},
    {NodeType::Polystar, "rotation", TargetChannelRole::PolystarRotation},
    {NodeType::Polystar, "position.x", TargetChannelRole::PolystarPositionX},
    {NodeType::Polystar, "position.y", TargetChannelRole::PolystarPositionY},
    {NodeType::Rectangle, "size.width", TargetChannelRole::GeometryWidth},
    {NodeType::Rectangle, "size.height", TargetChannelRole::GeometryHeight},
    {NodeType::Rectangle, "position.x", TargetChannelRole::GeometryPosX},
    {NodeType::Rectangle, "position.y", TargetChannelRole::GeometryPosY},
    {NodeType::Ellipse, "size.height", TargetChannelRole::GeometryHeight},
    {NodeType::Ellipse, "position.x", TargetChannelRole::GeometryPosX},
    {NodeType::Ellipse, "position.y", TargetChannelRole::GeometryPosY},
    {NodeType::Rectangle, "roundness", TargetChannelRole::RectangleRoundness},
    {NodeType::Ellipse, "size.width", TargetChannelRole::GeometryWidth},
    {NodeType::TrimPath, "end", TargetChannelRole::TrimEnd},
    {NodeType::TrimPath, "start", TargetChannelRole::TrimStart},
    {NodeType::TrimPath, "offset", TargetChannelRole::TrimOffset},
    {NodeType::LinearGradient, "startPoint.x", TargetChannelRole::GradientStartX},
    {NodeType::LinearGradient, "startPoint.y", TargetChannelRole::GradientStartY},
    {NodeType::LinearGradient, "endPoint.x", TargetChannelRole::GradientEndX},
    {NodeType::LinearGradient, "endPoint.y", TargetChannelRole::GradientEndY},
    {NodeType::RadialGradient, "center.x", TargetChannelRole::GradientCenterX},
    {NodeType::RadialGradient, "center.y", TargetChannelRole::GradientCenterY},
    {NodeType::RadialGradient, "radius", TargetChannelRole::GradientRadius},
    {NodeType::ColorStop, "color", TargetChannelRole::StopColor},
    {NodeType::TextModifier, "position.x", TargetChannelRole::ModifierPosX},
    {NodeType::TextModifier, "position.y", TargetChannelRole::ModifierPosY},
    {NodeType::TextModifier, "rotation", TargetChannelRole::ModifierRotation},
    {NodeType::TextModifier, "scale.x", TargetChannelRole::ModifierScaleX},
    {NodeType::TextModifier, "scale.y", TargetChannelRole::ModifierScaleY},
    {NodeType::TextModifier, "skew", TargetChannelRole::ModifierSkew},
    {NodeType::TextModifier, "skewAxis", TargetChannelRole::ModifierSkewAxis},
    {NodeType::TextModifier, "anchor.x", TargetChannelRole::ModifierAnchorX},
    {NodeType::TextModifier, "anchor.y", TargetChannelRole::ModifierAnchorY},
    {NodeType::TextModifier, "alpha", TargetChannelRole::ModifierAlpha},
    {NodeType::TextModifier, "fillColor", TargetChannelRole::ModifierFillColor},
    {NodeType::TextModifier, "strokeColor", TargetChannelRole::ModifierStrokeColor},
    {NodeType::TextModifier, "strokeWidth", TargetChannelRole::ModifierStrokeWidth},
    {NodeType::DropShadowStyle, "offsetX", TargetChannelRole::ShadowOffsetX},
    {NodeType::DropShadowStyle, "offsetY", TargetChannelRole::ShadowOffsetY},
    {NodeType::DropShadowStyle, "color", TargetChannelRole::ShadowColor},
    {NodeType::DropShadowStyle, "spread", TargetChannelRole::ShadowSpread},
    {NodeType::InnerShadowStyle, "color", TargetChannelRole::FilterFloodColor},
    {NodeType::Repeater, "rotation", TargetChannelRole::RepeaterRotation},
    {NodeType::Repeater, "copies", TargetChannelRole::RepeaterCopies},
    {NodeType::Repeater, "startAlpha", TargetChannelRole::RepeaterStartAlpha},
    {NodeType::Repeater, "position.x", TargetChannelRole::RepeaterPositionX},
    {NodeType::Repeater, "position.y", TargetChannelRole::RepeaterPositionY},
    {NodeType::Repeater, "scale.x", TargetChannelRole::RepeaterScaleX},
    {NodeType::Repeater, "scale.y", TargetChannelRole::RepeaterScaleY},
    {NodeType::Repeater, "anchor.x", TargetChannelRole::RepeaterAnchorX},
    {NodeType::Repeater, "anchor.y", TargetChannelRole::RepeaterAnchorY},
    {NodeType::Repeater, "endAlpha", TargetChannelRole::RepeaterEndAlpha},
    {NodeType::Repeater, "offset", TargetChannelRole::RepeaterOffset},
    {NodeType::RangeSelector, "start", TargetChannelRole::RangeSelectorStart},
    {NodeType::RangeSelector, "end", TargetChannelRole::RangeSelectorEnd},
    {NodeType::RangeSelector, "offset", TargetChannelRole::RangeSelectorOffset},
    {NodeType::RangeSelector, "easeIn", TargetChannelRole::RangeEaseIn},
    {NodeType::RangeSelector, "easeOut", TargetChannelRole::RangeEaseOut},
    {NodeType::RangeSelector, "weight", TargetChannelRole::RangeWeight},
    {NodeType::RoundCorner, "radius", TargetChannelRole::RoundCornerRadius},

    // Group & TextBox channels
    {NodeType::Group, "alpha", TargetChannelRole::Opacity},
    {NodeType::Group, "position.x", TargetChannelRole::GroupPosX},
    {NodeType::Group, "position.y", TargetChannelRole::GroupPosY},
    {NodeType::Group, "rotation", TargetChannelRole::Rotation},
    {NodeType::Group, "scale.x", TargetChannelRole::ScaleX},
    {NodeType::Group, "scale.y", TargetChannelRole::ScaleY},
    {NodeType::Group, "anchor.x", TargetChannelRole::AnchorX},
    {NodeType::Group, "anchor.y", TargetChannelRole::AnchorY},
    {NodeType::Group, "skew", TargetChannelRole::Skew},
    {NodeType::Group, "skewAxis", TargetChannelRole::SkewAxis},
    {NodeType::Text, "fontSize", TargetChannelRole::FontSize},
    {NodeType::Text, "letterSpacing", TargetChannelRole::LetterSpacing},
    {NodeType::Text, "x", TargetChannelRole::TextAnchorX},
    {NodeType::Text, "y", TargetChannelRole::TextAnchorY},
    {NodeType::Text, "fauxBold", TargetChannelRole::TextFauxBold},
    {NodeType::Text, "fauxItalic", TargetChannelRole::TextFauxItalic},
    {NodeType::Text, "fontFamily", TargetChannelRole::TextFontFamily},
    {NodeType::Text, "fontStyle", TargetChannelRole::TextFontStyle},
    {NodeType::TextBox, "alpha", TargetChannelRole::Opacity},
    {NodeType::TextBox, "position.x", TargetChannelRole::GroupPosX},
    {NodeType::TextBox, "position.y", TargetChannelRole::GroupPosY},
    {NodeType::TextBox, "rotation", TargetChannelRole::Rotation},
    {NodeType::TextBox, "scale.x", TargetChannelRole::ScaleX},
    {NodeType::TextBox, "scale.y", TargetChannelRole::ScaleY},
    {NodeType::TextBox, "anchor.x", TargetChannelRole::AnchorX},
    {NodeType::TextBox, "anchor.y", TargetChannelRole::AnchorY},
    {NodeType::TextBox, "skew", TargetChannelRole::Skew},
    {NodeType::TextBox, "skewAxis", TargetChannelRole::SkewAxis},

    // Painter & ColorResource channels
    {NodeType::Fill, "color", TargetChannelRole::FillColor},
    {NodeType::Fill, "alpha", TargetChannelRole::FillAlpha},
    {NodeType::Stroke, "color", TargetChannelRole::StrokeColor},
    {NodeType::Stroke, "alpha", TargetChannelRole::StrokeAlpha},
    {NodeType::Stroke, "width", TargetChannelRole::StrokeWidth},
    {NodeType::Stroke, "dashOffset", TargetChannelRole::StrokeDashOffset},
    {NodeType::Stroke, "miterLimit", TargetChannelRole::StrokeMiterLimit},
    {NodeType::SolidColor, "color", TargetChannelRole::SolidColorValue},

    // LayerFilter channels
    {NodeType::BlurFilter, "blurX", TargetChannelRole::FilterBlurX},
    {NodeType::BlurFilter, "blurY", TargetChannelRole::FilterBlurY},
    {NodeType::DropShadowFilter, "blurX", TargetChannelRole::FilterBlurX},
    {NodeType::DropShadowFilter, "blurY", TargetChannelRole::FilterBlurY},
    {NodeType::DropShadowFilter, "offsetX", TargetChannelRole::FilterOffsetX},
    {NodeType::DropShadowFilter, "offsetY", TargetChannelRole::FilterOffsetY},
    {NodeType::DropShadowFilter, "color", TargetChannelRole::FilterColor},
    {NodeType::InnerShadowFilter, "color", TargetChannelRole::FilterFloodColor},
    {NodeType::BlendFilter, "color", TargetChannelRole::FilterFloodColor},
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

TargetChannelRole LookupChannelRole(NodeType nodeType, const std::string& channelName) {
  for (const auto& rule : CHANNEL_BINDING_TABLE) {
    if (rule.nodeType == nodeType && channelName == rule.channelName) {
      return rule.role;
    }
  }
  return TargetChannelRole::Unknown;
}

}  // namespace html_animation
}  // namespace pagx
