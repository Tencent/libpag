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

#include "pagx/html/animation/HTMLAnimationPaintCss.h"
#include <cmath>
#include <string>
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/utils/StringParser.h"

namespace pagx {
namespace html_animation {

namespace {

// Returns the solid color a painter shows when its color is not animated, or opaque black when the
// painter has no solid color (gradient and image painters are not color-animated).
Color StaticPainterColor(const ColorSource* source) {
  if (source != nullptr && source->nodeType() == NodeType::SolidColor) {
    return static_cast<const SolidColor*>(source)->color;
  }
  return Color{};
}

// A gradient or image painter paints from a URL instead of a solid color. Re-emitting a solid color
// in a keyframe stop would replace that paint, so only the alpha may be animated for such painters.
bool HasSolidPaint(const ColorSource* source) {
  return source != nullptr && source->nodeType() == NodeType::SolidColor;
}

}  // namespace

bool IsSvgShapeTag(const std::string& tagName) {
  return tagName == "path" || tagName == "rect" || tagName == "ellipse" || tagName == "use";
}

void EmitPaintCssAtFrame(const BundleChannelSet& chSet, const std::string& tagName, Frame t,
                         std::string& decls) {
  bool isSvgShape = IsSvgShapeTag(tagName);
  // PAGX paints with the color's own alpha multiplied by the painter alpha. A keyframe stop
  // replaces the element's static paint, so each stop re-emits that product, taking the static
  // value for whichever factor is not animated. The product is folded into the paint color rather
  // than element `opacity`, which would also fade the element's children and text stroke and
  // collide with an animated Layer alpha.
  if (chSet.fillColorCh != nullptr || chSet.fillAlphaCh != nullptr) {
    const Fill* fill = chSet.fillPainter;
    const ColorSource* source = fill != nullptr ? fill->color : nullptr;
    float painterAlpha = EvalFloatChannel(chSet.fillAlphaCh, t,
                                          fill != nullptr ? fill->alpha : 1.0f, chSet.frameRate);
    if (HasSolidPaint(source)) {
      Color color =
          EvalColorChannel(chSet.fillColorCh, t, StaticPainterColor(source), chSet.frameRate);
      if (isSvgShape) {
        AppendCssDecl(decls, "fill", ColorToSVGHex(color));
        AppendCssDecl(decls, "fill-opacity", CssFloatToString(color.alpha * painterAlpha));
      } else {
        AppendCssDecl(decls, tagName == "span" ? "color" : "background-color",
                      ColorToRGBA(color, painterAlpha));
      }
    } else if (isSvgShape) {
      // Keep fill="url(#…)" and fade the referenced paint server instead of replacing it.
      AppendCssDecl(decls, "fill-opacity", CssFloatToString(painterAlpha));
    } else {
      // A CSS box paints the gradient as its own background, so a background-color would only add a
      // black layer underneath it. The box is a leaf that paints nothing else, so fading the box as
      // a whole matches the painter alpha.
      AppendCssDecl(decls, "opacity", CssFloatToString(painterAlpha));
    }
  }
  if (chSet.strokeColorCh != nullptr || chSet.strokeAlphaCh != nullptr) {
    const Stroke* stroke = chSet.strokePainter;
    const ColorSource* source = stroke != nullptr ? stroke->color : nullptr;
    float painterAlpha = EvalFloatChannel(
        chSet.strokeAlphaCh, t, stroke != nullptr ? stroke->alpha : 1.0f, chSet.frameRate);
    if (HasSolidPaint(source)) {
      Color color =
          EvalColorChannel(chSet.strokeColorCh, t, StaticPainterColor(source), chSet.frameRate);
      if (isSvgShape) {
        AppendCssDecl(decls, "stroke", ColorToSVGHex(color));
        AppendCssDecl(decls, "stroke-opacity", CssFloatToString(color.alpha * painterAlpha));
      } else {
        // A span is not stroked by SVG properties: the static text path paints it with
        // `-webkit-text-stroke`, which carries both the width and the colour.
        AppendCssDecl(decls, "-webkit-text-stroke-color", ColorToRGBA(color, painterAlpha));
      }
    } else if (isSvgShape) {
      AppendCssDecl(decls, "stroke-opacity", CssFloatToString(painterAlpha));
    }
  }
  if (chSet.strokeWidthCh != nullptr) {
    float sw = EvalFloatChannel(chSet.strokeWidthCh, t, 1.0f, chSet.frameRate);
    // Chromium does not interpolate `-webkit-text-stroke-width`: a stop holding it steps between
    // values at the animation midpoint, so a span stroke popped instead of growing. The width is
    // animated through a registered custom property instead (see TEXT_STROKE_WIDTH_VAR), which the
    // element's static `-webkit-text-stroke-width` consumes.
    AppendCssDecl(decls, isSvgShape ? "stroke-width" : TEXT_STROKE_WIDTH_VAR,
                  CssFloatToString(sw) + "px");
  }
  if (chSet.miterLimitCh != nullptr) {
    const Stroke* miterStroke = chSet.strokePainter;
    float limit =
        EvalFloatChannel(chSet.miterLimitCh, t,
                         miterStroke != nullptr ? miterStroke->miterLimit : 4.0f, chSet.frameRate);
    AppendCssDecl(decls, "stroke-miterlimit", CssFloatToString(limit));
  }
  if (chSet.dashOffsetCh != nullptr) {
    float doff = EvalFloatChannel(chSet.dashOffsetCh, t, 0.0f, chSet.frameRate);
    AppendCssDecl(decls, "stroke-dashoffset", CssFloatToString(doff));
  }
}

// A gradient's geometry lives in attributes (x1/y1/x2/y2, cx/cy/r), which CSS cannot animate, but
// Chromium maps a CSS `transform` on the gradient element onto gradientTransform. So the frame solves
// for the affine move that takes the authored gradient geometry to this frame's geometry: a linear
// gradient maps its two endpoints (translate + rotate + scale), a radial/diamond one maps its centre
// and radius.
void EmitGradientCssAtFrame(const BundleChannelSet& chSet, const std::string& tagName, Frame t,
                            std::string& decls) {
  if (chSet.stopColorCh != nullptr && tagName == "stop") {
    Color color = EvalColorChannel(chSet.stopColorCh, t, chSet.stopBaseColor, chSet.frameRate);
    AppendCssDecl(decls, "stop-color", ColorToSVGHex(color));
    AppendCssDecl(decls, "stop-opacity", CssFloatToString(color.alpha));
    return;
  }
  if (chSet.gradientTarget == nullptr) {
    return;
  }
  auto type = chSet.gradientTarget->nodeType();
  if (type == NodeType::LinearGradient && tagName == "lineargradient") {
    auto* g = static_cast<const LinearGradient*>(chSet.gradientTarget);
    // The def keeps objectBoundingBox units for a single-shape fill, so both the attributes and the
    // transform are in normalised fractions. (A shared fill converts the def to userSpaceOnUse
    // pixels, where these units would not line up; that path leaves the gradient static.)
    float x1 = EvalFloatChannel(chSet.gradStartXCh, t, g->startPoint.x, chSet.frameRate);
    float y1 = EvalFloatChannel(chSet.gradStartYCh, t, g->startPoint.y, chSet.frameRate);
    float x2 = EvalFloatChannel(chSet.gradEndXCh, t, g->endPoint.x, chSet.frameRate);
    float y2 = EvalFloatChannel(chSet.gradEndYCh, t, g->endPoint.y, chSet.frameRate);
    double dx = g->endPoint.x - g->startPoint.x;
    double dy = g->endPoint.y - g->startPoint.y;
    double ndx = x2 - x1;
    double ndy = y2 - y1;
    double len = std::hypot(dx, dy);
    double nextLen = std::hypot(ndx, ndy);
    std::string transform =
        "translate(" + CssFloatToString(x1) + "px, " + CssFloatToString(y1) + "px)";
    if (len > 1e-6 && nextLen > 1e-6) {
      double degrees = (std::atan2(ndy, ndx) - std::atan2(dy, dx)) * 180.0 / 3.14159265358979323846;
      transform += " rotate(" + CssFloatToString(static_cast<float>(degrees)) + "deg) scale(" +
                   CssFloatToString(static_cast<float>(nextLen / len)) + ")";
    }
    transform += " translate(" + CssFloatToString(-g->startPoint.x) + "px, " +
                 CssFloatToString(-g->startPoint.y) + "px)";
    AppendCssDecl(decls, "transform", transform);
    return;
  }
  if ((type == NodeType::RadialGradient || type == NodeType::DiamondGradient) &&
      (tagName == "radialgradient")) {
    Point center = {};
    float radius = 0.0f;
    bool fitsToGeometry = false;
    if (type == NodeType::RadialGradient) {
      auto* g = static_cast<const RadialGradient*>(chSet.gradientTarget);
      center = g->center;
      radius = g->radius;
      fitsToGeometry = g->fitsToGeometry;
    } else {
      auto* g = static_cast<const DiamondGradient*>(chSet.gradientTarget);
      center = g->center;
      radius = g->radius;
      fitsToGeometry = g->fitsToGeometry;
    }
    (void)fitsToGeometry;
    float cx = EvalFloatChannel(chSet.gradCenterXCh, t, center.x, chSet.frameRate);
    float cy = EvalFloatChannel(chSet.gradCenterYCh, t, center.y, chSet.frameRate);
    float nextRadius = EvalFloatChannel(chSet.gradRadiusCh, t, radius, chSet.frameRate);
    std::string transform =
        "translate(" + CssFloatToString(cx) + "px, " + CssFloatToString(cy) + "px)";
    if (radius > 1e-6f && nextRadius > 1e-6f) {
      transform += " scale(" + CssFloatToString(nextRadius / radius) + ")";
    }
    transform +=
        " translate(" + CssFloatToString(-center.x) + "px, " + CssFloatToString(-center.y) + "px)";
    AppendCssDecl(decls, "transform", transform);
  }
}

// `flood-color` is a CSS property on <feFlood>, so a filter colour can ride on that element even
// though the pipeline's geometry attributes (dx, dy, stdDeviation) are not animatable.
void EmitFloodColorCssAtFrame(const BundleChannelSet& chSet, const std::string& tagName, Frame t,
                              std::string& decls) {
  // The tag index lower-cases element names.
  if (chSet.floodColorCh == nullptr || (tagName != "feFlood" && tagName != "feflood")) {
    return;
  }
  Color color = EvalColorChannel(chSet.floodColorCh, t, chSet.floodBaseColor, chSet.frameRate);
  AppendCssDecl(decls, "flood-color", ColorToSVGHex(color));
  if (color.alpha < 1.0f) {
    AppendCssDecl(decls, "flood-opacity", CssFloatToString(color.alpha));
  }
}

}  // namespace html_animation
}  // namespace pagx
