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

#include "pagx/html/animation/HTMLAnimationCompiler.h"
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelCollection.h"
#include "pagx/html/animation/HTMLAnimationChannelRoles.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/html/animation/HTMLAnimationDocumentIndex.h"
#include "pagx/html/animation/HTMLAnimationDomBundles.h"
#include "pagx/html/animation/HTMLAnimationDomEdits.h"
#include "pagx/html/animation/HTMLAnimationDomIndex.h"
#include "pagx/html/animation/HTMLAnimationGeometryCss.h"
#include "pagx/html/animation/HTMLAnimationGlyphCss.h"
#include "pagx/html/animation/HTMLAnimationKeyframes.h"
#include "pagx/html/animation/HTMLAnimationMixedLayout.h"
#include "pagx/html/animation/HTMLAnimationPaintCss.h"
#include "pagx/html/animation/HTMLAnimationRepeaterCss.h"
#include "pagx/html/animation/HTMLAnimationScalarTracks.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LayerFilter.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Text.h"
#include "pagx/utils/FrameRate.h"

namespace pagx {
namespace html_animation {

namespace {

// Whether the residual filter stage can ride on a wrapper around `id`'s own tag. The wrapper is an
// extra absolutely positioned box, so it only reproduces the host's layout when the host is itself
// pinned absolutely. The writer records that fact on the tag it emits; both the frame that has to
// inline the stage and the compiler that builds the wrapper ask this single question.
bool ResidualWrapperAvailable(
    const std::unordered_map<std::string, HTMLWriterContext::AnimationState::TagInfo>& facts,
    const std::string& id) {
  auto it = facts.find(id);
  return it != facts.end() && it->second.tagName == "div" && it->second.inlineAbsolute;
}

// Mounts that share a timeline (duration, frame rate, loop mode, offset, scope and play state) are
// grouped before bundling. Two separate animations driving one element each produced their own rule,
// and two rules that both write `transform` do not compose: CSS keeps the last one, so a slide and a
// spin authored as two animations lost the slide entirely. Merging the object lists lets the bundle
// see every channel of that element at once and emit one transform list.
struct MountGroup {
  const Animation* animation = nullptr;
  size_t scope = 0;
  int64_t offset = 0;
  bool playing = true;
  std::vector<AnimationObject*> objects = {};
  std::unordered_set<const AnimationObject*> seen = {};
  // Mount index each animation joined this group at. A skipped animation must not keep deciding the
  // playback window or the rule order, so both are re-derived from the animations that survive.
  std::unordered_map<const Animation*, size_t> sourceMountIndex = {};
  // Index of the last authored mount that joined this group. Rules have to be emitted in this order:
  // a group created early can still own the later writer, and CSS applies the claim of the last
  // `animation` in the list (mounts of 60, 120 and 60 frames can interleave).
  size_t lastMountIndex = 0;
};

bool CompareMountGroupsByLastIndex(const MountGroup& a, const MountGroup& b) {
  return a.lastMountIndex < b.lastMountIndex;
}

// One rule of one bundle: the channel view it is built from and its own window. A bundle normally
// produces one, and two when the opacity group and the transform/paint group need different timing
// functions.
struct RulePlan {
  BundleChannelSet channels = {};
  BundleTimingInfo timing = {};
};

// The rules one mount group dedupes across its bundles: identical stops share one `@keyframes` rule
// even when they come from different bundles (a per-glyph fan-out where every glyph ends up with the
// same keyframes must not emit N copies).
struct MountGroupOutput {
  std::vector<std::pair<std::string, std::string>> emittedRules = {};
  std::set<std::string> emittedRepeaterScale = {};
  std::unordered_map<const Text*, MixedLayoutCache> mixedLayouts = {};
};

// Everything one export shares across mounts: the document views, the accumulated CSS, the edit plan
// and the registries that make repeated work idempotent.
struct CompileContext {
  PAGXDocument& doc;
  HTMLWriterContext& ctx;
  const std::unordered_map<const SolidColor*, const Node*>& solidToPainter;
  const std::unordered_map<const LayerFilter*, const Layer*>& filterToLayer;
  const std::unordered_map<const Path*, Layer*>& maskPathToLayer;
  BodyTagIndex tagIndex = {};
  AnimatedTagIndex tagIndexByNode = {};
  std::map<std::pair<const Text*, size_t>, std::pair<const Animation*, Frame>> mixedMounts = {};
  std::unordered_set<std::string> warnedDashOffsets = {};
  std::string keyframesCss = {};
  int animCounter = 0;
  ElementEdits edits = {};
};

std::vector<MountGroup> CollectMountGroups(const std::vector<AnimationMount>& mounts) {
  std::vector<MountGroup> groups;
  std::map<std::tuple<int64_t, float, int, size_t, int64_t, bool>, size_t> groupIndex;
  size_t mountIndex = 0;
  int64_t unmergeableSerial = 0;
  for (const auto& mount : mounts) {
    size_t thisMountIndex = mountIndex++;
    const auto* anim = mount.animation;
    if (anim->duration <= 0 || anim->objects.empty()) {
      continue;
    }
    // The duration stays out of the key: a timeline that only differs by length shares one rule
    // whose window is the longest one, and the shorter timeline's channels freeze on their last
    // key. That is what the runtime does once a Once timeline ends, and it is the only way to keep
    // a translation from one timeline and a rotation from another in one `transform`.
    int64_t mergeKey = 0;
    // Only a Once timeline can share a longer window: it freezes on its last key when its own
    // duration ends. A Loop / PingPong timeline has a period, and stretching it to another
    // timeline's window would change that period, so its duration stays part of the key —
    // identical loops still share one rule, different ones do not.
    if (AnimationHasKeysPastEnd(anim)) {
      // The serial and the loop period below are different meanings and must not collide in the
      // same integer: a serial of 60 would look like a 60-frame loop. Serial stays negative.
      mergeKey = -++unmergeableSerial;
    } else if (anim->loop != LoopMode::Once) {
      mergeKey = std::max<int64_t>(static_cast<int64_t>(anim->duration), 1);
    }
    auto key =
        std::make_tuple(mergeKey, NormalizeFrameRate(anim->frameRate), static_cast<int>(anim->loop),
                        mount.scope, mount.offset, mount.playing);
    auto it = groupIndex.find(key);
    if (it == groupIndex.end()) {
      it = groupIndex.emplace(key, groups.size()).first;
      MountGroup group = {};
      group.animation = anim;
      group.scope = mount.scope;
      group.offset = mount.offset;
      group.playing = mount.playing;
      groups.push_back(std::move(group));
    }
    auto& group = groups[it->second];
    group.lastMountIndex = thisMountIndex;
    group.sourceMountIndex[anim] = thisMountIndex;
    // The rule's window is the longest timeline in the group; every shorter one holds its end value.
    if (anim->duration > group.animation->duration) {
      group.animation = anim;
    }
    for (auto* obj : anim->objects) {
      if (obj != nullptr && group.seen.insert(obj).second) {
        group.objects.push_back(obj);
      }
    }
  }
  std::stable_sort(groups.begin(), groups.end(), CompareMountGroupsByLastIndex);
  return groups;
}

void RecordElementAnimation(ElementEdits& edits, const std::string& elementId,
                            const std::vector<std::string>& decls) {
  if (edits.animDecls.find(elementId) == edits.animDecls.end()) {
    edits.idOrder.push_back(elementId);
  }
  for (const auto& decl : decls) {
    edits.animDecls[elementId].push_back(decl);
  }
}

void AppendRulePlan(std::vector<RulePlan>& plans, const BundleChannelSet& channels,
                    const BundleTimingInfo& timing) {
  if (channels.keyTimes.empty()) {
    return;
  }
  RulePlan plan = {};
  plan.channels = channels;
  plan.timing = timing;
  if (plan.channels.suppressTrailingSpringTailAtEnd) {
    plan.channels.trailingSpringTailWindowEnd = timing.bundleShiftFrames + timing.effectiveDuration;
  }
  plans.push_back(std::move(plan));
}

std::vector<RulePlan> PlanBundleRules(const BundleChannelSet& chSet, const BundleTimingInfo& timing,
                                      const Animation* anim, int64_t offset) {
  std::vector<RulePlan> plans;
  if (!chSet.crossGroupConflict && !chSet.steppedConflict) {
    BundleChannelSet single = chSet;
    if (!chSet.steppedGroupTimes.empty()) {
      single.propertyGroups |= 4;
    }
    plans.push_back({single, timing});
    return plans;
  }
  if (chSet.steppedConflict) {
    BundleChannelSet steppedSet = chSet;
    steppedSet.propertyGroups = 4;
    steppedSet.keyTimes = chSet.steppedGroupTimes;
    steppedSet.stopEasings = chSet.steppedGroupEasings;
    steppedSet.mixedEasingTimes = chSet.steppedGroupMixed;
    steppedSet.easingSegmentEnds = chSet.steppedGroupEasingEnds;
    steppedSet.springSegments = chSet.steppedGroupSpringSegments;
    AppendRulePlan(plans, steppedSet, ComputeBundleTiming(anim, offset, steppedSet));
    // The stepped channels got their own rule; everything else in the bundle still has to be
    // emitted. Without this the transform (or paint) group disappeared entirely whenever a hold key
    // sat next to a linear channel - a sliding box simply stopped moving.
    BundleChannelSet restAfterStepped = chSet;
    restAfterStepped.propertyGroups = 2;
    restAfterStepped.holdPinTimes = chSet.transformGroupHoldPinTimes;
    if (!chSet.transformGroupTimes.empty()) {
      restAfterStepped.keyTimes = chSet.transformGroupTimes;
      restAfterStepped.stopEasings = chSet.transformGroupEasings;
      restAfterStepped.mixedEasingTimes = chSet.transformGroupMixed;
      restAfterStepped.easingSegmentEnds = chSet.transformGroupEasingEnds;
      restAfterStepped.springSegments = chSet.transformGroupSpringSegments;
    }
    AppendRulePlan(plans, restAfterStepped, ComputeBundleTiming(anim, offset, restAfterStepped));
  }
  if (chSet.crossGroupConflict) {
    BundleChannelSet opacitySet = chSet;
    opacitySet.propertyGroups = 1;
    opacitySet.keyTimes = chSet.opacityGroupTimes;
    opacitySet.stopEasings = chSet.opacityGroupEasings;
    opacitySet.mixedEasingTimes = chSet.opacityGroupMixed;
    opacitySet.easingSegmentEnds = chSet.opacityGroupEasingEnds;
    opacitySet.springSegments = chSet.opacityGroupSpringSegments;
    opacitySet.holdPinTimes = {};
    AppendRulePlan(plans, opacitySet, ComputeBundleTiming(anim, offset, opacitySet));
    BundleChannelSet restSet = chSet;
    restSet.propertyGroups = 2;
    restSet.keyTimes = chSet.transformGroupTimes;
    restSet.stopEasings = chSet.transformGroupEasings;
    restSet.mixedEasingTimes = chSet.transformGroupMixed;
    restSet.easingSegmentEnds = chSet.transformGroupEasingEnds;
    restSet.springSegments = chSet.transformGroupSpringSegments;
    restSet.holdPinTimes = chSet.transformGroupHoldPinTimes;
    AppendRulePlan(plans, restSet, ComputeBundleTiming(anim, offset, restSet));
    return plans;
  }
  // Opacity agrees with the rest on the curve, so it stays in the same rule.
  BundleChannelSet restSet = chSet;
  restSet.propertyGroups = 3;
  restSet.keyTimes = chSet.transformGroupTimes;
  restSet.stopEasings = chSet.transformGroupEasings;
  restSet.mixedEasingTimes = chSet.transformGroupMixed;
  restSet.easingSegmentEnds = chSet.transformGroupEasingEnds;
  restSet.springSegments = chSet.transformGroupSpringSegments;
  restSet.holdPinTimes = chSet.transformGroupHoldPinTimes;
  for (Frame frame : chSet.opacityGroupTimes) {
    restSet.keyTimes.insert(frame);
  }
  for (const auto& easing : chSet.opacityGroupEasings) {
    restSet.stopEasings.insert(easing);
  }
  for (const auto& ends : chSet.opacityGroupEasingEnds) {
    restSet.easingSegmentEnds.insert(ends);
  }
  for (const auto& spring : chSet.opacityGroupSpringSegments) {
    MergeSpringSegmentRange(restSet.springSegments, spring.first, spring.second);
  }
  for (Frame frame : chSet.opacityGroupMixed) {
    restSet.mixedEasingTimes.insert(frame);
  }
  AppendRulePlan(plans, restSet, ComputeBundleTiming(anim, offset, restSet));
  return plans;
}

bool CompileMaskBundle(CompileContext& c, const MountGroup& group, const DomTargetBundle& bundle,
                       const BundleChannelSet& chSet, const BundleTimingInfo& timing,
                       const std::vector<BundleElement>& elements) {
  // A mask source renders inside the masked element's inline <mask>: its geometry animates on its
  // own tag, with the same inline declaration every other target uses. A coverage mask must never be
  // rewritten as a clip polygon, which would drop its paint.
  const Frame windowStart = timing.bundleShiftFrames;
  const Frame windowEnd = windowStart + timing.effectiveDuration;
  std::set<Frame> stopTimes;
  for (Frame t : chSet.keyTimes) {
    if (t >= windowStart && t <= windowEnd) {
      stopTimes.insert(t);
    }
  }
  for (Frame pin : chSet.holdPinTimes) {
    if (pin > windowStart && pin <= windowEnd) {
      stopTimes.insert(pin);
    }
  }
  stopTimes.insert(windowStart);
  stopTimes.insert(windowEnd);
  bool springSampled = false;
  AddSpringSampleStops(chSet, windowStart, windowEnd, stopTimes, &springSampled);
  std::string stops;
  for (Frame t : stopTimes) {
    // The tag already carries the mask's ancestor transform; d stays in its own frame.
    std::string d = RebuildAnimatedPathSVGString(bundle.maskPath, chSet.pointX, chSet.pointY,
                                                 EvalFrameFor(chSet, t), chSet);
    Frame relTime = (t >= windowStart) ? (t - windowStart) : 0;
    // The mask writes `d` directly instead of going through the CSS emitters, so it has to carry its
    // own timing: a hold key on a mask point used to be sampled like any other and the vertex crept
    // toward the next key instead of jumping at the key after the hold.
    std::string timingDecl;
    AppendStopTimingFunction(chSet, t, timingDecl);
    std::string body = "d: path(\"" + d + "\");";
    if (!timingDecl.empty()) {
      body += " " + timingDecl + ";";
    }
    stops += "  " + FormatPercent(relTime, timing.effectiveDuration) + " { " + body + " }\n";
  }
  // The mask path resolves to exactly one tag, so every rule of this bundle lands on it.
  const std::string& maskId = elements.front().id;
  std::string kfName = MakeSafeKeyframesName(maskId, c.animCounter++);
  if (springSampled) {
    c.keyframesCss +=
        "/* approximated: spring easing sampled into linear stops, not a source event */\n";
  }
  c.keyframesCss += "@keyframes " + kfName + " {\n" + stops + "}\n";
  RecordElementAnimation(
      c.edits, maskId,
      {BuildAnimationShorthand(group.animation, kfName, timing, group.offset, group.scope != 0)});
  return true;
}

// Whether a bundle drives any key of its own. `Skip` means it has nothing to compile (no key inside
// its window), `Failed` carries an error the context already recorded.
enum class BundlePlan { Skip, Ready, Failed };

void ApplyDashTrimFallback(CompileContext& context, const BundleElement& element,
                           BundleChannelSet& channels) {
  const auto facts = context.ctx.animation.tagFacts.find(element.id);
  if (facts == context.ctx.animation.tagFacts.end()) {
    return;
  }
  // The writer chose dash over trim for a real dashed paint. That per-tag decision is known before
  // any mount is compiled, so rule order cannot let a discarded trim overwrite a retained dash.
  if (facts->second.hasDashes) {
    channels.trimStartCh = nullptr;
    channels.trimEndCh = nullptr;
    channels.trimOffsetCh = nullptr;
    channels.trimTarget = nullptr;
    return;
  }
  const bool hasTrim = facts->second.hasTrimWindow || channels.trimStartCh != nullptr ||
                       channels.trimEndCh != nullptr || channels.trimOffsetCh != nullptr;
  if (hasTrim && channels.dashOffsetCh != nullptr) {
    if ((channels.propertyGroups & 2) != 0 && context.warnedDashOffsets.insert(element.id).second) {
      context.ctx.addWarning(
          "HTMLExporter: warning: stroke dashOffset was ignored on solid paint '" + element.id +
          "'; trim was retained.");
    }
    channels.dashOffsetCh = nullptr;
  }
}

bool PrepareRuleChannels(CompileContext& c, const DomTargetBundle& bundle,
                         const BundleElement& element, const BundleChannelSet& ruleSet,
                         const Layer* alphaHost, BundleChannelSet& stopSet) {
  ApplyDashTrimFallback(c, element, stopSet);
  if (ruleSet.fauxBoldCh != nullptr) {
    // The emulation and a real Stroke write the same width variable. When the span has a real
    // outline the emulation adds to its width instead of replacing it; when that width is animated
    // the stroke owns the variable and the emulation stands down. The width is the one the span
    // recorded when it wrote the outline, not a value read back from the markup.
    auto factIt = c.ctx.animation.tagFacts.find(element.id);
    if (factIt != c.ctx.animation.tagFacts.end() && factIt->second.textStrokeWidth >= 0.0f) {
      stopSet.hasFauxBoldBaseWidth = true;
      stopSet.fauxBoldBaseWidth = factIt->second.textStrokeWidth;
    }
  }
  if (!bundle.residualFilterId.empty()) {
    // Exactly one of the two routes carries the stage: the wrapper, or this element's own filter
    // list. A host with no record is not a candidate for the wrapper, so the stage stays inline
    // rather than being applied twice.
    stopSet.residualInline = !ResidualWrapperAvailable(c.ctx.animation.tagFacts, element.id);
  }
  const bool fadeOnPaints = ruleSet.alphaCh != nullptr && LayerFadesOnPaints(alphaHost);
  if (fadeOnPaints) {
    auto fadeNameIt = c.ctx.fadeVarNames.find(alphaHost);
    if (fadeNameIt != c.ctx.fadeVarNames.end()) {
      stopSet.fadeVarName = fadeNameIt->second;
      c.edits.fadeVariable = true;
      c.edits.fadeVariableNames.insert(fadeNameIt->second);
    }
  }
  return true;
}

// A pure translation becomes per-channel tracks instead of one baked rule. Returns false when the
// bundle does not take that route, so the caller falls through to the stop assembly.
bool TryPoseTrackRoute(CompileContext& c, const MountGroup& group, const DomTargetBundle& bundle,
                       const BundleElement& element, const BundleChannelSet& stopSet,
                       const BundleTimingInfo& ruleTiming, bool singleRule) {
  std::string poseBaseDecl;
  std::vector<std::string> poseTrackDecls;
  if (!IsPureTranslationBundle(c.doc, bundle) ||
      !EmitPoseTrackRules(bundle, stopSet, ruleTiming, element.tagName, singleRule, group.offset,
                          group.scope != 0, group.animation, c.animCounter, c.keyframesCss,
                          poseTrackDecls, poseBaseDecl, c.edits.registeredVars)) {
    return false;
  }
  RecordElementAnimation(c.edits, element.id, poseTrackDecls);
  if (!poseBaseDecl.empty()) {
    c.edits.baseDecls[element.id] = poseBaseDecl;
  }
  return true;
}

// Only an element whose own filter is animated gets the wrapper: the reference must leave the
// animated declaration, and without an animated declaration the static filter already holds the full
// chain (wrapping then would blend twice).
void RecordResidualWrapperRoute(CompileContext& c, const DomTargetBundle& bundle,
                                const BundleChannelSet& chSet, const BundleElement& element,
                                const BundleChannelSet& stopSet) {
  if (!chSet.hasFilterAnim || bundle.residualFilterId.empty() || stopSet.residualInline) {
    return;
  }
  // Only the wrapper route produces a wrap request: the inline route already carries the stage in
  // the element's own filter list, and re-testing that decision here is how the two sides drifted
  // apart.
  const auto factIt = c.ctx.animation.tagFacts.find(element.id);
  // An inner box can only move the whole residual group to the front, and only when it sits exactly
  // on the host's box. A split chain, or a host whose own padding would offset the box, keeps the
  // outer route instead of silently reordering the authored chain.
  const bool residualFirst = factIt != c.ctx.animation.tagFacts.end() &&
                             factIt->second.residualPrecedesAnimated &&
                             !factIt->second.residualChainSplit && !factIt->second.hasPadding &&
                             !factIt->second.isLayoutContainer;
  if (residualFirst) {
    c.edits.residualInnerWrappers[element.id] = bundle.residualFilterId;
  } else {
    c.edits.residualFilterWrappers[element.id] = bundle.residualFilterId;
  }
}

// The stop assembly of one rule: the stops themselves, the repeater's registered scale tracks, the
// `@keyframes` rule (shared with an identical one already emitted for this mount group), and the
// element's `animation:` declaration plus the wrapper the residual filter stage needs.
bool EmitStopsAndRule(CompileContext& c, const MountGroup& group, const DomTargetBundle& bundle,
                      const BundleChannelSet& chSet, const BundleElement& element,
                      BundleChannelSet& stopSet, const BundleTimingInfo& ruleTiming,
                      const MixedLayoutCache* mixedLayout, MountGroupOutput& out,
                      bool& needsZeroOrigin, bool& movesExtent) {
  const auto* anim = group.animation;
  const bool smoothClip =
      element.tagName == "div" && bundle.primaryHost != nullptr &&
      bundle.primaryHost->nodeType() == NodeType::Rectangle &&
      static_cast<const Rectangle*>(bundle.primaryHost)->resolvedSmoothness() > 0;
  if (element.tagName == "path" || smoothClip) {
    PlanRectanglePathStops(bundle, ruleTiming, stopSet);
  }
  const bool gridSampled = stopSet.sampledStops;
  bool glyphSampled = false;
  bool springSampled = false;
  std::string stops =
      mixedLayout != nullptr
          ? MixedGlyphStops(stopSet, ruleTiming, *mixedLayout)
          : EmitBundleKeyframeStops(bundle, stopSet, ruleTiming, element.tagName, needsZeroOrigin,
                                    movesExtent, &glyphSampled, &springSampled);
  if (!StopsDeclareSomething(stops)) {
    return true;
  }
  const bool sampledGrid = gridSampled || glyphSampled || mixedLayout != nullptr;
  if (sampledGrid || springSampled) {
    stopSet.sampledStops = true;
  }
  const std::string scaleKey = stopSet.repeaterScaleVarX + stopSet.repeaterScaleVarY +
                               stopSet.repeaterOffsetVar + stopSet.repeaterRotationVar;
  if (!scaleKey.empty()) {
    const bool firstCopy = out.emittedRepeaterScale.insert(scaleKey).second;
    std::vector<std::string> scaleDecls;
    if (EmitRepeaterScaleTracks(stopSet, ruleTiming, group.offset, group.scope != 0, anim,
                                firstCopy, c.keyframesCss, scaleDecls, c.edits.registeredVars,
                                c.edits.registeredVarInitials)) {
      RecordElementAnimation(c.edits, element.id, scaleDecls);
    }
  }
  std::string kfName;
  for (const auto& rule : out.emittedRules) {
    if (rule.first == stops) {
      kfName = rule.second;
      break;
    }
  }
  if (kfName.empty()) {
    kfName = MakeSafeKeyframesName(bundle.domId, c.animCounter++);
    if (sampledGrid) {
      // Declared approximation: the stops below are a 4-frame grid, not source events.
      c.keyframesCss += "/* approximated: sampled every 4 frames (step=4), not a source event */\n";
    }
    if (springSampled) {
      c.keyframesCss +=
          "/* approximated: spring easing sampled into linear stops, not a source event */\n";
    }
    c.keyframesCss += "@keyframes " + kfName + " {\n" + stops + "}\n";
    out.emittedRules.emplace_back(stops, kfName);
  }
  const std::string shorthand =
      BuildAnimationShorthand(anim, kfName, ruleTiming, group.offset, group.scope != 0);
  RecordElementAnimation(c.edits, element.id, {shorthand});
  if (!IsSvgShapeTag(element.tagName)) {
    unsigned drivers = 0;
    if (chSet.strokeWidthCh != nullptr) {
      drivers |= ElementEdits::RealStrokeWidth;
    }
    if (chSet.fauxBoldCh != nullptr) {
      drivers |= ElementEdits::FauxBoldWidth;
    }
    if (drivers != 0) {
      c.edits.textStrokeWidthVars[element.id] |= drivers;
    }
  }
  RecordResidualWrapperRoute(c, bundle, chSet, element, stopSet);
  return true;
}

bool CompileRuleForElement(CompileContext& c, const MountGroup& group,
                           const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                           const BundleElement& element, const RulePlan& plan,
                           const MixedLayoutCache* mixedLayout, bool singleRule,
                           MountGroupOutput& out, bool& needsZeroOrigin, bool& movesExtent) {
  const BundleChannelSet& ruleSet = plan.channels;
  const BundleTimingInfo& ruleTiming = plan.timing;
  // `groupOpacity=false` means the runtime multiplies the alpha into every child, not into one group
  // surface: two overlapping children at 0.5 composite to 0.75 that way and to 0.5 through a
  // container opacity. The opacity half of the rule therefore reaches the paints inside the layer
  // instead of the layer itself. A rule that writes nothing but `opacity` is the alpha half; with an
  // empty rest group it is the only thing the bundle drives.
  const auto* alphaHost =
      bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::Layer
          ? static_cast<const Layer*>(bundle.primaryHost)
          : nullptr;
  // A `groupOpacity=false` layer multiplies its alpha into every paint, not into one group surface:
  // two overlapping paints at 0.5 composite to 0.75 that way and to 0.5 through a container opacity.
  // The rule therefore publishes the registered variable the paints read, which keeps one rule for
  // the layer and needs no selector to find them.
  BundleChannelSet stopSet = ruleSet;
  if (!PrepareRuleChannels(c, bundle, element, ruleSet, alphaHost, stopSet)) {
    return false;
  }
  // An outside-stroke clip outline mirrors the painted shape's geometry, preceded by its padded
  // bounds. The writer recorded which tags are those clip outlines when it emitted the <clipPath>.
  auto tagFactsIt = c.ctx.animation.tagFacts.find(element.id);
  if (tagFactsIt != c.ctx.animation.tagFacts.end() && tagFactsIt->second.strokeClipOutside) {
    stopSet.strokeClipOutside = true;
    stopSet.strokeClipPad = tagFactsIt->second.strokeClipPad;
  }
  if (TryPoseTrackRoute(c, group, bundle, element, stopSet, ruleTiming, singleRule)) {
    return true;
  }
  return EmitStopsAndRule(c, group, bundle, chSet, element, stopSet, ruleTiming, mixedLayout, out,
                          needsZeroOrigin, movesExtent);
}

// Fills in what a bundle compiles from: the bound channels, the rounded box or flattened shape its
// `d` route needs, its window, and the mixed layout cache a composed glyph shares with its siblings.
BundlePlan PrepareBundleChannels(CompileContext& c, const MountGroup& group,
                                 const DomTargetBundle& bundle, MountGroupOutput& out,
                                 BundleChannelSet& chSet, BundleTimingInfo& timing,
                                 const MixedLayoutCache*& mixedLayout, std::string& failureReason,
                                 bool& wholeMountFailure) {
  const auto* anim = group.animation;
  // A paused mount still has to publish the pose it holds: omitting the rule fell back to the
  // authored static value, which differs from the paused frame whenever the first key does. Every
  // rule below collapses onto that frame.
  const bool pausedMount = !group.playing;
  chSet = CollectBundleChannels(c.doc, bundle, c.solidToPainter, c.maskPathToLayer, anim->duration,
                                NormalizeFrameRate(anim->frameRate), anim->loop == LoopMode::Once,
                                c.ctx.animation.objectOwner);
  if (bundle.rangeGlyphIndex >= 0) {
    chSet.rangeGlyph = &c.ctx.animation.rangeSelectorGlyphs[bundle.rangeGlyphIndex];
  }
  if (chSet.roundCornerTarget != nullptr) {
    auto shapeIt = c.ctx.animation.roundCornerShapes.find(chSet.roundCornerTarget);
    if (shapeIt != c.ctx.animation.roundCornerShapes.end()) {
      // Record the rounded box either way: the CSS route needs its size, the `d` route needs its
      // geometry.
      chSet.roundCornerShape = shapeIt->second;
    }
  }
  // Every route that rebuilds `d` needs the matrix a flattened Group baked into the static path: the
  // modifier's shape, a Polystar outline, or a Path whose own points move.
  const Element* rebuiltShape = chSet.roundCornerShape;
  if (rebuiltShape == nullptr && bundle.primaryHost != nullptr) {
    // A flattened Group bakes its matrix into every shape it contains, and Rectangle geometry or
    // corner channels rebuild that outline through `d` as well, so every flattened shape host needs
    // the same matrix rather than only Polystar.
    const auto type = bundle.primaryHost->nodeType();
    if (type == NodeType::Rectangle || type == NodeType::Ellipse || type == NodeType::Path ||
        type == NodeType::Polystar) {
      rebuiltShape = static_cast<const Element*>(bundle.primaryHost);
    }
  }
  if (rebuiltShape == nullptr && chSet.pointPath != nullptr) {
    rebuiltShape = chSet.pointPath;
  }
  auto matrixIt = rebuiltShape != nullptr ? c.ctx.animation.bakedShapeMatrices.find(rebuiltShape)
                                          : c.ctx.animation.bakedShapeMatrices.end();
  if (matrixIt != c.ctx.animation.bakedShapeMatrices.end()) {
    chSet.hasShapeMatrix = true;
    chSet.shapeMatrix = matrixIt->second;
  }
  if (chSet.keyTimes.empty()) {
    return BundlePlan::Skip;
  }
  timing = ComputeBundleTiming(anim, group.offset, chSet);
  if (anim->loop == LoopMode::Once) {
    chSet.suppressTrailingSpringTailAtEnd = true;
    chSet.trailingSpringTailWindowEnd = timing.bundleShiftFrames + timing.effectiveDuration;
  }
  if (pausedMount) {
    // Layout and every keyed output must evaluate the same held frame.
    chSet.pausedFrame = PausedPoseFrame(timing);
  }
  if (bundle.composedGlyph && timing.effectiveDuration > 0) {
    const auto* owner = chSet.rangeGlyph->ownerText;
    auto key = std::make_pair(owner, group.scope);
    auto identity = std::make_pair(anim, group.offset);
    auto previous = c.mixedMounts.find(key);
    if (previous != c.mixedMounts.end() && previous->second != identity) {
      failureReason = "mixed text channels must share one animation mount";
      wholeMountFailure = true;
      return BundlePlan::Failed;
    }
    auto found = out.mixedLayouts.find(owner);
    if (found == out.mixedLayouts.end()) {
      MixedLayoutCache layout;
      if (!BuildMixedLayoutFrames(c.doc, chSet, timing, layout, c.ctx, failureReason)) {
        return BundlePlan::Failed;
      }
      found = out.mixedLayouts.emplace(owner, std::move(layout)).first;
    } else if (found->second.fontSizeChannel != chSet.fontSizeCh ||
               found->second.spacingChannel != chSet.letterSpacingCh) {
      failureReason = "mixed text animation has conflicting layout channels";
      return BundlePlan::Failed;
    }
    c.mixedMounts[key] = identity;
    mixedLayout = &found->second;
    chSet.crossGroupConflict = false;
    chSet.steppedConflict = false;
  }
  return BundlePlan::Ready;
}

// Two things can expand SVG paint beyond its static viewBox: a wider stroke, and a geometry rewrite
// the emitter reported (`d`, size or position). Other paint channels (color, opacity, dash offset) do
// not change the viewport-sized extent.
void ApplyBundleEdits(CompileContext& c, const BundleChannelSet& chSet,
                      const std::vector<BundleElement>& elements, bool needsZeroOrigin,
                      bool movesExtent) {
  if (needsZeroOrigin) {
    for (const auto& element : elements) {
      c.edits.needsZeroOrigin[element.id] = true;
    }
  }
  if (chSet.strokeWidthCh != nullptr || movesExtent) {
    for (const auto& element : elements) {
      c.edits.liftsSvgClip[element.id] = true;
    }
  }
}

void CompileBundle(CompileContext& c, const MountGroup& group, const DomTargetBundle& bundle,
                   MountGroupOutput& out) {
  auto elements = FindBundleElementsForNode(c.tagIndex.nameById, c.tagIndexByNode, bundle,
                                            group.scope, c.ctx.animation.maskPathIds);
  if (elements.empty()) {
    return;
  }
  BundleChannelSet chSet = {};
  BundleTimingInfo timing = {};
  const MixedLayoutCache* mixedLayout = nullptr;
  std::string failureReason;
  bool wholeMountFailure = false;
  const BundlePlan plan = PrepareBundleChannels(c, group, bundle, out, chSet, timing, mixedLayout,
                                                failureReason, wholeMountFailure);
  if (plan != BundlePlan::Ready) {
    return;
  }
  if (bundle.maskPath != nullptr) {
    CompileMaskBundle(c, group, bundle, chSet, timing, elements);
    return;
  }
  // One animated node can render into tags of different kinds (a Fill painting both a box and a text
  // span), and paint channels map to a different CSS property per kind. Keyframes are therefore
  // generated per tag name, and kinds that produce identical stops share one rule.
  bool needsZeroOrigin = false;
  // Set while the stops are generated when any of them rewrites the outline or the box, which can
  // paint outside the static bounding box the hosting <svg> is sized for.
  bool movesExtent = false;
  const std::vector<RulePlan> plans = PlanBundleRules(chSet, timing, group.animation, group.offset);
  for (const auto& element : elements) {
    for (const auto& rulePlan : plans) {
      CompileRuleForElement(c, group, bundle, chSet, element, rulePlan, mixedLayout,
                            plans.size() == 1, out, needsZeroOrigin, movesExtent);
    }
  }
  ApplyBundleEdits(c, chSet, elements, needsZeroOrigin, movesExtent);
}

// The Text one bundle belongs to: the composed glyph's owner, the Text a plain bundle styles, or
// the Text whose modifier / selector a fanned-out bundle drives. Skipping a target drops every
// bundle this resolves to, so a text never keeps a fraction of its animation.
const Text* OwningText(const CompileContext& c, const DomTargetBundle& bundle) {
  const auto& glyphs = c.ctx.animation.rangeSelectorGlyphs;
  if (bundle.rangeGlyphIndex >= 0 && static_cast<size_t>(bundle.rangeGlyphIndex) < glyphs.size()) {
    return glyphs[bundle.rangeGlyphIndex].ownerText;
  }
  return TextOfTarget(c.ctx, bundle.primaryHost);
}

// The single animation behind one bundle, or nullptr when several animations contributed to it.
const Animation* SingleSourceOf(const CompileContext& c, const DomTargetBundle& bundle) {
  const Animation* source = nullptr;
  for (const auto* obj : bundle.objects) {
    auto it = c.ctx.animation.objectOwner.find(obj);
    if (it == c.ctx.animation.objectOwner.end() || it->second == nullptr) {
      continue;
    }
    if (source == nullptr) {
      source = it->second;
    } else if (source != it->second) {
      return nullptr;
    }
  }
  return source;
}

// The animation whose objects drive the layout channels of this bundle. A layout failure can only
// come from them, so they are the ones to blame even when the bundle mixes several animations.
const Animation* LayoutFailureSource(const CompileContext& c, const DomTargetBundle& bundle) {
  for (const auto* obj : bundle.objects) {
    if (obj == nullptr || !AnimatesLayoutChannel(obj)) {
      continue;
    }
    auto it = c.ctx.animation.objectOwner.find(obj);
    if (it != c.ctx.animation.objectOwner.end() && it->second != nullptr) {
      return it->second;
    }
  }
  return SingleSourceOf(c, bundle);
}

// Judges every composed bundle of one Text before any of them emits a rule: a channel set that only
// the last glyph conflicts with must not leave the earlier glyphs animated. The mixed layout a
// passing owner builds is cached in `out` and reused by the emit pass. A failed judgement restores
// the mount it registered, so the next animation is not rejected against a mount that never emitted.
bool JudgeComposedText(CompileContext& c, const MountGroup& group,
                       const std::vector<DomTargetBundle>& bundles,
                       const std::vector<size_t>& memberIndices, const Text& owner,
                       MountGroupOutput& out, const Animation** failedSource, bool& wholeMount,
                       std::string& failureReason) {
  const auto key = std::make_pair(&owner, group.scope);
  auto saved = c.mixedMounts.find(key);
  const bool hadSaved = saved != c.mixedMounts.end();
  const std::pair<const Animation*, int64_t> savedIdentity =
      hadSaved ? saved->second : std::pair<const Animation*, int64_t>{};
  for (size_t index : memberIndices) {
    if (!bundles[index].composedGlyph) {
      continue;
    }
    BundleChannelSet chSet = {};
    BundleTimingInfo timing = {};
    const MixedLayoutCache* mixedLayout = nullptr;
    bool wholeMountFailure = false;
    if (PrepareBundleChannels(c, group, bundles[index], out, chSet, timing, mixedLayout,
                              failureReason, wholeMountFailure) == BundlePlan::Failed) {
      wholeMount = wholeMountFailure;
      if (failedSource != nullptr) {
        *failedSource = LayoutFailureSource(c, bundles[index]);
      }
      if (hadSaved) {
        c.mixedMounts[key] = savedIdentity;
      } else {
        c.mixedMounts.erase(key);
      }
      return false;
    }
  }
  return true;
}

// The window and the rule order belong to the animations that still have objects, not to the
// longest one the merge happened to see: a skipped animation must not stretch another one's
// playback or push its rule later.
void RecomputeGroupTimeline(const CompileContext& c, MountGroup& group) {
  const Animation* playback = nullptr;
  size_t liveLastMount = 0;
  bool hasLiveMount = false;
  for (auto* obj : group.objects) {
    auto sourceIt = c.ctx.animation.objectOwner.find(obj);
    if (sourceIt == c.ctx.animation.objectOwner.end() || sourceIt->second == nullptr) {
      continue;
    }
    const Animation* source = sourceIt->second;
    if (playback == nullptr || source->duration > playback->duration) {
      playback = source;
    }
    auto mountIt = group.sourceMountIndex.find(source);
    if (mountIt == group.sourceMountIndex.end()) {
      continue;
    }
    liveLastMount = hasLiveMount ? std::max(liveLastMount, mountIt->second) : mountIt->second;
    hasLiveMount = true;
  }
  if (playback != nullptr) {
    group.animation = playback;
  }
  if (hasLiveMount) {
    group.lastMountIndex = liveLastMount;
  }
}

void CompileMountGroup(CompileContext& c, MountGroup& group) {
  std::vector<DomTargetBundle> bundles = {};
  std::unordered_map<const Text*, std::vector<size_t>> ownerBundles = {};
  std::unordered_set<const Text*> skipped = {};
  MountGroupOutput out = {};

  // Judgement runs before anything emits. A layout failure inside the mount is blamed on the
  // animation driving the layout channel; its objects are removed and the mount is re-bundled, so
  // the animations that survive keep their rules. A cross-mount conflict, or a failure with no
  // single owner, costs the whole mount's contribution to that Text instead.
  constexpr int MAX_REBUILDS = 8;
  for (int attempt = 0;; ++attempt) {
    bundles =
        GroupObjectsIntoDomBundles(c.doc, group.animation, c.ctx, c.solidToPainter, c.filterToLayer,
                                   c.maskPathToLayer, group.scope, &group.objects);
    MergeBundlesByDomId(bundles);
    for (auto& bundle : bundles) {
      if (bundle.primaryHost == nullptr || bundle.primaryHost->nodeType() != NodeType::Layer) {
        continue;
      }
      const auto* hostLayerNode = static_cast<const Layer*>(bundle.primaryHost);
      bundle.primaryHostPlacedByFlex = c.ctx.animation.flexItems.count(hostLayerNode) > 0;
      bundle.primaryHostPositionZeroed =
          c.ctx.animation.poseDrivenLayers.count(hostLayerNode) > 0 ||
          c.ctx.animation.matrixDrivenLayers.count(hostLayerNode) > 0;
    }
    ownerBundles.clear();
    for (size_t index = 0; index < bundles.size(); ++index) {
      const Text* owner = OwningText(c, bundles[index]);
      if (owner != nullptr) {
        ownerBundles[owner].push_back(index);
      }
    }

    out = {};
    skipped.clear();
    const Animation* rebuild = nullptr;
    std::unordered_set<const Text*> judged = {};
    for (size_t index = 0; index < bundles.size(); ++index) {
      const Text* owner = OwningText(c, bundles[index]);
      if (owner == nullptr || !judged.insert(owner).second) {
        continue;
      }
      bool wholeMount = false;
      const Animation* failedSource = nullptr;
      std::string failureReason;
      if (JudgeComposedText(c, group, bundles, ownerBundles[owner], *owner, out, &failedSource,
                            wholeMount, failureReason)) {
        continue;
      }
      // A later animation of the same Text must build its own layout, not reuse a rejected one.
      out.mixedLayouts.erase(owner);
      if (!wholeMount && failedSource != nullptr) {
        ReportSkippedAnimationTarget(c.ctx, *failedSource, *owner, failureReason);
        rebuild = failedSource;
        break;
      }
      ReportSkippedAnimationMount(c.ctx, *group.animation, *owner, failureReason);
      skipped.insert(owner);
    }
    if (rebuild == nullptr || attempt >= MAX_REBUILDS) {
      break;
    }
    std::vector<AnimationObject*> kept = {};
    for (auto* obj : group.objects) {
      auto it = c.ctx.animation.objectOwner.find(obj);
      if (it != c.ctx.animation.objectOwner.end() && it->second == rebuild) {
        continue;
      }
      kept.push_back(obj);
    }
    group.objects = std::move(kept);
    RecomputeGroupTimeline(c, group);
  }

  for (size_t index = 0; index < bundles.size(); ++index) {
    const Text* owner = OwningText(c, bundles[index]);
    if (owner != nullptr && skipped.count(owner) > 0) {
      continue;
    }
    CompileBundle(c, group, bundles[index], out);
  }
}

// Prepends the `@property` registrations the compiled rules read. A `<length>` track starts at 0px,
// a `<number>` scale at 1 (the identity factor); one copy of the declaration serves both, so the
// initial value follows the syntax it registers.
void FinalizeRegistrations(const ElementEdits& edits, std::string& keyframesCss) {
  for (const auto& entry : edits.registeredVars) {
    auto initialIt = edits.registeredVarInitials.find(entry.first);
    const std::string initial = initialIt != edits.registeredVarInitials.end()
                                    ? initialIt->second
                                    : (entry.second == "<number>" ? "1" : "0px");
    keyframesCss = std::string("@property ") + entry.first + " {\n  syntax: '" + entry.second +
                   "';\n  inherits: false;\n  initial-value: " + initial + ";\n}\n" + keyframesCss;
  }
  for (const auto& name : edits.fadeVariableNames) {
    keyframesCss = std::string("@property ") + name +
                   " {\n  syntax: '<number>';\n  inherits: true;\n  initial-value: 1;\n}\n" +
                   keyframesCss;
  }
  if (!edits.textStrokeWidthVars.empty()) {
    keyframesCss = std::string("@property ") + TEXT_STROKE_WIDTH_VAR +
                   " {\n  syntax: '<length>';\n  inherits: false;\n  initial-value: 0px;\n}\n" +
                   keyframesCss;
  }
}

}  // namespace

std::vector<AnimationMount> CollectAnimationMounts(
    PAGXDocument& doc, HTMLWriterContext& ctx,
    const std::unordered_map<std::string, int64_t>& timelineOffsets) {
  std::vector<AnimationMount> mounts;
  for (auto* node : doc.animations) {
    if (node == nullptr || node->nodeType() != NodeType::Animation) {
      continue;
    }
    auto* anim = static_cast<const Animation*>(node);
    int64_t offset = 0;
    auto it = timelineOffsets.find(anim->id);
    if (it != timelineOffsets.end()) {
      offset = it->second;
    }
    mounts.push_back({anim, 0, offset, true});
  }
  // Each Composition slot creates a distinct timeline. Preserve its scope, offset and play state
  // instead of collapsing mounts by Animation id: siblings can share the same source Composition.
  for (const auto& instance : ctx.animation.instances) {
    for (const auto& driver : instance.slot->timelines) {
      if (driver == nullptr || driver->timelineType() != TimelineType::Animation) {
        continue;
      }
      auto* timeline = static_cast<const AnimationTimeline*>(driver.get());
      for (auto* node : instance.composition->animations) {
        if (node != nullptr && node->nodeType() == NodeType::Animation &&
            static_cast<const Animation*>(node)->id == StripAtPrefix(timeline->animationId)) {
          mounts.push_back({static_cast<const Animation*>(node), instance.scope,
                            timeline->evaluationOffset, timeline->playing});
          break;
        }
      }
    }
  }
  // Every mounted animation owns its objects, including the ones declared inside a Composition: the
  // transform precedence is per animation, and a bundle can mix objects from several of them.
  for (const auto& mount : mounts) {
    if (mount.animation == nullptr) {
      continue;
    }
    for (auto* obj : mount.animation->objects) {
      if (obj != nullptr) {
        ctx.animation.objectOwner.emplace(obj, mount.animation);
      }
    }
  }
  return mounts;
}

std::string CompileAnimation(
    PAGXDocument& doc, HTMLWriterContext& ctx, std::string& bodyHtml,
    const std::vector<AnimationMount>& mounts,
    const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
    const std::unordered_map<const LayerFilter*, const Layer*>& filterToLayer,
    const std::unordered_map<const Path*, Layer*>& maskPathToLayer, std::string* errorMsg) {
  // All indexes are built once: resolving every animated tag per bundle would otherwise rescan the
  // whole body for each target.
  CompileContext c = {doc,
                      ctx,
                      solidToPainter,
                      filterToLayer,
                      maskPathToLayer,
                      BuildTagIndex(bodyHtml),
                      BuildAnimatedTagIndex(ctx)};
  auto groups = CollectMountGroups(mounts);
  for (auto& group : groups) {
    FilterGroupContributions(c.doc, c.ctx, group.objects, group.animation);
    RecomputeGroupTimeline(c, group);
  }
  std::stable_sort(groups.begin(), groups.end(), CompareMountGroupsByLastIndex);
  for (auto& group : groups) {
    CompileMountGroup(c, group);
  }
  std::string editError;
  if (!ApplyElementEdits(bodyHtml, c.tagIndex.rangeById, c.edits, &editError)) {
    // The generated body and the index it was built from disagree, which is an exporter defect, not
    // a document the caller can fix. Report it instead of shipping a body with half the animation
    // declarations missing.
    if (errorMsg != nullptr) {
      *errorMsg = "animation weave failed: " + editError;
    }
    return {};
  }
  FinalizeRegistrations(c.edits, c.keyframesCss);
  return c.keyframesCss;
}

}  // namespace html_animation
}  // namespace pagx
