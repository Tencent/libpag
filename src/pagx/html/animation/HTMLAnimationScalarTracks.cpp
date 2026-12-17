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

#include "pagx/html/animation/HTMLAnimationScalarTracks.h"
#include <algorithm>
#include <map>
#include <string>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/html/animation/HTMLAnimationChannelRoles.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/html/animation/HTMLAnimationTransformCss.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Layer.h"
#include "pagx/runtime/FrameRate.h"
#include "pagx/utils/StringParser.h"

namespace pagx {
namespace html_animation {

// A CSS identifier fragment for a registered variable: same sanitising as a keyframes name, without
// the per-rule counter (one repeater owns one scale animation per axis).
std::string MakeSafeVarFragment(const std::string& text) {
  std::string out = text;
  for (char& c : out) {
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
          c == '-')) {
      c = '_';
    }
  }
  return out;
}

std::string MakeSafeKeyframesName(const std::string& domId, int animIndex) {
  std::string kfName = "pagx_" + domId + "_" + std::to_string(animIndex);
  for (char& c : kfName) {
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
          c == '-')) {
      c = '_';
    }
  }
  return kfName;
}

// A duplicated key time is a jump: one registered property cannot express it through the stops this
// step writes, so such a channel keeps the per-stop path (which pins the held value separately).
bool HasStrictlyIncreasingKeys(const Channel* channel) {
  if (channel == nullptr) {
    return true;
  }
  if (channel->valueType() != ChannelValueType::Float) {
    return false;
  }
  const auto& keys = static_cast<const TypedChannel<float>*>(channel)->keyframes;
  for (size_t i = 1; i < keys.size(); ++i) {
    if (keys[i].time <= keys[i - 1].time) {
      return false;
    }
  }
  return true;
}

// True when every channel the bundle drives is one of a layer's two translation axes. The route is
// chosen from the source objects, before any stop text exists, so a rule that also drives a
// rotation, a paint or a geometry channel keeps the per-stop builder.
bool IsPureTranslationBundle(PAGXDocument& doc, const DomTargetBundle& bundle) {
  if (bundle.repeaterIndex >= 0 || bundle.hasTextOrigin || bundle.maskPath != nullptr ||
      bundle.composedGlyph || bundle.hasShadowBox) {
    return false;
  }
  const Node* host = bundle.primaryHost;
  if (host == nullptr) {
    return false;
  }
  bool sawAxis = false;
  for (const auto* object : bundle.objects) {
    const auto* target = ResolveTargetNode(doc, object->target);
    if (target == nullptr) {
      return false;
    }
    const NodeType targetType = target->nodeType();
    for (const auto* channel : object->channels) {
      if (channel == nullptr) {
        continue;
      }
      // A channel with no role never reaches the output (a z-plane scale, a cap style), so it must
      // not decide the route: the same document without it has to export the same way.
      const auto role = LookupChannelRole(targetType, channel->name);
      if (role == TargetChannelRole::Unknown) {
        continue;
      }
      if (role == TargetChannelRole::LayerX || role == TargetChannelRole::LayerY) {
        // Spring segments have no CSS timing function, so they cannot be emitted as raw key
        // tracks; the per-stop path samples them into linear pieces.
        if (ChannelHasSpringSegment(channel)) {
          return false;
        }
        sawAxis = true;
        continue;
      }
      return false;
    }
  }
  return sawAxis;
}

std::string FormatPercent(Frame time, Frame duration) {
  if (duration <= 0) {
    return "0%";
  }
  float pct = static_cast<float>(time) * 100.0f / static_cast<float>(duration);
  pct = std::clamp(pct, 0.0f, 100.0f);
  return CssFloatToString(pct) + "%";
}

