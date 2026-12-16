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

#include "pagx/html/animation/HTMLAnimationTransformCss.h"
#include <string>
#include "base/utils/MathUtil.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/html/animation/HTMLAnimationRepeaterCss.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Text.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "pagx/utils/StringParser.h"

namespace pagx {
namespace html_animation {

namespace {

// Mirrors LerpKeyframeValueWithMode<Matrix>: one segment is spelled from a fixed point only when
// both of its keys share one, or when one of them is the identity pose and the other supplies one.
// A key that merely fails to produce a fixed point is not identity - a pure translation has none -
// and for that segment the runtime falls back to a linearly interpolated translation, so claiming a
// pivot there would swallow the translation.
bool SegmentMatrixPivot(const Keyframe<Matrix>& from, const Keyframe<Matrix>& to, Point* pivot) {
  Point fromPivot = {};
  Point toPivot = {};
  const bool fromHas = SolveMatrixFixedPoint(from.value, &fromPivot.x, &fromPivot.y);
  const bool toHas = SolveMatrixFixedPoint(to.value, &toPivot.x, &toPivot.y);
  if (fromHas && toHas) {
    // The runtime requires both centres to agree to within half a pixel.
    if (std::abs(fromPivot.x - toPivot.x) < 0.5f && std::abs(fromPivot.y - toPivot.y) < 0.5f) {
      *pivot = fromPivot;
      return true;
    }
    return false;
  }
  if (toHas && IsIdentityTransform(from.value)) {
    *pivot = toPivot;
    return true;
  }
  if (fromHas && IsIdentityTransform(to.value)) {
    *pivot = fromPivot;
    return true;
  }
  return false;
}

// Pivot shared by every segment of the channel.
//
// The runtime decides the mode per key pair, but one CSS rule carries one chain: at a shared key the
// chain's parameters are single values, so two segments rotating about different centres - or a
// pivot segment next to a linear one - cannot both be spelled. Such a channel keeps the linear
// translation for every stop, which is the runtime's own fallback for a segment without a pivot;
// the per-segment case stays a documented support boundary rather than being papered over with
// extra stops.
bool ChannelMatrixPivot(const Channel* channel, Point* pivot) {
  if (channel == nullptr || channel->valueType() != ChannelValueType::Matrix) {
    return false;
  }
  const auto& keys = static_cast<const TypedChannel<Matrix>*>(channel)->keyframes;
  if (keys.size() < 2) {
    return false;
  }
  Point shared = {};
  for (size_t index = 0; index + 1 < keys.size(); ++index) {
    Point segment = {};
    if (!SegmentMatrixPivot(keys[index], keys[index + 1], &segment)) {
      // One segment already needs the linear form, so the rule cannot carry a chain.
      return false;
    }
    if (index == 0) {
      shared = segment;
      continue;
    }
    if (std::abs(shared.x - segment.x) >= 0.5f || std::abs(shared.y - segment.y) >= 0.5f) {
      return false;
    }
  }
  *pivot = shared;
  return true;
}

// Expresses an affine matrix as a CSS function list instead of matrix(). Two reasons:
//  - CSS interpolates matrix() through its own decomposition, which disagrees with the runtime for
//    a reflection and refuses to interpolate at all when an endpoint is singular;
//  - a function list interpolates one factor at a time, which is exactly what the runtime's
//    DecomposeAffine / MixDecomposed pair does, so the browser never re-derives anything.
//
// Both the layer anchor and a fixed-point channel are spelled as translations *around* the
// interpolated body, never mixed into it: baking either one into the endpoint translation is what
// drags the centre of a rotation along a chord between stops.
std::string FormatDecomposedMatrixCss(const Matrix& matrix, const Point& anchor, const Point* pivot,
                                      MatrixAngleState* angleState) {
  auto components = DecomposeAffine(matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty);
  static constexpr float RadiansToDegrees = 57.29577951308232f;
  const float rawDegrees = components.rotation * RadiansToDegrees;
  float degrees = rawDegrees;
  if (angleState != nullptr) {
    if (angleState->hasPrevious) {
      float delta = rawDegrees - angleState->previousRawDegrees;
      if (delta > 180.0f) {
        delta -= 360.0f;
      } else if (delta < -180.0f) {
        delta += 360.0f;
      }
      degrees = angleState->previousDegrees + delta;
    }
    angleState->hasPrevious = true;
    angleState->previousRawDegrees = rawDegrees;
    angleState->previousDegrees = degrees;
  }
  Point lead = pivot != nullptr ? *pivot : Point{components.translateX, components.translateY};
  Point tail = pivot != nullptr ? Point{-pivot->x, -pivot->y} : Point{0.0f, 0.0f};
  lead.x += anchor.x;
  lead.y += anchor.y;
  tail.x -= anchor.x;
  tail.y -= anchor.y;
  std::string transform = "translate(" + CssFloatToString(lead.x) + "px, " +
                          CssFloatToString(lead.y) + "px) rotate(" + CssFloatToString(degrees) +
                          "deg) skewX(" + CssFloatToString(components.skew * RadiansToDegrees) +
                          "deg) scale(" + CssFloatToString(components.scaleX) + ", " +
                          CssFloatToString(components.scaleY) + ") translate(" +
                          CssFloatToString(tail.x) + "px, " + CssFloatToString(tail.y) + "px)";
  return transform;
}

// The per-frame values of the 2D Layer / Group pose chain, resolved in one place so every factor of
// the transform list is spelled from the same evaluated values.
struct PoseComponents {
  bool isLayerHost = false;
  bool isTextBoxHost = false;
  float px = 0.0f;
  float py = 0.0f;
  float rot = 0.0f;
  float sx = 1.0f;
  float sy = 1.0f;
  float skew = 0.0f;
  float skewAxis = 0.0f;
  float baseSkew = 0.0f;
  float baseSkewAxis = 0.0f;
  float baseSkewX = 0.0f;
  float baseSkewY = 0.0f;
  Point baseAnchor = {0.0f, 0.0f};
  float anchorX = 0.0f;
  float anchorY = 0.0f;
};

// Reads the authored pose of the host and evaluates every channel on top of it, in the order the
// channels are declared. A TextBox keeps its own left/top, so its translate is measured from the
// authored position; a Layer pose owns the position, so the constraint slot has to come back through
// the translate.
PoseComponents ResolvePoseComponents(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                                     Frame t) {
  PoseComponents values = {};
  float basePosX = 0.0f;
  float basePosY = 0.0f;
  float baseRot = 0.0f;
  float baseSX = 1.0f;
  float baseSY = 1.0f;
  float baseSkew = 0.0f;
  float baseSkewAxis = 0.0f;
  float baseSkewX = 0.0f;
  float baseSkewY = 0.0f;
  Point baseAnchor = {0.0f, 0.0f};
  values.isTextBoxHost =
      (bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::TextBox);
  values.isLayerHost =
      (bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::Layer);
  if (bundle.primaryHost != nullptr &&
      (bundle.primaryHost->nodeType() == NodeType::Group || values.isTextBoxHost)) {
    auto* grp = static_cast<const Group*>(bundle.primaryHost);
    auto rp = grp->renderPosition();
    basePosX = rp.x;
    basePosY = rp.y;
    baseRot = grp->rotation;
    baseSX = grp->scale.x;
    baseSY = grp->scale.y;
    baseSkew = grp->skew;
    baseSkewAxis = grp->skewAxis;
    baseAnchor = grp->anchor;
  } else if (values.isLayerHost) {
    auto* layer = static_cast<const Layer*>(bundle.primaryHost);
    if (bundle.primaryHostPositionZeroed) {
      // A pose channel zeroed the tag's left/top so the frame owns the position, and the runtime
      // composes the layout slot outside the local pose - so the constraint slot has to come back
      // through the translate (a constrained layer sat at the origin without it).
      // Only the slot: an authored x/y already rides in `LayerTransformCSS` below, and adding it
      // here as well shifted every layer/scale or layer/skew case by its own position. The slot is
      // the resolved layout position, which is what left/top carry for a constrained layer - a
      // right / bottom / centre box has them unset and would otherwise sit at the origin.
      auto layoutPos = layer->layoutPosition();
      basePosX = std::isnan(layoutPos.x) ? 0.0f : layoutPos.x;
      basePosY = std::isnan(layoutPos.y) ? 0.0f : layoutPos.y;
    }
    baseRot = layer->rotationZ;
    baseSX = layer->scaleX;
    baseSY = layer->scaleY;
    baseSkewX = layer->skewX;
    baseSkewY = layer->skewY;
    baseAnchor = {layer->anchor.x, layer->anchor.y};
  }
  values.px = EvalFloatChannel(chSet.posXCh, t, basePosX, chSet.frameRate);
  values.py = EvalFloatChannel(chSet.posYCh, t, basePosY, chSet.frameRate);
  // Unlike Group (`position:relative` at 0,0 with renderPosition baked into its CSS transform),
  // TextBox containers already emit `position:absolute;left:basePosX;top:basePosY`, so any CSS
  // translate() on a TextBox must be relative to (basePosX, basePosY).
  if (values.isTextBoxHost) {
    values.px -= basePosX;
    values.py -= basePosY;
  }
  values.rot = EvalFloatChannel(chSet.rotCh, t, baseRot, chSet.frameRate);
  values.sx = EvalFloatChannel(chSet.scaleXCh, t, baseSX, chSet.frameRate);
  values.sy = EvalFloatChannel(chSet.scaleYCh, t, baseSY, chSet.frameRate);
  values.skew = EvalFloatChannel(chSet.skewCh, t, baseSkew, chSet.frameRate);
  values.skewAxis = EvalFloatChannel(chSet.skewAxisCh, t, baseSkewAxis, chSet.frameRate);
  values.baseAnchor = baseAnchor;
  values.baseSkew = baseSkew;
  values.baseSkewAxis = baseSkewAxis;
  values.baseSkewX = baseSkewX;
  values.baseSkewY = baseSkewY;
  values.anchorX = EvalFloatChannel(chSet.anchorXCh, t, baseAnchor.x, chSet.frameRate);
  values.anchorY = EvalFloatChannel(chSet.anchorYCh, t, baseAnchor.y, chSet.frameRate);
  return values;
}

void AppendPoseTranslation(std::string& tf, const BundleChannelSet& chSet, Frame t,
                           const Layer* hostLayer, const PoseComponents& values) {
  if (values.isLayerHost) {
    // The pose list owns the position for a Layer, so the authored x/y is folded in here instead of
    // being emitted as left/top. An x/y channel supplies the value per frame.
    float layerX = EvalFloatChannel(chSet.xCh, t, hostLayer->x, chSet.frameRate);
    float layerY = EvalFloatChannel(chSet.yCh, t, hostLayer->y, chSet.frameRate);
    if (chSet.xCh != nullptr || chSet.yCh != nullptr || !FloatNearlyZero(layerX) ||
        !FloatNearlyZero(layerY)) {
      AppendTransformPart(
          tf, "translate(" + CssFloatToString(layerX) + "px, " + CssFloatToString(layerY) + "px)");
    }
  }
  if (!FloatNearlyZero(values.px) || !FloatNearlyZero(values.py) || chSet.posXCh != nullptr ||
      chSet.posYCh != nullptr) {
    AppendTransformPart(tf, "translate(" + CssFloatToString(values.px) + "px, " +
                                CssFloatToString(values.py) + "px)");
  }
}

void AppendPoseAnchorForward(std::string& tf, const BundleChannelSet& chSet,
                             const PoseComponents& values) {
  // A Layer pose translates the pivot forward before the rotation; the Group matrix only carries the
  // trailing -anchor, so only a Layer emits this half of the pair.
  if (values.isLayerHost &&
      (chSet.anchorXCh != nullptr || chSet.anchorYCh != nullptr ||
       !FloatNearlyZero(values.baseAnchor.x) || !FloatNearlyZero(values.baseAnchor.y))) {
    AppendTransformPart(tf, "translate(" + CssFloatToString(values.anchorX) + "px, " +
                                CssFloatToString(values.anchorY) + "px)");
  }
}

void AppendPoseRotation(std::string& tf, const BundleChannelSet& chSet,
                        const PoseComponents& values) {
  if (chSet.rotCh != nullptr || !FloatNearlyZero(values.rot)) {
    AppendTransformPart(tf, "rotate(" + CssFloatToString(values.rot) + "deg)");
  }
}

void AppendPoseSkew(std::string& tf, const BundleChannelSet& chSet, Frame t,
                    const PoseComponents& values) {
  // The keyframes replace the tag's static transform, so a skew that is not animated still has to be
  // re-emitted; otherwise a pose on a skewed layer loses the skew.
  if (chSet.layerSkewXCh != nullptr || chSet.layerSkewYCh != nullptr ||
      !FloatNearlyZero(values.baseSkewX) || !FloatNearlyZero(values.baseSkewY)) {
    // Layer skew.x / skew.y already are the CSS skew angles (the 2D shear is [[1, tan(x)],
    // [tan(y), 1]]), so they map straight onto the two CSS functions.
    float skewX = EvalFloatChannel(chSet.layerSkewXCh, t, values.baseSkewX, chSet.frameRate);
    float skewY = EvalFloatChannel(chSet.layerSkewYCh, t, values.baseSkewY, chSet.frameRate);
    // One shear matrix carries both axes in the runtime: [[1, tan(x)], [tan(y), 1]]. Chaining
    // `skewX(a) skewY(b)` multiplies two matrices instead, which adds a tan(x)*tan(y) term to the
    // first element and overshoots whenever both angles are non-zero.
    if (!FloatNearlyZero(skewX) && !FloatNearlyZero(skewY)) {
      constexpr float DEG_TO_RAD = 3.14159265358979323846f / 180.0f;
      AppendTransformPart(tf, "matrix(1, " + CssFloatToString(std::tan(skewY * DEG_TO_RAD)) + ", " +
                                  CssFloatToString(std::tan(skewX * DEG_TO_RAD)) + ", 1, 0, 0)");
    } else if (chSet.layerSkewXCh != nullptr || !FloatNearlyZero(skewX)) {
      AppendTransformPart(tf, "skewX(" + CssFloatToString(skewX) + "deg)");
    } else if (chSet.layerSkewYCh != nullptr || !FloatNearlyZero(skewY)) {
      AppendTransformPart(tf, "skewY(" + CssFloatToString(skewY) + "deg)");
    }
  } else if (chSet.skewCh != nullptr || !FloatNearlyZero(values.baseSkew)) {
    // A zero skew is an identity shear, so the skew axis only matters while there is a skew.
    bool hasSkewAxis = chSet.skewAxisCh != nullptr || !FloatNearlyZero(values.baseSkewAxis);
    if (hasSkewAxis) {
      AppendTransformPart(tf, "rotate(" + CssFloatToString(-values.skewAxis) + "deg)");
    }
    AppendTransformPart(tf, "skewX(" + CssFloatToString(-values.skew) + "deg)");
    if (hasSkewAxis) {
      AppendTransformPart(tf, "rotate(" + CssFloatToString(values.skewAxis) + "deg)");
    }
  }
}

void AppendPoseScale(std::string& tf, const BundleChannelSet& chSet, const PoseComponents& values) {
  if (chSet.scaleXCh != nullptr || chSet.scaleYCh != nullptr ||
      !FloatNearlyZero(values.sx - 1.0f) || !FloatNearlyZero(values.sy - 1.0f)) {
    if (FloatNearlyZero(values.sx - values.sy)) {
      AppendTransformPart(tf, "scale(" + CssFloatToString(values.sx) + ")");
    } else {
      AppendTransformPart(
          tf, "scale(" + CssFloatToString(values.sx) + ", " + CssFloatToString(values.sy) + ")");
    }
  }
}

void AppendPoseAnchorBack(std::string& tf, const BundleChannelSet& chSet,
                          const PoseComponents& values) {
  if (chSet.anchorXCh != nullptr || chSet.anchorYCh != nullptr ||
      !FloatNearlyZero(values.baseAnchor.x) || !FloatNearlyZero(values.baseAnchor.y)) {
    AppendTransformPart(tf, "translate(" + CssFloatToString(-values.anchorX) + "px, " +
                                CssFloatToString(-values.anchorY) + "px)");
  }
}

// The whole 2D pose chain, in the runtime's composition order:
// T(position) * R(rotation) * R(-skewAxis) * Shear(tan(-skew)) * R(skewAxis) * S(scale) * T(-anchor).
// Every factor gets its own transform function so the browser interpolates each one independently, as
// the runtime does.
void EmitPoseTransform2DCss(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                            const Layer* hostLayer, Frame t, std::string& decls,
                            bool& needsZeroOrigin) {
  PoseComponents values = ResolvePoseComponents(bundle, chSet, t);
  std::string tf;
  AppendPoseTranslation(tf, chSet, t, hostLayer, values);
  AppendPoseAnchorForward(tf, chSet, values);
  AppendPoseRotation(tf, chSet, values);
  AppendPoseSkew(tf, chSet, t, values);
  AppendPoseScale(tf, chSet, values);
  AppendPoseAnchorBack(tf, chSet, values);
  if (tf.empty()) {
    tf = "rotate(0deg)";
  }
  AppendCssDecl(decls, "transform", tf);
  needsZeroOrigin = true;
}

// A `matrix` channel is the layer's whole transform, so any x/y beside it is folded into the matrix
// chain instead of becoming a second translation.
void EmitMatrixTransform2DCss(const BundleChannelSet& chSet, const Layer* hostLayer, Frame t,
                              std::string& decls, bool& needsZeroOrigin,
                              MatrixAngleState* matrixAngle) {
  // The runtime composes the layer transform as Translate(x, y) * matrix (see
  // LayerRuntimeTarget::recompose). A keyframe `transform` replaces the element's inline transform
  // instead of stacking on it, so every frame re-emits the full chain: the animated translation
  // relative to the static left/top first, then the matrix part, which is the animated matrix
  // channel when present and otherwise the layer's static transform as written inline.
  std::string tf = {};
  // A matrix channel is the layer's whole transform, translation included (its keys carry tx/ty and
  // they follow x/y in the authoring). Adding the x/y delta on top double-counts the move: a card ended
  // 40px right and 35px down of the reference that way.
  if (chSet.matrixCh == nullptr && (chSet.xCh != nullptr || chSet.yCh != nullptr)) {
    Point basePos = TranslationBase(hostLayer);
    float dx = EvalFloatChannel(chSet.xCh, t, basePos.x, chSet.frameRate) - basePos.x;
    float dy = EvalFloatChannel(chSet.yCh, t, basePos.y, chSet.frameRate) - basePos.y;
    tf = "translate(" + CssFloatToString(dx) + "px, " + CssFloatToString(dy) + "px)";
  }
  std::string matrixPart = {};
  if (chSet.matrixCh != nullptr) {
    Matrix staticMatrix = hostLayer != nullptr ? hostLayer->matrix : Matrix::Identity();
    auto matrix = EvalMatrixChannel(chSet.matrixCh, t, staticMatrix, chSet.frameRate);
    // The anchor is a conjugation of its own and stays outside the interpolated body: the runtime
    // interpolates the matrix first and applies the anchor to the result, so baking it into the
    // endpoint translations would drag a rotation's centre along a chord.
    Point anchor = {};
    if (hostLayer != nullptr) {
      anchor.x = EvalFloatChannel(chSet.anchorXCh, t, hostLayer->anchor.x, chSet.frameRate);
      anchor.y = EvalFloatChannel(chSet.anchorYCh, t, hostLayer->anchor.y, chSet.frameRate);
    }
    // A fixed-point segment carries its pivot the same way, as a conjugation around the body.
    Point pivot = {};
    const Point* pivotRef = nullptr;
    if (chSet.matrixCh->pivotInterpolation && ChannelMatrixPivot(chSet.matrixCh, &pivot)) {
      pivotRef = &pivot;
    }
    matrixPart = FormatDecomposedMatrixCss(matrix, anchor, pivotRef, matrixAngle);
  } else if (hostLayer != nullptr) {
    matrixPart = LayerTransformCSS(hostLayer);
  }
  if (!matrixPart.empty()) {
    if (!tf.empty()) {
      tf += ' ';
    }
    tf += matrixPart;
    needsZeroOrigin = true;
  }
  AppendCssDecl(decls, "transform", tf);
}

// Ordinary 2D bundles: either the matrix / translation pair, or the pose component chain.
void EmitTransform2DCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                               const Layer* hostLayer, Frame t, std::string& decls,
                               bool& needsZeroOrigin, MatrixAngleState* matrixAngle) {
  // A pose channel (rotation / scale / skew / anchor) folds the authored x/y into the transform, so
  // the tag drops its left/top; the translation branch below assumes left/top still carries the base
  // position and would silently lose both the base and the pose when the two are combined.
  bool hasPoseChannel =
      chSet.rotCh != nullptr || chSet.scaleXCh != nullptr || chSet.scaleYCh != nullptr ||
      chSet.posXCh != nullptr || chSet.posYCh != nullptr || chSet.anchorXCh != nullptr ||
      chSet.anchorYCh != nullptr || chSet.skewCh != nullptr || chSet.skewAxisCh != nullptr ||
      chSet.layerSkewXCh != nullptr || chSet.layerSkewYCh != nullptr;
  // An anchor channel is the pivot of the pose rather than a pose of its own: beside a matrix channel
  // it modulates that matrix's conjugation, so it must not divert the frame onto the component path.
  // Doing so dropped the matrix entirely, and the layer only kept the anchor's own translate pair.
  // Without a matrix the anchor stays a component like any other, so a translation channel beside it
  // keeps composing the full pose.
  bool hasPoseOutsideMatrix = hasPoseChannel;
  if (chSet.matrixCh != nullptr) {
    hasPoseOutsideMatrix = chSet.rotCh != nullptr || chSet.scaleXCh != nullptr ||
                           chSet.scaleYCh != nullptr || chSet.posXCh != nullptr ||
                           chSet.posYCh != nullptr || chSet.skewCh != nullptr ||
                           chSet.skewAxisCh != nullptr || chSet.layerSkewXCh != nullptr ||
                           chSet.layerSkewYCh != nullptr;
  }
  if (!hasPoseOutsideMatrix &&
      (chSet.matrixCh != nullptr || chSet.xCh != nullptr || chSet.yCh != nullptr)) {
    EmitMatrixTransform2DCss(chSet, hostLayer, t, decls, needsZeroOrigin, matrixAngle);
    return;
  }
  if (hasPoseChannel || chSet.xCh != nullptr || chSet.yCh != nullptr) {
    EmitPoseTransform2DCss(bundle, chSet, hostLayer, t, decls, needsZeroOrigin);
  }
}

}  // namespace

// The slot an animated translation is measured from: the layer's resolved position, or the authored
// x/y when the layer owns a layout slot (with layout constraints left/top is the slot while the
// static transform already carries the authored x/y, so subtracting the resolved position would
// subtract that slot twice). The per-stop rule and the per-axis tracks share this one definition,
// or the same animation would land in two different places.
Point TranslationBase(const Layer* hostLayer) {
  Point basePos = hostLayer != nullptr ? hostLayer->renderPosition() : Point{0.0f, 0.0f};
  if (hostLayer != nullptr && hostLayer->matrix.isIdentity() && hostLayer->matrix3D.isIdentity()) {
    auto layoutPos = hostLayer->layoutPosition();
    if (!std::isnan(layoutPos.x)) {
      basePos.x = hostLayer->x;
    }
    if (!std::isnan(layoutPos.y)) {
      basePos.y = hostLayer->y;
    }
  }
  return basePos;
}

void EmitTransformCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet, Frame t,
                             std::string& decls, bool& needsZeroOrigin,
                             MatrixAngleState* matrixAngle) {
  if ((chSet.textAnchorXCh != nullptr || chSet.textAnchorYCh != nullptr) && bundle.hasTextOrigin &&
      bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::Text) {
    // Text.x / Text.y feed the layout anchor, so the tag keeps its position:absolute placement and
    // the frame moves left/top by the channel delta instead of wrapping it in a transform.
    const Text* text = static_cast<const Text*>(bundle.primaryHost);
    float x = EvalFloatChannel(chSet.textAnchorXCh, t, text->position.x, chSet.frameRate);
    float y = EvalFloatChannel(chSet.textAnchorYCh, t, text->position.y, chSet.frameRate);
    AppendCssDecl(decls, "left",
                  CssFloatToString(bundle.textOriginX + x - text->position.x) + "px");
    AppendCssDecl(decls, "top", CssFloatToString(bundle.textOriginY + y - text->position.y) + "px");
    return;
  }
  bool hasRepeaterChannel =
      chSet.repeaterCopiesCh != nullptr || chSet.repeaterRotationCh != nullptr ||
      chSet.repeaterStartAlphaCh != nullptr || chSet.repeaterEndAlphaCh != nullptr ||
      chSet.repeaterOffsetCh != nullptr || chSet.repeaterPositionXCh != nullptr ||
      chSet.repeaterPositionYCh != nullptr || chSet.repeaterScaleXCh != nullptr ||
      chSet.repeaterScaleYCh != nullptr || chSet.repeaterAnchorXCh != nullptr ||
      chSet.repeaterAnchorYCh != nullptr;
  if (hasRepeaterChannel && chSet.repeaterTarget != nullptr && chSet.repeaterIndex >= 0) {
    EmitRepeaterTransformCssAtFrame(bundle, chSet, t, decls, needsZeroOrigin);
    return;
  }
  const Layer* hostLayer = nullptr;
  if (bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::Layer) {
    hostLayer = static_cast<const Layer*>(bundle.primaryHost);
  }
  // anchor.z moves the pivot along the depth axis, so it needs the 3D list even on its own.
  bool has3DChannel = chSet.layerRotXCh != nullptr || chSet.layerRotYCh != nullptr ||
                      chSet.layerZCh != nullptr || chSet.layerPerspectiveCh != nullptr ||
                      chSet.layerMatrix3DCh != nullptr || chSet.anchorZCh != nullptr;
  // A layer carrying its own matrix3D is placed by that matrix alone: the runtime applies it as the
  // full transform, so an animated pose or position channel must not be stacked on top (the case
  // measured: a layer with matrix3D and a rotation channel exported a pure spin).
  if (hostLayer != nullptr && !hostLayer->matrix3D.isIdentity() &&
      chSet.layerMatrix3DCh == nullptr) {
    EmitStaticMatrix3DCssAtFrame(*hostLayer, decls);
    needsZeroOrigin = true;
    return;
  }
  if (has3DChannel && hostLayer != nullptr) {
    EmitTransform3DCssAtFrame(bundle, chSet, hostLayer, t, decls, needsZeroOrigin);
    return;
  }
  EmitTransform2DCssAtFrame(bundle, chSet, hostLayer, t, decls, needsZeroOrigin, matrixAngle);
}

}  // namespace html_animation
}  // namespace pagx
