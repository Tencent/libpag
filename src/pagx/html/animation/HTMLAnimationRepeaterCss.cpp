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

#include "pagx/html/animation/HTMLAnimationRepeaterCss.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>
#include "base/utils/MathUtil.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/Channel.h"
#include "pagx/utils/StringParser.h"

namespace pagx {
namespace html_animation {

namespace {

// Every Repeater channel of this bundle evaluated at `t`, on top of the authored pose.
RepeaterValues EvaluateRepeaterValues(const BundleChannelSet& chSet, Frame t, const Repeater* rep) {
  RepeaterValues values = RepeaterValuesFrom(rep);
  values.rotation = EvalFloatChannel(chSet.repeaterRotationCh, t, rep->rotation, chSet.frameRate);
  values.startAlpha =
      EvalFloatChannel(chSet.repeaterStartAlphaCh, t, rep->startAlpha, chSet.frameRate);
  values.endAlpha = EvalFloatChannel(chSet.repeaterEndAlphaCh, t, rep->endAlpha, chSet.frameRate);
  values.offset = EvalFloatChannel(chSet.repeaterOffsetCh, t, rep->offset, chSet.frameRate);
  values.positionX =
      EvalFloatChannel(chSet.repeaterPositionXCh, t, rep->position.x, chSet.frameRate);
  values.positionY =
      EvalFloatChannel(chSet.repeaterPositionYCh, t, rep->position.y, chSet.frameRate);
  values.scaleX = EvalFloatChannel(chSet.repeaterScaleXCh, t, rep->scale.x, chSet.frameRate);
  values.scaleY = EvalFloatChannel(chSet.repeaterScaleYCh, t, rep->scale.y, chSet.frameRate);
  values.anchorX = EvalFloatChannel(chSet.repeaterAnchorXCh, t, rep->anchor.x, chSet.frameRate);
  values.anchorY = EvalFloatChannel(chSet.repeaterAnchorYCh, t, rep->anchor.y, chSet.frameRate);
  return values;
}

// How many copies exist at this frame, which copy this bundle paints, and how much of that copy the
// authored `copies` value covers.
struct CopyCoverage {
  int count = 0;
  int index = 0;
  int copyIndex = 0;
  float frac = 0.0f;
};

CopyCoverage ResolveCopyIndexAndCoverage(const BundleChannelSet& chSet, Frame t,
                                         const Repeater* rep) {
  CopyCoverage coverage = {};
  float copiesValue = EvalFloatChannel(chSet.repeaterCopiesCh, t, rep->copies, chSet.frameRate);
  // A non-finite key would make the copy count meaningless (and the cast undefined); the static
  // path already treats such an authored value as "no copies", so the frame does the same.
  copiesValue = std::isfinite(copiesValue) ? std::max(copiesValue, 0.0f) : 0.0f;
  coverage.count = static_cast<int>(std::ceil(copiesValue));
  coverage.frac = copiesValue - std::floor(copiesValue);
  coverage.index = chSet.repeaterIndex;
  coverage.copyIndex = (rep->order == RepeaterOrder::AboveOriginal)
                           ? coverage.index
                           : (coverage.count - 1 - coverage.index);
  return coverage;
}

// The copy's opacity, as a number unless the offset animates: then the normalized index - and its
// clamp - have to follow the variable, so the whole ramp becomes a `calc()`.
std::string BuildCopyOpacity(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                             const RepeaterValues& values, const CopyCoverage& coverage) {
  float alpha = 0.0f;
  std::string alphaCss = {};
  if (coverage.index < coverage.count) {
    alpha = 1.0f;
    if (bundle.repeaterApplyDecay) {
      float denom = std::max(static_cast<float>(coverage.count), 1.0f);
      float np =
          std::clamp((static_cast<float>(coverage.copyIndex) + values.offset) / denom, 0.0f, 1.0f);
      alpha *= values.startAlpha + (values.endAlpha - values.startAlpha) * np;
    }
    if (coverage.copyIndex == coverage.count - 1 && coverage.frac > 0.0f && coverage.frac < 1.0f) {
      // The trailing copy is only partially there.
      alpha *= coverage.frac;
    }
  }
  if (!chSet.repeaterOffsetVar.empty() && chSet.pausedFrame < 0 && bundle.repeaterApplyDecay &&
      coverage.index < coverage.count) {
    // The offset moves, so the normalized index - and its clamp - have to follow it. CSS evaluates
    // the same `clamp()`, so the bend stays where the runtime puts it instead of being smoothed
    // over by two interpolated endpoints.
    const float denom = std::max(static_cast<float>(coverage.count), 1.0f);
    std::string curve = "calc((var(" + chSet.repeaterOffsetVar + ") + " +
                        CssFloatToString(static_cast<float>(coverage.copyIndex)) + ") / " +
                        CssFloatToString(denom) + ")";
    // `start + (end - start) * t` with a negative slope reads as a subtraction: printing
    // `1 + (-0.7) * t` keeps the same value but hides which number is the start and which the
    // step, which is the part a reader has to check by hand.
    const float slope = values.endAlpha - values.startAlpha;
    std::string expr = CssFloatToString(values.startAlpha) + (slope < 0.0f ? " - " : " + ") +
                       CssFloatToString(std::fabs(slope)) + " * clamp(0, " + curve + ", 1)";
    if (coverage.copyIndex == coverage.count - 1 && coverage.frac > 0.0f && coverage.frac < 1.0f) {
      expr = "(" + expr + ") * " + CssFloatToString(coverage.frac);
    }
    alphaCss = "calc(" + expr + ")";
  }
  return alphaCss.empty() ? CssFloatToString(alpha) : alphaCss;
}

// Which parts of the pose ride a registered variable instead of a per-frame number.
struct RepeaterProgress {
  bool scaleFromVar = false;
  bool offsetFromVar = false;
  bool rotationFromVar = false;
  std::string offsetVar = {};
};

RepeaterProgress BuildRepeaterProgress(const BundleChannelSet& chSet, RepeaterValues& values,
                                       std::string& decls) {
  RepeaterProgress progress = {};
  // A paused mount evaluates every stop at the frame it holds, so the numeric form is the frozen
  // one; a variable would keep advancing with the document clock.
  const bool variablePose = chSet.pausedFrame < 0;
  progress.scaleFromVar =
      variablePose && (!chSet.repeaterScaleVarX.empty() || !chSet.repeaterScaleVarY.empty());
  progress.offsetFromVar = variablePose && !chSet.repeaterOffsetVar.empty();
  progress.rotationFromVar = variablePose && !chSet.repeaterRotationVar.empty();
  if (progress.scaleFromVar || progress.offsetFromVar || progress.rotationFromVar) {
    // The anchor leaves the matrix: `transform-origin` applies the same conjugation, and the
    // emitted functions stay linear in the variables.
    values.anchorX = 0.0f;
    values.anchorY = 0.0f;
    if (!FloatNearlyZero(chSet.repeaterOrigin.x) || !FloatNearlyZero(chSet.repeaterOrigin.y)) {
      AppendCssDecl(decls, "transform-origin",
                    CssFloatToString(chSet.repeaterOrigin.x) + "px " +
                        CssFloatToString(chSet.repeaterOrigin.y) + "px");
    }
  }
  progress.offsetVar =
      progress.offsetFromVar ? "var(" + chSet.repeaterOffsetVar + ")" : std::string();
  return progress;
}

// `prog = index + offset(t)`: the rigid part is linear in the same variable the exponent uses, so it
// is written as a `calc()` over it instead of a per-frame number.
std::string FormatRepeaterAxis(float per, int index, float offset, const std::string& offsetVar,
                               bool offsetFromVar) {
  if (offsetFromVar) {
    std::string expr = CssFloatToString(per * static_cast<float>(index)) + "px";
    if (!FloatNearlyZero(per)) {
      expr += " + " + offsetVar + " * " + CssFloatToString(per) + "px";
    }
    return "calc(" + expr + ")";
  }
  return CssFloatToString(per * (static_cast<float>(index) + offset)) + "px";
}

// The copy's transform function list, built either from the registered variables or from the
// numeric matrix of this frame.
std::string BuildCopyTransform(const Repeater* rep, const BundleChannelSet& chSet,
                               RepeaterValues& values, const CopyCoverage& coverage,
                               const RepeaterProgress& progress) {
  std::string css = {};
  if (progress.scaleFromVar || progress.offsetFromVar || progress.rotationFromVar) {
    if (!FloatNearlyZero(values.positionX) || !FloatNearlyZero(values.positionY)) {
      css = "translate(" +
            FormatRepeaterAxis(values.positionX, coverage.copyIndex, values.offset,
                               progress.offsetVar, progress.offsetFromVar) +
            ", " +
            FormatRepeaterAxis(values.positionY, coverage.copyIndex, values.offset,
                               progress.offsetVar, progress.offsetFromVar) +
            ")";
    }
    // A copy whose angle is identically zero needs no `rotate()` at all: `rotate(var * 0deg)` would
    // only add an identity function to every stop.
    const bool rotationMatters =
        progress.rotationFromVar
            ? (static_cast<float>(coverage.copyIndex) != 0.0f || progress.offsetFromVar)
            : !FloatNearlyZero(values.rotation *
                               (static_cast<float>(coverage.copyIndex) + values.offset));
    if (rotationMatters) {
      // `rotation(t) * (index + offset)`: with one of the two moving this stays linear, and the
      // other is folded in as a constant factor. Emitting the angle as a `calc()` also keeps a full
      // turn continuous - a decomposed matrix would report 0 degrees at both ends.
      const std::string angle =
          progress.rotationFromVar
              ? "calc(var(" + chSet.repeaterRotationVar + ") * " +
                    CssFloatToString(static_cast<float>(coverage.copyIndex)) + "deg)"
              : "calc(" +
                    CssFloatToString(values.rotation * static_cast<float>(coverage.copyIndex)) +
                    "deg" +
                    (FloatNearlyZero(values.rotation)
                         ? std::string()
                         : " + " + progress.offsetVar + " * " + CssFloatToString(values.rotation) +
                               "deg") +
                    ")";
      css += (css.empty() ? std::string() : " ") + "rotate(" + angle + ")";
    }
  } else {
    if (progress.scaleFromVar) {
      // The scale is a registered variable raised to this copy's constant exponent, so the numeric
      // matrix carries the rigid part only and the browser computes `pow(scale, index)` itself.
      values.scaleX = 1.0f;
      values.scaleY = 1.0f;
    }
    Matrix m = BuildRepeaterCopyMatrixAtProg(
        rep, static_cast<float>(coverage.copyIndex) + values.offset, values);
    css = MatrixTransformToCSS(m);
  }
  return css;
}

// The exponential scale: `pow(authored, prog)` per copy, either as registered variables or as the
// constant a non-animating scale still applies.
void AppendScaleExpression(std::string& css, const BundleChannelSet& chSet,
                           const RepeaterValues& values, const CopyCoverage& coverage,
                           const RepeaterProgress& progress) {
  if (progress.scaleFromVar) {
    const std::string exponent =
        progress.offsetFromVar ? "calc(" + progress.offsetVar + " + " +
                                     CssFloatToString(static_cast<float>(coverage.copyIndex)) + ")"
                               : CssFloatToString(chSet.repeaterScaleExponent);
    std::string expr = "scale(";
    expr += chSet.repeaterScaleVarX.empty()
                ? "1"
                : "pow(var(" + chSet.repeaterScaleVarX + "), " + exponent + ")";
    expr += ", ";
    expr += chSet.repeaterScaleVarY.empty()
                ? "1"
                : "pow(var(" + chSet.repeaterScaleVarY + "), " + exponent + ")";
    expr += ")";
    css = css.empty() ? expr : css + " " + expr;
  } else if (!css.empty() && (progress.offsetFromVar || progress.rotationFromVar)) {
    // The scale does not animate, but the exponential still applies: `pow(authored, prog)` is a
    // constant here because the exponent is constant.
    const std::string sx = CssFloatToString(
        std::pow(values.scaleX, static_cast<float>(coverage.copyIndex) + values.offset));
    const std::string sy = CssFloatToString(
        std::pow(values.scaleY, static_cast<float>(coverage.copyIndex) + values.offset));
    // A unit scale is the identity: printing it would only add noise.
    if (!FloatNearlyZero(values.scaleX - 1.0f) || !FloatNearlyZero(values.scaleY - 1.0f)) {
      css += " scale(" + sx + ", " + sy + ")";
    }
  }
}

}  // namespace

void EmitRepeaterTransformCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                                     Frame t, std::string& decls, bool& needsZeroOrigin) {
  // A repeater paints one copy per repetition, so every copy recomposes its own pose and opacity
  // from the channel values at this frame. `copies` additionally decides how many copies exist and
  // shifts the remaining indices, which is why n and idx are evaluated here too.
  const Repeater* rep = chSet.repeaterTarget;
  RepeaterValues values = EvaluateRepeaterValues(chSet, t, rep);
  CopyCoverage coverage = ResolveCopyIndexAndCoverage(chSet, t, rep);
  AppendCssDecl(decls, "opacity", BuildCopyOpacity(bundle, chSet, values, coverage));
  RepeaterProgress progress = BuildRepeaterProgress(chSet, values, decls);
  std::string css = BuildCopyTransform(rep, chSet, values, coverage, progress);
  AppendScaleExpression(css, chSet, values, coverage, progress);
  // An identity copy has no matrix to print; `none` keeps the stop valid instead of emitting an
  // empty declaration the browser would drop.
  AppendCssDecl(decls, "transform", css.empty() ? "none" : css);
  needsZeroOrigin = true;
}

// Emits the registered variables a repeater copy raises to its own exponent. The variable carries the
// authored scale keys and their per-segment curves, so the copy's `pow(var(...), <exponent>)` needs
// no stops of its own beyond the keys the animation already has.
bool EmitRepeaterScaleTracks(const BundleChannelSet& chSet, const BundleTimingInfo& timing,
                             int64_t evalOffset, bool compositionScoped, const Animation* anim,
                             bool emitDefinitions, std::string& keyframesCss,
                             std::vector<std::string>& animDeclsOut,
                             std::map<std::string, std::string>& registeredVars,
                             std::map<std::string, std::string>& registeredVarInitials) {
  if (chSet.repeaterScaleVarX.empty() && chSet.repeaterScaleVarY.empty() &&
      chSet.repeaterOffsetVar.empty() && chSet.repeaterRotationVar.empty()) {
    return false;
  }
  // A paused mount holds one pose. A registered variable keeps advancing with the document clock, so
  // the frozen path is the numeric one.
  if (chSet.pausedFrame >= 0) {
    return false;
  }
  const Repeater* rep = chSet.repeaterTarget;
  const float repScaleX = rep != nullptr ? rep->scale.x : 1.0f;
  const float repScaleY = rep != nullptr ? rep->scale.y : 1.0f;
  const float repOffset = rep != nullptr ? rep->offset : 0.0f;
  const float repRotation = rep != nullptr ? rep->rotation : 0.0f;
  const Channel* axes[] = {chSet.repeaterScaleXCh, chSet.repeaterScaleYCh, chSet.repeaterOffsetCh,
                           chSet.repeaterRotationCh};
  const std::string names[] = {chSet.repeaterScaleVarX, chSet.repeaterScaleVarY,
                               chSet.repeaterOffsetVar, chSet.repeaterRotationVar};
  bool emitted = false;
  std::string css = {};
  for (int axis = 0; axis < 4; ++axis) {
    const Channel* channel = axes[axis];
    if (channel == nullptr || names[axis].empty()) {
      continue;
    }
    const auto& keys = static_cast<const TypedChannel<float>*>(channel)->keyframes;
    if (keys.empty()) {
      continue;
    }
    const std::string kfName = names[axis].substr(2) + "_kf";
    std::string stops = {};
    if (keys.front().time > timing.bundleShiftFrames) {
      stops += "  0% { " + names[axis] + ": " + CssFloatToString(keys.front().value) + "; }\n";
    }
    for (size_t i = 0; i < keys.size(); ++i) {
      Frame relTime = (keys[i].time >= timing.bundleShiftFrames)
                          ? (keys[i].time - timing.bundleShiftFrames)
                          : 0;
      std::string decl = names[axis] + ": " + CssFloatToString(keys[i].value);
      if (i + 1 < keys.size()) {
        SegmentEasing seg = SegmentEasingBetween(keys[i], keys[i + 1]);
        if (seg.type != KeyframeInterpolationType::Linear) {
          decl += "; animation-timing-function: " + seg.toCss();
        }
      }
      stops += "  " + FormatPercent(relTime, timing.effectiveDuration) + " { " + decl + "; }\n";
    }
    if (keys.back().time < timing.bundleShiftFrames + timing.effectiveDuration) {
      stops += "  100% { " + names[axis] + ": " + CssFloatToString(keys.back().value) + "; }\n";
    }
    if (emitDefinitions) {
      css += "@keyframes " + kfName + " {\n" + stops + "}\n";
      registeredVars[names[axis]] = "<number>";
      // The authored value is what the element shows outside the animated window.
      const float authored = axis == 0   ? repScaleX
                             : axis == 1 ? repScaleY
                             : axis == 2 ? repOffset
                                         : repRotation;
      registeredVarInitials[names[axis]] = CssFloatToString(authored);
    }
    // Every copy runs the same variable animation; only its definition is emitted once.
    animDeclsOut.push_back(
        BuildAnimationShorthand(anim, kfName, timing, evalOffset, compositionScoped));
    emitted = true;
  }
  if (emitted) {
    keyframesCss += css;
  }
  return emitted;
}

}  // namespace html_animation
}  // namespace pagx
