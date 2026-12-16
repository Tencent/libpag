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

#include <cmath>
#include <string>
#include "base/utils/MathUtil.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/html/animation/HTMLAnimationTransformCss.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Layer.h"
#include "pagx/utils/LayerTransformUtils.h"
#include "pagx/utils/StringParser.h"

namespace pagx {
namespace html_animation {

namespace {

void Append3DAnchor(std::string& tf, float x, float y, float z) {
  AppendTransformPart(tf, "translate3d(" + CssFloatToString(x) + "px, " + CssFloatToString(y) +
                              "px, " + CssFloatToString(z) + "px)");
}

void AppendProjection(std::string& tf, const BundleChannelSet& chSet, const Layer* hostLayer,
                      Frame t) {
  float persist =
      EvalFloatChannel(chSet.layerPerspectiveCh, t, hostLayer->perspective, chSet.frameRate);
  if (persist > 0.0f) {
    AppendTransformPart(tf, "perspective(" + CssFloatToString(persist) + "px)");
  }
}

void AppendSlotTranslation(std::string& tf, const DomTargetBundle& bundle,
                           const BundleChannelSet& chSet, const Layer* hostLayer, Frame t) {
  float z = EvalFloatChannel(chSet.layerZCh, t, hostLayer->z, chSet.frameRate);
  // The in-plane position is a channel like any other: taking the authored x/y here dropped a
  // slide the moment the same layer also rotated in 3D (x 0->100 with rotation.y 0->30 exported as
  // `rotateY(...)` alone, so the layer never moved).
  // A Layer binds its position as LayerX/LayerY, a Group as GroupPosX/GroupPosY: both feed the
  // same translate slot.
  const Channel* xCh = chSet.xCh != nullptr ? chSet.xCh : chSet.posXCh;
  const Channel* yCh = chSet.yCh != nullptr ? chSet.yCh : chSet.posYCh;
  // The animated tag drops `left`/`top` (the 3D list carries the translation), so the base has to
  // come from the resolved position rather than the authored x/y attributes - a layer placed with
  // `left`/`top` has x/y at 0 and would otherwise jump to the origin.
  // Same source the static writer uses once a layer carries transform components: the resolved
  // layout position, which is what `left`/`top` would have carried.
  // `renderPosition()`/`layoutPosition()` read the live `x`/`y`, which the animation state has
  // already overwritten with the value at the sampling frame; the authored `left`/`top` still hold
  // the box's origin, so prefer them and fall back to the live position.
  // A flex item is already placed by its container: folding the slot position into the transform
  // put a second copy of the slot on screen, so the box showed up one slot to the right of where it
  // belongs. Only a driven x/y channel may translate such a layer.
  // The transform carries two things the tag does not: the layout slot (what `left`/`right`/centre
  // resolved to) and the layer's own local `x`/`y`. Using `left` as the base of the animated value
  // dropped the local part, so a layer at left 100 with x 20 rendered at 100 instead of 120; a flex
  // item is already placed by its container, so its slot stays out. Same split the 2D pose route
  // makes.
  bool placedByFlex = bundle.primaryHostPlacedByFlex;
  auto layoutPos = hostLayer->layoutPosition();
  float slotX = placedByFlex || std::isnan(layoutPos.x) ? 0.0f : layoutPos.x;
  float slotY = placedByFlex || std::isnan(layoutPos.y) ? 0.0f : layoutPos.y;
  float px = slotX + EvalFloatChannel(xCh, t, hostLayer->x, chSet.frameRate);
  float py = slotY + EvalFloatChannel(yCh, t, hostLayer->y, chSet.frameRate);
  if (!FloatNearlyZero(px) || !FloatNearlyZero(py) || !FloatNearlyZero(z) ||
      chSet.layerZCh != nullptr || xCh != nullptr || yCh != nullptr) {
    AppendTransformPart(tf, "translate3d(" + CssFloatToString(px) + "px, " + CssFloatToString(py) +
                                "px, " + CssFloatToString(z) + "px)");
  }
}

void AppendRotation(std::string& tf, const BundleChannelSet& chSet, const Layer* hostLayer,
                    Frame t) {
  float rx = EvalFloatChannel(chSet.layerRotXCh, t, hostLayer->rotationX, chSet.frameRate);
  float ry = EvalFloatChannel(chSet.layerRotYCh, t, hostLayer->rotationY, chSet.frameRate);
  // These have to come from the channels too: a 3D layer that also animates its in-plane rotation
  // (or skew / scale) used to keep the authored value here, so the spin simply vanished from the
  // transform - a 13.5 degree rotation was rendered as none.
  float rz = EvalFloatChannel(chSet.rotCh, t, hostLayer->rotationZ, chSet.frameRate);
  // Composition order matters: the runtime builds Rz * Ry * Rx (measured: that order reproduces the
  // reference while every other one drifts by several percent).
  if (chSet.rotCh != nullptr || !FloatNearlyZero(rz)) {
    AppendTransformPart(tf, "rotateZ(" + CssFloatToString(rz) + "deg)");
  }
  if (!FloatNearlyZero(ry) || chSet.layerRotYCh != nullptr) {
    AppendTransformPart(tf, "rotateY(" + CssFloatToString(ry) + "deg)");
  }
  if (!FloatNearlyZero(rx) || chSet.layerRotXCh != nullptr) {
    AppendTransformPart(tf, "rotateX(" + CssFloatToString(rx) + "deg)");
  }
}

void AppendShear(std::string& tf, const BundleChannelSet& chSet, const Layer* hostLayer, Frame t) {
  float skewX = EvalFloatChannel(chSet.layerSkewXCh, t, hostLayer->skewX, chSet.frameRate);
  float skewY = EvalFloatChannel(chSet.layerSkewYCh, t, hostLayer->skewY, chSet.frameRate);
  if (chSet.layerSkewXCh != nullptr || chSet.layerSkewYCh != nullptr || !FloatNearlyZero(skewX) ||
      !FloatNearlyZero(skewY)) {
    AppendTransformPart(
        tf, "skew(" + CssFloatToString(skewX) + "deg, " + CssFloatToString(skewY) + "deg)");
  }
}

void AppendScale(std::string& tf, const BundleChannelSet& chSet, const Layer* hostLayer, Frame t) {
  float scaleX = EvalFloatChannel(chSet.scaleXCh, t, hostLayer->scaleX, chSet.frameRate);
  float scaleY = EvalFloatChannel(chSet.scaleYCh, t, hostLayer->scaleY, chSet.frameRate);
  if (chSet.scaleXCh != nullptr || chSet.scaleYCh != nullptr || !FloatNearlyZero(scaleX - 1.0f) ||
      !FloatNearlyZero(scaleY - 1.0f)) {
    AppendTransformPart(
        tf, "scale(" + CssFloatToString(scaleX) + ", " + CssFloatToString(scaleY) + ")");
  }
}

}  // namespace

void EmitStaticMatrix3DCssAtFrame(const Layer& hostLayer, std::string& decls) {
  // The static exporter emits the matrix alone and matches the reference exactly, so no
  // `perspective()` function goes on top: the matrix already carries the projection it needs.
  auto anchored = ApplyAnchorToMatrix(hostLayer.matrix3D, hostLayer.anchor, hostLayer.anchorZ);
  AppendCssDecl(decls, "transform", Matrix3DToCSS(anchored));
}

void EmitTransform3DCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                               const Layer* hostLayer, Frame t, std::string& decls,
                               bool& needsZeroOrigin) {
  // PAGX composes P * T * T(anchor) * L * T(-anchor), with the projection outermost. A CSS function
  // list in the same order reproduces it exactly: `perspective()` is the projection, the anchor is
  // spelled out as a translate pair so no transform-origin conjugation applies, and the pose
  // functions interpolate the way the runtime re-composes each frame instead of relying on matrix
  // decomposition.
  std::string tf;
  if (chSet.layerMatrix3DCh != nullptr) {
    Matrix3D matrix =
        EvalMatrix3DChannel(chSet.layerMatrix3DCh, t, hostLayer->matrix3D, chSet.frameRate);
    auto anchored = ApplyAnchorToMatrix(matrix, hostLayer->anchor, hostLayer->anchorZ);
    AppendCssDecl(decls, "transform", Matrix3DToCSS(anchored));
    needsZeroOrigin = true;
    return;
  }
  AppendProjection(tf, chSet, hostLayer, t);
  AppendSlotTranslation(tf, bundle, chSet, hostLayer, t);
  // The anchor conjugates the affine part only; spelling it out keeps the projection outside.
  float anchorX = EvalFloatChannel(chSet.anchorXCh, t, hostLayer->anchor.x, chSet.frameRate);
  float anchorY = EvalFloatChannel(chSet.anchorYCh, t, hostLayer->anchor.y, chSet.frameRate);
  float anchorZ = EvalFloatChannel(chSet.anchorZCh, t, hostLayer->anchorZ, chSet.frameRate);
  bool hasAnchor =
      !FloatNearlyZero(anchorX) || !FloatNearlyZero(anchorY) || !FloatNearlyZero(anchorZ);
  if (hasAnchor) {
    Append3DAnchor(tf, anchorX, anchorY, anchorZ);
  }
  AppendRotation(tf, chSet, hostLayer, t);
  AppendShear(tf, chSet, hostLayer, t);
  AppendScale(tf, chSet, hostLayer, t);
  if (hasAnchor) {
    Append3DAnchor(tf, -anchorX, -anchorY, -anchorZ);
  }
  if (tf.empty()) {
    return;
  }
  AppendCssDecl(decls, "transform", tf);
  needsZeroOrigin = true;
}

}  // namespace html_animation
}  // namespace pagx
