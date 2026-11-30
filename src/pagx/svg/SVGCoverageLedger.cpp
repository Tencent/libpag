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

#include "pagx/svg/SVGCoverageLedger.h"
#include <algorithm>
#include <string>
#include <unordered_map>
#include "pagx/PAGXChannelTable.h"

namespace pagx {

namespace {

constexpr auto S = SVGChannelStatus::Supported;
constexpr auto P = SVGChannelStatus::Planned;

std::vector<SVGChannelEntry> BuildLedger() {
  std::vector<SVGChannelEntry> entries = {};

  // Layer
  entries.push_back({NodeType::Layer, "visible", S, "animate visibility discrete"});
  entries.push_back({NodeType::Layer, "alpha", S, "animate opacity on the wrapping g"});
  entries.push_back({NodeType::Layer, "blendMode", S, "discrete mix-blend-mode style switch"});
  entries.push_back({NodeType::Layer, "x", S, "sampled into the layer matrix"});
  entries.push_back({NodeType::Layer, "y", S, "sampled into the layer matrix"});
  entries.push_back(
      {NodeType::Layer, "z", S, "generated when the complete pose has affine projection"});
  entries.push_back(
      {NodeType::Layer, "rotation.x", S, "generated with a full-time affine projection proof"});
  entries.push_back(
      {NodeType::Layer, "rotation.y", S, "generated with a full-time affine projection proof"});
  entries.push_back({NodeType::Layer, "rotation.z", S, "sampled into the layer matrix"});
  entries.push_back({NodeType::Layer, "scale.x", S, "sampled into the layer matrix"});
  entries.push_back({NodeType::Layer, "scale.y", S, "sampled into the layer matrix"});
  entries.push_back(
      {NodeType::Layer, "scale.z", S, "generated with a full-time affine projection proof"});
  entries.push_back({NodeType::Layer, "skew.x", S, "sampled into the layer matrix"});
  entries.push_back({NodeType::Layer, "skew.y", S, "sampled into the layer matrix"});
  entries.push_back({NodeType::Layer, "perspective", S,
                     "generated only for a provable plane-constant homogeneous divisor"});
  entries.push_back({NodeType::Layer, "matrix", S, "decomposed into four animateTransform tracks"});
  entries.push_back(
      {NodeType::Layer, "matrix3D", S, "generated with a complete affine projection certificate"});
  entries.push_back({NodeType::Layer, "anchor.x", S, "sampled into the layer matrix"});
  entries.push_back({NodeType::Layer, "anchor.y", S, "sampled into the layer matrix"});
  entries.push_back(
      {NodeType::Layer, "anchor.z", S, "generated with a full-time affine projection proof"});

  // Group / TextBox share the same animation contract.
  for (auto type : {NodeType::Group, NodeType::TextBox}) {
    entries.push_back({type, "anchor.x", S, "pushed down to descendant elements"});
    entries.push_back({type, "anchor.y", S, "pushed down to descendant elements"});
    entries.push_back({type, "position.x", S, "pushed down to descendant elements"});
    entries.push_back({type, "position.y", S, "pushed down to descendant elements"});
    entries.push_back({type, "rotation", S, "pushed down to descendant elements"});
    entries.push_back({type, "scale.x", S, "pushed down to descendant elements"});
    entries.push_back({type, "scale.y", S, "pushed down to descendant elements"});
    entries.push_back({type, "skew", S, "pushed down to descendant elements"});
    entries.push_back({type, "skewAxis", S, "pushed down to descendant elements"});
    entries.push_back({type, "alpha", S, "pushed down as fill/stroke-opacity"});
  }

  // Rectangle
  entries.push_back({NodeType::Rectangle, "position.x", S, "animate x on the rect"});
  entries.push_back({NodeType::Rectangle, "position.y", S, "animate y on the rect"});
  entries.push_back({NodeType::Rectangle, "size.width", S, "animate width on the rect"});
  entries.push_back({NodeType::Rectangle, "size.height", S, "animate height on the rect"});
  entries.push_back({NodeType::Rectangle, "roundness", S, "animate rx and ry"});

  // Ellipse
  entries.push_back({NodeType::Ellipse, "position.x", S, "animate cx"});
  entries.push_back({NodeType::Ellipse, "position.y", S, "animate cy"});
  entries.push_back({NodeType::Ellipse, "size.width", S, "animate r or rx"});
  entries.push_back({NodeType::Ellipse, "size.height", S, "animate r or ry"});

  // Polystar
  entries.push_back({NodeType::Polystar, "position.x", S, "d track with recomputed placement"});
  entries.push_back({NodeType::Polystar, "position.y", S, "d track with recomputed placement"});
  entries.push_back({NodeType::Polystar, "pointCount", S, "discrete d track, topology change"});
  entries.push_back({NodeType::Polystar, "outerRadius", S, "d track, fixed topology"});
  entries.push_back({NodeType::Polystar, "innerRadius", S, "d track, fixed topology"});
  entries.push_back({NodeType::Polystar, "rotation", S, "d track, fixed topology"});
  entries.push_back(
      {NodeType::Polystar, "outerRoundness", S, "d track on the baked path, fixed topology"});
  entries.push_back(
      {NodeType::Polystar, "innerRoundness", S, "d track on the baked path, fixed topology"});

  // Text
  entries.push_back({NodeType::Text, "text", S, "prepared text variant dictionary"});
  entries.push_back({NodeType::Text, "x", S, "wrapping g translate, no reshape"});
  entries.push_back({NodeType::Text, "y", S, "wrapping g translate, no reshape"});
  entries.push_back({NodeType::Text, "fontFamily", S, "prepared text variant dictionary"});
  entries.push_back({NodeType::Text, "fontStyle", S, "prepared text variant dictionary"});
  entries.push_back({NodeType::Text, "fontSize", S, "prepared glyph placement with font scale"});
  entries.push_back({NodeType::Text, "letterSpacing", S, "prepared glyph placement track"});
  entries.push_back({NodeType::Text, "fauxBold", S, "prepared text variant dictionary"});
  entries.push_back({NodeType::Text, "fauxItalic", S, "prepared text variant dictionary"});

  // Fill / Stroke
  entries.push_back({NodeType::Fill, "color", S, "animate fill and fill-opacity (solid only)"});
  entries.push_back({NodeType::Fill, "alpha", S, "animate fill-opacity"});
  entries.push_back({NodeType::Stroke, "color", S, "animate stroke and stroke-opacity"});
  entries.push_back({NodeType::Stroke, "width", S, "animate stroke-width"});
  entries.push_back({NodeType::Stroke, "alpha", S, "animate stroke-opacity"});
  entries.push_back({NodeType::Stroke, "miterLimit", S, "animate stroke-miterlimit"});
  entries.push_back({NodeType::Stroke, "dashOffset", S, "animate stroke-dashoffset"});

  // Path modifiers
  entries.push_back({NodeType::TrimPath, "start", S, "baked into the sibling shape d track"});
  entries.push_back({NodeType::TrimPath, "end", S, "baked into the sibling shape d track"});
  entries.push_back({NodeType::TrimPath, "offset", S, "baked into the sibling shape d track"});
  entries.push_back({NodeType::RoundCorner, "radius", S, "baked into the sibling shape d track"});
  entries.push_back(
      {NodeType::Repeater, "copies", S, "pre-built copies with per-copy opacity steps"});
  entries.push_back({NodeType::Repeater, "offset", S, "per-copy transform and alpha ramp"});
  entries.push_back({NodeType::Repeater, "anchor.x", S, "per-copy transform"});
  entries.push_back({NodeType::Repeater, "anchor.y", S, "per-copy transform"});
  entries.push_back({NodeType::Repeater, "position.x", S, "per-copy transform"});
  entries.push_back({NodeType::Repeater, "position.y", S, "per-copy transform"});
  entries.push_back({NodeType::Repeater, "rotation", S, "per-copy transform"});
  entries.push_back({NodeType::Repeater, "scale.x", S, "per-copy transform"});
  entries.push_back({NodeType::Repeater, "scale.y", S, "per-copy transform"});
  entries.push_back({NodeType::Repeater, "startAlpha", S, "per-copy alpha ramp"});
  entries.push_back({NodeType::Repeater, "endAlpha", S, "per-copy alpha ramp"});

  // Text modifiers
  entries.push_back({NodeType::TextModifier, "anchor.x", S, "prepared glyph transform track"});
  entries.push_back({NodeType::TextModifier, "anchor.y", S, "prepared glyph transform track"});
  entries.push_back({NodeType::TextModifier, "position.x", S, "prepared glyph transform track"});
  entries.push_back({NodeType::TextModifier, "position.y", S, "prepared glyph transform track"});
  entries.push_back({NodeType::TextModifier, "rotation", S, "prepared glyph transform track"});
  entries.push_back({NodeType::TextModifier, "scale.x", S, "prepared glyph transform track"});
  entries.push_back({NodeType::TextModifier, "scale.y", S, "prepared glyph transform track"});
  entries.push_back({NodeType::TextModifier, "skew", S, "prepared glyph transform track"});
  entries.push_back({NodeType::TextModifier, "skewAxis", S, "prepared glyph transform track"});
  entries.push_back({NodeType::TextModifier, "alpha", S, "relative prepared glyph opacity track"});
  entries.push_back({NodeType::TextModifier, "fillColor", S, "prepared solid fill color track"});
  entries.push_back(
      {NodeType::TextModifier, "strokeColor", S, "prepared solid stroke color track"});
  entries.push_back({NodeType::TextModifier, "strokeWidth", S, "prepared stroke width track"});
  entries.push_back({NodeType::RangeSelector, "start", S, "prepared glyph factor sampling"});
  entries.push_back({NodeType::RangeSelector, "end", S, "prepared glyph factor sampling"});
  entries.push_back({NodeType::RangeSelector, "offset", S, "prepared glyph factor sampling"});
  entries.push_back({NodeType::RangeSelector, "easeIn", S, "prepared glyph factor sampling"});
  entries.push_back({NodeType::RangeSelector, "easeOut", S, "prepared glyph factor sampling"});
  entries.push_back({NodeType::RangeSelector, "weight", S, "prepared glyph factor sampling"});

  // Color sources
  entries.push_back(
      {NodeType::SolidColor, "color", S, "shared source drives every Fill/Stroke consumer"});
  entries.push_back({NodeType::LinearGradient, "startPoint.x", S, "animate x1"});
  entries.push_back({NodeType::LinearGradient, "startPoint.y", S, "animate y1"});
  entries.push_back({NodeType::LinearGradient, "endPoint.x", S, "animate x2"});
  entries.push_back({NodeType::LinearGradient, "endPoint.y", S, "animate y2"});
  entries.push_back({NodeType::RadialGradient, "center.x", S, "animate cx"});
  entries.push_back({NodeType::RadialGradient, "center.y", S, "animate cy"});
  entries.push_back({NodeType::RadialGradient, "radius", S, "animate r, negative samples clamped"});
  entries.push_back({NodeType::ConicGradient, "center.x", P,
                     "requires a finite-scene bake; degenerate constants stay native"});
  entries.push_back({NodeType::ConicGradient, "center.y", P,
                     "requires a finite-scene bake; degenerate constants stay native"});
  entries.push_back({NodeType::ConicGradient, "startAngle", P,
                     "requires a finite-scene bake; degenerate constants stay native"});
  entries.push_back({NodeType::ConicGradient, "endAngle", P,
                     "requires a finite-scene bake; degenerate constants stay native"});
  entries.push_back({NodeType::DiamondGradient, "center.x", P,
                     "requires a finite-scene bake; degenerate constants stay native"});
  entries.push_back({NodeType::DiamondGradient, "center.y", P,
                     "requires a finite-scene bake; degenerate constants stay native"});
  entries.push_back({NodeType::DiamondGradient, "radius", P,
                     "requires a finite-scene bake; degenerate constants stay native"});
  entries.push_back(
      {NodeType::ColorStop, "offset", S, "animate stop offset in linear/radial defs"});
  entries.push_back({NodeType::ColorStop, "color", S,
                     "stop-color/stop-opacity in linear/radial; conic/diamond "
                     "consumers are rejected"});

  // Layer styles
  entries.push_back({NodeType::DropShadowStyle, "offsetX", S, "animate feOffset dx"});
  entries.push_back({NodeType::DropShadowStyle, "offsetY", S, "animate feOffset dy"});
  entries.push_back({NodeType::DropShadowStyle, "blurX", S, "animate feGaussianBlur stdDeviation"});
  entries.push_back({NodeType::DropShadowStyle, "blurY", S, "animate feGaussianBlur stdDeviation"});
  entries.push_back({NodeType::DropShadowStyle, "spread", S, "animate feMorphology radius"});
  entries.push_back({NodeType::DropShadowStyle, "color", S, "animate feColorMatrix values"});
  entries.push_back({NodeType::DropShadowStyle, "showBehindLayer", S, "discrete filter variant"});
  entries.push_back({NodeType::InnerShadowStyle, "offsetX", S, "animate feOffset dx"});
  entries.push_back({NodeType::InnerShadowStyle, "offsetY", S, "animate feOffset dy"});
  entries.push_back(
      {NodeType::InnerShadowStyle, "blurX", S, "animate feGaussianBlur stdDeviation"});
  entries.push_back(
      {NodeType::InnerShadowStyle, "blurY", S, "animate feGaussianBlur stdDeviation"});
  entries.push_back({NodeType::InnerShadowStyle, "spread", S, "animate feMorphology radius"});
  entries.push_back({NodeType::InnerShadowStyle, "color", S, "animate feColorMatrix values"});
  entries.push_back(
      {NodeType::BackgroundBlurStyle, "blurX", P, "requires a finite-scene backdrop bake"});
  entries.push_back(
      {NodeType::BackgroundBlurStyle, "blurY", P, "requires a finite-scene backdrop bake"});
  entries.push_back(
      {NodeType::GlassStyle, "refraction", P, "requires a finite-scene background bake"});
  entries.push_back({NodeType::GlassStyle, "depth", P, "requires a finite-scene background bake"});
  entries.push_back({NodeType::GlassStyle, "frost", P, "requires a finite-scene background bake"});
  entries.push_back(
      {NodeType::GlassStyle, "dispersion", P, "requires a finite-scene background bake"});
  entries.push_back({NodeType::GlassStyle, "splay", P, "requires a finite-scene background bake"});
  entries.push_back(
      {NodeType::GlassStyle, "lightAngle", P, "requires a finite-scene background bake"});
  entries.push_back(
      {NodeType::GlassStyle, "lightIntensity", P, "requires a finite-scene background bake"});
  entries.push_back({NodeType::NoiseStyle, "size", P, "active noise requires a finite-scene bake"});
  entries.push_back(
      {NodeType::NoiseStyle, "density", P, "active noise requires a finite-scene bake"});
  entries.push_back({NodeType::NoiseStyle, "seed", P, "active noise requires a finite-scene bake"});
  entries.push_back(
      {NodeType::NoiseStyle, "color", P, "active noise requires a finite-scene bake"});
  entries.push_back(
      {NodeType::NoiseStyle, "firstColor", P, "active noise requires a finite-scene bake"});
  entries.push_back(
      {NodeType::NoiseStyle, "secondColor", P, "active noise requires a finite-scene bake"});
  entries.push_back(
      {NodeType::NoiseStyle, "opacity", P, "per-mode compositing requires a finite-scene bake"});

  // Layer filters
  entries.push_back({NodeType::BlurFilter, "blurX", S, "animate feGaussianBlur stdDeviation"});
  entries.push_back({NodeType::BlurFilter, "blurY", S, "animate feGaussianBlur stdDeviation"});
  entries.push_back({NodeType::DropShadowFilter, "offsetX", S, "animate feOffset dx"});
  entries.push_back({NodeType::DropShadowFilter, "offsetY", S, "animate feOffset dy"});
  entries.push_back(
      {NodeType::DropShadowFilter, "blurX", S, "animate feGaussianBlur stdDeviation"});
  entries.push_back(
      {NodeType::DropShadowFilter, "blurY", S, "animate feGaussianBlur stdDeviation"});
  entries.push_back({NodeType::DropShadowFilter, "color", S, "animate feColorMatrix values"});
  entries.push_back({NodeType::DropShadowFilter, "shadowOnly", S, "discrete filter variant"});
  entries.push_back({NodeType::InnerShadowFilter, "offsetX", S, "animate feOffset dx"});
  entries.push_back({NodeType::InnerShadowFilter, "offsetY", S, "animate feOffset dy"});
  entries.push_back(
      {NodeType::InnerShadowFilter, "blurX", S, "animate feGaussianBlur stdDeviation"});
  entries.push_back(
      {NodeType::InnerShadowFilter, "blurY", S, "animate feGaussianBlur stdDeviation"});
  entries.push_back({NodeType::InnerShadowFilter, "color", S, "animate feColorMatrix values"});
  entries.push_back({NodeType::InnerShadowFilter, "shadowOnly", S, "discrete filter variant"});
  entries.push_back({NodeType::BlendFilter, "color", S, "animate feFlood flood-color"});
  entries.push_back(
      {NodeType::NoiseFilter, "size", P, "active noise requires a finite-scene bake"});
  entries.push_back(
      {NodeType::NoiseFilter, "density", P, "active noise requires a finite-scene bake"});
  entries.push_back(
      {NodeType::NoiseFilter, "seed", P, "active noise requires a finite-scene bake"});
  entries.push_back(
      {NodeType::NoiseFilter, "color", P, "active noise requires a finite-scene bake"});
  entries.push_back(
      {NodeType::NoiseFilter, "firstColor", P, "active noise requires a finite-scene bake"});
  entries.push_back(
      {NodeType::NoiseFilter, "secondColor", P, "active noise requires a finite-scene bake"});
  entries.push_back(
      {NodeType::NoiseFilter, "opacity", P, "per-mode compositing requires a finite-scene bake"});

  return entries;
}

std::string LedgerKey(NodeType type, const std::string& channel) {
  return std::to_string(static_cast<int>(type)) + "/" + channel;
}

struct LedgerIndex {
  std::unordered_map<std::string, const SVGChannelEntry*> map = {};

