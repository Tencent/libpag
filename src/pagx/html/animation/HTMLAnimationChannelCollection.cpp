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

#include "pagx/html/animation/HTMLAnimationChannelCollection.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include "base/utils/MathUtil.h"
#include "pagx/PAGXDocument.h"
#include "pagx/html/animation/HTMLAnimationChannelBinding.h"
#include "pagx/html/animation/HTMLAnimationChannelRoles.h"
#include "pagx/html/animation/HTMLAnimationDocumentIndex.h"
#include "pagx/html/animation/HTMLAnimationScalarTracks.h"
#include "pagx/html/animation/HTMLAnimationTargets.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/runtime/FrameRate.h"
#include "pagx/types/Matrix.h"

namespace pagx {
namespace html_animation {

namespace {

// The runtime filters a target's channels once per animation: `matrix3D` overrides `matrix`, both
// override `x` / `y` and every transform component (PAGAnimation::FilterLayerChannels). Channels a
// matrix covers must not reach the bundle, or the frame rebuilds the pose from them instead and the
// matrix disappears (`matrix` I->T(100,0) beside `rotation.z` 0->90 exported a pure spin).
// The transform components the runtime treats as matrix-covered. `Matrix3DComponentFromChannel`
// lists exactly these names; the role table is broader (it also carries Group poses and the anchor),
// and filtering a channel the runtime still applies changes the pose.
bool IsMatrixCoveredComponentName(const std::string& name) {
  return name == "rotation.x" || name == "rotation.y" || name == "rotation.z" ||
         name == "scale.x" || name == "scale.y" || name == "scale.z" || name == "skew.x" ||
         name == "skew.y" || name == "perspective";
}

void CollectMatrixCoveredChannels(
    const DomTargetBundle& bundle,
    const std::unordered_map<const AnimationObject*, const Animation*>& objectOwner,
    std::unordered_set<const Channel*>& covered) {
  std::unordered_set<const Animation*> matrixOwners = {};
  std::unordered_set<const Animation*> matrix3DOwners = {};
  for (const auto* obj : bundle.objects) {
    auto ownerIt = objectOwner.find(obj);
    if (obj == nullptr || ownerIt == objectOwner.end()) {
      continue;
    }
    for (const auto* ch : obj->channels) {
      if (ch == nullptr) {
        continue;
      }
      if (ch->name == "matrix") {
        matrixOwners.insert(ownerIt->second);
      } else if (ch->name == "matrix3D") {
        matrix3DOwners.insert(ownerIt->second);
      }
    }
  }
  if (matrixOwners.empty() && matrix3DOwners.empty()) {
    return;
  }
  for (const auto* obj : bundle.objects) {
    auto ownerIt = objectOwner.find(obj);
    if (obj == nullptr || ownerIt == objectOwner.end()) {
      continue;
    }
    const bool ownerHasMatrix = matrixOwners.count(ownerIt->second) > 0;
    const bool ownerHasMatrix3D = matrix3DOwners.count(ownerIt->second) > 0;
    if (!ownerHasMatrix && !ownerHasMatrix3D) {
      continue;
    }
    for (const auto* ch : obj->channels) {
      if (ch == nullptr) {
        continue;
      }
      bool overridden =
          ch->name == "x" || ch->name == "y" || IsMatrixCoveredComponentName(ch->name);
      if (ownerHasMatrix3D) {
        overridden = overridden || ch->name == "z" || ch->name == "matrix";
      }
      if (overridden) {
        covered.insert(ch);
      }
    }
  }
}

void ApplyTransformPrecedence(bool poseComponentInObject, bool matrixFromEarlierObject,
                              bool matrixInObject, BundleChannelSet& out) {
  if (poseComponentInObject && matrixFromEarlierObject && !matrixInObject) {
    // This animation poses the layer with its own components, so the matrix an earlier animation
    // wrote no longer describes the layer. Dropping it here is what makes the priority local to
    // each animation instead of spanning the whole bundle.
    out.matrixCh = nullptr;
    out.layerMatrix3DCh = nullptr;
  }
}

// Accumulated timing data per rule group. Kept as separate extraction structures until binding
// finishes, then moved into the bundle's property-group fields.
struct ChannelTimingGroups {
  ChannelTimingExtraction main = {};
  ChannelTimingExtraction stepped = {};
  ChannelTimingExtraction opacity = {};
  ChannelTimingExtraction transform = {};
};

void AccumulateChannelTiming(const DomTargetBundle& bundle, const Channel* ch,
                             TargetChannelRole role, BundleChannelSet& out,
                             ChannelTimingGroups& timing) {
  if (bundle.composedGlyph) {
    ChannelTimingExtraction extracted = {};
    ExtractChannelTimesAndEasing(ch, extracted);
    for (auto time = extracted.times.begin(); time != extracted.times.end(); ++time) {
      auto next = std::next(time);
      auto easing = extracted.easings.find(*time);
      if (next != extracted.times.end() && easing != extracted.easings.end() &&
          easing->second.type == KeyframeInterpolationType::Hold) {
        out.holdEnds.insert(*next);
      }
    }
  }
  if (role == TargetChannelRole::PolystarPointCount) {
    // The point count decides how many vertices the outline has, which CSS cannot interpolate; the
    // crossing stops and the floored `d` already express its jump, and its spring crossings are
    // sampled on the geometry side. Its easings or spring ranges must stay out of the bundle's
    // shared timing: a spring start in `mixedEasingTimes` drops the hold `steps(1, end)`, and a
    // merged settle range shortens the sampled spring span of unrelated channels. Keep only the
    // key times so the geometry stops remain bounded by the channel's own keys.
    ChannelTimingExtraction extracted = {};
    ExtractChannelTimesAndEasing(ch, extracted);
    timing.main.times.insert(extracted.times.begin(), extracted.times.end());
    return;
  }
  ExtractChannelTimesAndEasing(ch, timing.main);
  // Opacity and visibility are their own property group: they can ride their own animation
  // without colliding with the transform/paint group.
  bool stepped =
      role == TargetChannelRole::TextFauxBold || role == TargetChannelRole::LayerVisibility;
  bool opacityGroup = !stepped && role == TargetChannelRole::Opacity;
  if (stepped) {
    ExtractChannelTimesAndEasing(ch, timing.stepped);
  } else if (opacityGroup) {
    ExtractChannelTimesAndEasing(ch, timing.opacity);
  } else {
    ExtractChannelTimesAndEasing(ch, timing.transform);
  }
}

void BindObjectChannels(PAGXDocument& doc, const DomTargetBundle& bundle,
                        const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
                        const std::unordered_set<const Channel*>& matrixCovered,
                        BundleChannelSet& out, ChannelTimingGroups& timing) {
  for (auto* obj : bundle.objects) {
    Node* objTarget = ResolveTargetNode(doc, obj->target);
    if (objTarget == nullptr) {
      continue;
    }
    // A `matrix` replaces the whole transform, but only inside the animation that writes it: a later
    // animation posing the same layer overrides that matrix with its own components (a matrix3D timeline
    // followed by an independent position timeline, say).
    bool poseComponentInObject = false;
    const bool matrixFromEarlierObject = out.matrixCh != nullptr || out.layerMatrix3DCh != nullptr;
    bool matrixInObject = false;
    for (auto* ch : obj->channels) {
      if (ch == nullptr || matrixCovered.count(ch) > 0) {
        continue;
      }
      // An unbound channel has no CSS property to drive, so its keys must not split the bound
      // channels' keyframes or override their easing.
      if (BindChannelToBundleSet(objTarget, ch, solidToPainter, out)) {
        ++out.boundChannels;
        auto role = LookupChannelRole(objTarget->nodeType(), ch->name);
        if (role == TargetChannelRole::LayerMatrix || role == TargetChannelRole::LayerMatrix3D) {
          matrixInObject = true;
        } else if (IsPoseComponentRole(role)) {
          poseComponentInObject = true;
        }
        AccumulateChannelTiming(bundle, ch, role, out, timing);
      }
    }
    ApplyTransformPrecedence(poseComponentInObject, matrixFromEarlierObject, matrixInObject, out);
  }
}

void DetectTimingGroupConflicts(BundleChannelSet& out) {
  for (const auto& entry : out.opacityGroupEasings) {
    auto other = out.transformGroupEasings.find(entry.first);
    if (other != out.transformGroupEasings.end() && other->second != entry.second) {
      out.crossGroupConflict = true;
      break;
    }
  }
  out.steppedConflict = !out.steppedGroupTimes.empty() &&
                        (!out.opacityGroupTimes.empty() || !out.transformGroupTimes.empty());
}

bool IsValidSpringSegment(const Keyframe<float>& key) {
  return key.interpolation == KeyframeInterpolationType::Spring && key.spring.isValid();
}

// A spring point count can cross the same integer several times (overshoot and rebound), so the
// monotone bisection of ValueCrossingFrames cannot see those crossings. Sample the spring range
// frame by frame, including a trailing physical spring tail, and add the jump stops wherever the
// floored point count changes.
void AddSpringPointCountCrossings(BundleChannelSet& out, Frame samplingLimit) {
  if (out.starPointCountCh == nullptr ||
      out.starPointCountCh->valueType() != ChannelValueType::Float) {
    return;
  }
  ChannelTimingExtraction extracted = {};
  ExtractChannelTimesAndEasing(out.starPointCountCh, extracted);
  if (extracted.springSegments.empty()) {
    return;
  }
  const auto& keys = static_cast<const TypedChannel<float>*>(out.starPointCountCh)->keyframes;
  const float fallback = keys.empty() ? 0.0f : keys.front().value;
  const float frameRate = NormalizeFrameRate(out.frameRate);
  constexpr Frame CROSSING_EPSILON = 1;
  for (const auto& entry : extracted.springSegments) {
    const SpringSegmentRange& range = entry.second;
    const Frame rangeEnd = range.extendToWindowEnd ? samplingLimit : range.end;
    const Frame start = std::max<Frame>(entry.first, 0);
    const Frame end = std::min(rangeEnd, samplingLimit);
    if (end <= start) {
      continue;
    }
    const Frame activeEnd =
        std::clamp(SpringActiveEndFrame(range, entry.first, end, frameRate), start, end);
    float previous = EvalFloatChannel(out, out.starPointCountCh, start, fallback);
    for (Frame t = start + 1; t <= activeEnd; ++t) {
      const float current = EvalFloatChannel(out, out.starPointCountCh, t, fallback);
      if (std::floor(current) != std::floor(previous)) {
        const Frame before = std::clamp(t - CROSSING_EPSILON, Frame(0), samplingLimit);
        const Frame after = std::clamp(t + CROSSING_EPSILON, Frame(0), samplingLimit);
        AddBoundedSample(out.keyTimes, before, samplingLimit);
        AddBoundedSample(out.keyTimes, after, samplingLimit);
      }
      previous = current;
    }
  }
}

void PlanGeometryEvents(BundleChannelSet& out, Frame samplingLimit) {
  if (out.starPointCountCh != nullptr &&
      out.starPointCountCh->valueType() == ChannelValueType::Float) {
    // Everything else about a polystar is linear in the path's coordinates (position and rotation
    // ride on `transform`), but a point count step changes how many points the outline has, which
    // CSS cannot interpolate. Stop on both sides of every integer the channel crosses.
    const auto& keys = static_cast<const TypedChannel<float>*>(out.starPointCountCh)->keyframes;
    constexpr Frame CROSSING_EPSILON = 1;
    if (!keys.empty()) {
      // A count that lands on an integer at the end must not be reached by morphing the whole last
      // segment: hold the previous count until the frame before the final key.
      out.keyTimes.insert(keys.back().time - CROSSING_EPSILON);
    }
    AddSpringPointCountCrossings(out, samplingLimit);
    for (size_t k = 0; k + 1 < keys.size(); ++k) {
      double v0 = keys[k].value;
      double v1 = keys[k + 1].value;
      if (v1 == v0) {
        continue;
      }
      if (IsValidSpringSegment(keys[k])) {
        continue;
      }
      for (Frame crossing : ValueCrossingFrames(out, out.starPointCountCh, v0, v1, keys[k].time,
                                                keys[k + 1].time, samplingLimit)) {
        // Hold the old point count up to the crossing, then switch: CSS would otherwise morph the
        // two outlines into each other across the whole interval.
        AddBoundedSample(out.keyTimes, crossing - CROSSING_EPSILON, samplingLimit);
        AddBoundedSample(out.keyTimes, crossing + CROSSING_EPSILON, samplingLimit);
      }
    }
  }
  if ((out.starOuterRoundnessCh != nullptr || out.starInnerRoundnessCh != nullptr) &&
      out.starPointCountCh != nullptr && !out.keyTimes.empty()) {
    // Roundness only moves the bezier handles, and each handle is affine in it: with a fixed point
    // count the whole outline interpolates straight between two keys. A changing point count is the
    // one thing that alters the command structure (a vertex appears or disappears), so only that
    // case keeps the grid; sampling the fixed-count case baked a 2-key animation into 16 stops.
    // The emptiness check matters: a roundness channel with no keys is a legal document, and the
    // grid would otherwise be dereferenced while empty.
    constexpr Frame ROUNDNESS_STEP = 4;
    out.sampledStops = true;
    Frame first = *out.keyTimes.begin();
    Frame last = std::min(*out.keyTimes.rbegin(), samplingLimit);
    for (Frame t = first; t <= last; t += ROUNDNESS_STEP) {
      AddBoundedSample(out.keyTimes, t, samplingLimit);
    }
  }
}

// A copy's pose composes several factors of `prog = index + offset`: a translation, a rotation and a
// `pow(scale, prog)` scale, all conjugated by the anchor. Linear interpolation of the emitted matrix
// is exact only for a narrow shape, so the grid is dropped only where that shape holds; any other
// combination keeps it. "Unit scale" alone is not the test: two animated factors multiply into one
// emitted number, an atan2-decomposed rotation can lose a full turn, and the alpha decay clamps at
// the ends.
bool RepeaterCompositionNeedsGrid(const DomTargetBundle& bundle, const BundleChannelSet& out,
                                  const Repeater* rep) {
  const bool anchorIsZero = FloatNearlyZero(rep->anchor.x) && FloatNearlyZero(rep->anchor.y);
  // A rotation that is zero at both ends can still describe motion (`0 -> 360`): the decomposed
  // output would carry no `rotate()` at all, so a rotating repeater always keeps the grid.
  const bool rotationIsFixed = FloatNearlyZero(rep->rotation) && out.repeaterRotationCh == nullptr;
  const bool copiesIsFixed = out.repeaterCopiesCh == nullptr;
  const bool scaleIsOne = FloatNearlyZero(rep->scale.x - 1.0f) &&
                          FloatNearlyZero(rep->scale.y - 1.0f) && out.repeaterScaleXCh == nullptr &&
                          out.repeaterScaleYCh == nullptr;
  const bool offsetMoves = out.repeaterOffsetCh != nullptr;
  const bool positionMoves =
      out.repeaterPositionXCh != nullptr || out.repeaterPositionYCh != nullptr;
  const bool alphaMoves = out.repeaterStartAlphaCh != nullptr || out.repeaterEndAlphaCh != nullptr;
  // `position * prog`, `alpha * normalized index`: two animated factors bend the product.
  const int movingFactors = (offsetMoves ? 1 : 0) + (positionMoves ? 1 : 0) + (alphaMoves ? 1 : 0);
  bool alphaUnclamped = true;
  if (bundle.repeaterApplyDecay) {
    // The decay clamps its normalized index to [0, 1]; once the window can leave that range the curve
    // bends, and CSS would interpolate straight through the bend.
    const float copies = std::max(std::ceil(rep->copies), 1.0f);
    const int count = static_cast<int>(copies);
    const int index = bundle.repeaterIndex;
    const float idx = static_cast<float>(
        rep->order == RepeaterOrder::AboveOriginal ? index : (count - 1 - index));
    float offsetLow = rep->offset;
    float offsetHigh = rep->offset;
    if (offsetMoves) {
      const auto& keys = static_cast<const TypedChannel<float>*>(out.repeaterOffsetCh)->keyframes;
      for (const auto& key : keys) {
        offsetLow = std::min(offsetLow, key.value);
        offsetHigh = std::max(offsetHigh, key.value);
      }
    }
    alphaUnclamped = (idx + offsetLow) / copies >= 0.0f && (idx + offsetHigh) / copies <= 1.0f;
  }
  return !(anchorIsZero && rotationIsFixed && copiesIsFixed && scaleIsOne && movingFactors <= 1 &&
           alphaUnclamped);
}

// The scale compounds as `pow(scale, prog)`. A registered variable carries the authored keys and each
// copy raises it to a constant exponent, which a browser evaluates exactly - so the grid is not
// needed for a scale animation either. Conditions: a positive base (a fractional exponent of a
// non-positive base is not a real number), no anchor conjugation, no rotation, and a constant
// exponent (offset / copies must not move).
// An animated offset turns the exponent into `index + offset(t)`, which `pow()` takes as a `calc()`
// expression. Two side effects have to stay out of the way first: the alpha decay clamps its
// normalized index (a kink a pair of stops cannot express) and a copy-count change moves the index
// itself. A constant alpha has no clamp to bend, so that case is trackable.
// The decay clamps its normalized index, and CSS has the same `clamp()`: with constant alpha ends the
// whole curve is one expression over the offset variable, so an animated offset no longer needs the
// grid. An alpha channel that animates would multiply two variables, which a `calc()` cannot express.
bool ApplyRepeaterTrackVars(const DomTargetBundle& bundle, BundleChannelSet& out,
                            const Repeater* rep) {
  const bool alphaIsConstant =
      out.repeaterStartAlphaCh == nullptr && out.repeaterEndAlphaCh == nullptr;
  const bool offsetTrackable = out.repeaterOffsetCh == nullptr || alphaIsConstant;
  // Two animated factors multiply into one emitted number (`rotation(t) * offset(t)`), which a
  // `calc()` cannot express, so that pair keeps the grid. The anchor is no such product: it is
  // applied as `transform-origin`, which the browser conjugates natively.
  const bool rotationTrackable =
      out.repeaterRotationCh == nullptr || out.repeaterOffsetCh == nullptr;
  // A spring segment has no CSS timing function, so a registered variable carrying raw keys would
  // linearize it; such channels keep the sampled stop path.
  const bool hasSpringTrack = ChannelHasSpringSegment(out.repeaterScaleXCh) ||
                              ChannelHasSpringSegment(out.repeaterScaleYCh) ||
                              ChannelHasSpringSegment(out.repeaterOffsetCh) ||
                              ChannelHasSpringSegment(out.repeaterRotationCh);
  const bool trackable = !hasSpringTrack &&
                         (out.repeaterScaleXCh != nullptr || out.repeaterScaleYCh != nullptr ||
                          out.repeaterOffsetCh != nullptr || out.repeaterRotationCh != nullptr) &&
                         rep->scale.x > 0.0f && rep->scale.y > 0.0f && offsetTrackable &&
                         rotationTrackable && out.repeaterCopiesCh == nullptr;
  if (!trackable) {
    return false;
  }
  const int count = static_cast<int>(std::max(std::ceil(rep->copies), 1.0f));
  const int index = bundle.repeaterIndex;
  const float exponent =
      static_cast<float>(rep->order == RepeaterOrder::AboveOriginal ? index : (count - 1 - index)) +
      rep->offset;
  // One variable per repeater, not per copy: every copy raises the same authored scale, so
  // duplicating the rule and its keys per copy would only bloat the output. The repeater's own id
  // names it; a copy's id is the fallback when the node is anonymous.
  const std::string owner = rep->id.empty() ? bundle.domId : rep->id;
  const std::string fragment = "pagx_rep_" + MakeSafeVarFragment(owner);
  out.repeaterScaleExponent = exponent;
  if (out.repeaterScaleXCh != nullptr) {
    out.repeaterScaleVarX = "--" + fragment + "-sx";
  }
  if (out.repeaterScaleYCh != nullptr) {
    out.repeaterScaleVarY = "--" + fragment + "-sy";
  }
  if (out.repeaterOffsetCh != nullptr) {
    out.repeaterOffsetVar = "--" + fragment + "-off";
  }
  if (out.repeaterRotationCh != nullptr) {
    out.repeaterRotationVar = "--" + fragment + "-rot";
  }
  out.repeaterOrigin = Point{rep->anchor.x, rep->anchor.y};
  // The copy's own rule now carries no per-frame numbers: the scale and the offset come from their
  // own variables, so a sample inserted to reconcile two channels' curves has nothing left to
  // express. A spring channel in another factor still needs its sampled stops.
  if (out.springSegments.empty()) {
    out.mixedEasingTimes.clear();
    // A curve on a stop that repeats the same declarations would only be noise.
    out.stopEasings.clear();
  }
  return true;
}

// A bundle whose only animated repeater channel is `copies` needs no grid: `n = ceil(copies)` only
// changes where the count crosses an integer, and the stops already inserted for those crossings pin
// every value in between. Sampling the pose every few frames added nothing.
bool RepeaterCopiesOnly(const BundleChannelSet& out) {
  return out.repeaterCopiesCh != nullptr && out.repeaterScaleXCh == nullptr &&
         out.repeaterScaleYCh == nullptr && out.repeaterOffsetCh == nullptr &&
         out.repeaterRotationCh == nullptr && out.repeaterStartAlphaCh == nullptr &&
         out.repeaterEndAlphaCh == nullptr && out.repeaterAnchorXCh == nullptr &&
         out.repeaterAnchorYCh == nullptr && out.repeaterPositionXCh == nullptr &&
         out.repeaterPositionYCh == nullptr;
}

// An animated anchor is affine in the pose as long as the rotation is static: the runtime's
// `T(-a) R(rot*prog) T(pos*prog) T(a)` gives `pos*prog + (I - R(rot*prog)) * a`, and with one copy
// `R` is a constant matrix. Two keys then interpolate exactly - the grid only existed because the
// anchor used to be folded into a matrix computed per frame.
bool RepeaterAnchorOnly(const BundleChannelSet& out, const Repeater* rep) {
  // A spring anchor has no CSS timing function and still needs its sampled stops.
  return (out.repeaterAnchorXCh != nullptr) != (out.repeaterAnchorYCh != nullptr) &&
         !ChannelHasSpringSegment(out.repeaterAnchorXCh) &&
         !ChannelHasSpringSegment(out.repeaterAnchorYCh) && out.repeaterCopiesCh == nullptr &&
         out.repeaterOffsetCh == nullptr && out.repeaterScaleXCh == nullptr &&
         out.repeaterScaleYCh == nullptr && out.repeaterRotationCh == nullptr &&
         out.repeaterStartAlphaCh == nullptr && out.repeaterEndAlphaCh == nullptr &&
         out.repeaterPositionXCh == nullptr && out.repeaterPositionYCh == nullptr &&
         FloatNearlyZero(rep->scale.x - 1.0f) && FloatNearlyZero(rep->scale.y - 1.0f);
}

void PlanRepeaterCopiesCrossings(BundleChannelSet& out, Frame samplingLimit) {
  if (out.repeaterCopiesCh == nullptr ||
      out.repeaterCopiesCh->valueType() != ChannelValueType::Float) {
    return;
  }
  // Crossing an integer copy count appends a copy and shifts every other copy's index, which is a
  // step in the middle of an otherwise linear channel. Stops on both sides of each crossing keep
  // that step instead of letting CSS interpolate through it.
  const auto& keys = static_cast<const TypedChannel<float>*>(out.repeaterCopiesCh)->keyframes;
  // One frame after the crossing: the stop carries the new copy layout.
  constexpr Frame CROSSING_EPSILON = 1;
  for (size_t k = 0; k + 1 < keys.size(); ++k) {
    // Only linear segments have a single crossing time; other segments are sampled at their keys.
    double v0 = keys[k].value;
    double v1 = keys[k + 1].value;
    if (v1 == v0) {
      continue;
    }
    // A key that lands exactly on an integer starts a new copy count immediately after it, so the
    // frame right after the key already shows the shifted layout.
    AddBoundedSample(out.keyTimes, keys[k].time + CROSSING_EPSILON, samplingLimit);
    for (Frame crossing : ValueCrossingFrames(out, out.repeaterCopiesCh, v0, v1, keys[k].time,
                                              keys[k + 1].time, samplingLimit)) {
      AddBoundedSample(out.keyTimes, crossing, samplingLimit);
      AddBoundedSample(out.keyTimes, crossing + CROSSING_EPSILON, samplingLimit);
    }
  }
}

void PlanRepeaterOutput(const DomTargetBundle& bundle, Frame samplingLimit, BundleChannelSet& out) {
  // Only a copy bundle has copies to place; every other bundle takes the plain route.
  bool repeaterNeedsGrid = false;
  if (!out.keyTimes.empty() && bundle.repeaterIndex >= 0) {
    repeaterNeedsGrid = true;
    const Repeater* rep = out.repeaterTarget;
    if (rep != nullptr) {
      repeaterNeedsGrid = RepeaterCompositionNeedsGrid(bundle, out, rep);
      if (ApplyRepeaterTrackVars(bundle, out, rep)) {
        repeaterNeedsGrid = false;
      }
      if (RepeaterCopiesOnly(out)) {
        repeaterNeedsGrid = false;
      }
      if (RepeaterAnchorOnly(out, rep)) {
        repeaterNeedsGrid = false;
        out.mixedEasingTimes.clear();
        out.stopEasings.clear();
      }
    }
  }
  if (repeaterNeedsGrid && !out.keyTimes.empty()) {
    constexpr Frame REPEATER_STEP = 4;
    out.sampledStops = true;
    Frame first = *out.keyTimes.begin();
    Frame last = std::min(*out.keyTimes.rbegin(), samplingLimit);
    for (Frame t = first; t <= last; t += REPEATER_STEP) {
      AddBoundedSample(out.keyTimes, t, samplingLimit);
    }
  }
  // A Repeater copy bundle drives exactly one copy; the emitter needs its index to recompose the
  // per-copy matrix.
  out.repeaterIndex = bundle.repeaterIndex;
  PlanRepeaterCopiesCrossings(out, samplingLimit);
}
void FinalizeWindow(const std::unordered_map<const Path*, Layer*>& maskPathToLayer,
                    Frame samplingLimit, BundleChannelSet& out) {
  // Keys past the window are unreachable; drop whatever the channel collection added beyond it so
  // the stop emitter never sees an out-of-range time.
  for (auto it = out.keyTimes.upper_bound(samplingLimit); it != out.keyTimes.end();) {
    it = out.keyTimes.erase(it);
  }
  if (out.keyTimes.empty() && samplingLimit >= 0 && out.boundChannels > 0) {
    // Every key sits past the window, and the channel still holds its first key's value there: the
    // runtime does not fall back to the authored value (measured on a probe whose only key is at
    // frame 100 of a 60-frame timeline - the reference shows that key's 0.3 from frame 0). One stop
    // inside the window makes the rule exist and evaluate that held value.
    out.keyTimes.insert(0);
  }
  if (out.pointPath != nullptr) {
    auto maskIt = maskPathToLayer.find(out.pointPath);
    if (maskIt != maskPathToLayer.end() && maskIt->second != nullptr &&
        maskIt->second->mask != nullptr) {
      Matrix maskMatrix = {};
      if (FindMaskPathMatrix(maskIt->second->mask, out.pointPath, {}, 0, maskMatrix)) {
        out.maskMatrix = maskMatrix;
      }
    }
  }
}

}  // namespace

BundleChannelSet CollectBundleChannels(
    PAGXDocument& doc, const DomTargetBundle& bundle,
    const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
    const std::unordered_map<const Path*, Layer*>& maskPathToLayer, Frame samplingLimit,
    float frameRate, bool suppressTrailingSpringTailAtEnd,
    const std::unordered_map<const AnimationObject*, const Animation*>& objectOwner) {
  BundleChannelSet result = {};
  result.frameRate = NormalizeFrameRate(frameRate);
  result.suppressTrailingSpringTailAtEnd = suppressTrailingSpringTailAtEnd;
  result.trailingSpringTailWindowEnd = samplingLimit;
  // Channels a matrix covers inside their own animation never reach the bundle.
  std::unordered_set<const Channel*> matrixCovered = {};
  CollectMatrixCoveredChannels(bundle, objectOwner, matrixCovered);
  ChannelTimingGroups timing = {};
  BindObjectChannels(doc, bundle, solidToPainter, matrixCovered, result, timing);
  result.keyTimes = std::move(timing.main.times);
  result.stopEasings = std::move(timing.main.easings);
  result.mixedEasingTimes = std::move(timing.main.mixed);
  result.holdPinTimes = std::move(timing.main.holdPins);
  result.holdEndsByStart = std::move(timing.main.holdEndsByStart);
  result.easingSegmentEnds = std::move(timing.main.segmentEnds);
  result.springSegments = std::move(timing.main.springSegments);
  result.steppedGroupTimes = std::move(timing.stepped.times);
  result.steppedGroupEasings = std::move(timing.stepped.easings);
  result.steppedGroupMixed = std::move(timing.stepped.mixed);
  result.steppedGroupEasingEnds = std::move(timing.stepped.segmentEnds);
  result.steppedGroupSpringSegments = std::move(timing.stepped.springSegments);
  result.opacityGroupTimes = std::move(timing.opacity.times);
  result.opacityGroupEasings = std::move(timing.opacity.easings);
  result.opacityGroupMixed = std::move(timing.opacity.mixed);
  result.opacityGroupEasingEnds = std::move(timing.opacity.segmentEnds);
  result.opacityGroupSpringSegments = std::move(timing.opacity.springSegments);
  result.transformGroupTimes = std::move(timing.transform.times);
  result.transformGroupEasings = std::move(timing.transform.easings);
  result.transformGroupMixed = std::move(timing.transform.mixed);
  result.transformGroupEasingEnds = std::move(timing.transform.segmentEnds);
  result.transformGroupSpringSegments = std::move(timing.transform.springSegments);
  result.transformGroupHoldPinTimes = std::move(timing.transform.holdPins);
  DetectTimingGroupConflicts(result);
  PlanGeometryEvents(result, samplingLimit);
  PlanRepeaterOutput(bundle, samplingLimit, result);
  FinalizeWindow(maskPathToLayer, samplingLimit, result);
  return result;
}

}  // namespace html_animation
}  // namespace pagx