std::string BuildAnimationShorthand(const Animation* anim, const std::string& kfName,
                                    const BundleTimingInfo& timing, int64_t evalOffsetFrames,
                                    bool compositionMount) {
  const float frameRate = NormalizeFrameRate(anim->frameRate);
  float durationSec = static_cast<float>(timing.effectiveDuration) / frameRate;
  // The shorthand stays linear and every stop declares its own curve, so a rule mixing an eased
  // segment with a sampled one cannot ease a stop twice or lose the curve of the segment it did not
  // sample.
  std::string shorthand = kfName + " " + CssFloatToString(durationSec) + "s linear";

  int64_t totalDelayFrames = evalOffsetFrames + static_cast<int64_t>(timing.bundleShiftFrames);
  if (compositionMount && anim->loop != LoopMode::Once) {
    // PAGX folds (elapsed - offset) into the playback period from t=0, even for positive
    // offsets. A negative CSS delay starts at that same phase instead of freezing during a
    // positive CSS delay. PingPong's period includes the backward leg.
    int64_t period =
        static_cast<int64_t>(anim->duration) * (anim->loop == LoopMode::PingPong ? 2 : 1);
    if (period > 0) {
      int64_t offset = totalDelayFrames % period;
      int64_t phase = ((period - offset) % period + period) % period;
      totalDelayFrames = -phase;
    }
  }
  if (totalDelayFrames != 0) {
    float delaySec = static_cast<float>(totalDelayFrames) / frameRate;
    shorthand += " " + CssFloatToString(delaySec) + "s";
  }

  if (anim->loop == LoopMode::Loop) {
    shorthand += (timing.bundleShiftFrames > 0) ? " infinite both" : " infinite";
  } else if (anim->loop == LoopMode::PingPong) {
    shorthand +=
        (timing.bundleShiftFrames > 0) ? " infinite alternate both" : " infinite alternate";
  } else {
    // PAGX shows the first key value while the evaluationOffset delay elapses, which maps to the
    // backwards fill; the forwards fill keeps the last value after playback ends.
    shorthand += " 1 both";
  }
  return shorthand;
}

// One axis track's CSS: the registered property's keyframes plus the shorthand that plays it. Keys
// that do not cover the window hold their first and last value outside the key range, so the edges
// get an explicit stop; without one the browser falls back to the element's static `transform`.
namespace {

// One registered custom property per scalar pose channel, composed by a single `transform`: each axis
// keeps its own keys and its own per-segment easing, which one `transform` keyframe cannot express (a
// stop's timing function covers every property in its rule, so two axes with different curves had to
// be sampled onto shared stops).
struct PoseTrackOutput {
  std::string css = {};
  std::vector<std::string> shorthands = {};
  std::map<std::string, std::string> vars = {};
};

void EmitOnePoseTrack(PoseTrackOutput& out, const std::string& kfName, const std::string& varName,
                      const Channel* channel, float baseValue, const BundleTimingInfo& timing,
                      const Animation* anim, int64_t evalOffset, bool compositionScoped) {
  const auto& keys = static_cast<const TypedChannel<float>*>(channel)->keyframes;
  std::string trackStops = {};
  if (keys.front().time > timing.bundleShiftFrames) {
    trackStops +=
        "  0% { " + varName + ": " + CssFloatToString(keys.front().value - baseValue) + "px; }\n";
  }
  for (size_t i = 0; i < keys.size(); ++i) {
    Frame relTime =
        (keys[i].time >= timing.bundleShiftFrames) ? (keys[i].time - timing.bundleShiftFrames) : 0;
    std::string decl = varName + ": " + CssFloatToString(keys[i].value - baseValue) + "px";
    if (i + 1 < keys.size()) {
      SegmentEasing seg = SegmentEasingBetween(keys[i], keys[i + 1]);
      if (seg.type != KeyframeInterpolationType::Linear) {
        decl += "; animation-timing-function: " + seg.toCss();
      }
    }
    trackStops += "  " + FormatPercent(relTime, timing.effectiveDuration) + " { " + decl + "; }\n";
  }
  if (keys.back().time < timing.bundleShiftFrames + timing.effectiveDuration) {
    trackStops +=
        "  100% { " + varName + ": " + CssFloatToString(keys.back().value - baseValue) + "px; }\n";
  }
  out.css += "@keyframes " + kfName + " {\n" + trackStops + "}\n";
  out.vars[varName] = "<length>";
  out.shorthands.push_back(
      BuildAnimationShorthand(anim, kfName, timing, evalOffset, compositionScoped));
}

// Emits the per-axis tracks for a pure translation. The caller has already accepted the rule through
// IsPureTranslationBundle, so no other property can be lost by building tracks instead of stops.
}  // namespace

