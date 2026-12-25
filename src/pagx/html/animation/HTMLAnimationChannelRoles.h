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

#pragma once

#include <cstddef>
#include <string>
#include "pagx/nodes/Node.h"

namespace pagx {
namespace html_animation {

enum class TargetChannelRole {
  Unknown = 0,
  Opacity,
  LayerX,
  LayerY,
  LayerMatrix,
  LayerVisibility,
  GeometryWidth,
  RectangleRoundness,
  RectangleTopLeftRadius,
  RectangleTopRightRadius,
  RectangleBottomRightRadius,
  RectangleBottomLeftRadius,
  TrimEnd,
  TrimStart,
  // A Repeater channel fans out to its copies: each copy recomposes the per-copy matrix per frame.
  RepeaterRotation,
  RepeaterCopies,
  RepeaterStartAlpha,
  RepeaterEndAlpha,
  RepeaterOffset,
  RepeaterPositionX,
  RepeaterPositionY,
  RepeaterScaleX,
  RepeaterScaleY,
  RepeaterAnchorX,
  RepeaterAnchorY,
  // Text.x / Text.y are layout channels: they move the text anchor, not a transform.
  TextAnchorX,
  TextAnchorY,
  // RangeSelector range channels fan out to the glyphs of the TextModifier that owns the selector.
  RangeSelectorStart,
  RangeSelectorEnd,
  RangeSelectorOffset,
  GroupPosX,
  GroupPosY,
  Rotation,
  ScaleX,
  ScaleY,
  AnchorX,
  AnchorY,
  Skew,
  SkewAxis,
  FillColor,
  FillAlpha,
  StrokeColor,
  StrokeAlpha,
  StrokeWidth,
  StrokeDashOffset,
  StrokeMiterLimit,
  SolidColorValue,
  FilterBlurX,
  FilterBlurY,
  FilterOffsetX,
  FilterOffsetY,
  FilterColor,
  // Colour of the <feFlood> inside an SVG filter pipeline (inner shadow, blend).
  FilterFloodColor,
  // Polystar outline channels: every one of them changes the path, so the frame rebuilds it.
  PolystarPointCount,
  PolystarOuterRadius,
  PolystarInnerRadius,
  PolystarOuterRoundness,
  PolystarInnerRoundness,
  PolystarRotation,
  PolystarPositionX,
  PolystarPositionY,
  // Rectangle / Ellipse geometry: the shape is a box, so these map onto CSS box properties.
  GeometryHeight,
  GeometryPosX,
  GeometryPosY,
  // TrimPath offset shifts the visible run along the path (degrees, 360 = one full lap).
  TrimOffset,
  // Gradient geometry: the attributes are not CSS properties, so the frame transforms the gradient
  // element instead (Chromium maps CSS `transform` onto gradientTransform).
  GradientStartX,
  GradientStartY,
  GradientEndX,
  GradientEndY,
  GradientCenterX,
  GradientCenterY,
  GradientRadius,
  // Colour of a gradient's <stop>: `stop-color` is a CSS property on that element.
  StopColor,
  // A synthetic bold is drawn by stroking the glyph outline, so the animated form is a stroke width
  // step rather than a font weight (measured: `font-weight: bold` renders identically to regular in
  // this pipeline). The width scales with the font size, not the family.
  TextFauxBold,
  // Synthetic italic shears the glyphs around the baseline; fontFamily / fontStyle swap the face
  // outright (a hold key, so they land as a step).
  TextFauxItalic,
  TextFontFamily,
  TextFontStyle,
  // TextModifier channels: every glyph the modifier reaches gets its own rule, like a selector.
  ModifierPosX,
  ModifierPosY,
  ModifierRotation,
  ModifierScaleX,
  ModifierScaleY,
  ModifierSkew,
  ModifierSkewAxis,
  ModifierAnchorX,
  ModifierAnchorY,
  ModifierAlpha,
  ModifierFillColor,
  ModifierStrokeColor,
  ModifierStrokeWidth,
  // DropShadowStyle on a box shape: the shadow is its own blurred div, so these are plain CSS.
  ShadowOffsetX,
  ShadowOffsetY,
  ShadowColor,
  ShadowSpread,
  // RangeSelector falloff shaping (triangle curve handles and the overall weight).
  RangeEaseIn,
  RangeEaseOut,
  RangeWeight,
  // `mix-blend-mode` is discrete, so its keys step instead of interpolating.
  LayerBlendMode,
  // Layer skew.x / skew.y are the CSS skew angles already, unlike the Group single-axis skew.
  LayerSkewX,
  LayerSkewY,
  RoundCornerRadius,
  // Layer 3D channels: no 2D transform function expresses them, so the frame emits a matrix3d.
  AnchorZ,
  LayerRotationX,
  LayerRotationY,
  LayerZ,
  LayerPerspective,
  LayerMatrix3D,
  FontSize,
  LetterSpacing,
  // Not a role: the first value past the last real one, so a test can walk every role without a
  // hand-kept list that would drift from the enum.
  Count,
};

// True for the channel roles that build the layer / group transform list. A `matrix` channel
// replaces that whole list, so the pose components are what a matrix competes with.
bool IsPoseComponentRole(TargetChannelRole role);

// True for the channel roles that drive a Repeater: they are all fanned out over the copies.
bool IsRepeaterRole(TargetChannelRole role);

// The binder that routes a role. Each family owns one `Bind*Channel` helper, and the helper keeps
// the conditions of its own family, so registering a channel decides its route by naming a family
// on its table row instead of adding a case to a dispatch switch.
enum class ChannelFamily {
  Unknown = 0,
  Transform,
  Transform3D,
  Geometry,
  Trim,
  Paint,
  Gradient,
  Filter,
  Text,
  Repeater,
  RangeSelector,
  Modifier,
};

struct ChannelBindingRule {
  NodeType nodeType;
  const char* channelName;
  TargetChannelRole role;
  ChannelFamily family;
};

// Returns the whole rule registered for `nodeType` + `channelName`, or nullptr when the pair is not
// registered. The returned pointer stays valid for the lifetime of the process.
const ChannelBindingRule* LookupChannelBinding(NodeType nodeType, const std::string& channelName);

/**
 * Parses a Path's dynamic point channel name (`point<N>.x` / `point<N>.y`). Those channels are not
 * table rows because the point index is data, so they are matched by shape here and in the binder.
 * Returns false for any other name.
 */
bool ParsePathPointChannel(const std::string& channelName, size_t& outIndex, bool& outIsX);

TargetChannelRole LookupChannelRole(NodeType nodeType, const std::string& channelName);

// The registered rules, for the consistency test that checks every row names a real family and that
// each role is registered exactly once.
const ChannelBindingRule* ChannelBindingRules(size_t* count);

}  // namespace html_animation
}  // namespace pagx