  LedgerIndex() {
    for (const auto& entry : SVGChannelLedger()) {
      map[LedgerKey(entry.type, entry.channel)] = &entry;
    }
  }
};

const std::unordered_map<std::string, const SVGChannelEntry*>& GetLedgerIndex() {
  static const LedgerIndex index = {};
  return index.map;
}

bool IsLayerPoseChannel(const std::string& channel) {
  return channel == "x" || channel == "y" || channel == "z" || channel == "perspective" ||
         channel == "matrix" || channel == "matrix3D" || channel.rfind("rotation", 0) == 0 ||
         channel.rfind("scale", 0) == 0 || channel.rfind("skew", 0) == 0 ||
         channel.rfind("anchor", 0) == 0;
}

SVGChannelRepresentation RepresentationOf(const SVGChannelEntry& entry) {
  if (entry.status != SVGChannelStatus::Supported) {
    return SVGChannelRepresentation::None;
  }
  std::string channel = entry.channel;
  switch (entry.type) {
    case NodeType::Layer:
      if (channel == "visible") {
        return SVGChannelRepresentation::Visibility;
      }
      if (channel == "alpha") {
        return SVGChannelRepresentation::Opacity;
      }
      if (channel == "blendMode") {
        return SVGChannelRepresentation::Attribute;
      }
      return SVGChannelRepresentation::Transform;
    case NodeType::Group:
    case NodeType::TextBox:
      return channel == "alpha" ? SVGChannelRepresentation::Opacity
                                : SVGChannelRepresentation::Transform;
    case NodeType::Path:
    case NodeType::TrimPath:
    case NodeType::RoundCorner:
    case NodeType::Polystar:
      return SVGChannelRepresentation::SampledData;
    case NodeType::Fill:
    case NodeType::Stroke:
      return channel == "alpha" ? SVGChannelRepresentation::Opacity
                                : SVGChannelRepresentation::Attribute;
    case NodeType::Text:
      return channel == "x" || channel == "y" ? SVGChannelRepresentation::Transform
                                              : SVGChannelRepresentation::SampledData;
    case NodeType::TextModifier:
      return channel == "alpha" ? SVGChannelRepresentation::Attribute
                                : SVGChannelRepresentation::SampledData;
    case NodeType::RangeSelector:
      return SVGChannelRepresentation::SampledData;
    case NodeType::Repeater:
      return SVGChannelRepresentation::SampledData;
    default:
      return SVGChannelRepresentation::Attribute;
  }
}

SVGChannelConsumer ConsumerOf(NodeType type, const std::string& channel) {
  switch (type) {
    case NodeType::Layer:
      return IsLayerPoseChannel(channel) ? SVGChannelConsumer::LayerPose
                                         : SVGChannelConsumer::LayerComposite;
    case NodeType::Group:
    case NodeType::TextBox:
      return channel == "alpha" ? SVGChannelConsumer::Painter : SVGChannelConsumer::GroupPose;
    case NodeType::Path:
    case NodeType::Rectangle:
    case NodeType::Ellipse:
    case NodeType::Polystar:
    case NodeType::TrimPath:
    case NodeType::RoundCorner:
    case NodeType::Repeater:
      return SVGChannelConsumer::Geometry;
    case NodeType::Text:
    case NodeType::TextModifier:
    case NodeType::RangeSelector:
      return SVGChannelConsumer::PreparedText;
    case NodeType::Fill:
    case NodeType::Stroke:
      return SVGChannelConsumer::Painter;
    case NodeType::SolidColor:
      return SVGChannelConsumer::ColorSource;
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient:
      return SVGChannelConsumer::Gradient;
    case NodeType::ColorStop:
      return SVGChannelConsumer::GradientStop;
    case NodeType::ImagePattern:
      return SVGChannelConsumer::ImageDictionary;
    case NodeType::BlurFilter:
    case NodeType::DropShadowFilter:
    case NodeType::InnerShadowFilter:
    case NodeType::BlendFilter:
    case NodeType::NoiseFilter:
    case NodeType::DropShadowStyle:
    case NodeType::InnerShadowStyle:
    case NodeType::NoiseStyle:
    case NodeType::BackgroundBlurStyle:
    case NodeType::GlassStyle:
      return SVGChannelConsumer::Filter;
    default:
      return SVGChannelConsumer::None;
  }
}

void CompleteDescriptor(SVGChannelDescriptor* descriptor) {
  descriptor->consumer = ConsumerOf(descriptor->type, descriptor->channel);
  descriptor->conditions = SVGChannelCondition::SerializedReconstruction;
  if (descriptor->capability == SVGCapabilityClass::Generated) {
    descriptor->conditions = descriptor->conditions | SVGChannelCondition::ContinuousProof;
  }
  descriptor->representations = {descriptor->representation};
  switch (descriptor->consumer) {
    case SVGChannelConsumer::LayerPose:
      descriptor->conditions = descriptor->conditions | SVGChannelCondition::OrderedPose |
                               SVGChannelCondition::AffineProjection;
      break;
    case SVGChannelConsumer::Geometry:
    case SVGChannelConsumer::PreparedText:
      descriptor->conditions = descriptor->conditions | SVGChannelCondition::PreparedGeometry;
      descriptor->representations.push_back(SVGChannelRepresentation::SampledData);
      break;
    case SVGChannelConsumer::Painter:
    case SVGChannelConsumer::ColorSource:
    case SVGChannelConsumer::Gradient:
    case SVGChannelConsumer::GradientStop:
      descriptor->conditions = descriptor->conditions | SVGChannelCondition::PaintSpace;
      break;
    case SVGChannelConsumer::ImageDictionary:
      descriptor->conditions = descriptor->conditions | SVGChannelCondition::FiniteDictionary;
      break;
    default:
      break;
  }
  if (descriptor->type == NodeType::NoiseStyle || descriptor->type == NodeType::NoiseFilter) {
    descriptor->conditions = descriptor->conditions | SVGChannelCondition::FullTimeNoOp;
  }
}

// Channels that need a finite-scene bake, listed explicitly so capability never depends on the
// wording of a note. Adding a Planned row without classifying it here keeps it Unsupported.
bool IsBakeOnlyChannel(NodeType type, const std::string& channel) {
  switch (type) {
    case NodeType::Layer:
      return channel == "z" || channel == "rotation.x" || channel == "rotation.y" ||
             channel == "scale.z" || channel == "perspective" || channel == "matrix3D" ||
             channel == "anchor.z";
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient:
      return true;
    case NodeType::BackgroundBlurStyle:
      return channel == "blurX" || channel == "blurY";
    case NodeType::GlassStyle:
      return true;
    case NodeType::NoiseStyle:
    case NodeType::NoiseFilter:
      return true;
    default:
      return false;
  }
}

SVGCapabilityClass CapabilityOf(const SVGChannelEntry& entry,
                                SVGChannelRepresentation representation) {
  if (entry.status == SVGChannelStatus::NotExpressible) {
    return SVGCapabilityClass::Unsupported;
  }
  if (entry.status == SVGChannelStatus::Planned) {
    return IsBakeOnlyChannel(entry.type, entry.channel) ? SVGCapabilityClass::Baked
                                                        : SVGCapabilityClass::Unsupported;
  }
  if (entry.type == NodeType::Layer && IsLayerPoseChannel(entry.channel)) {
    return SVGCapabilityClass::Generated;
  }
  if (entry.type == NodeType::Group || entry.type == NodeType::TextBox) {
    return std::string(entry.channel) == "alpha" ? SVGCapabilityClass::Native
                                                 : SVGCapabilityClass::Generated;
  }
  return representation == SVGChannelRepresentation::SampledData ? SVGCapabilityClass::Generated
                                                                 : SVGCapabilityClass::Native;
}

SVGChannelPrerequisite PrerequisitesOf(NodeType type) {
  auto result = SVGChannelPrerequisite::HostWriter | SVGChannelPrerequisite::LayoutApplied;
  if (type == NodeType::Text || type == NodeType::TextBox || type == NodeType::TextModifier ||
      type == NodeType::RangeSelector) {
    result = result | SVGChannelPrerequisite::TextLayout;
  }
  if (type == NodeType::Image || type == NodeType::ImagePattern) {
    result = result | SVGChannelPrerequisite::Resource;
  }
  return result;
}

SVGChannelReject RejectsOf(SVGCapabilityClass capability) {
  auto result = SVGChannelReject::MissingTarget | SVGChannelReject::MissingWriter |
                SVGChannelReject::UnsupportedOutput | SVGChannelReject::InvalidPayload |
                SVGChannelReject::NonFinite | SVGChannelReject::Budget;
  if (capability == SVGCapabilityClass::Generated) {
    result = result | SVGChannelReject::UnprovenContinuity | SVGChannelReject::TopologyChange;
  } else if (capability == SVGCapabilityClass::Baked) {
    result = result | SVGChannelReject::BakeDisabled;
  }
  return result;
}

}  // namespace

const std::vector<SVGChannelEntry>& SVGChannelLedger() {
  static const std::vector<SVGChannelEntry> entries = BuildLedger();
  return entries;
}

const SVGChannelEntry* FindSVGChannelEntry(NodeType type, const std::string& channel) {
  const auto& index = GetLedgerIndex();
  auto iter = index.find(LedgerKey(type, channel));
  return iter == index.end() ? nullptr : iter->second;
}

size_t SVGClassifiedNodeTypeCount() {
  std::unordered_map<int, bool> types = {};
  for (const auto& entry : SVGChannelLedger()) {
    types[static_cast<int>(entry.type)] = true;
  }
  return types.size();
}

SVGChannelDescriptor DescribeSVGChannel(NodeType type, const std::string& channel) {
  SVGChannelDescriptor descriptor = {};
  descriptor.type = type;
  descriptor.channel = channel;
  descriptor.prerequisites = PrerequisitesOf(type);
  descriptor.rejects = RejectsOf(SVGCapabilityClass::Unsupported);
  const auto* definition = FindAnimationChannelDef(type, channel);
  if (definition != nullptr) {
    descriptor.authorType = definition->authorType;
    descriptor.runtimeType = definition->runtimeType;
  }
  size_t pointIndex = 0;
  bool pointIsX = false;
  if (type == NodeType::Path && ParsePathPointChannel(channel, &pointIndex, &pointIsX)) {
    descriptor.status = SVGChannelStatus::Supported;
    descriptor.capability = SVGCapabilityClass::Generated;
    descriptor.representation = SVGChannelRepresentation::SampledData;
    descriptor.authorType = ChannelValueType::Float;
    descriptor.runtimeType = ChannelValueType::Float;
    descriptor.note = "table-external Path point family";
    descriptor.rejects = RejectsOf(descriptor.capability);
    CompleteDescriptor(&descriptor);
    return descriptor;
  }
  if (type == NodeType::ImagePattern && channel == "image") {
    descriptor.status = SVGChannelStatus::Supported;
    descriptor.capability = SVGCapabilityClass::Generated;
    descriptor.representation = SVGChannelRepresentation::SampledData;
    descriptor.authorType = ChannelValueType::ImageRef;
    descriptor.runtimeType = ChannelValueType::PAGImage;
    descriptor.note = "finite typed ImageRef resource dictionary";
    descriptor.rejects = RejectsOf(descriptor.capability);
    CompleteDescriptor(&descriptor);
    return descriptor;
  }
  const auto* entry = FindSVGChannelEntry(type, channel);
  if (entry == nullptr) {
    descriptor.note = "unclassified channel";
    CompleteDescriptor(&descriptor);
    return descriptor;
  }
  descriptor.status = entry->status;
  descriptor.representation = RepresentationOf(*entry);
  descriptor.capability = CapabilityOf(*entry, descriptor.representation);
  descriptor.note = entry->note != nullptr ? entry->note : "";
  descriptor.rejects = RejectsOf(descriptor.capability);
  CompleteDescriptor(&descriptor);
  return descriptor;
}

bool ValidateSVGChannelOutput(const SVGChannelDescriptor& descriptor, SVGChannelConsumer consumer,
                              SVGChannelRepresentation representation, ChannelValueType payload,
                              std::string* reason) {
  if (descriptor.status != SVGChannelStatus::Supported ||
      descriptor.capability == SVGCapabilityClass::Baked ||
      descriptor.capability == SVGCapabilityClass::Unsupported) {
    if (reason != nullptr) {
      *reason = descriptor.note.empty() ? "channel has no certified SVG output" : descriptor.note;
    }
    return false;
  }
  if (descriptor.consumer == SVGChannelConsumer::None || descriptor.consumer != consumer) {
    if (reason != nullptr) {
      *reason = "channel was routed to a different output consumer";
    }
    return false;
  }
  if (std::find(descriptor.representations.begin(), descriptor.representations.end(),
                representation) == descriptor.representations.end()) {
    if (reason != nullptr) {
      *reason = "channel was routed to an undeclared output representation";
    }
    return false;
  }
  if (payload != descriptor.authorType && payload != descriptor.runtimeType) {
    if (reason != nullptr) {
      *reason = "output payload does not match the descriptor schema";
    }
    return false;
  }
  return true;
}

bool IsSVGChannelSupported(NodeType type, const std::string& channel) {
  auto descriptor = DescribeSVGChannel(type, channel);
  return descriptor.status == SVGChannelStatus::Supported &&
         descriptor.capability != SVGCapabilityClass::Baked &&
         descriptor.capability != SVGCapabilityClass::Unsupported &&
         descriptor.consumer != SVGChannelConsumer::None;
}

}  // namespace pagx