bool EmitPoseTrackRules(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                        const BundleTimingInfo& timing, const std::string& tagName, bool singleRule,
                        int64_t evalOffset, bool compositionScoped, const Animation* anim,
                        int& animCounter, std::string& keyframesCss,
                        std::vector<std::string>& animDeclsOut, std::string& baseDeclOut,
                        std::map<std::string, std::string>& registeredVars) {
  // One element owns one `transform`: a second rule writing it would need the two composed, which
  // this step does not model yet.
  if (tagName != "div" || !singleRule) {
    return false;
  }
  // A paused mount holds one frame; a track would keep advancing, so the per-stop rule (which emits
  // that frame's values on every stop) keeps it.
  if (chSet.pausedFrame >= 0) {
    return false;
  }
  const Layer* hostLayer =
      bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::Layer
          ? static_cast<const Layer*>(bundle.primaryHost)
          : nullptr;
  if (hostLayer == nullptr || bundle.primaryHostPlacedByFlex || !hostLayer->matrix.isIdentity() ||
      !hostLayer->matrix3D.isIdentity()) {
    return false;
  }
  // A static pose of its own (rotation, scale, skew) is part of the element's `transform`: this step
  // does not compose the two yet, so such a layer keeps the per-stop rule instead of losing it.
  if (!LayerTransformCSS(hostLayer).empty()) {
    return false;
  }
  const Channel* xCh = chSet.xCh;
  const Channel* yCh = chSet.yCh;
  if (xCh == nullptr && yCh == nullptr) {
    return false;
  }
  if (ChannelHasSpringSegment(xCh) || ChannelHasSpringSegment(yCh)) {
    return false;
  }
  if (!HasStrictlyIncreasingKeys(xCh) || !HasStrictlyIncreasingKeys(yCh)) {
    return false;
  }
  // The track spans the mount window; a key reaching past either edge would collapse onto the same
  // percentage and silently move the whole curve, so those channels keep the per-stop rule (which
  // pins the edge value separately).
  const Frame windowEnd = timing.bundleShiftFrames + timing.effectiveDuration;
  const Channel* axes[] = {xCh, yCh};
  for (const Channel* channel : axes) {
    if (channel == nullptr) {
      continue;
    }
    const auto& keys = static_cast<const TypedChannel<float>*>(channel)->keyframes;
    if (keys.size() < 2 || keys.front().time < timing.bundleShiftFrames ||
        keys.back().time > windowEnd) {
      return false;
    }
  }
  const Point base = TranslationBase(hostLayer);
  // Built aside and only appended on success, so a rejected shape leaves no half-written track.
  PoseTrackOutput out = {};
  std::string xVar = {};
  std::string yVar = {};
  if (xCh != nullptr) {
    const std::string kfName = MakeSafeKeyframesName(bundle.domId, animCounter++);
    xVar = "--" + kfName + "-x";
    EmitOnePoseTrack(out, kfName, xVar, xCh, base.x, timing, anim, evalOffset, compositionScoped);
  }
  if (yCh != nullptr) {
    const std::string kfName = MakeSafeKeyframesName(bundle.domId, animCounter++);
    yVar = "--" + kfName + "-y";
    EmitOnePoseTrack(out, kfName, yVar, yCh, base.y, timing, anim, evalOffset, compositionScoped);
  }
  // The element composes the axes it has; a missing axis keeps its authored slot.
  const std::string xValue = xVar.empty() ? "0px" : "var(" + xVar + ", 0px)";
  const std::string yValue = yVar.empty() ? "0px" : "var(" + yVar + ", 0px)";
  baseDeclOut = "transform:translate(" + xValue + ", " + yValue + ")";
  keyframesCss += out.css;
  animDeclsOut.insert(animDeclsOut.end(), out.shorthands.begin(), out.shorthands.end());
  registeredVars.insert(out.vars.begin(), out.vars.end());
  return true;
}

}  // namespace html_animation
}  // namespace pagx
