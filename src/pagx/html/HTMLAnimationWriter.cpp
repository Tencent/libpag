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

#include "pagx/html/HTMLAnimationWriter.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include "base/utils/MathUtil.h"
#include "pagx/LayoutContext.h"
#include "pagx/SystemFonts.h"
#include "pagx/TextLayout.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/runtime/BezierEasing.h"
#include "pagx/runtime/KeyframeEvaluatorImpl.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/runtime/MatrixDecompose.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/utils/ColorSpaceUtils.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/LayerTransformUtils.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/UTF8Utils.h"
#include "tgfx/core/Font.h"

namespace pagx {

namespace {

using pag::FloatNearlyZero;
using pag::RadiansToDegrees;

// Name of the registered custom property that carries a span's animated text stroke width. One name
// serves the whole document: custom properties are per element, so spans that share a keyframes rule
// still animate their own copy. Chromium does not interpolate `-webkit-text-stroke-width` itself.
constexpr const char* kTextStrokeWidthVar = "--pagx-text-stroke-width";
// tgfx fakes italic by shearing the chosen face with Matrix::postSkew(ITALIC_SKEW = -0.2, 0) about
// the baseline, so the CSS equivalent is a skew of atan(0.2) pivoting on that same baseline.
float FauxItalicSkewDegrees() {
  return RadiansToDegrees(std::atan(-0.2f));
}

// Distance from the top of the span's line box down to its baseline. HTMLWriterText sizes that box
// so the browser baseline lands on PAGX's row; the shear has to pivot there, not at the box bottom.
bool TextBaselineOffset(const Text* text, float* offset) {
  auto typeface = SystemFonts::ResolveTypeface(text->fontFamily, text->fontStyle);
  if (typeface == nullptr) {
    return false;
  }
  tgfx::Font font(typeface, text->renderFontSize());
  auto metrics = font.getMetrics();
#ifdef __APPLE__
  // Same substitution adjustment the static span applies (GetTextLayoutMetrics): Chromium and
  // Safari raise the ascent of Helvetica/Times/Courier by 15% of (ascent + descent), and the
  // faux-italic shear axis has to sit on the baseline the span actually gets.
  if (auto appleTypeface = font.getTypeface(); appleTypeface != nullptr) {
    auto family = appleTypeface->fontFamily();
    if (family == "Helvetica" || family == "Times" || family == "Courier") {
      float roundedAscent = roundf(fabsf(metrics.ascent));
      float roundedDescent = roundf(metrics.descent);
      metrics.ascent -= floorf((roundedAscent + roundedDescent) * 0.15f + 0.5f);
    }
  }
#endif
  auto ascent = fabsf(metrics.ascent);
  auto descent = metrics.descent;
  auto leading = std::max(0.0f, metrics.leading);
  auto metricsHeight = ascent + descent + leading;
  if (metricsHeight <= 0.0f) {
    return false;
  }
  auto lineBox = roundf(metricsHeight);
  if (text->text.find('\n') == std::string::npos) {
    // Single line: the static span uses the height that already puts the baseline on PAGX's row.
    auto halfLeading = (lineBox - metricsHeight) / 2;
    *offset = roundf((halfLeading + ascent) * (lineBox / metricsHeight));
  } else {
    // Multi-line: the box is PAGX's line advance, so the first baseline is half-leading + ascent.
    *offset = (lineBox - (roundf(ascent) + roundf(descent))) / 2 + roundf(ascent);
  }
  return true;
}

std::string StripAtPrefix(const std::string& ref) {
  if (!ref.empty() && ref[0] == '@') {
    return ref.substr(1);
  }
  return ref;
}

// A coverage mask (Alpha / Luminance) is emitted as an inline <mask> whose geometry is a live SVG
// subtree, so the animated mask path needs a tag of its own. A contour mask is a clip outline: its
// animated geometry belongs to the masked element's `clip-path` instead.
bool MaskPathHasOwnTag(const Layer* maskedLayer) {
  return maskedLayer != nullptr && maskedLayer->maskType != MaskType::Contour;
}

// A generated DOM id must not collide with an authored one: the tag index keeps the first match, so
// a collision silently attaches the keyframes to another element.
std::string GenerateUnusedNodeId(const PAGXDocument& doc, HTMLWriterContext& ctx,
                                 const std::string& prefix) {
  std::string id = ctx.nextId(prefix);
  while (doc.findNode(id) != nullptr) {
    id = ctx.nextId(prefix);
  }
  return id;
}

// The id a target's tag carries: the authored one when there is one, otherwise the reference the
// animation used (the authored id minus any '@'), and only then a generated id that the document
// does not already use.
std::string TargetDomId(const Node* node, const std::string& target, PAGXDocument& doc,
                        HTMLWriterContext& ctx, const char* prefix) {
  if (node != nullptr && !node->id.empty()) {
    return node->id;
  }
  std::string stripped = StripAtPrefix(target);
  if (!stripped.empty()) {
    return stripped;
  }
  return GenerateUnusedNodeId(doc, ctx, prefix);
}

Node* ResolveTargetNode(PAGXDocument& doc, const std::string& target) {
  if (target.empty()) {
    return nullptr;
  }
  auto* node = doc.findNode(target);
  if (node != nullptr) {
    return node;
  }
  std::string stripped = StripAtPrefix(target);
  if (stripped != target) {
    return doc.findNode(stripped);
  }
  return nullptr;
}

// Everything the animation export needs from the document tree. Collected by a single traversal:
// the playable animations, the SolidColor and filter owners, the mask paths and the timeline
// offsets all describe the same tree, so walking it once keeps those views consistent.
struct DocumentIndex {
  std::vector<const Animation*> animations = {};
  std::unordered_map<const SolidColor*, const Node*> solidToPainter = {};
  std::unordered_map<const LayerFilter*, const Layer*> filterToLayer = {};
  std::unordered_map<const Path*, Layer*> maskPathToLayer = {};
  std::unordered_map<std::string, int64_t> timelineOffsets = {};
};

// Appends the playable animations among `nodes` that were not collected yet.
void AppendPlayableAnimations(const std::vector<Node*>& nodes, DocumentIndex& index,
                              std::unordered_set<const Animation*>& seen) {
  for (auto* node : nodes) {
    if (node == nullptr || node->nodeType() != NodeType::Animation) {
      continue;
    }
    auto* anim = static_cast<const Animation*>(node);
    if (anim->duration > 0 && anim->frameRate > 0.0f && !anim->objects.empty() &&
        seen.insert(anim).second) {
      index.animations.push_back(anim);
    }
  }
}

void IndexElements(const std::vector<Element*>& elements,
                   std::unordered_map<const SolidColor*, const Node*>& solidToPainter) {
  for (auto* el : elements) {
    if (el == nullptr) {
      continue;
    }
    auto type = el->nodeType();
    if (type == NodeType::Fill) {
      auto* fill = static_cast<const Fill*>(el);
      if (fill->color != nullptr && fill->color->nodeType() == NodeType::SolidColor) {
        solidToPainter[static_cast<const SolidColor*>(fill->color)] = fill;
      }
    } else if (type == NodeType::Stroke) {
      auto* stroke = static_cast<const Stroke*>(el);
      if (stroke->color != nullptr && stroke->color->nodeType() == NodeType::SolidColor) {
        solidToPainter[static_cast<const SolidColor*>(stroke->color)] = stroke;
      }
    } else if (type == NodeType::Group || type == NodeType::TextBox) {
      auto* grp = static_cast<const Group*>(el);
      IndexElements(grp->elements, solidToPainter);
    }
  }
}

// A mask reaches its paths through the same tree the static mask writer walks: element contents,
// nested layers and the mounted composition. Groups wrap the mask shapes in the common authored
// form, so a Group's own elements have to be visited too — otherwise a point animation on a path
// inside a mask Group finds no DOM target and the whole mask stays static.
void CollectMaskElements(const std::vector<Element*>& elements, Layer* hostLayer,
                         std::unordered_map<const Path*, Layer*>& maskPathToLayer, int depth);

void CollectMaskPaths(const Layer* maskLayer, Layer* hostLayer,
                      std::unordered_map<const Path*, Layer*>& maskPathToLayer, int depth = 0) {
  if (maskLayer == nullptr || hostLayer == nullptr ||
      depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return;
  }
  CollectMaskElements(maskLayer->contents, hostLayer, maskPathToLayer, depth);
  for (auto* child : maskLayer->children) {
    CollectMaskPaths(child, hostLayer, maskPathToLayer, depth + 1);
  }
  if (maskLayer->composition != nullptr) {
    for (auto* layer : maskLayer->composition->layers) {
      CollectMaskPaths(layer, hostLayer, maskPathToLayer, depth + 1);
    }
  }
}

void CollectMaskElements(const std::vector<Element*>& elements, Layer* hostLayer,
                         std::unordered_map<const Path*, Layer*>& maskPathToLayer, int depth) {
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return;
  }
  for (auto* el : elements) {
    if (el == nullptr) {
      continue;
    }
    if (el->nodeType() == NodeType::Path) {
      maskPathToLayer[static_cast<const Path*>(el)] = hostLayer;
    } else if (el->nodeType() == NodeType::Group) {
      CollectMaskElements(static_cast<const Group*>(el)->elements, hostLayer, maskPathToLayer,
                          depth + 1);
    }
  }
}

// Collects what a single layer contributes on its own: its element painters, its animation filters,
// the paths of its mask subtree and the offsets of the timelines it mounts.
void IndexLayerContents(Layer* layer, DocumentIndex& index, bool insideComposition) {
  IndexElements(layer->contents, index.solidToPainter);
  for (auto* filter : layer->filters) {
    if (filter != nullptr) {
      index.filterToLayer[filter] = layer;
    }
  }
  if (layer->mask != nullptr) {
    CollectMaskPaths(layer->mask, layer, index.maskPathToLayer);
  }
  for (const auto& tl : layer->timelines) {
    if (tl != nullptr && tl->timelineType() == TimelineType::Animation) {
      auto* animTl = static_cast<const AnimationTimeline*>(tl.get());
      std::string id = StripAtPrefix(animTl->animationId);
      // The offset is applied by the playback that owns a pre-composition: measured on
      // boundary/03, a root-level layer mounting a root animation renders identically with
      // evaluationOffset 0, 15 and 30, so emitting it as a CSS delay put the whole channel 30
      // frames late. A composition instance (and anything inside one) does honour it, which is
      // what timing/04-08 measure.
      bool offsetApplies = layer->composition != nullptr || insideComposition;
      if (!id.empty() && animTl->evaluationOffset != 0 && offsetApplies) {
        index.timelineOffsets[id] = animTl->evaluationOffset;
      }
    }
  }
}

// Walks the layer tree once, filling every part of `index`. A Composition is visited only the first
// time it is reached: siblings can mount the same source Composition.
void IndexLayerTree(const std::vector<Layer*>& layers, DocumentIndex& index,
                    std::unordered_set<const Animation*>& seenAnimations,
                    std::unordered_set<const Composition*>& visitedCompositions,
                    bool insideComposition) {
  for (auto* layer : layers) {
    if (layer == nullptr) {
      continue;
    }
    IndexLayerContents(layer, index, insideComposition);
    if (layer->composition != nullptr && visitedCompositions.insert(layer->composition).second) {
      AppendPlayableAnimations(layer->composition->animations, index, seenAnimations);
      IndexLayerTree(layer->composition->layers, index, seenAnimations, visitedCompositions, true);
    }
    IndexLayerTree(layer->children, index, seenAnimations, visitedCompositions,
                   insideComposition || layer->composition != nullptr);
  }
}

// Single entry point for every document view the animation export needs.
DocumentIndex BuildDocumentIndex(const PAGXDocument& doc) {
  DocumentIndex index = {};
  std::unordered_set<const Animation*> seenAnimations = {};
  AppendPlayableAnimations(doc.animations, index, seenAnimations);
  std::unordered_set<const Composition*> visitedCompositions = {};
  IndexLayerTree(doc.layers, index, seenAnimations, visitedCompositions, false);
  return index;
}

// The runtime reads `None` and `Hold` the same way: the value jumps at the next key.
bool IsHoldInterpolation(KeyframeInterpolationType type) {
  return type == KeyframeInterpolationType::Hold || type == KeyframeInterpolationType::None;
}

// Segment easing descriptor extracted from a Channel at a given keyframe time.
struct SegmentEasing {
  KeyframeInterpolationType type = KeyframeInterpolationType::Linear;
  Point p1 = {0.0f, 0.0f};
  Point p2 = {1.0f, 1.0f};

  // CSS accepts a cubic-bezier only while both x handles stay inside [0, 1]; the runtime solves any
  // curve. Such a segment keeps its two keys and puts the curve into a `linear()` timing function
  // instead of being baked into extra stops.
  bool CssExpressible() const {
    if (type != KeyframeInterpolationType::Bezier) {
      return true;
    }
    return p1.x >= 0.0f && p1.x <= 1.0f && p2.x >= 0.0f && p2.x <= 1.0f;
  }

  // Piecewise-linear progress of a curve CSS cannot express as-is. The samples come from the
  // runtime's own solver, so the shape followed is the one the renderer plays; the keys and their
  // times stay untouched, and the approximation lives in the timing function.
  std::string LinearApproximationCss() const {
    constexpr int kSamples = 16;
    std::string css = "linear(0";
    for (int i = 1; i <= kSamples; ++i) {
      double input = static_cast<double>(i) / kSamples;
      double eased = SolveBezierEasing(p1.x, p1.y, p2.x, p2.y, input);
      css += ", " + CssFloatToString(static_cast<float>(eased)) + " " +
             CssFloatToString(static_cast<float>(input * 100.0)) + "%";
    }
    css += ")";
    return css;
  }

  std::string toCss() const {
    if (type == KeyframeInterpolationType::Hold) {
      return "steps(1, end)";
    }
    if (type == KeyframeInterpolationType::Bezier) {
      if (!CssExpressible()) {
        return LinearApproximationCss();
      }
      return "cubic-bezier(" + CssFloatToString(p1.x) + ", " + CssFloatToString(p1.y) + ", " +
             CssFloatToString(p2.x) + ", " + CssFloatToString(p2.y) + ")";
    }
    return "linear";
  }

  bool operator==(const SegmentEasing& other) const {
    if (type != other.type) {
      return false;
    }
    if (type == KeyframeInterpolationType::Bezier) {
      return FloatNearlyZero(p1.x - other.p1.x) && FloatNearlyZero(p1.y - other.p1.y) &&
             FloatNearlyZero(p2.x - other.p2.x) && FloatNearlyZero(p2.y - other.p2.y);
    }
    return true;
  }

  bool operator!=(const SegmentEasing& other) const {
    return !(*this == other);
  }
};

// The curve of the segment that starts at `key`, read the way the runtime reads it: the left key's
// `out` handle and the right key's `in` handle. Shared by the per-stop rule builder and the
// per-channel track builder, so both describe one segment identically.
template <typename T>
SegmentEasing SegmentEasingBetween(const Keyframe<T>& key, const Keyframe<T>& next) {
  SegmentEasing seg = {};
  // Normalize once here, so a `None` segment cannot share a stop with a linear channel as
  // `steps(1, end)` and freeze it.
  seg.type =
      IsHoldInterpolation(key.interpolation) ? KeyframeInterpolationType::Hold : key.interpolation;
  if (seg.type == KeyframeInterpolationType::Bezier) {
    // The segment's handles are the left key's `out` and the right key's `in`, exactly as the
    // runtime reads them. Borrowing the left key's `in` (which belongs to the previous segment)
    // replaced a legitimately zero handle and bent the second half of a split curve (R15).
    Point outPt = key.bezierOut;
    Point inPt = next.bezierIn;
    if (FloatNearlyZero(outPt.x) && FloatNearlyZero(outPt.y) && FloatNearlyZero(inPt.x) &&
        FloatNearlyZero(inPt.y)) {
      // All-zero handles mean "no curve was authored": tgfx shortcuts that to a straight line
      // between the keys, so the CSS equivalent is the identity bezier, not an ease-in-out.
      outPt = {0.0f, 0.0f};
      inPt = {1.0f, 1.0f};
    }
    seg.p1 = outPt;
    seg.p2 = inPt;
  }
  return seg;
}

template <typename T>
void CollectKeyframeTimesAndEasing(const std::vector<Keyframe<T>>& keys, std::set<Frame>& timesOut,
                                   std::unordered_map<Frame, SegmentEasing>& easingOut,
                                   std::set<Frame>& mixedOut, std::set<Frame>& holdPinOut,
                                   std::unordered_map<Frame, std::set<Frame>>& holdEndsByStart,
                                   std::unordered_map<Frame, Frame>& segmentEndOut) {
  for (size_t i = 0; i < keys.size(); ++i) {
    const auto& k = keys[i];
    timesOut.insert(k.time);
    if (i + 1 < keys.size()) {
      SegmentEasing seg = SegmentEasingBetween(k, keys[i + 1]);
      if (seg.type == KeyframeInterpolationType::Hold) {
        holdEndsByStart[k.time].insert(keys[i + 1].time);
      }

      // A CSS stop's timing function drives every property in the rule, so two channels with
      // different curves on the same segment cannot share one stop: remember the time and split the
      // segment into linear sub-stops instead (see EmitBundleKeyframeStops).
      auto it = easingOut.find(k.time);
      if (it == easingOut.end()) {
        easingOut[k.time] = seg;
        segmentEndOut[k.time] = keys[i + 1].time;
      } else {
        bool curveConflict = it->second != seg &&
                             it->second.type != KeyframeInterpolationType::Hold &&
                             seg.type != KeyframeInterpolationType::Hold;
        if (curveConflict) {
          // Two channels disagree on this segment.
          mixedOut.insert(k.time);
        }
        // A hold beside an interpolating channel cannot stay a step: one stop's timing function
        // covers every property in the rule, so `steps(1, end)` would freeze the other channel.
        // Record the conflict so the emitter can pin the held value with an extra stop instead.
        bool holdVsOther = (it->second.type == KeyframeInterpolationType::Hold) !=
                           (seg.type == KeyframeInterpolationType::Hold);
        auto holdEnds = holdEndsByStart.find(k.time);
        bool pinable = holdEnds != holdEndsByStart.end();
        if (holdVsOther && pinable) {
          for (Frame end : holdEnds->second) {
            if (end - 1 > k.time) {
              holdPinOut.insert(end - 1);
            }
          }
          if (seg.type != KeyframeInterpolationType::Hold) {
            easingOut[k.time] = seg;
            segmentEndOut[k.time] = keys[i + 1].time;
          }
        } else if (it->second.type == KeyframeInterpolationType::Linear) {
          // Keep the non-linear curve as the representative of the stop.
          easingOut[k.time] = seg;
          segmentEndOut[k.time] = keys[i + 1].time;
        }
      }
    }
  }
}

void ExtractChannelTimesAndEasing(const Channel* ch, std::set<Frame>& timesOut,
                                  std::unordered_map<Frame, SegmentEasing>& easingOut,
                                  std::set<Frame>& mixedOut, std::set<Frame>& holdPinOut,
                                  std::unordered_map<Frame, std::set<Frame>>& holdEndsByStart,
                                  std::unordered_map<Frame, Frame>& segmentEndOut) {
  if (ch == nullptr) {
    return;
  }
  switch (ch->valueType()) {
    case ChannelValueType::Float:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<float>*>(ch)->keyframes,
                                    timesOut, easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut);
      break;
    case ChannelValueType::Color:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<Color>*>(ch)->keyframes,
                                    timesOut, easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut);
      break;
    case ChannelValueType::Matrix:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<Matrix>*>(ch)->keyframes,
                                    timesOut, easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut);
      break;
    case ChannelValueType::Bool:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<bool>*>(ch)->keyframes, timesOut,
                                    easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut);
      break;
    case ChannelValueType::Int:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<int>*>(ch)->keyframes, timesOut,
                                    easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut);
      break;
    case ChannelValueType::String:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<std::string>*>(ch)->keyframes,
                                    timesOut, easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut);
      break;
    case ChannelValueType::ImageRef:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<ImageRef>*>(ch)->keyframes,
                                    timesOut, easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut);
      break;
    case ChannelValueType::Matrix3D:
      CollectKeyframeTimesAndEasing(static_cast<const TypedChannel<Matrix3D>*>(ch)->keyframes,
                                    timesOut, easingOut, mixedOut, holdPinOut, holdEndsByStart,
                                    segmentEndOut);
      break;
    case ChannelValueType::PAGImage:
      // An image reference has no CSS animation channel.
      break;
  }
}

int EvalIntChannel(const Channel* ch, Frame frame, int fallback) {
  if (ch == nullptr || ch->valueType() != ChannelValueType::Int) {
    return fallback;
  }
  KeyValue value = ch->evaluateAt(frame);
  const auto* v = std::get_if<int>(&value);
  return v != nullptr ? *v : fallback;
}

bool EvalBoolChannel(const Channel* ch, Frame frame, bool fallback) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue value = ch->evaluateAt(frame);
  const auto* result = std::get_if<bool>(&value);
  return result != nullptr ? *result : fallback;
}

float EvalFloatChannel(const Channel* ch, Frame frame, float fallback) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv = ch->evaluateAt(frame);
  const auto* v = std::get_if<float>(&kv);
  return v != nullptr ? *v : fallback;
}

std::string EvalStringChannel(const Channel* ch, Frame frame, const std::string& fallback) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv = ch->evaluateAt(frame);
  const auto* v = std::get_if<std::string>(&kv);
  return v != nullptr ? *v : fallback;
}

Color EvalColorChannel(const Channel* ch, Frame frame, const Color& fallback) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv = ch->evaluateAt(frame);
  const auto* v = std::get_if<Color>(&kv);
  return v != nullptr ? *v : fallback;
}

Matrix EvalMatrixChannel(const Channel* ch, Frame frame, const Matrix& fallback) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv = ch->evaluateAt(frame);
  const auto* v = std::get_if<Matrix>(&kv);
  return v != nullptr ? *v : fallback;
}

Matrix3D EvalMatrix3DChannel(const Channel* ch, Frame frame, const Matrix3D& fallback) {
  if (ch == nullptr) {
    return fallback;
  }
  KeyValue kv = ch->evaluateAt(frame);
  const auto* v = std::get_if<Matrix3D>(&kv);
  return v != nullptr ? *v : fallback;
}

// Whether the residual filter stage can ride on a wrapper around `id`'s own tag. The wrapper is an
// extra absolutely positioned box, so it only reproduces the host's layout when the host is itself
// pinned absolutely. The writer records that fact on the tag it emits; both the frame that has to
// inline the stage and the weaver that builds the wrapper ask this single question.
bool ResidualWrapperAvailable(
    const std::unordered_map<std::string, HTMLWriterContext::AnimationState::TagInfo>& facts,
    const std::string& id) {
  auto it = facts.find(id);
  return it != facts.end() && it->second.tagName == "div" && it->second.inlineAbsolute;
}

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

// Per-rule bookkeeping for a matrix channel. `DecomposeAffine` reports every angle inside
// (-180, 180], so consecutive stops have to accumulate: the direction of each step is taken from the
// raw pair, exactly like MixDecomposed wraps its rotDiff, and only then added to the running total.
// Comparing the total against the raw angle instead flips an exact half turn.
struct MatrixAngleState {
  bool hasPrevious = false;
  float previousRawDegrees = 0.0f;
  float previousDegrees = 0.0f;
};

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

std::string FormatPercent(Frame time, Frame duration) {
  if (duration <= 0) {
    return "0%";
  }
  float pct = static_cast<float>(time) * 100.0f / static_cast<float>(duration);
  pct = std::clamp(pct, 0.0f, 100.0f);
  return CssFloatToString(pct) + "%";
}

void AppendCssDecl(std::string& decls, const std::string& prop, const std::string& val) {
  if (!decls.empty()) {
    decls += "; ";
  }
  decls += prop + ": " + val;
}

bool ParsePointChannelName(const std::string& name, size_t& outIndex, bool& outIsX) {
  if (name.rfind("point", 0) != 0) {
    return false;
  }
  size_t dotPos = name.find('.', 5);
  if (dotPos == std::string::npos || dotPos == 5) {
    return false;
  }
  std::string idxStr = name.substr(5, dotPos - 5);
  for (char c : idxStr) {
    if (c < '0' || c > '9') {
      return false;
    }
  }
  std::string axis = name.substr(dotPos + 1);
  if (axis == "x") {
    outIsX = true;
  } else if (axis == "y") {
    outIsX = false;
  } else {
    return false;
  }
  outIndex = static_cast<size_t>(std::strtoul(idxStr.c_str(), nullptr, 10));
  return true;
}

// Returns the matrix that maps the mask path's own coordinates into the masked element's space.
// A Path used by a mask lives in the mask layer's subtree, so the chain from the mask root down to
// its parent layer has to be accumulated the same way writeMaskGeometry does.
// Element-level half of the mask-path lookup. The target can sit directly in a layer's contents or
// inside a Group, and a Group bakes its own matrix into everything it paints, so a path nested in one
// carries that factor too. Only `contents` used to be scanned, so a mask path inside a Group came
// back as "not found" and its rebuilt `d` was emitted untransformed.
bool FindMaskPathMatrixInElements(const std::vector<Element*>& elements, const Path* target,
                                  const Matrix& parent, int depth, Matrix& out) {
  // Same ceiling the writers use: a pathological group tree must not recurse without bound.
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return false;
  }
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element == target) {
      out = parent;
      return true;
    }
    if (element->nodeType() != NodeType::Group) {
      continue;
    }
    auto* group = static_cast<const Group*>(element);
    if (FindMaskPathMatrixInElements(group->elements, target, parent * BuildGroupMatrix(group),
                                     depth + 1, out)) {
      return true;
    }
  }
  return false;
}

bool FindMaskPathMatrix(const Layer* layer, const Path* target, const Matrix& parent, int depth,
                        Matrix& out) {
  if (layer == nullptr || depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return false;
  }
  Matrix combined = parent * BuildLayerMatrix(layer);
  if (FindMaskPathMatrixInElements(layer->contents, target, combined, depth, out)) {
    return true;
  }
  for (auto* child : layer->children) {
    if (FindMaskPathMatrix(child, target, combined, depth + 1, out)) {
      return true;
    }
  }
  if (layer->composition != nullptr) {
    // A composition mount renders the same tree again, starting from this layer's matrix.
    for (auto* compLayer : layer->composition->layers) {
      if (FindMaskPathMatrix(compLayer, target, combined, depth + 1, out)) {
        return true;
      }
    }
  }
  return false;
}

std::string RebuildAnimatedPathSVGString(const Path* pathNode,
                                         const std::unordered_map<size_t, const Channel*>& xChs,
                                         const std::unordered_map<size_t, const Channel*>& yChs,
                                         Frame frame, const Matrix& transform = {}) {
  if (pathNode == nullptr || pathNode->data == nullptr || pathNode->data->isEmpty()) {
    return "";
  }
  const PathData& base = *pathNode->data;
  const auto& verbs = base.verbs();
  std::vector<Point> pts = base.points();
  for (const auto& kv : xChs) {
    if (kv.first < pts.size()) {
      pts[kv.first].x = EvalFloatChannel(kv.second, frame, pts[kv.first].x);
    }
  }
  for (const auto& kv : yChs) {
    if (kv.first < pts.size()) {
      pts[kv.first].y = EvalFloatChannel(kv.second, frame, pts[kv.first].y);
    }
  }
  // The path's own placement applies inside the mask subtree, so it must be composed before the
  // mask transform: maskMatrix * pathLocal. Applying them one after another in the wrong order
  // offsets the geometry whenever both are non-identity.
  auto pathPos = pathNode->renderPosition();
  float pathScale = pathNode->renderScale();
  Matrix pathLocal = Matrix::Translate(pathPos.x, pathPos.y) * Matrix::Scale(pathScale, pathScale);
  Matrix combined = transform * pathLocal;
  if (!combined.isIdentity()) {
    for (auto& pt : pts) {
      pt = combined.mapPoint(pt);
    }
  }
  PathData rebuilt = PathDataFromSVGString("");
  size_t ptIdx = 0;
  for (auto verb : verbs) {
    switch (verb) {
      case PathVerb::Move:
        if (ptIdx < pts.size()) {
          rebuilt.moveTo(pts[ptIdx].x, pts[ptIdx].y);
          ptIdx += 1;
        }
        break;
      case PathVerb::Line:
        if (ptIdx < pts.size()) {
          rebuilt.lineTo(pts[ptIdx].x, pts[ptIdx].y);
          ptIdx += 1;
        }
        break;
      case PathVerb::Quad:
        if (ptIdx + 1 < pts.size()) {
          rebuilt.quadTo(pts[ptIdx].x, pts[ptIdx].y, pts[ptIdx + 1].x, pts[ptIdx + 1].y);
          ptIdx += 2;
        }
        break;
      case PathVerb::Cubic:
        if (ptIdx + 2 < pts.size()) {
          rebuilt.cubicTo(pts[ptIdx].x, pts[ptIdx].y, pts[ptIdx + 1].x, pts[ptIdx + 1].y,
                          pts[ptIdx + 2].x, pts[ptIdx + 2].y);
          ptIdx += 3;
        }
        break;
      case PathVerb::Close:
        rebuilt.close();
        break;
    }
  }
  // Reversed paths wind the other way; the mask fill rule depends on it, and the static path string
  // (GetPathSVGString) applies the same reversal.
  if (pathNode->reversed) {
    PathData reversedData = PathDataFromSVGString("");
    ReversePathData(rebuilt, reversedData);
    return PathDataToSVGString(reversedData);
  }
  return PathDataToSVGString(rebuilt);
}

// Returns the start of the innermost `<svg` opening tag that encloses `pos`, or npos when `pos` is
// not inside an <svg>. Scans backwards, skipping sibling <svg> elements that close before `pos`.
size_t FindEnclosingSvgStart(const std::string& html, size_t pos) {
  int closedSiblings = 0;
  size_t cursor = pos;
  while (cursor > 0) {
    size_t openPos = html.rfind("<svg", cursor - 1);
    size_t closePos = html.rfind("</svg>", cursor - 1);
    if (openPos == std::string::npos) {
      return std::string::npos;
    }
    if (closePos != std::string::npos && closePos > openPos) {
      closedSiblings++;
      cursor = closePos;
      continue;
    }
    if (closedSiblings == 0) {
      return openPos;
    }
    closedSiblings--;
    cursor = openPos;
  }
  return std::string::npos;
}

// Rewrites the width of a span's text stroke declarations so they read the animated variable, keeping
// the authored width as its fallback. The width cannot ride on the `-webkit-text-stroke` shorthand's
// own animation: Chromium treats `-webkit-text-stroke-width` as non-interpolable and steps it at the
// midpoint. A separate longhand declaration would not work either: the style extractor hoists
// declarations into class rules by value, and a class carrying the shorthand (which resets the width)
// would win over the longhand. Every declaration is bound because a span can carry both the real
// Stroke and the faux-bold emulation, and each writes the same property.
bool BindTextStrokeWidthVars(std::string& style) {
  static const std::string strokeProp = "-webkit-text-stroke:";
  bool bound = false;
  size_t pos = style.find(strokeProp);
  while (pos != std::string::npos) {
    size_t widthStart = pos + strokeProp.size();
    size_t widthEnd = style.find(' ', widthStart);
    if (widthEnd == std::string::npos) {
      return bound;
    }
    std::string fallback = style.substr(widthStart, widthEnd - widthStart);
    style.replace(widthStart, widthEnd - widthStart,
                  std::string("var(") + kTextStrokeWidthVar + ", " + fallback + ")");
    bound = true;
    size_t colorEnd = style.find(';', widthEnd);
    pos = style.find(strokeProp, colorEnd == std::string::npos ? style.size() : colorEnd);
  }
  return bound;
}

// Builds the opening tag text with the animation declarations added to its style attribute. A tag
// without a style attribute gets one after its last attribute. `tagStr` is the opening tag without
// its closing '>', so the new attribute goes at the end, or before the '/' of a self-closing tag.
std::string BuildWovenTag(const std::string& tagStr, const std::string& animDecl,
                          const std::string& baseDecl, bool needsZeroTransformOrigin,
                          bool consumesTextStrokeWidthVar, bool fauxBoldStrokeWidth) {
  std::string woven = tagStr;
  size_t stylePos = woven.find(" style=\"");
  if (stylePos != std::string::npos) {
    size_t valStart = stylePos + 8;
    size_t valEnd = woven.find('"', valStart);
    if (valEnd != std::string::npos) {
      std::string styleVal = woven.substr(valStart, valEnd - valStart);
      if (needsZeroTransformOrigin && styleVal.find("transform-origin:") == std::string::npos) {
        if (!styleVal.empty() && styleVal.back() != ';') {
          styleVal += ';';
        }
        styleVal += "transform-origin:0 0";
      }
      if (consumesTextStrokeWidthVar) {
        bool bound = BindTextStrokeWidthVars(styleVal);
        // A faux-bold-only span has nothing to bind: the emulation exists only while the animation
        // says the text is bold, so the document never wrote a text stroke for it. The properties the
        // rule animates are declared here instead; the width starts at zero and is invisible until
        // the rule raises it.
        if (!bound && fauxBoldStrokeWidth) {
          if (!styleVal.empty() && styleVal.back() != ';') {
            styleVal += ';';
          }
          styleVal += "-webkit-text-stroke-color:currentColor;";
          styleVal += std::string("-webkit-text-stroke-width:var(") + kTextStrokeWidthVar + ")";
        }
      }
      if (!baseDecl.empty()) {
        if (!styleVal.empty() && styleVal.back() != ';') {
          styleVal += ';';
        }
        styleVal += baseDecl;
      }
      if (!styleVal.empty() && styleVal.back() != ';') {
        styleVal += ';';
      }
      styleVal += "animation:" + animDecl;
      woven.replace(valStart, valEnd - valStart, styleVal);
      return woven;
    }
  }
  std::string newStyle = " style=\"";
  if (needsZeroTransformOrigin) {
    newStyle += "transform-origin:0 0;";
  }
  if (!baseDecl.empty()) {
    newStyle += baseDecl + ";";
  }
  newStyle += "animation:" + animDecl + "\"";
  size_t insertPos = woven.size();
  if (insertPos > 0 && woven[insertPos - 1] == '>') {
    insertPos -= 1;
  }
  if (insertPos > 0 && woven[insertPos - 1] == '/') {
    insertPos -= 1;
  }
  woven.insert(insertPos, newStyle);
  return woven;
}

// Builds the <svg ...> opening tag with clipping lifted, or returns an empty string when the tag
// already exposes clipping or has no style attribute to extend.
std::string BuildLiftedSvgTag(const std::string& svgTag) {
  size_t stylePos = svgTag.find(" style=\"");
  if (stylePos == std::string::npos) {
    std::string lifted = svgTag;
    size_t insertPos = lifted.size() - 1;
    lifted.insert(insertPos, " style=\"overflow:visible\"");
    return lifted;
  }
  size_t valStart = stylePos + 8;
  size_t valEnd = svgTag.find('"', valStart);
  if (valEnd == std::string::npos) {
    return {};
  }
  std::string styleVal = svgTag.substr(valStart, valEnd - valStart);
  if (styleVal.find("overflow:") != std::string::npos) {
    return {};
  }
  if (!styleVal.empty() && styleVal.back() != ';') {
    styleVal += ';';
  }
  styleVal += "overflow:visible";
  std::string lifted = svgTag;
  lifted.replace(valStart, valEnd - valStart, styleVal);
  return lifted;
}

// ============================================================================
// Centralized NodeType + Channel Name -> Semantic Role Mapping Table
// ============================================================================
// To support a new PAGX animated property in HTML export:
//   1. Add a semantic role in `TargetChannelRole` (if not already covered).
//   2. Register `{NodeType::..., "channelName", TargetChannelRole::...}` in `kChannelBindingTable`.
//   3. Handle the role in `BindChannelToBundleSet` and the corresponding `Emit*Css` helper.

enum class TargetChannelRole {
  Unknown = 0,
  Opacity,
  LayerX,
  LayerY,
  LayerMatrix,
  LayerVisibility,
  GeometryWidth,
  RectangleRoundness,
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
  GradientStartAngle,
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
};

// True for the channel roles that build the layer / group transform list. A `matrix` channel
// replaces that whole list, so the pose components are what a matrix competes with.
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

// True for the channel roles that drive a Repeater: they are all fanned out over the copies.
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

struct ChannelBindingRule {
  NodeType nodeType;
  const char* channelName;
  TargetChannelRole role;
};

constexpr ChannelBindingRule kChannelBindingTable[] = {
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

TargetChannelRole LookupChannelRole(NodeType nodeType, const std::string& channelName) {
  for (const auto& rule : kChannelBindingTable) {
    if (rule.nodeType == nodeType && channelName == rule.channelName) {
      return rule.role;
    }
  }
  return TargetChannelRole::Unknown;
}

// ============================================================================
// Per-DOM-Target Bundle Data Structures & Pipeline Step Helpers
// ============================================================================

struct DomTargetBundle {
  std::string domId;
  const Node* primaryHost = nullptr;
  // The host layer is placed by a parent's flex layout, so its slot must not be folded into the
  // animated transform as well.
  bool primaryHostPlacedByFlex = false;
  // The host's static left/top were zeroed because a pose or matrix channel owns the position, so
  // the frame has to carry the authored layout origin inside the transform.
  bool primaryHostPositionZeroed = false;
  // The copy's alpha decay is only real when a painter existed before the Repeater.
  bool repeaterApplyDecay = false;
  std::vector<const AnimationObject*> objects = {};
  // Set for a Repeater copy bundle: which copy this tag paints.
  int repeaterIndex = -1;
  // Set for a RangeSelector glyph bundle: index into AnimationState::rangeSelectorGlyphs.
  int rangeGlyphIndex = -1;
  bool composedGlyph = false;
  size_t glyphScope = 0;
  // Set for a mask source bundle: the animated geometry lives inside the masked element's inline
  // <mask>, on a tag of its own. The masked layer keeps a separate bundle, so its own channels are
  // not consumed by the mask rule.
  const Path* maskPath = nullptr;
  // Set for a contour mask's animated path: its geometry is a clip outline on the masked element
  // rather than a painted shape with a tag of its own.
  bool maskPathAsClip = false;
  // Set when the layer's filter chain has stages CSS cannot rewrite per frame: the frame appends
  // this def to its own `blur()` / `drop-shadow()` chain.
  std::string residualFilterId = {};
  // Set for a DropShadowStyle bundle: the box its shadow div was emitted for.
  bool hasShadowBox = false;
  HTMLWriterContext::AnimationState::ShadowBox shadowBox = {};
  // Set for a Text bundle whose x/y channel is animated: the left/top the tag was placed at.
  bool hasTextOrigin = false;
  float textOriginX = 0.0f;
  float textOriginY = 0.0f;
};

struct FilterChannelSlot {
  const LayerFilter* filter = nullptr;
  const Channel* blurX = nullptr;
  const Channel* blurY = nullptr;
  const Channel* offsetX = nullptr;
  const Channel* offsetY = nullptr;
  const Channel* color = nullptr;
};

struct BundleChannelSet {
  const Channel* alphaCh = nullptr;
  const Channel* xCh = nullptr;
  const Channel* yCh = nullptr;
  const Channel* matrixCh = nullptr;
  const Channel* visibleCh = nullptr;
  const Channel* geometryWidthCh = nullptr;
  const Channel* roundnessCh = nullptr;
  const Channel* trimEndCh = nullptr;
  const Channel* trimStartCh = nullptr;
  const Channel* repeaterRotationCh = nullptr;
  const Channel* floodColorCh = nullptr;
  const Channel* geometryHeightCh = nullptr;
  const Channel* geometryPosXCh = nullptr;
  const Channel* geometryPosYCh = nullptr;
  const Channel* trimOffsetCh = nullptr;
  // Gradient geometry: `gradientTarget` is the colour source the element paints with.
  const ColorSource* gradientTarget = nullptr;
  const Channel* gradStartXCh = nullptr;
  const Channel* gradStartYCh = nullptr;
  const Channel* gradEndXCh = nullptr;
  const Channel* gradEndYCh = nullptr;
  const Channel* gradCenterXCh = nullptr;
  const Channel* gradCenterYCh = nullptr;
  const Channel* gradRadiusCh = nullptr;
  const Channel* gradStartAngleCh = nullptr;
  const Channel* stopColorCh = nullptr;
  // DropShadowStyle channels and the style node they belong to.
  const Node* shadowStyleTarget = nullptr;
  const Channel* shadowOffsetXCh = nullptr;
  const Channel* shadowOffsetYCh = nullptr;
  const Channel* shadowColorCh = nullptr;
  const Channel* shadowSpreadCh = nullptr;
  // Synthetic bold on a Text node: a stroke width, scaled by the font size.
  const Channel* fauxBoldCh = nullptr;
  const Channel* fauxItalicCh = nullptr;
  const Channel* fontFamilyCh = nullptr;
  const Channel* fontStyleCh = nullptr;
  // TextModifier channels; `modifierTarget` is the modifier they belong to.
  const Node* modifierTarget = nullptr;
  const Channel* modPosXCh = nullptr;
  const Channel* modPosYCh = nullptr;
  const Channel* modRotationCh = nullptr;
  const Channel* modScaleXCh = nullptr;
  const Channel* modScaleYCh = nullptr;
  const Channel* modSkewCh = nullptr;
  const Channel* modSkewAxisCh = nullptr;
  const Channel* modAnchorXCh = nullptr;
  const Channel* modAnchorYCh = nullptr;
  const Channel* modAlphaCh = nullptr;
  const Channel* modFillColorCh = nullptr;
  const Channel* modStrokeColorCh = nullptr;
  const Channel* modStrokeWidthCh = nullptr;
  const Channel* blendModeCh = nullptr;
  Color stopBaseColor = {};
  // Polystar: every channel rewrites the outline, so one struct keeps them together.
  bool hasPolystarGeometry = false;
  const Channel* starPointCountCh = nullptr;
  const Channel* starOuterRadiusCh = nullptr;
  const Channel* starInnerRadiusCh = nullptr;
  const Channel* starOuterRoundnessCh = nullptr;
  const Channel* starInnerRoundnessCh = nullptr;
  const Channel* starRotationCh = nullptr;
  const Channel* starPosXCh = nullptr;
  const Channel* starPosYCh = nullptr;
  // Static colour of the flooding filter, used when the channel is absent from a stop.
  Color floodBaseColor = {};
  const Channel* repeaterCopiesCh = nullptr;
  const Channel* repeaterStartAlphaCh = nullptr;
  const Channel* repeaterEndAlphaCh = nullptr;
  const Channel* repeaterOffsetCh = nullptr;
  const Channel* repeaterPositionXCh = nullptr;
  const Channel* repeaterPositionYCh = nullptr;
  const Channel* repeaterScaleXCh = nullptr;
  const Channel* repeaterScaleYCh = nullptr;
  const Channel* repeaterAnchorXCh = nullptr;
  const Channel* repeaterAnchorYCh = nullptr;
  const Channel* textAnchorXCh = nullptr;
  const Channel* textAnchorYCh = nullptr;
  const Channel* rangeStartCh = nullptr;
  const Channel* rangeEndCh = nullptr;
  const Channel* rangeOffsetCh = nullptr;
  const Channel* rangeEaseInCh = nullptr;
  const Channel* rangeEaseOutCh = nullptr;
  const Channel* rangeWeightCh = nullptr;
  const HTMLWriterContext::AnimationState::RangeSelectorGlyph* rangeGlyph = nullptr;
  // A flattened Group bakes its matrix into the static path data of every shape it holds, so any
  // route that rebuilds `d` has to reapply it: the tag keeps no `transform` of its own.
  bool hasShapeMatrix = false;
  Matrix shapeMatrix = {};
  const Repeater* repeaterTarget = nullptr;
  int repeaterIndex = -1;
  // When a copy's scale is expressed through a registered variable raised to this copy's constant
  // exponent (`pow()`), these carry the variable names and the exponent. Empty means the numeric
  // matrix path.
  std::string repeaterScaleVarX = {};
  std::string repeaterScaleVarY = {};
  float repeaterScaleExponent = 0.0f;
  // Set when the offset itself animates: the copy's exponent becomes `calc(var(--off) + index)` and
  // its translation follows the same variable instead of a constant per-frame number.
  std::string repeaterOffsetVar = {};
  // Set when the rule's stops come from a sampling grid rather than from source events. The output
  // carries a comment for it: an approximation has to be visible, not inferred from a stop count.
  bool sampledStops = false;
  // Set when the repeater's rotation animates: the copy's angle is `rotation(t) * index`, written as
  // a `calc()` over this variable so a full turn stays a real rotation instead of collapsing through
  // an `atan2` decomposition of the matrix.
  std::string repeaterRotationVar = {};
  // The copy's anchor, published as `transform-origin`: the browser then conjugates the pose
  // natively, which is what keeps the matrix linear once the scale is a variable.
  Point repeaterOrigin = {};
  // RoundCorner rounds the geometry declared before it, so the frame rebuilds that shape's `d`.
  const Channel* roundCornerCh = nullptr;
  const RoundCorner* roundCornerTarget = nullptr;
  const Element* roundCornerShape = nullptr;
  const TrimPath* trimTarget = nullptr;
  const Channel* rotCh = nullptr;
  const Channel* scaleXCh = nullptr;
  const Channel* scaleYCh = nullptr;
  const Channel* anchorXCh = nullptr;
  const Channel* anchorYCh = nullptr;
  const Channel* skewCh = nullptr;
  const Channel* layerSkewXCh = nullptr;
  const Channel* layerSkewYCh = nullptr;
  const Channel* anchorZCh = nullptr;
  const Channel* layerRotXCh = nullptr;
  const Channel* layerRotYCh = nullptr;
  const Channel* layerZCh = nullptr;
  const Channel* layerPerspectiveCh = nullptr;
  const Channel* layerMatrix3DCh = nullptr;
  const Channel* skewAxisCh = nullptr;
  const Channel* posXCh = nullptr;
  const Channel* posYCh = nullptr;
  const Channel* fillColorCh = nullptr;
  const Channel* fillAlphaCh = nullptr;
  const Channel* strokeColorCh = nullptr;
  const Channel* strokeAlphaCh = nullptr;
  const Channel* strokeWidthCh = nullptr;
  const Channel* dashOffsetCh = nullptr;
  const Channel* miterLimitCh = nullptr;
  const Fill* fillPainter = nullptr;
  const Stroke* strokePainter = nullptr;
  // Text shaping channels that map to a single CSS property. Text content, font family and font
  // style would need a step swap, and resizing a short single-line label is the only shaping
  // animation CSS reproduces faithfully, so only these two are bound.
  const Channel* fontSizeCh = nullptr;
  const Channel* letterSpacingCh = nullptr;

  std::unordered_map<const LayerFilter*, FilterChannelSlot> filterChMap = {};
  bool hasFilterAnim = false;

  // A Path whose point channels animate. The runtime moves the geometry itself, so the frame
  // rewrites `d`; only a contour mask turns that into a clip outline instead.
  const Path* pointPath = nullptr;
  // The point channels, keyed by point index. A coverage mask's path animates through the same maps.
  std::unordered_map<size_t, const Channel*> pointX = {};
  std::unordered_map<size_t, const Channel*> pointY = {};
  // Mask layer transform. A clip-path carries no matrix of its own, so the mask geometry has to be
  // baked into the generated coordinates.
  Matrix maskMatrix = {};

  std::set<Frame> keyTimes = {};
  std::unordered_map<Frame, SegmentEasing> stopEasings = {};
  // Times where two channels of the same rule want different timing functions. The stop there must
  // be split into linear sub-stops, because one stop's easing drives every property in the rule.
  std::set<Frame> mixedEasingTimes = {};
  std::set<Frame> holdEnds = {};
  // Start time -> end times of the hold segments in this bundle. A hold ends at its own next key,
  // which is not necessarily the next stop of the rule: another channel may have keys in between.
  std::unordered_map<Frame, std::set<Frame>> holdEndsByStart = {};
  // Frames that need an extra stop because a hold shares its rule with an interpolating channel.
  // Such a hold cannot use `steps(1, end)`: one stop's timing function covers every property in the
  // rule, so a held translation would freeze a rotating one. Pinning the held value
  // one frame before its end confines the jump to that frame and leaves the other channel's curve.
  // The merged set feeds the single-rule path, the transform one the split paths.
  std::set<Frame> holdPinTimes = {};
  std::set<Frame> transformGroupHoldPinTimes = {};
  // Which property groups this rule drives, as a bit mask: 1 = opacity/visibility, 2 = everything
  // else (transform, paint, geometry...). A rule normally drives both; when the two groups want
  // different timing functions the bundle is emitted as two rules with disjoint properties.
  int propertyGroups = 3;
  // Per-group timing, so each split rule keeps only its own stops and easing.
  std::set<Frame> opacityGroupTimes = {};
  // A hold channel (fauxBold, visibility) needs `steps(1, end)`, and a stop's timing function covers
  // every property in its rule - so it has to ride a rule of its own or it freezes the linear
  // channels beside it (a growing font used to freeze that way).
  std::set<Frame> steppedGroupTimes = {};
  std::unordered_map<Frame, SegmentEasing> steppedGroupEasings = {};
  std::set<Frame> steppedGroupMixed = {};
  bool steppedConflict = false;
  std::set<Frame> transformGroupTimes = {};
  std::unordered_map<Frame, SegmentEasing> opacityGroupEasings = {};
  std::unordered_map<Frame, SegmentEasing> transformGroupEasings = {};
  std::set<Frame> opacityGroupMixed = {};
  std::set<Frame> transformGroupMixed = {};
  bool crossGroupConflict = false;
  // Stop time -> end of the owning channel's own segment, for the curve that became the
  // representative easing at that time. A curve has to be sampled across its whole segment even
  // when another channel adds keys inside it (a linear `y` key at frame 10 must not cut the `x` Bezier
  // that runs to frame 60).
  std::unordered_map<Frame, Frame> easingSegmentEnds = {};
  std::unordered_map<Frame, Frame> steppedGroupEasingEnds = {};
  std::unordered_map<Frame, Frame> opacityGroupEasingEnds = {};
  std::unordered_map<Frame, Frame> transformGroupEasingEnds = {};
  // This rule drives a distributing layer's alpha. The stops write that layer's registered variable
  // (a ratio) instead of `opacity`, because the paints consume it themselves. Each layer has its own
  // name so nested fades multiply instead of overwriting each other.
  std::string fadeVarName = {};
  // The residual filter stage has no wrapper to live in (the host is not an absolutely positioned
  // div), so the frame has to carry it inside its own `filter` list.
  bool residualInline = false;
  // How many channels this bundle actually drives. A bundle whose animation only declares channels
  // the exporter does not support drives nothing and must not produce a rule at all.
  int boundChannels = 0;
  // Set for a paused mount: every stop evaluates this frame, so the rule holds the pose the runtime
  // shows at frame 0 instead of advancing or falling back to the authored value.
  Frame pausedFrame = -1;
  // Authored width of a real Stroke on the same span. The faux-bold emulation writes the same width
  // variable, so its stops add to this base instead of replacing it: writing `0px` while not bold
  // erased the authored outline.
  float fauxBoldBaseWidth = 0.0f;
  bool hasFauxBoldBaseWidth = false;
};

// The transform a rebuilt path carries: the mask's own matrix, then the flattened Group's. A
// clip-path has no matrix of its own, so both have to be baked into the generated coordinates.
Matrix PathRebuildMatrix(const BundleChannelSet& chSet) {
  return chSet.hasShapeMatrix ? chSet.maskMatrix * chSet.shapeMatrix : chSet.maskMatrix;
}

struct BundleTimingInfo {
  Frame bundleShiftFrames = 0;
  Frame effectiveDuration = 0;
};

// Binds `ch` to the CSS-mapped slot it drives and returns true, or returns false when the exporter
// has no CSS mapping for it (an unknown channel, a SolidColor no painter uses, or a malformed Path
// point channel). Only bound channels may contribute keyframe stops and easing to the bundle.
bool BindChannelToBundleSet(
    const Node* objTarget, const Channel* ch,
    const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
    BundleChannelSet& out) {
  auto tType = objTarget->nodeType();
  if (tType == NodeType::Path) {
    size_t ptIdx = 0;
    bool isX = false;
    if (!ParsePointChannelName(ch->name, ptIdx, isX)) {
      return false;
    }
    out.pointPath = static_cast<const Path*>(objTarget);
    if (isX) {
      out.pointX[ptIdx] = ch;
    } else {
      out.pointY[ptIdx] = ch;
    }
    return true;
  }

  TargetChannelRole role = LookupChannelRole(tType, ch->name);
  switch (role) {
    case TargetChannelRole::Opacity:
      out.alphaCh = ch;
      return true;
    case TargetChannelRole::LayerX:
      out.xCh = ch;
      return true;
    case TargetChannelRole::LayerY:
      out.yCh = ch;
      return true;
    case TargetChannelRole::LayerMatrix:
      out.matrixCh = ch;
      return true;
    case TargetChannelRole::LayerVisibility:
      if (ch->valueType() != ChannelValueType::Bool) {
        return false;
      }
      out.visibleCh = ch;
      return true;
    case TargetChannelRole::GeometryWidth:
      out.geometryWidthCh = ch;
      return true;
    case TargetChannelRole::GeometryHeight:
      out.geometryHeightCh = ch;
      return true;
    case TargetChannelRole::GeometryPosX:
      out.geometryPosXCh = ch;
      return true;
    case TargetChannelRole::GeometryPosY:
      out.geometryPosYCh = ch;
      return true;
    case TargetChannelRole::RectangleRoundness:
      out.roundnessCh = ch;
      return true;
    case TargetChannelRole::RoundCornerRadius:
      out.roundCornerCh = ch;
      out.roundCornerTarget = static_cast<const RoundCorner*>(objTarget);
      return true;
    // A 3D channel is emitted as one composed matrix3d. Anchored layers need the pivot folded into
    // that matrix differently than the static path does, so they keep the previous behaviour (the
    // channel is not exported) until anchor support lands.
    case TargetChannelRole::AnchorZ:
      out.anchorZCh = ch;
      return true;
    case TargetChannelRole::LayerRotationX:
      out.layerRotXCh = ch;
      return true;
    case TargetChannelRole::LayerRotationY:
      out.layerRotYCh = ch;
      return true;
    case TargetChannelRole::LayerZ:
      out.layerZCh = ch;
      return true;
    case TargetChannelRole::LayerPerspective:
      out.layerPerspectiveCh = ch;
      return true;
    case TargetChannelRole::LayerMatrix3D:
      out.layerMatrix3DCh = ch;
      return true;
    case TargetChannelRole::LayerSkewX:
      out.layerSkewXCh = ch;
      return true;
    case TargetChannelRole::LayerSkewY:
      out.layerSkewYCh = ch;
      return true;
    case TargetChannelRole::RangeSelectorStart:
      out.rangeStartCh = ch;
      return true;
    case TargetChannelRole::RangeSelectorEnd:
      out.rangeEndCh = ch;
      return true;
    case TargetChannelRole::RangeEaseIn:
      out.rangeEaseInCh = ch;
      return true;
    case TargetChannelRole::RangeEaseOut:
      out.rangeEaseOutCh = ch;
      return true;
    case TargetChannelRole::RangeWeight:
      out.rangeWeightCh = ch;
      return true;
    case TargetChannelRole::RangeSelectorOffset:
      out.rangeOffsetCh = ch;
      return true;
    case TargetChannelRole::RepeaterCopies:
      out.repeaterCopiesCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::TextAnchorX:
      out.textAnchorXCh = ch;
      return true;
    case TargetChannelRole::TextAnchorY:
      out.textAnchorYCh = ch;
      return true;
    case TargetChannelRole::RepeaterStartAlpha:
      out.repeaterStartAlphaCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterPositionX:
      out.repeaterPositionXCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterPositionY:
      out.repeaterPositionYCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterScaleX:
      out.repeaterScaleXCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterScaleY:
      out.repeaterScaleYCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterAnchorX:
      out.repeaterAnchorXCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterAnchorY:
      out.repeaterAnchorYCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterEndAlpha:
      out.repeaterEndAlphaCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterOffset:
      out.repeaterOffsetCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::RepeaterRotation:
      out.repeaterRotationCh = ch;
      out.repeaterTarget = static_cast<const Repeater*>(objTarget);
      return true;
    case TargetChannelRole::LayerBlendMode:
      out.blendModeCh = ch;
      return true;
    case TargetChannelRole::TextFauxBold:
      out.fauxBoldCh = ch;
      return true;
    case TargetChannelRole::TextFauxItalic:
      out.fauxItalicCh = ch;
      return true;
    case TargetChannelRole::TextFontFamily:
      out.fontFamilyCh = ch;
      return true;
    case TargetChannelRole::TextFontStyle:
      out.fontStyleCh = ch;
      return true;
    case TargetChannelRole::ModifierPosX:
      out.modPosXCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierPosY:
      out.modPosYCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierRotation:
      out.modRotationCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierScaleX:
      out.modScaleXCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierScaleY:
      out.modScaleYCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierSkew:
      out.modSkewCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierSkewAxis:
      out.modSkewAxisCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierAnchorX:
      out.modAnchorXCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierAnchorY:
      out.modAnchorYCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierAlpha:
      out.modAlphaCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierFillColor:
      out.modFillColorCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierStrokeColor:
      out.modStrokeColorCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ModifierStrokeWidth:
      out.modStrokeWidthCh = ch;
      out.modifierTarget = objTarget;
      return true;
    case TargetChannelRole::ShadowOffsetX:
      out.shadowOffsetXCh = ch;
      out.shadowStyleTarget = objTarget;
      return true;
    case TargetChannelRole::ShadowOffsetY:
      out.shadowOffsetYCh = ch;
      out.shadowStyleTarget = objTarget;
      return true;
    case TargetChannelRole::ShadowColor:
      out.shadowColorCh = ch;
      out.shadowStyleTarget = objTarget;
      return true;
    case TargetChannelRole::ShadowSpread:
      out.shadowSpreadCh = ch;
      out.shadowStyleTarget = objTarget;
      return true;
    case TargetChannelRole::StopColor:
      out.stopColorCh = ch;
      if (objTarget != nullptr && objTarget->nodeType() == NodeType::ColorStop) {
        out.stopBaseColor = static_cast<const ColorStop*>(objTarget)->color;
      }
      return true;
    case TargetChannelRole::GradientStartX:
      out.gradStartXCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientStartY:
      out.gradStartYCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientEndX:
      out.gradEndXCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientEndY:
      out.gradEndYCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientCenterX:
      out.gradCenterXCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientCenterY:
      out.gradCenterYCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientRadius:
      out.gradRadiusCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::GradientStartAngle:
      out.gradStartAngleCh = ch;
      out.gradientTarget = static_cast<const ColorSource*>(objTarget);
      return true;
    case TargetChannelRole::TrimOffset: {
      auto* trim = static_cast<const TrimPath*>(objTarget);
      if (trim->type != TrimType::Separate) {
        return false;
      }
      out.trimOffsetCh = ch;
      out.trimTarget = trim;
      return true;
    }
    case TargetChannelRole::TrimStart: {
      auto* trim = static_cast<const TrimPath*>(objTarget);
      if (trim->type != TrimType::Separate || trim->offset != 0.0f) {
        return false;
      }
      out.trimStartCh = ch;
      out.trimTarget = trim;
      return true;
    }
    case TargetChannelRole::TrimEnd: {
      auto* trim = static_cast<const TrimPath*>(objTarget);
      // A CSS dash animation models a separate trim on a single path. Multi-path continuous
      // trims redistribute length across paths and require different per-path stop values.
      if (trim->type != TrimType::Separate || trim->start != 0.0f || trim->offset != 0.0f) {
        return false;
      }
      out.trimEndCh = ch;
      out.trimTarget = trim;
      return true;
    }
    case TargetChannelRole::GroupPosX:
      out.posXCh = ch;
      return true;
    case TargetChannelRole::GroupPosY:
      out.posYCh = ch;
      return true;
    case TargetChannelRole::Rotation:
      out.rotCh = ch;
      return true;
    case TargetChannelRole::ScaleX:
      out.scaleXCh = ch;
      return true;
    case TargetChannelRole::ScaleY:
      out.scaleYCh = ch;
      return true;
    case TargetChannelRole::AnchorX:
      out.anchorXCh = ch;
      return true;
    case TargetChannelRole::AnchorY:
      out.anchorYCh = ch;
      return true;
    case TargetChannelRole::Skew:
      out.skewCh = ch;
      return true;
    case TargetChannelRole::SkewAxis:
      out.skewAxisCh = ch;
      return true;
    case TargetChannelRole::FontSize:
      out.fontSizeCh = ch;
      return true;
    case TargetChannelRole::LetterSpacing:
      out.letterSpacingCh = ch;
      return true;
    case TargetChannelRole::FillColor:
      out.fillColorCh = ch;
      out.fillPainter = static_cast<const Fill*>(objTarget);
      return true;
    case TargetChannelRole::FillAlpha:
      out.fillAlphaCh = ch;
      out.fillPainter = static_cast<const Fill*>(objTarget);
      return true;
    case TargetChannelRole::StrokeColor:
      out.strokeColorCh = ch;
      out.strokePainter = static_cast<const Stroke*>(objTarget);
      return true;
    case TargetChannelRole::StrokeAlpha:
      out.strokeAlphaCh = ch;
      out.strokePainter = static_cast<const Stroke*>(objTarget);
      return true;
    case TargetChannelRole::StrokeWidth:
      out.strokeWidthCh = ch;
      return true;
    case TargetChannelRole::StrokeMiterLimit:
      out.miterLimitCh = ch;
      return true;
    case TargetChannelRole::StrokeDashOffset:
      out.dashOffsetCh = ch;
      return true;
    case TargetChannelRole::SolidColorValue: {
      auto sIt = solidToPainter.find(static_cast<const SolidColor*>(objTarget));
      if (sIt == solidToPainter.end() || sIt->second == nullptr) {
        return false;
      }
      if (sIt->second->nodeType() == NodeType::Fill) {
        out.fillPainter = static_cast<const Fill*>(sIt->second);
        out.fillColorCh = ch;
        return true;
      }
      if (sIt->second->nodeType() == NodeType::Stroke) {
        out.strokePainter = static_cast<const Stroke*>(sIt->second);
        if (role == TargetChannelRole::SolidColorValue) {
          out.strokeColorCh = ch;
        } else {
          out.strokeAlphaCh = ch;
        }
        return true;
      }
      return false;
    }
    case TargetChannelRole::PolystarPointCount:
      out.starPointCountCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarOuterRadius:
      out.starOuterRadiusCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarInnerRadius:
      out.starInnerRadiusCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarOuterRoundness:
      out.starOuterRoundnessCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarInnerRoundness:
      out.starInnerRoundnessCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarRotation:
      out.starRotationCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarPositionX:
      out.starPosXCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::PolystarPositionY:
      out.starPosYCh = ch;
      out.hasPolystarGeometry = true;
      return true;
    case TargetChannelRole::FilterFloodColor:
      // Colour of the <feFlood> inside a pipeline filter: the only filter property CSS can animate.
      out.floodColorCh = ch;
      if (objTarget != nullptr && objTarget->nodeType() == NodeType::InnerShadowFilter) {
        out.floodBaseColor = static_cast<const InnerShadowFilter*>(objTarget)->color;
      } else if (objTarget != nullptr && objTarget->nodeType() == NodeType::BlendFilter) {
        out.floodBaseColor = static_cast<const BlendFilter*>(objTarget)->color;
      } else if (objTarget != nullptr && objTarget->nodeType() == NodeType::InnerShadowStyle) {
        out.floodBaseColor = static_cast<const InnerShadowStyle*>(objTarget)->color;
      }
      return true;
    case TargetChannelRole::FilterBlurX:
    case TargetChannelRole::FilterBlurY:
    case TargetChannelRole::FilterOffsetX:
    case TargetChannelRole::FilterOffsetY:
    case TargetChannelRole::FilterColor: {
      auto* flt = static_cast<const LayerFilter*>(objTarget);
      if (!IsCssAnimatableFilter(flt)) {
        // No CSS function expresses this stage, so the frame cannot rewrite it: binding it would
        // count a channel that writes nothing, attach an animation with no declarations and, beside
        // a residual def, wrap the element for a filter that never moves.
        return false;
      }
      auto& fc = out.filterChMap[flt];
      fc.filter = flt;
      out.hasFilterAnim = true;
      if (role == TargetChannelRole::FilterBlurX) {
        fc.blurX = ch;
      } else if (role == TargetChannelRole::FilterBlurY) {
        fc.blurY = ch;
      } else if (role == TargetChannelRole::FilterOffsetX) {
        fc.offsetX = ch;
      } else if (role == TargetChannelRole::FilterOffsetY) {
        fc.offsetY = ch;
      } else {
        fc.color = ch;
      }
      return true;
    }
    case TargetChannelRole::Unknown:
      return false;
  }
  return false;
}

// A bundle's stop count and the key times it is sampled from are bounded by the playable window: a
// legal but unreachable tail key (frame 1e9) used to walk every sampling loop across the whole
// authored range, which allocated hundreds of millions of times before the window was ever applied.
constexpr Frame kMaxBundleStops = 4096;
// Ceilings for the budgets that guard the expensive paths: a channel longer than this is not treated
// as a hand-authored curve, and a mixed text pose beyond these bounds is refused with an error rather
// than ground through per glyph.
constexpr size_t kMaxKeysPerChannel = 4096;
constexpr int kMaxMixedGlyphs = 1024;
constexpr Frame kMaxMixedDurationFrames = 4096;
constexpr double kMaxMixedGlyphFrames = 262144.0;

// Inserts a sampled frame when it is inside the window and the bundle still has budget.
static void AddBoundedSample(std::set<Frame>& times, Frame t, Frame limit) {
  if (t < 0 || t > limit || times.size() >= kMaxBundleStops) {
    return;
  }
  times.insert(t);
}

// Frames where a linear segment passes an integer value, clipped to the playable window.
// The enumeration runs over value boundaries, and those crossings are NOT ordered in time when the
// value descends: iterating 4,5,…,9 on a 10->3 segment yields 102,85,68,51,34,17, so treating the
// first out-of-window crossing as "every later one is out too" dropped all the reachable switches
//. The band is clipped to the values the segment actually reaches inside the window, and a
// probe budget keeps an absurd range from guessing.
std::vector<Frame> ValueCrossingFrames(const Channel* channel, double v0, double v1, Frame t0,
                                       Frame t1, Frame limit) {
  std::vector<Frame> frames = {};
  if (v0 == v1) {
    return frames;
  }
  const Frame span = t1 - t0;
  double reachable = 1.0;
  if (span > 0) {
    reachable = static_cast<double>(limit - t0) / static_cast<double>(span);
  }
  reachable = std::clamp(reachable, 0.0, 1.0);
  // The window can end inside the segment, and an eased segment is not linear there: the linear
  // reading said 6 where the channel has already reached 8.25, so the integers in between were never
  // enumerated and no amount of bisection could find them. Ask the channel for its value at the last
  // frame of the window instead.
  const Frame windowEnd = std::min(limit, t1);
  double reachableValue = v0 + (v1 - v0) * reachable;
  if (channel != nullptr && windowEnd >= t0) {
    reachableValue = EvalFloatChannel(channel, windowEnd, static_cast<float>(v0));
  }
  const double lo = std::min(v0, reachableValue);
  const double hi = std::max(v0, reachableValue);
  const bool ascending = reachableValue >= v0;
  constexpr int kMaxCrossingProbes = 512;
  int probes = 0;
  for (double boundary = std::floor(lo) + 1.0; boundary < hi && probes < kMaxCrossingProbes;
       boundary += 1.0, ++probes) {
    // Solve on the channel's own evaluator instead of assuming the value is linear in time: an eased
    // segment reaches the same integer at a different frame, and pinning the step at the linear
    // estimate switched the outline early or late. Bisection over whole frames costs log2(span)
    // evaluations per boundary and adds no stop of its own.
    if (channel == nullptr) {
      // No bound channel to ask (the caller only has the key values): keep the linear estimate.
      const double ratio = (boundary - v0) / (v1 - v0);
      const Frame crossing = t0 + static_cast<Frame>(ratio * span);
      if (crossing >= 0 && crossing <= limit) {
        frames.push_back(crossing);
      }
      continue;
    }
    auto passes = [&](Frame frame) {
      const double value = EvalFloatChannel(channel, frame, static_cast<float>(v0));
      return ascending ? value >= boundary : value <= boundary;
    };
    Frame low = t0;
    Frame high = windowEnd;
    if (high < low || !passes(high)) {
      continue;
    }
    while (low < high) {
      const Frame mid = low + (high - low) / 2;
      if (passes(mid)) {
        high = mid;
      } else {
        low = mid + 1;
      }
    }
    if (low >= 0 && low <= limit) {
      frames.push_back(low);
    }
  }
  return frames;
}

// The frame a paused mount shows: the start of its rule window. The evaluation offset is not folded
// in - a paused instance holds currentTime at zero, so it shows its first frame even when the
// timeline declares an offset (measured on a probe: offset 30 of a 0.2->1 ramp still shows 0.2).
Frame PausedPoseFrame(const BundleTimingInfo& timing) {
  return timing.bundleShiftFrames;
}

// The frame a stop evaluates. A paused mount shows one pose, so every stop reads that frame while
// the stops themselves keep the rule's own span - a rule collapsed onto {held, held + 1} only holds
// the pose for one frame and lets the last stop evaluate a frame later.
Frame EvalFrameFor(const BundleChannelSet& chSet, Frame t) {
  return chSet.pausedFrame >= 0 ? chSet.pausedFrame : t;
}

// Same rule at sub-frame precision: glyph pieces are cut at fractional times, and rounding them to a
// whole frame would move the stop.
double EvalFrameForAt(const BundleChannelSet& chSet, double t) {
  return chSet.pausedFrame >= 0 ? static_cast<double>(chSet.pausedFrame) : t;
}

// True when a channel of the animation keeps keys beyond the animation's own duration. Such a
// timeline cannot share a rule with a longer one: the merged window would evaluate those keys
// instead of freezing at the timeline's end, which is what the runtime does.
bool AnimationHasKeysPastEnd(const Animation* anim) {
  for (auto* obj : anim->objects) {
    if (obj == nullptr) {
      continue;
    }
    for (auto* ch : obj->channels) {
      if (ch == nullptr) {
        continue;
      }
      std::set<Frame> times = {};
      std::unordered_map<Frame, SegmentEasing> easings = {};
      std::set<Frame> mixed = {};
      std::set<Frame> pins = {};
      std::unordered_map<Frame, std::set<Frame>> holdEnds = {};
      std::unordered_map<Frame, Frame> segmentEnds = {};
      ExtractChannelTimesAndEasing(ch, times, easings, mixed, pins, holdEnds, segmentEnds);
      if (!times.empty() && *times.rbegin() > anim->duration) {
        return true;
      }
    }
  }
  return false;
}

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

std::string MakeSafeVarFragment(const std::string& text);

BundleChannelSet CollectBundleChannels(
    PAGXDocument& doc, const DomTargetBundle& bundle,
    const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
    const std::unordered_map<const Path*, Layer*>& maskPathToLayer, Frame samplingLimit,
    const std::unordered_map<const AnimationObject*, const Animation*>& objectOwner) {
  BundleChannelSet result = {};
  // Channels a matrix covers inside their own animation never reach the bundle.
  std::unordered_set<const Channel*> matrixCovered = {};
  CollectMatrixCoveredChannels(bundle, objectOwner, matrixCovered);
  for (auto* obj : bundle.objects) {
    Node* objTarget = ResolveTargetNode(doc, obj->target);
    if (objTarget == nullptr) {
      continue;
    }
    // A `matrix` replaces the whole transform, but only inside the animation that writes it: a later
    // animation posing the same layer overrides that matrix with its own components (a matrix3D timeline
    // followed by an independent position timeline, say).
    bool poseComponentInObject = false;
    const bool matrixFromEarlierObject =
        result.matrixCh != nullptr || result.layerMatrix3DCh != nullptr;
    bool matrixInObject = false;
    for (auto* ch : obj->channels) {
      if (ch == nullptr || matrixCovered.count(ch) > 0) {
        continue;
      }
      // An unbound channel has no CSS property to drive, so its keys must not split the bound
      // channels' keyframes or override their easing.
      if (BindChannelToBundleSet(objTarget, ch, solidToPainter, result)) {
        ++result.boundChannels;
        // Throwaway sinks for the extractions that do not feed a pinned hold.
        std::set<Frame> unusedPins = {};
        std::unordered_map<Frame, std::set<Frame>> unusedHoldEnds = {};
        std::unordered_map<Frame, Frame> unusedSegmentEnds = {};
        if (bundle.composedGlyph) {
          std::set<Frame> times;
          std::unordered_map<Frame, SegmentEasing> easings;
          std::set<Frame> mixed;
          ExtractChannelTimesAndEasing(ch, times, easings, mixed, unusedPins, unusedHoldEnds,
                                       unusedSegmentEnds);
          for (auto time = times.begin(); time != times.end(); ++time) {
            auto next = std::next(time);
            auto easing = easings.find(*time);
            if (next != times.end() && easing != easings.end() &&
                easing->second.type == KeyframeInterpolationType::Hold) {
              result.holdEnds.insert(*next);
            }
          }
        }
        auto role = LookupChannelRole(objTarget->nodeType(), ch->name);
        if (role == TargetChannelRole::LayerMatrix || role == TargetChannelRole::LayerMatrix3D) {
          matrixInObject = true;
        } else if (IsPoseComponentRole(role)) {
          poseComponentInObject = true;
        }
        if (role == TargetChannelRole::PolystarPointCount) {
          // The point count decides how many vertices the outline has, which CSS cannot interpolate;
          // the crossing stops and the floored `d` already express its jump. Letting its `hold` keys
          // into the bundle's shared easings made every linear channel beside it step as well
          // (a star froze in 4-frame jumps that way). Only its times are needed.
          std::set<Frame> countTimes = {};
          std::unordered_map<Frame, SegmentEasing> ignoredEasings = {};
          std::set<Frame> ignoredMixed = {};
          ExtractChannelTimesAndEasing(ch, countTimes, ignoredEasings, ignoredMixed, unusedPins,
                                       unusedHoldEnds, unusedSegmentEnds);
          result.keyTimes.insert(countTimes.begin(), countTimes.end());
          continue;
        }
        ExtractChannelTimesAndEasing(ch, result.keyTimes, result.stopEasings,
                                     result.mixedEasingTimes, result.holdPinTimes,
                                     result.holdEndsByStart, result.easingSegmentEnds);
        // Opacity and visibility are their own property group: they can ride their own animation
        // without colliding with the transform/paint group.
        bool stepped =
            role == TargetChannelRole::TextFauxBold || role == TargetChannelRole::LayerVisibility;
        bool opacityGroup = !stepped && role == TargetChannelRole::Opacity;
        if (stepped) {
          ExtractChannelTimesAndEasing(ch, result.steppedGroupTimes, result.steppedGroupEasings,
                                       result.steppedGroupMixed, unusedPins, result.holdEndsByStart,
                                       result.steppedGroupEasingEnds);
        } else {
          ExtractChannelTimesAndEasing(
              ch, opacityGroup ? result.opacityGroupTimes : result.transformGroupTimes,
              opacityGroup ? result.opacityGroupEasings : result.transformGroupEasings,
              opacityGroup ? result.opacityGroupMixed : result.transformGroupMixed,
              opacityGroup ? unusedPins : result.transformGroupHoldPinTimes, result.holdEndsByStart,
              opacityGroup ? result.opacityGroupEasingEnds : result.transformGroupEasingEnds);
        }
      }
    }
    if (poseComponentInObject && matrixFromEarlierObject && !matrixInObject) {
      // This animation poses the layer with its own components, so the matrix an earlier animation
      // wrote no longer describes the layer. Dropping it here is what makes the priority local to
      // each animation instead of spanning the whole bundle.
      result.matrixCh = nullptr;
      result.layerMatrix3DCh = nullptr;
    }
  }
  for (const auto& entry : result.opacityGroupEasings) {
    auto other = result.transformGroupEasings.find(entry.first);
    if (other != result.transformGroupEasings.end() && other->second != entry.second) {
      result.crossGroupConflict = true;
      break;
    }
  }
  result.steppedConflict =
      !result.steppedGroupTimes.empty() &&
      (!result.opacityGroupTimes.empty() || !result.transformGroupTimes.empty());
  if (result.starPointCountCh != nullptr &&
      result.starPointCountCh->valueType() == ChannelValueType::Float) {
    // Everything else about a polystar is linear in the path's coordinates (position and rotation
    // ride on `transform`), but a point count step changes how many points the outline has, which
    // CSS cannot interpolate. Stop on both sides of every integer the channel crosses.
    const auto& keys = static_cast<const TypedChannel<float>*>(result.starPointCountCh)->keyframes;
    constexpr Frame kCrossingEpsilon = 1;
    if (!keys.empty()) {
      // A count that lands on an integer at the end must not be reached by morphing the whole last
      // segment: hold the previous count until the frame before the final key.
      result.keyTimes.insert(keys.back().time - kCrossingEpsilon);
    }
    for (size_t k = 0; k + 1 < keys.size(); ++k) {
      double v0 = keys[k].value;
      double v1 = keys[k + 1].value;
      if (v1 == v0) {
        continue;
      }
      for (Frame crossing : ValueCrossingFrames(result.starPointCountCh, v0, v1, keys[k].time,
                                                keys[k + 1].time, samplingLimit)) {
        // Hold the old point count up to the crossing, then switch: CSS would otherwise morph the
        // two outlines into each other across the whole interval.
        AddBoundedSample(result.keyTimes, crossing - kCrossingEpsilon, samplingLimit);
        AddBoundedSample(result.keyTimes, crossing + kCrossingEpsilon, samplingLimit);
      }
    }
  }
  if ((result.starOuterRoundnessCh != nullptr || result.starInnerRoundnessCh != nullptr) &&
      result.starPointCountCh != nullptr && !result.keyTimes.empty()) {
    // Roundness only moves the bezier handles, and each handle is affine in it: with a fixed point
    // count the whole outline interpolates straight between two keys. A changing point count is the
    // one thing that alters the command structure (a vertex appears or disappears), so only that
    // case keeps the grid; sampling the fixed-count case baked a 2-key animation into 16 stops.
    // The emptiness check matters: a roundness channel with no keys is a legal document, and the
    // grid would otherwise be dereferenced while empty.
    constexpr Frame kRoundnessStep = 4;
    result.sampledStops = true;
    Frame first = *result.keyTimes.begin();
    Frame last = std::min(*result.keyTimes.rbegin(), samplingLimit);
    for (Frame t = first; t <= last; t += kRoundnessStep) {
      AddBoundedSample(result.keyTimes, t, samplingLimit);
    }
  }
  // A copy's pose composes several factors of `prog = index + offset`: a translation, a rotation and
  // a `pow(scale, prog)` scale, all conjugated by the anchor. Linear interpolation of the emitted
  // matrix is exact only for a narrow shape, so the grid is dropped only where that shape holds; any
  // other combination keeps it. "Unit scale" alone is not the test: two animated factors multiply
  // into one emitted number, an atan2-decomposed rotation can lose a full turn, and the alpha decay
  // clamps at the ends.
  // Only a copy bundle has copies to place; every other bundle takes the plain route.
  bool repeaterNeedsGrid = false;
  if (!result.keyTimes.empty() && bundle.repeaterIndex >= 0) {
    repeaterNeedsGrid = true;
    const Repeater* rep = result.repeaterTarget;
    if (rep != nullptr) {
      const bool anchorIsZero = FloatNearlyZero(rep->anchor.x) && FloatNearlyZero(rep->anchor.y);
      // A rotation that is zero at both ends can still describe motion (`0 -> 360`): the decomposed
      // output would carry no `rotate()` at all, so a rotating repeater always keeps the grid.
      const bool rotationIsFixed =
          FloatNearlyZero(rep->rotation) && result.repeaterRotationCh == nullptr;
      const bool copiesIsFixed = result.repeaterCopiesCh == nullptr;
      const bool scaleIsOne =
          FloatNearlyZero(rep->scale.x - 1.0f) && FloatNearlyZero(rep->scale.y - 1.0f) &&
          result.repeaterScaleXCh == nullptr && result.repeaterScaleYCh == nullptr;
      const bool offsetMoves = result.repeaterOffsetCh != nullptr;
      const bool positionMoves =
          result.repeaterPositionXCh != nullptr || result.repeaterPositionYCh != nullptr;
      const bool alphaMoves =
          result.repeaterStartAlphaCh != nullptr || result.repeaterEndAlphaCh != nullptr;
      // `position * prog`, `alpha * normalized index`: two animated factors bend the product.
      const int movingFactors =
          (offsetMoves ? 1 : 0) + (positionMoves ? 1 : 0) + (alphaMoves ? 1 : 0);
      bool alphaUnclamped = true;
      if (bundle.repeaterApplyDecay) {
        // The decay clamps its normalized index to [0, 1]; once the window can leave that range the
        // curve bends, and CSS would interpolate straight through the bend.
        const float copies = std::max(std::ceil(rep->copies), 1.0f);
        const int count = static_cast<int>(copies);
        const int index = bundle.repeaterIndex;
        const float idx = static_cast<float>(
            rep->order == RepeaterOrder::AboveOriginal ? index : (count - 1 - index));
        float offsetLow = rep->offset;
        float offsetHigh = rep->offset;
        if (offsetMoves) {
          const auto& keys =
              static_cast<const TypedChannel<float>*>(result.repeaterOffsetCh)->keyframes;
          for (const auto& key : keys) {
            offsetLow = std::min(offsetLow, key.value);
            offsetHigh = std::max(offsetHigh, key.value);
          }
        }
        alphaUnclamped = (idx + offsetLow) / copies >= 0.0f && (idx + offsetHigh) / copies <= 1.0f;
      }
      repeaterNeedsGrid = !(anchorIsZero && rotationIsFixed && copiesIsFixed && scaleIsOne &&
                            movingFactors <= 1 && alphaUnclamped);
      // The scale compounds as `pow(scale, prog)`. A registered variable carries the authored keys
      // and each copy raises it to a constant exponent, which a browser evaluates exactly - so the
      // grid is not needed for a scale animation either. Conditions: a positive base (a fractional
      // exponent of a non-positive base is not a real number), no anchor conjugation, no rotation,
      // and a constant exponent (offset / copies must not move).
      // An animated offset turns the exponent into `index + offset(t)`, which `pow()` takes as a
      // `calc()` expression. Two side effects have to stay out of the way first: the alpha decay
      // clamps its normalized index (a kink a pair of stops cannot express) and a copy-count change
      // moves the index itself. A constant alpha has no clamp to bend, so that case is trackable.
      // The decay clamps its normalized index, and CSS has the same `clamp()`: with constant alpha
      // ends the whole curve is one expression over the offset variable, so an animated offset no
      // longer needs the grid. An alpha channel that animates would multiply two variables, which a
      // `calc()` cannot express.
      const bool alphaIsConstant =
          result.repeaterStartAlphaCh == nullptr && result.repeaterEndAlphaCh == nullptr;
      const bool offsetTrackable = result.repeaterOffsetCh == nullptr || alphaIsConstant;
      // Two animated factors multiply into one emitted number (`rotation(t) * offset(t)`), which a
      // `calc()` cannot express, so that pair keeps the grid. The anchor is no such product: it is
      // applied as `transform-origin`, which the browser conjugates natively.
      const bool rotationTrackable =
          result.repeaterRotationCh == nullptr || result.repeaterOffsetCh == nullptr;
      const bool poseTrackable =
          (result.repeaterScaleXCh != nullptr || result.repeaterScaleYCh != nullptr ||
           result.repeaterOffsetCh != nullptr || result.repeaterRotationCh != nullptr) &&
          rep->scale.x > 0.0f && rep->scale.y > 0.0f && offsetTrackable && rotationTrackable &&
          result.repeaterCopiesCh == nullptr;
      const bool scaleTrackable = poseTrackable;
      if (scaleTrackable) {
        const int count = static_cast<int>(std::max(std::ceil(rep->copies), 1.0f));
        const int index = bundle.repeaterIndex;
        const float exponent =
            static_cast<float>(rep->order == RepeaterOrder::AboveOriginal ? index
                                                                          : (count - 1 - index)) +
            rep->offset;
        // One variable per repeater, not per copy: every copy raises the same authored scale, so
        // duplicating the rule and its keys per copy would only bloat the output. The repeater's own
        // id names it; a copy's id is the fallback when the node is anonymous.
        const std::string owner = rep->id.empty() ? bundle.domId : rep->id;
        const std::string fragment = "pagx_rep_" + MakeSafeVarFragment(owner);
        result.repeaterScaleExponent = exponent;
        if (result.repeaterScaleXCh != nullptr) {
          result.repeaterScaleVarX = "--" + fragment + "-sx";
        }
        if (result.repeaterScaleYCh != nullptr) {
          result.repeaterScaleVarY = "--" + fragment + "-sy";
        }
        if (result.repeaterOffsetCh != nullptr) {
          result.repeaterOffsetVar = "--" + fragment + "-off";
        }
        if (result.repeaterRotationCh != nullptr) {
          result.repeaterRotationVar = "--" + fragment + "-rot";
        }
        result.repeaterOrigin = Point{rep->anchor.x, rep->anchor.y};
        repeaterNeedsGrid = false;
        // The copy's own rule now carries no per-frame numbers: the scale and the offset come from
        // their own variables, so a sample inserted to reconcile two channels' curves has nothing
        // left to express.
        result.mixedEasingTimes.clear();
        // A curve on a stop that repeats the same declarations would only be noise.
        result.stopEasings.clear();
      }
      // A bundle whose only animated repeater channel is `copies` needs no grid: `n = ceil(copies)`
      // only changes where the count crosses an integer, and the stops already inserted for those
      // crossings pin every value in between. Sampling the pose every few frames added nothing.
      const bool copiesOnly =
          result.repeaterCopiesCh != nullptr && result.repeaterScaleXCh == nullptr &&
          result.repeaterScaleYCh == nullptr && result.repeaterOffsetCh == nullptr &&
          result.repeaterRotationCh == nullptr && result.repeaterStartAlphaCh == nullptr &&
          result.repeaterEndAlphaCh == nullptr && result.repeaterAnchorXCh == nullptr &&
          result.repeaterAnchorYCh == nullptr && result.repeaterPositionXCh == nullptr &&
          result.repeaterPositionYCh == nullptr;
      if (copiesOnly) {
        repeaterNeedsGrid = false;
      }
      // An animated anchor is affine in the pose as long as the rotation is static: the runtime's
      // `T(-a) R(rot*prog) T(pos*prog) T(a)` gives `pos*prog + (I - R(rot*prog)) * a`, and with one
      // copy `R` is a constant matrix. Two keys then interpolate exactly - the grid only existed
      // because the anchor used to be folded into a matrix computed per frame.
      const bool anchorOnly =
          (result.repeaterAnchorXCh != nullptr) != (result.repeaterAnchorYCh != nullptr) &&
          result.repeaterCopiesCh == nullptr && result.repeaterOffsetCh == nullptr &&
          result.repeaterScaleXCh == nullptr && result.repeaterScaleYCh == nullptr &&
          result.repeaterRotationCh == nullptr && result.repeaterStartAlphaCh == nullptr &&
          result.repeaterEndAlphaCh == nullptr && result.repeaterPositionXCh == nullptr &&
          result.repeaterPositionYCh == nullptr && FloatNearlyZero(rep->scale.x - 1.0f) &&
          FloatNearlyZero(rep->scale.y - 1.0f);
      if (anchorOnly) {
        repeaterNeedsGrid = false;
        result.mixedEasingTimes.clear();
        result.stopEasings.clear();
      }
    }
  }
  if (repeaterNeedsGrid && !result.keyTimes.empty()) {
    constexpr Frame kRepeaterStep = 4;
    result.sampledStops = true;
    Frame first = *result.keyTimes.begin();
    Frame last = std::min(*result.keyTimes.rbegin(), samplingLimit);
    for (Frame t = first; t <= last; t += kRepeaterStep) {
      AddBoundedSample(result.keyTimes, t, samplingLimit);
    }
  }
  // A Repeater copy bundle drives exactly one copy; the emitter needs its index to recompose the
  // per-copy matrix.
  result.repeaterIndex = bundle.repeaterIndex;
  if (result.repeaterCopiesCh != nullptr &&
      result.repeaterCopiesCh->valueType() == ChannelValueType::Float) {
    // Crossing an integer copy count appends a copy and shifts every other copy's index, which is a
    // step in the middle of an otherwise linear channel. Stops on both sides of each crossing keep
    // that step instead of letting CSS interpolate through it.
    const auto& keys = static_cast<const TypedChannel<float>*>(result.repeaterCopiesCh)->keyframes;
    // One frame after the crossing: the stop carries the new copy layout.
    constexpr Frame kCrossingEpsilon = 1;
    for (size_t k = 0; k + 1 < keys.size(); ++k) {
      // Only linear segments have a single crossing time; other segments are sampled at their keys.
      double v0 = keys[k].value;
      double v1 = keys[k + 1].value;
      if (v1 == v0) {
        continue;
      }
      // A key that lands exactly on an integer starts a new copy count immediately after it, so the
      // frame right after the key already shows the shifted layout.
      AddBoundedSample(result.keyTimes, keys[k].time + kCrossingEpsilon, samplingLimit);
      for (Frame crossing :
           ValueCrossingFrames(nullptr, v0, v1, keys[k].time, keys[k + 1].time, samplingLimit)) {
        AddBoundedSample(result.keyTimes, crossing, samplingLimit);
        AddBoundedSample(result.keyTimes, crossing + kCrossingEpsilon, samplingLimit);
      }
    }
  }
  // Keys past the window are unreachable; drop whatever the channel collection added beyond it so
  // the stop emitter never sees an out-of-range time.
  for (auto it = result.keyTimes.upper_bound(samplingLimit); it != result.keyTimes.end();) {
    it = result.keyTimes.erase(it);
  }
  if (result.keyTimes.empty() && samplingLimit >= 0 && result.boundChannels > 0) {
    // Every key sits past the window, and the channel still holds its first key's value there: the
    // runtime does not fall back to the authored value (measured on a probe whose only key is at
    // frame 100 of a 60-frame timeline - the reference shows that key's 0.3 from frame 0). One stop
    // inside the window makes the rule exist and evaluate that held value.
    result.keyTimes.insert(0);
  }
  if (result.pointPath != nullptr) {
    auto maskIt = maskPathToLayer.find(result.pointPath);
    if (maskIt != maskPathToLayer.end() && maskIt->second != nullptr &&
        maskIt->second->mask != nullptr) {
      Matrix maskMatrix = {};
      if (FindMaskPathMatrix(maskIt->second->mask, result.pointPath, {}, 0, maskMatrix)) {
        result.maskMatrix = maskMatrix;
      }
    }
  }
  return result;
}

// A selector channel moves the range edges every frame, so the glyph factor is not one easing per
// key segment: the frame samples it and writes the timing per stop instead.
bool IsSelectorDriven(const BundleChannelSet& chSet) {
  return chSet.rangeGlyph != nullptr &&
         (chSet.rangeStartCh != nullptr || chSet.rangeEndCh != nullptr ||
          chSet.rangeOffsetCh != nullptr || chSet.rangeEaseInCh != nullptr ||
          chSet.rangeEaseOutCh != nullptr || chSet.rangeWeightCh != nullptr);
}

BundleTimingInfo ComputeBundleTiming(const Animation* anim, int64_t evalOffsetFrames,
                                     const BundleChannelSet& chSet) {
  BundleTimingInfo timing = {};
  Frame minKeyTime = *chSet.keyTimes.begin();
  Frame maxKeyTime = *chSet.keyTimes.rbegin();

  // Detect per-bundle keyframe shift when multiple delayed animations were coalesced
  // into a single Animation with duration D, leaving this bundle's keyframes on [D0, D0 + D]
  // where maxKeyTime > anim->duration, OR when LoopMode::Once has no explicit evaluationOffset
  // and keyframes start at minKeyTime > 0 (HTMLAnimationBuilder bakes delayFrames into duration
  // and keyframe times for LoopMode::Once).
  if (minKeyTime > 0 &&
      (maxKeyTime > anim->duration || (anim->loop == LoopMode::Once && evalOffsetFrames == 0))) {
    timing.bundleShiftFrames = minKeyTime;
  }

  timing.effectiveDuration = anim->duration;
  if (timing.bundleShiftFrames > 0 && anim->duration > timing.bundleShiftFrames) {
    timing.effectiveDuration = anim->duration - timing.bundleShiftFrames;
  }
  // A key past the duration is only an interpolation target: the runtime never advances beyond
  // anim->duration, so entering the window at that boundary already yields the interpolated value.
  // Extending the CSS duration to reach such a key would both slow the animation down and change
  // the loop period, so the window stays anim->duration long and the key itself is dropped.

  return timing;
}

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
    float x = EvalFloatChannel(chSet.textAnchorXCh, t, text->position.x);
    float y = EvalFloatChannel(chSet.textAnchorYCh, t, text->position.y);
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
    // A repeater paints one copy per repetition, so every copy recomposes its own pose and opacity
    // from the channel values at this frame. `copies` additionally decides how many copies exist and
    // shifts the remaining indices, which is why n and idx are evaluated here too.
    const Repeater* rep = chSet.repeaterTarget;
    RepeaterValues values = RepeaterValuesFrom(rep);
    values.rotation = EvalFloatChannel(chSet.repeaterRotationCh, t, rep->rotation);
    values.startAlpha = EvalFloatChannel(chSet.repeaterStartAlphaCh, t, rep->startAlpha);
    values.endAlpha = EvalFloatChannel(chSet.repeaterEndAlphaCh, t, rep->endAlpha);
    values.offset = EvalFloatChannel(chSet.repeaterOffsetCh, t, rep->offset);
    values.positionX = EvalFloatChannel(chSet.repeaterPositionXCh, t, rep->position.x);
    values.positionY = EvalFloatChannel(chSet.repeaterPositionYCh, t, rep->position.y);
    values.scaleX = EvalFloatChannel(chSet.repeaterScaleXCh, t, rep->scale.x);
    values.scaleY = EvalFloatChannel(chSet.repeaterScaleYCh, t, rep->scale.y);
    values.anchorX = EvalFloatChannel(chSet.repeaterAnchorXCh, t, rep->anchor.x);
    values.anchorY = EvalFloatChannel(chSet.repeaterAnchorYCh, t, rep->anchor.y);
    float copiesValue = EvalFloatChannel(chSet.repeaterCopiesCh, t, rep->copies);
    // A non-finite key would make the copy count meaningless (and the cast undefined); the static
    // path already treats such an authored value as "no copies", so the frame does the same.
    copiesValue = std::isfinite(copiesValue) ? std::max(copiesValue, 0.0f) : 0.0f;
    int n = static_cast<int>(std::ceil(copiesValue));
    float frac = copiesValue - std::floor(copiesValue);
    int i = chSet.repeaterIndex;
    int idx = (rep->order == RepeaterOrder::AboveOriginal) ? i : (n - 1 - i);
    float alpha = 0.0f;
    std::string alphaCss = {};
    if (i < n) {
      alpha = 1.0f;
      if (bundle.repeaterApplyDecay) {
        float denom = std::max(static_cast<float>(n), 1.0f);
        float np = std::clamp((static_cast<float>(idx) + values.offset) / denom, 0.0f, 1.0f);
        alpha *= values.startAlpha + (values.endAlpha - values.startAlpha) * np;
      }
      if (idx == n - 1 && frac > 0.0f && frac < 1.0f) {
        // The trailing copy is only partially there.
        alpha *= frac;
      }
    }
    if (!chSet.repeaterOffsetVar.empty() && chSet.pausedFrame < 0 && bundle.repeaterApplyDecay &&
        i < n) {
      // The offset moves, so the normalized index - and its clamp - have to follow it. CSS evaluates
      // the same `clamp()`, so the bend stays where the runtime puts it instead of being smoothed
      // over by two interpolated endpoints.
      const float denom = std::max(static_cast<float>(n), 1.0f);
      std::string curve = "calc((var(" + chSet.repeaterOffsetVar + ") + " +
                          CssFloatToString(static_cast<float>(idx)) + ") / " +
                          CssFloatToString(denom) + ")";
      // `start + (end - start) * t` with a negative slope reads as a subtraction: printing
      // `1 + (-0.7) * t` keeps the same value but hides which number is the start and which the
      // step, which is the part a reader has to check by hand.
      const float slope = values.endAlpha - values.startAlpha;
      std::string expr = CssFloatToString(values.startAlpha) + (slope < 0.0f ? " - " : " + ") +
                         CssFloatToString(std::fabs(slope)) + " * clamp(0, " + curve + ", 1)";
      if (idx == n - 1 && frac > 0.0f && frac < 1.0f) {
        expr = "(" + expr + ") * " + CssFloatToString(frac);
      }
      alphaCss = "calc(" + expr + ")";
    }
    AppendCssDecl(decls, "opacity", alphaCss.empty() ? CssFloatToString(alpha) : alphaCss);
    // A paused mount evaluates every stop at the frame it holds, so the numeric form is the frozen
    // one; a variable would keep advancing with the document clock.
    const bool variablePose = chSet.pausedFrame < 0;
    const bool scaleFromVar =
        variablePose && (!chSet.repeaterScaleVarX.empty() || !chSet.repeaterScaleVarY.empty());
    const bool offsetFromVar = variablePose && !chSet.repeaterOffsetVar.empty();
    const bool rotationFromVar = variablePose && !chSet.repeaterRotationVar.empty();
    if (scaleFromVar || offsetFromVar || rotationFromVar) {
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
    const std::string offsetVar =
        offsetFromVar ? "var(" + chSet.repeaterOffsetVar + ")" : std::string();
    std::string css = {};
    if (scaleFromVar || offsetFromVar || rotationFromVar) {
      // `prog = index + offset(t)`: the rigid part is linear in the same variable the exponent uses,
      // so it is written as a `calc()` over it instead of a per-frame number.
      const float indexValue = static_cast<float>(idx);
      const auto linear = [&](float per) {
        std::string expr = CssFloatToString(per * indexValue) + "px";
        if (!FloatNearlyZero(per)) {
          expr += " + " + offsetVar + " * " + CssFloatToString(per) + "px";
        }
        return expr;
      };
      if (!FloatNearlyZero(values.positionX) || !FloatNearlyZero(values.positionY)) {
        const auto axis = [&](float per) {
          if (offsetFromVar) {
            return "calc(" + linear(per) + ")";
          }
          return CssFloatToString(per * (static_cast<float>(idx) + values.offset)) + "px";
        };
        css = "translate(" + axis(values.positionX) + ", " + axis(values.positionY) + ")";
      }
      // A copy whose angle is identically zero needs no `rotate()` at all: `rotate(var * 0deg)` would
      // only add an identity function to every stop.
      const bool rotationMatters =
          rotationFromVar
              ? (static_cast<float>(idx) != 0.0f || offsetFromVar)
              : !FloatNearlyZero(values.rotation * (static_cast<float>(idx) + values.offset));
      if (rotationMatters) {
        // `rotation(t) * (index + offset)`: with one of the two moving this stays linear, and the
        // other is folded in as a constant factor. Emitting the angle as a `calc()` also keeps a full
        // turn continuous - a decomposed matrix would report 0 degrees at both ends.
        const std::string angle =
            rotationFromVar
                ? "calc(var(" + chSet.repeaterRotationVar + ") * " +
                      CssFloatToString(static_cast<float>(idx)) + "deg)"
                : "calc(" + CssFloatToString(values.rotation * static_cast<float>(idx)) + "deg" +
                      (FloatNearlyZero(values.rotation)
                           ? std::string()
                           : " + " + offsetVar + " * " + CssFloatToString(values.rotation) +
                                 "deg") +
                      ")";
        css += (css.empty() ? std::string() : " ") + "rotate(" + angle + ")";
      }
    } else {
      if (scaleFromVar) {
        // The scale is a registered variable raised to this copy's constant exponent, so the numeric
        // matrix carries the rigid part only and the browser computes `pow(scale, index)` itself.
        values.scaleX = 1.0f;
        values.scaleY = 1.0f;
      }
      Matrix m =
          BuildRepeaterCopyMatrixAtProg(rep, static_cast<float>(idx) + values.offset, values);
      css = MatrixTransformToCSS(m);
    }
    if (scaleFromVar) {
      const std::string exponent =
          offsetFromVar
              ? "calc(" + offsetVar + " + " + CssFloatToString(static_cast<float>(idx)) + ")"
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
    } else if (!css.empty() && (offsetFromVar || rotationFromVar)) {
      // The scale does not animate, but the exponential still applies: `pow(authored, prog)` is a
      // constant here because the exponent is constant.
      const std::string sx =
          CssFloatToString(std::pow(values.scaleX, static_cast<float>(idx) + values.offset));
      const std::string sy =
          CssFloatToString(std::pow(values.scaleY, static_cast<float>(idx) + values.offset));
      // A unit scale is the identity: printing it would only add noise.
      if (!FloatNearlyZero(values.scaleX - 1.0f) || !FloatNearlyZero(values.scaleY - 1.0f)) {
        css += " scale(" + sx + ", " + sy + ")";
      }
    }
    // An identity copy has no matrix to print; `none` keeps the stop valid instead of emitting an
    // empty declaration the browser would drop.
    AppendCssDecl(decls, "transform", css.empty() ? "none" : css);
    needsZeroOrigin = true;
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
  // names it "matrix3dWins" - with the matrix's translation at 0 the layer sits at the origin, not
  // at its authored x/y).
  if (hostLayer != nullptr && !hostLayer->matrix3D.isIdentity() &&
      chSet.layerMatrix3DCh == nullptr) {
    // The static exporter emits the matrix alone and matches the reference exactly, so no
    // `perspective()` function goes on top: the matrix already carries the projection it needs.
    auto anchored = ApplyAnchorToMatrix(hostLayer->matrix3D, hostLayer->anchor, hostLayer->anchorZ);
    AppendCssDecl(decls, "transform", Matrix3DToCSS(anchored));
    needsZeroOrigin = true;
    return;
  }
  if (has3DChannel && hostLayer != nullptr) {
    // PAGX composes P * T * T(anchor) * L * T(-anchor), with the projection outermost. A CSS
    // function list in the same order reproduces it exactly: `perspective()` is the projection,
    // the anchor is spelled out as a translate pair so no transform-origin conjugation applies,
    // and the pose functions interpolate the way the runtime re-composes each frame instead of
    // relying on matrix decomposition.
    std::string tf;
    auto append = [&tf](const std::string& part) {
      if (!tf.empty()) {
        tf += ' ';
      }
      tf += part;
    };
    if (chSet.layerMatrix3DCh != nullptr) {
      Matrix3D matrix = EvalMatrix3DChannel(chSet.layerMatrix3DCh, t, hostLayer->matrix3D);
      auto anchored = ApplyAnchorToMatrix(matrix, hostLayer->anchor, hostLayer->anchorZ);
      AppendCssDecl(decls, "transform", Matrix3DToCSS(anchored));
      needsZeroOrigin = true;
      return;
    }

    float persist = EvalFloatChannel(chSet.layerPerspectiveCh, t, hostLayer->perspective);
    if (persist > 0.0f) {
      append("perspective(" + CssFloatToString(persist) + "px)");
    }
    float z = EvalFloatChannel(chSet.layerZCh, t, hostLayer->z);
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
    float px = slotX + EvalFloatChannel(xCh, t, hostLayer->x);
    float py = slotY + EvalFloatChannel(yCh, t, hostLayer->y);
    if (!FloatNearlyZero(px) || !FloatNearlyZero(py) || !FloatNearlyZero(z) ||
        chSet.layerZCh != nullptr || xCh != nullptr || yCh != nullptr) {
      append("translate3d(" + CssFloatToString(px) + "px, " + CssFloatToString(py) + "px, " +
             CssFloatToString(z) + "px)");
    }
    // The anchor conjugates the affine part only; spelling it out keeps the projection outside.
    float anchorX = EvalFloatChannel(chSet.anchorXCh, t, hostLayer->anchor.x);
    float anchorY = EvalFloatChannel(chSet.anchorYCh, t, hostLayer->anchor.y);
    float anchorZ = EvalFloatChannel(chSet.anchorZCh, t, hostLayer->anchorZ);
    bool hasAnchor =
        !FloatNearlyZero(anchorX) || !FloatNearlyZero(anchorY) || !FloatNearlyZero(anchorZ);
    if (hasAnchor) {
      append("translate3d(" + CssFloatToString(anchorX) + "px, " + CssFloatToString(anchorY) +
             "px, " + CssFloatToString(anchorZ) + "px)");
    }
    float rx = EvalFloatChannel(chSet.layerRotXCh, t, hostLayer->rotationX);
    float ry = EvalFloatChannel(chSet.layerRotYCh, t, hostLayer->rotationY);
    // These have to come from the channels too: a 3D layer that also animates its in-plane rotation
    // (or skew / scale) used to keep the authored value here, so the spin simply vanished from the
    // transform - a 13.5 degree rotation was rendered as none.
    float rz = EvalFloatChannel(chSet.rotCh, t, hostLayer->rotationZ);
    // Composition order matters: the runtime builds Rz * Ry * Rx (measured: that order reproduces the
    // reference while every other one drifts by several percent).
    if (chSet.rotCh != nullptr || !FloatNearlyZero(rz)) {
      append("rotateZ(" + CssFloatToString(rz) + "deg)");
    }
    if (!FloatNearlyZero(ry) || chSet.layerRotYCh != nullptr) {
      append("rotateY(" + CssFloatToString(ry) + "deg)");
    }
    if (!FloatNearlyZero(rx) || chSet.layerRotXCh != nullptr) {
      append("rotateX(" + CssFloatToString(rx) + "deg)");
    }
    float skewX = EvalFloatChannel(chSet.layerSkewXCh, t, hostLayer->skewX);
    float skewY = EvalFloatChannel(chSet.layerSkewYCh, t, hostLayer->skewY);
    if (chSet.layerSkewXCh != nullptr || chSet.layerSkewYCh != nullptr || !FloatNearlyZero(skewX) ||
        !FloatNearlyZero(skewY)) {
      append("skew(" + CssFloatToString(skewX) + "deg, " + CssFloatToString(skewY) + "deg)");
    }
    float scaleX = EvalFloatChannel(chSet.scaleXCh, t, hostLayer->scaleX);
    float scaleY = EvalFloatChannel(chSet.scaleYCh, t, hostLayer->scaleY);
    if (chSet.scaleXCh != nullptr || chSet.scaleYCh != nullptr || !FloatNearlyZero(scaleX - 1.0f) ||
        !FloatNearlyZero(scaleY - 1.0f)) {
      append("scale(" + CssFloatToString(scaleX) + ", " + CssFloatToString(scaleY) + ")");
    }
    if (hasAnchor) {
      append("translate3d(" + CssFloatToString(-anchorX) + "px, " + CssFloatToString(-anchorY) +
             "px, " + CssFloatToString(-anchorZ) + "px)");
    }
    if (tf.empty()) {
      return;
    }
    AppendCssDecl(decls, "transform", tf);
    needsZeroOrigin = true;
    return;
  }
  // A pose channel (rotation / scale / skew / anchor) folds the authored x/y into the transform, so
  // the tag drops its left/top; the translation branch below assumes left/top still carries the
  // base position and would silently lose both the base and the pose when the two are combined.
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
      float dx = EvalFloatChannel(chSet.xCh, t, basePos.x) - basePos.x;
      float dy = EvalFloatChannel(chSet.yCh, t, basePos.y) - basePos.y;
      tf = "translate(" + CssFloatToString(dx) + "px, " + CssFloatToString(dy) + "px)";
    }
    std::string matrixPart = {};
    if (chSet.matrixCh != nullptr) {
      Matrix staticMatrix = hostLayer != nullptr ? hostLayer->matrix : Matrix::Identity();
      auto matrix = EvalMatrixChannel(chSet.matrixCh, t, staticMatrix);
      // The anchor is a conjugation of its own and stays outside the interpolated body: the runtime
      // interpolates the matrix first and applies the anchor to the result, so baking it into the
      // endpoint translations would drag a rotation's centre along a chord.
      Point anchor = {};
      if (hostLayer != nullptr) {
        anchor.x = EvalFloatChannel(chSet.anchorXCh, t, hostLayer->anchor.x);
        anchor.y = EvalFloatChannel(chSet.anchorYCh, t, hostLayer->anchor.y);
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
    return;
  }
  if (hasPoseChannel || chSet.xCh != nullptr || chSet.yCh != nullptr) {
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
    bool isTextBoxHost =
        (bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::TextBox);
    bool isLayerHost =
        (bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::Layer);
    if (bundle.primaryHost != nullptr &&
        (bundle.primaryHost->nodeType() == NodeType::Group || isTextBoxHost)) {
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
    } else if (isLayerHost) {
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
    float px = EvalFloatChannel(chSet.posXCh, t, basePosX);
    float py = EvalFloatChannel(chSet.posYCh, t, basePosY);
    // Unlike Group (`position:relative` at 0,0 with renderPosition baked into its CSS transform),
    // TextBox containers already emit `position:absolute;left:basePosX;top:basePosY`, so any CSS
    // translate() on a TextBox must be relative to (basePosX, basePosY).
    if (isTextBoxHost) {
      px -= basePosX;
      py -= basePosY;
    }
    float rot = EvalFloatChannel(chSet.rotCh, t, baseRot);
    float sx = EvalFloatChannel(chSet.scaleXCh, t, baseSX);
    float sy = EvalFloatChannel(chSet.scaleYCh, t, baseSY);
    float skew = EvalFloatChannel(chSet.skewCh, t, baseSkew);
    float skewAxis = EvalFloatChannel(chSet.skewAxisCh, t, baseSkewAxis);
    float anchorX = EvalFloatChannel(chSet.anchorXCh, t, baseAnchor.x);
    float anchorY = EvalFloatChannel(chSet.anchorYCh, t, baseAnchor.y);

    // Mirrors BuildGroupMatrix: T(position) * R(rotation) * R(-skewAxis) * Shear(tan(-skew)) *
    // R(skewAxis) * S(scale) * T(-anchor). Every factor gets its own transform function so the
    // browser interpolates each one independently, as the runtime does. Whether a factor is
    // emitted depends only on its channel or static value, so all stops share one function list.
    std::string tf;
    auto appendFunction = [&tf](const std::string& function) {
      if (!tf.empty()) {
        tf += ' ';
      }
      tf += function;
    };
    if (isLayerHost) {
      // The pose list owns the position for a Layer, so the authored x/y is folded in here instead
      // of being emitted as left/top. An x/y channel supplies the value per frame.
      auto* layer = static_cast<const Layer*>(bundle.primaryHost);
      float layerX = EvalFloatChannel(chSet.xCh, t, layer->x);
      float layerY = EvalFloatChannel(chSet.yCh, t, layer->y);
      if (chSet.xCh != nullptr || chSet.yCh != nullptr || !FloatNearlyZero(layerX) ||
          !FloatNearlyZero(layerY)) {
        appendFunction("translate(" + CssFloatToString(layerX) + "px, " + CssFloatToString(layerY) +
                       "px)");
      }
    }
    if (!FloatNearlyZero(px) || !FloatNearlyZero(py) || chSet.posXCh != nullptr ||
        chSet.posYCh != nullptr) {
      appendFunction("translate(" + CssFloatToString(px) + "px, " + CssFloatToString(py) + "px)");
    }
    // A Layer pose translates the pivot forward before the rotation; the Group matrix only carries
    // the trailing -anchor, so only a Layer emits this half of the pair.
    if (isLayerHost && (chSet.anchorXCh != nullptr || chSet.anchorYCh != nullptr ||
                        !FloatNearlyZero(baseAnchor.x) || !FloatNearlyZero(baseAnchor.y))) {
      appendFunction("translate(" + CssFloatToString(anchorX) + "px, " + CssFloatToString(anchorY) +
                     "px)");
    }
    if (chSet.rotCh != nullptr || !FloatNearlyZero(rot)) {
      appendFunction("rotate(" + CssFloatToString(rot) + "deg)");
    }
    // The keyframes replace the tag's static transform, so a skew that is not animated still has to
    // be re-emitted; otherwise a pose on a skewed layer loses the skew.
    if (chSet.layerSkewXCh != nullptr || chSet.layerSkewYCh != nullptr ||
        !FloatNearlyZero(baseSkewX) || !FloatNearlyZero(baseSkewY)) {
      // Layer skew.x / skew.y already are the CSS skew angles (the 2D shear is [[1, tan(x)],
      // [tan(y), 1]]), so they map straight onto the two CSS functions.
      float skewX = EvalFloatChannel(chSet.layerSkewXCh, t, baseSkewX);
      float skewY = EvalFloatChannel(chSet.layerSkewYCh, t, baseSkewY);
      // One shear matrix carries both axes in the runtime: [[1, tan(x)], [tan(y), 1]]. Chaining
      // `skewX(a) skewY(b)` multiplies two matrices instead, which adds a tan(x)*tan(y) term to the
      // first element and overshoots whenever both angles are non-zero.
      if (!FloatNearlyZero(skewX) && !FloatNearlyZero(skewY)) {
        constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
        appendFunction("matrix(1, " + CssFloatToString(std::tan(skewY * kDegToRad)) + ", " +
                       CssFloatToString(std::tan(skewX * kDegToRad)) + ", 1, 0, 0)");
      } else if (chSet.layerSkewXCh != nullptr || !FloatNearlyZero(skewX)) {
        appendFunction("skewX(" + CssFloatToString(skewX) + "deg)");
      } else if (chSet.layerSkewYCh != nullptr || !FloatNearlyZero(skewY)) {
        appendFunction("skewY(" + CssFloatToString(skewY) + "deg)");
      }
    } else if (chSet.skewCh != nullptr || !FloatNearlyZero(baseSkew)) {
      // A zero skew is an identity shear, so the skew axis only matters while there is a skew.
      bool hasSkewAxis = chSet.skewAxisCh != nullptr || !FloatNearlyZero(baseSkewAxis);
      if (hasSkewAxis) {
        appendFunction("rotate(" + CssFloatToString(-skewAxis) + "deg)");
      }
      appendFunction("skewX(" + CssFloatToString(-skew) + "deg)");
      if (hasSkewAxis) {
        appendFunction("rotate(" + CssFloatToString(skewAxis) + "deg)");
      }
    }
    if (chSet.scaleXCh != nullptr || chSet.scaleYCh != nullptr || !FloatNearlyZero(sx - 1.0f) ||
        !FloatNearlyZero(sy - 1.0f)) {
      if (FloatNearlyZero(sx - sy)) {
        appendFunction("scale(" + CssFloatToString(sx) + ")");
      } else {
        appendFunction("scale(" + CssFloatToString(sx) + ", " + CssFloatToString(sy) + ")");
      }
    }
    if (chSet.anchorXCh != nullptr || chSet.anchorYCh != nullptr ||
        !FloatNearlyZero(baseAnchor.x) || !FloatNearlyZero(baseAnchor.y)) {
      appendFunction("translate(" + CssFloatToString(-anchorX) + "px, " +
                     CssFloatToString(-anchorY) + "px)");
    }
    if (tf.empty()) {
      tf = "rotate(0deg)";
    }
    AppendCssDecl(decls, "transform", tf);
    needsZeroOrigin = true;
  }
}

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
    float painterAlpha =
        EvalFloatChannel(chSet.fillAlphaCh, t, fill != nullptr ? fill->alpha : 1.0f);
    if (HasSolidPaint(source)) {
      Color color = EvalColorChannel(chSet.fillColorCh, t, StaticPainterColor(source));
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
    float painterAlpha =
        EvalFloatChannel(chSet.strokeAlphaCh, t, stroke != nullptr ? stroke->alpha : 1.0f);
    if (HasSolidPaint(source)) {
      Color color = EvalColorChannel(chSet.strokeColorCh, t, StaticPainterColor(source));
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
    float sw = EvalFloatChannel(chSet.strokeWidthCh, t, 1.0f);
    // Chromium does not interpolate `-webkit-text-stroke-width`: a stop holding it steps between
    // values at the animation midpoint, so a span stroke popped instead of growing. The width is
    // animated through a registered custom property instead (see kTextStrokeWidthVar), which the
    // element's static `-webkit-text-stroke-width` consumes.
    AppendCssDecl(decls, isSvgShape ? "stroke-width" : kTextStrokeWidthVar,
                  CssFloatToString(sw) + "px");
  }
  if (chSet.miterLimitCh != nullptr) {
    const Stroke* miterStroke = chSet.strokePainter;
    float limit = EvalFloatChannel(chSet.miterLimitCh, t,
                                   miterStroke != nullptr ? miterStroke->miterLimit : 4.0f);
    AppendCssDecl(decls, "stroke-miterlimit", CssFloatToString(limit));
  }
  if (chSet.dashOffsetCh != nullptr) {
    float doff = EvalFloatChannel(chSet.dashOffsetCh, t, 0.0f);
    AppendCssDecl(decls, "stroke-dashoffset", CssFloatToString(doff));
  }
}

// Text shaping channels that map to a CSS property are emitted on the span itself. Only font size
// and letter spacing are bound: CSS interpolates them while re-laying out the text, which is what
// the runtime does when it reshapes. That holds for the short single-line labels this is used for;
// text content, font family and font style would need a step swap and stay static.
void EmitTextCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet, Frame t,
                        std::string& decls) {
  if (chSet.fontSizeCh == nullptr && chSet.letterSpacingCh == nullptr) {
    return;
  }
  const Text* text = nullptr;
  if (bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::Text) {
    text = static_cast<const Text*>(bundle.primaryHost);
  }
  if (chSet.fontSizeCh != nullptr) {
    float size = EvalFloatChannel(chSet.fontSizeCh, t, text != nullptr ? text->fontSize : 0.0f);
    AppendCssDecl(decls, "font-size", CssFloatToString(size) + "px");
    // The line box is what puts the glyphs on PAGX's baseline, and it scales with the font: leaving
    // it at the authored size makes a growing font drift off its row.
    if (text != nullptr) {
      bool singleLine = text->text.find('\n') == std::string::npos;
      float lineHeight = TextLineHeightForCSS(text->fontFamily, text->fontStyle, size, singleLine);
      if (lineHeight > 0.0f) {
        AppendCssDecl(decls, "line-height", CssFloatToString(lineHeight) + "px");
      }
    }
  }
  if (chSet.letterSpacingCh != nullptr) {
    float spacing =
        EvalFloatChannel(chSet.letterSpacingCh, t, text != nullptr ? text->letterSpacing : 0.0f);
    AppendCssDecl(decls, "letter-spacing", CssFloatToString(spacing) + "px");
  }
}

// A DropShadowStyle on a box shape is painted by its own blurred div, so its channels are ordinary
// CSS: the offset moves the div, the spread grows it on every side, the colour tints it.
void EmitShadowStyleCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                               Frame t, std::string& decls) {
  if (!bundle.hasShadowBox || chSet.shadowStyleTarget == nullptr) {
    return;
  }
  auto* style = static_cast<const DropShadowStyle*>(chSet.shadowStyleTarget);
  const auto& box = bundle.shadowBox;
  float spread = EvalFloatChannel(chSet.shadowSpreadCh, t, style->spread);
  float dx = EvalFloatChannel(chSet.shadowOffsetXCh, t, style->offsetX);
  float dy = EvalFloatChannel(chSet.shadowOffsetYCh, t, style->offsetY);
  AppendCssDecl(decls, "left", CssFloatToString(box.left + dx - spread) + "px");
  AppendCssDecl(decls, "top", CssFloatToString(box.top + dy - spread) + "px");
  AppendCssDecl(decls, "width", CssFloatToString(box.width + 2.0f * spread) + "px");
  AppendCssDecl(decls, "height", CssFloatToString(box.height + 2.0f * spread) + "px");
  if (box.hasRadius && !box.radiusPercent) {
    // The shadow div's radius follows the shape's own rounding plus the spread.
    AppendCssDecl(decls, "border-radius", CssFloatToString(box.radius + spread) + "px");
  }
  if (chSet.shadowColorCh != nullptr) {
    AppendCssDecl(decls, "background-color",
                  ColorToRGBA(EvalColorChannel(chSet.shadowColorCh, t, style->color)));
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
    Color color = EvalColorChannel(chSet.stopColorCh, t, chSet.stopBaseColor);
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
    float x1 = EvalFloatChannel(chSet.gradStartXCh, t, g->startPoint.x);
    float y1 = EvalFloatChannel(chSet.gradStartYCh, t, g->startPoint.y);
    float x2 = EvalFloatChannel(chSet.gradEndXCh, t, g->endPoint.x);
    float y2 = EvalFloatChannel(chSet.gradEndYCh, t, g->endPoint.y);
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
    float cx = EvalFloatChannel(chSet.gradCenterXCh, t, center.x);
    float cy = EvalFloatChannel(chSet.gradCenterYCh, t, center.y);
    float nextRadius = EvalFloatChannel(chSet.gradRadiusCh, t, radius);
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
  Color color = EvalColorChannel(chSet.floodColorCh, t, chSet.floodBaseColor);
  AppendCssDecl(decls, "flood-color", ColorToSVGHex(color));
  if (color.alpha < 1.0f) {
    AppendCssDecl(decls, "flood-opacity", CssFloatToString(color.alpha));
  }
}

void EmitFilterCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet, Frame t,
                          std::string& decls) {
  if (!chSet.hasFilterAnim || bundle.primaryHost == nullptr ||
      bundle.primaryHost->nodeType() != NodeType::Layer) {
    return;
  }
  auto* hostLayer = static_cast<const Layer*>(bundle.primaryHost);
  std::string filterVal;
  for (auto* f : hostLayer->filters) {
    if (f == nullptr) {
      continue;
    }
    if (!IsCssAnimatableFilter(f)) {
      // This stage rides on the residual def (or on the untouched static chain when the whole list
      // is residual), so rewriting it per frame would paint it twice.
      continue;
    }
    auto fIt = chSet.filterChMap.find(f);
    const FilterChannelSlot* fc = (fIt != chSet.filterChMap.end()) ? &fIt->second : nullptr;
    if (f->nodeType() == NodeType::BlurFilter) {
      auto* bf = static_cast<const BlurFilter*>(f);
      float bx = fc ? EvalFloatChannel(fc->blurX, t, bf->blurX) : bf->blurX;
      float by = fc ? EvalFloatChannel(fc->blurY, t, bf->blurY) : bf->blurY;
      // CSS blur() takes a single radius applied to both axes, so differing blurX and blurY can only
      // be approximated. Averaging them is what the static shadow-box path does, so the same authored
      // value renders the same way whether or not the layer is animated. A per-axis blur needs an SVG
      // feGaussianBlur, whose stdDeviation is an attribute CSS keyframes cannot animate.
      float r = (bx + by) * 0.5f;
      if (!filterVal.empty()) filterVal += ' ';
      filterVal += "blur(" + CssFloatToString(r) + "px)";
    } else if (f->nodeType() == NodeType::DropShadowFilter) {
      auto* ds = static_cast<const DropShadowFilter*>(f);
      float ox = fc ? EvalFloatChannel(fc->offsetX, t, ds->offsetX) : ds->offsetX;
      float oy = fc ? EvalFloatChannel(fc->offsetY, t, ds->offsetY) : ds->offsetY;
      float bx = fc ? EvalFloatChannel(fc->blurX, t, ds->blurX) : ds->blurX;
      float by = fc ? EvalFloatChannel(fc->blurY, t, ds->blurY) : ds->blurY;
      Color col = fc ? EvalColorChannel(fc->color, t, ds->color) : ds->color;
      // `ColorToRGBA(color, extra)` already multiplies by `color.alpha`, and this filter has no
      // separate alpha field (the runtime uses the colour as-is), so handing it `col.alpha` again
      // squared a 0.5 shadow down to 0.25 whenever any channel of the chain was animated.
      if (!filterVal.empty()) filterVal += ' ';
      // Same axis averaging as the raw blur above: CSS drop-shadow() has one radius too.
      float shadowBlur = (bx + by) * 0.5f;
      filterVal += "drop-shadow(" + CssFloatToString(ox) + "px " + CssFloatToString(oy) + "px " +
                   CssFloatToString(shadowBlur) + "px " + ColorToRGBA(col) + ")";
    }
  }
  // The stages CSS cannot rewrite per frame (a blend, an inner shadow) are NOT appended here. A
  // `filter` list containing a `url()` is non-interpolable in Chromium: it steps the whole list at
  // each segment's midpoint, freezing the blur and drop-shadow that do change per frame. The
  // reference therefore rides on a wrapper div around this element instead (see
  // residualFilterWrappers and ApplyElementEdits), which keeps the authored chain order because the
  // wrapper's own filter runs on the already-filtered subtree.
  if (!filterVal.empty() && !bundle.residualFilterId.empty() && chSet.residualInline) {
    // Only an absolutely positioned div host can take the wrapper that carries the residual stage
    // (see ApplyElementEdits again). An SVG shape, and an in-flow / flex div, cannot: both would gain
    // a new parent box or lose the stage entirely, so it goes back inside the frame's own list and
    // the interpolation degrades to steps for this host, which is better than losing the effect.
    // `residualInline` is the one answer to that question - deciding it again here (with a slightly
    // different condition) is how the two sides drifted apart.
    filterVal += " " + bundle.residualFilterId;
  }
  if (!filterVal.empty()) {
    AppendCssDecl(decls, "filter", filterVal);
  }
}

// Emits the outline / box declarations of one frame. `movesExtent` reports whether a declaration can
// push the painted geometry past the static bounding box: the hosting <svg> is sized for the static
// paint, so the weaving pass has to lift its clipping (see ElementEdits::liftsSvgClip).
void EmitGeometryCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                            const std::string& tagName, Frame t, std::string& decls,
                            bool& needsZeroOrigin, bool& movesExtent) {
  if (bundle.primaryHost == nullptr) {
    return;
  }
  if (chSet.roundCornerCh != nullptr && chSet.roundCornerTarget != nullptr &&
      chSet.roundCornerShape != nullptr && tagName == "path") {
    // The radius reshapes the outline, so every stop rewrites the path with that frame's radius.
    // Geometry channels on the same shape feed the same rewrite: dropping them here would leave the
    // outline at its authored size while the reference grows.
    GeometryOverrides overrides = {};
    NodeType shapeType = chSet.roundCornerShape->nodeType();
    if (shapeType == NodeType::Rectangle) {
      auto* rect = static_cast<const Rectangle*>(chSet.roundCornerShape);
      auto size = rect->renderSize();
      auto pos = rect->renderPosition();
      // A position channel is authored in the node's own space while renderPosition() folds in the
      // layout slot, so the frame applies the delta.
      pos.x += EvalFloatChannel(chSet.geometryPosXCh, t, rect->position.x) - rect->position.x;
      pos.y += EvalFloatChannel(chSet.geometryPosYCh, t, rect->position.y) - rect->position.y;
      overrides.hasPosition = true;
      overrides.position = pos;
      overrides.hasSize = true;
      overrides.width = EvalFloatChannel(chSet.geometryWidthCh, t, size.width);
      overrides.height = EvalFloatChannel(chSet.geometryHeightCh, t, size.height);
      overrides.hasRoundness = true;
      overrides.roundness = EvalFloatChannel(chSet.roundnessCh, t, rect->roundness);
    }
    PathData raw = PathDataFromSVGString("");
    GeoToPathData(chSet.roundCornerShape, shapeType, raw, &overrides);
    float radius = EvalFloatChannel(chSet.roundCornerCh, t, chSet.roundCornerTarget->radius);
    // A zero radius keeps the sharp outline - all line segments - while a rounded one emits cubics,
    // and CSS only interpolates `d` between paths of the same segment structure. A radius animation
    // starting at 0 therefore stepped from sharp to fully rounded instead of easing; a sub-pixel
    // radius is the same outline to the eye and keeps the structure.
    constexpr float kMinInterpolableRadius = 0.01f;
    PathData rounded = PathDataFromSVGString("");
    ApplyRoundCorner(raw, std::max(radius, kMinInterpolableRadius), rounded);
    // A flattened Group leaves its matrix in the static path data instead of on the tag.
    std::string d = chSet.hasShapeMatrix ? TransformPathDataToSVG(rounded, chSet.shapeMatrix)
                                         : PathDataToSVGString(rounded);
    AppendCssDecl(decls, "d", "path(\"" + d + "\")");
    movesExtent = true;
    return;
  }
  auto type = bundle.primaryHost->nodeType();
  if (type == NodeType::Polystar) {
    if (chSet.hasPolystarGeometry) {
      auto* star = static_cast<const Polystar*>(bundle.primaryHost);
      PolystarValues values = PolystarValuesFrom(star);
      // A Polygon quantises its point count (5.1 and 5.9 draw the same polygon), but a Star keeps
      // the fraction: `BuildPolystarPath` turns the decimal part into a shortened last vertex and
      // the runtime passes the float through, so flooring here changed a star's outline even when
      // only its radius was animated.
      values.pointCount = EvalFloatChannel(chSet.starPointCountCh, t, values.pointCount);
      if (star->type == PolystarType::Polygon) {
        values.pointCount = std::floor(values.pointCount);
      }
      values.outerRadius = EvalFloatChannel(chSet.starOuterRadiusCh, t, values.outerRadius);
      values.innerRadius = EvalFloatChannel(chSet.starInnerRadiusCh, t, values.innerRadius);
      values.outerRoundness =
          EvalFloatChannel(chSet.starOuterRoundnessCh, t, values.outerRoundness);
      values.innerRoundness =
          EvalFloatChannel(chSet.starInnerRoundnessCh, t, values.innerRoundness);
      values.rotation = EvalFloatChannel(chSet.starRotationCh, t, values.rotation);
      // The position channel is authored in the element's own space, while the outline is built
      // from renderPosition() (which folds in the layout slot), so the frame applies the delta.
      values.centerX += EvalFloatChannel(chSet.starPosXCh, t, star->position.x) - star->position.x;
      values.centerY += EvalFloatChannel(chSet.starPosYCh, t, star->position.y) - star->position.y;
      // Position and rotation are a rigid move of the whole outline, so they ride on `transform`
      // and leave `d` untouched: two stops then describe a linear slide exactly, instead of the
      // sampled per-point path rewrite a baked outline would need. A flattened Group's matrix is
      // baked into the static `d`, so there the outline has to be rebuilt in that space instead: a
      // group-local translate would no longer land the shape where the static outline put it.
      std::string transform;
      if (!chSet.hasShapeMatrix) {
        double centerX = values.centerX;
        double centerY = values.centerY;
        double rotation = values.rotation;
        values.centerX = 0.0f;
        values.centerY = 0.0f;
        values.rotation = 0.0f;
        if (!FloatNearlyZero(static_cast<float>(centerX)) ||
            !FloatNearlyZero(static_cast<float>(centerY))) {
          transform = "translate(" + CssFloatToString(static_cast<float>(centerX)) + "px, " +
                      CssFloatToString(static_cast<float>(centerY)) + "px)";
        }
        if (!FloatNearlyZero(static_cast<float>(rotation))) {
          if (!transform.empty()) {
            transform += ' ';
          }
          transform += "rotate(" + CssFloatToString(static_cast<float>(rotation)) + "deg)";
        }
        if (!transform.empty()) {
          AppendCssDecl(decls, "transform", transform);
          needsZeroOrigin = true;
        }
      }
      // An animated roundness keeps the curve structure at every stop, so two keys describe the
      // whole bend: the handles are affine in the roundness, and a zero-roundness cubic collapses
      // onto the straight edge it would draw otherwise.
      const bool forceCurves =
          chSet.starOuterRoundnessCh != nullptr || chSet.starInnerRoundnessCh != nullptr;
      std::string d = BuildPolystarPath(star, values, forceCurves);
      if (!d.empty() && chSet.hasShapeMatrix) {
        // The flattened Group's matrix sits in the static `d`, so the rebuilt outline carries it too.
        d = TransformPathDataToSVG(PathDataFromSVGString(d), chSet.shapeMatrix);
      }
      if (!d.empty()) {
        AppendCssDecl(decls, "d", "path(\"" + d + "\")");
        movesExtent = true;
      }
    }
    return;
  }
  // A RoundCorner on a Rectangle that still paints as a div costs one CSS length, so it runs on the
  // same div as the box's own geometry channels. An animated corner always emits the shape as a
  // <path> - `d` and `rx` are not interchangeable once the corner geometry moves - so that case is
  // handled by the `d` route above, and a div is the only tag left here.
  if (chSet.roundCornerCh != nullptr && chSet.roundCornerTarget != nullptr &&
      chSet.roundCornerShape != nullptr &&
      chSet.roundCornerShape->nodeType() == NodeType::Rectangle && tagName == "div") {
    auto* rect = static_cast<const Rectangle*>(chSet.roundCornerShape);
    auto size = rect->renderSize();
    float width = EvalFloatChannel(chSet.geometryWidthCh, t, size.width);
    float height = EvalFloatChannel(chSet.geometryHeightCh, t, size.height);
    float radius = EvalFloatChannel(chSet.roundCornerCh, t, chSet.roundCornerTarget->radius);
    float roundness = EvalFloatChannel(chSet.roundnessCh, t, rect->roundness);
    // The runtime's corner effect only rounds sharp (line-to-line) joins, so it does nothing once
    // the box already carries an authored roundness: the two lengths never add up.
    float corner = roundness > 0.0f ? roundness : radius;
    corner = std::min(corner, std::min(width, height) * 0.5f);
    AppendCssDecl(decls, "border-radius", CssFloatToString(corner) + "px");
    if (chSet.geometryWidthCh != nullptr || chSet.geometryHeightCh != nullptr ||
        chSet.geometryPosXCh != nullptr || chSet.geometryPosYCh != nullptr) {
      auto pos = rect->renderPosition();
      pos.x += EvalFloatChannel(chSet.geometryPosXCh, t, rect->position.x) - rect->position.x;
      pos.y += EvalFloatChannel(chSet.geometryPosYCh, t, rect->position.y) - rect->position.y;
      AppendCssDecl(decls, "left", CssFloatToString(pos.x - width * 0.5f) + "px");
      AppendCssDecl(decls, "top", CssFloatToString(pos.y - height * 0.5f) + "px");
      AppendCssDecl(decls, "width", CssFloatToString(width) + "px");
      AppendCssDecl(decls, "height", CssFloatToString(height) + "px");
      movesExtent = true;
    }
    return;
  }
  // Everything below rebuilds a box shape; a modifier host (the RoundCorner above) or any other node
  // type has nothing to emit here.
  if (type != NodeType::Rectangle && type != NodeType::Ellipse) {
    return;
  }
  Point center = {};
  float staticWidth = 0.0f;
  float staticHeight = 0.0f;
  if (type == NodeType::Rectangle) {
    auto* rect = static_cast<const Rectangle*>(bundle.primaryHost);
    center = rect->renderPosition();
    staticWidth = rect->renderSize().width;
    staticHeight = rect->renderSize().height;
    // A position channel is authored in the node's own space while renderPosition() folds in the
    // layout slot, so the frame applies the delta.
    center.x += EvalFloatChannel(chSet.geometryPosXCh, t, rect->position.x) - rect->position.x;
    center.y += EvalFloatChannel(chSet.geometryPosYCh, t, rect->position.y) - rect->position.y;
    if (chSet.roundnessCh != nullptr) {
      float roundness = EvalFloatChannel(chSet.roundnessCh, t, rect->roundness);
      if (tagName == "rect") {
        AppendCssDecl(decls, "rx", CssFloatToString(roundness) + "px");
        AppendCssDecl(decls, "ry", CssFloatToString(roundness) + "px");
      } else {
        AppendCssDecl(decls, "border-radius", CssFloatToString(roundness) + "px");
      }
    }
  } else {
    auto* ellipse = static_cast<const Ellipse*>(bundle.primaryHost);
    center = ellipse->renderPosition();
    staticWidth = ellipse->renderSize().width;
    staticHeight = ellipse->renderSize().height;
    center.x +=
        EvalFloatChannel(chSet.geometryPosXCh, t, ellipse->position.x) - ellipse->position.x;
    center.y +=
        EvalFloatChannel(chSet.geometryPosYCh, t, ellipse->position.y) - ellipse->position.y;
  }
  if (chSet.geometryWidthCh == nullptr && chSet.geometryHeightCh == nullptr &&
      chSet.geometryPosXCh == nullptr && chSet.geometryPosYCh == nullptr) {
    return;
  }
  float width = EvalFloatChannel(chSet.geometryWidthCh, t, staticWidth);
  float height = EvalFloatChannel(chSet.geometryHeightCh, t, staticHeight);
  if (tagName == "ellipse") {
    AppendCssDecl(decls, "cx", CssFloatToString(center.x) + "px");
    AppendCssDecl(decls, "cy", CssFloatToString(center.y) + "px");
    AppendCssDecl(decls, "rx", CssFloatToString(width * 0.5f) + "px");
    AppendCssDecl(decls, "ry", CssFloatToString(height * 0.5f) + "px");
    movesExtent = true;
    return;
  }
  // PAGX sizes shapes around their center. The CSS div/rect has a top-left origin, so the left/x
  // coordinate must move by half of the width delta to keep that center fixed.
  AppendCssDecl(decls, tagName == "rect" ? "x" : "left",
                CssFloatToString(center.x - width * 0.5f) + "px");
  AppendCssDecl(decls, tagName == "rect" ? "y" : "top",
                CssFloatToString(center.y - height * 0.5f) + "px");
  AppendCssDecl(decls, "width", CssFloatToString(width) + "px");
  AppendCssDecl(decls, "height", CssFloatToString(height) + "px");
  movesExtent = true;
}

// A stop's timing function drives every property in its rule, so the segment that starts there
// declares its own curve. The shorthand is always linear: a rule that mixes a sampled segment with
// an eased one then neither eases a stop twice nor drops the curve of the segment it did not sample.
// Attached from one place so the opacity-only rule (which returns before the transform/paint half)
// gets it too - it used to return early and lose the hold, so a held value played as a ramp.
void AppendStopTimingFunction(const BundleChannelSet& chSet, Frame t, std::string& decls) {
  auto easeIt = chSet.stopEasings.find(t);
  if (easeIt == chSet.stopEasings.end() ||
      easeIt->second.type == KeyframeInterpolationType::Linear ||
      chSet.mixedEasingTimes.count(t) > 0) {
    return;
  }
  // A hold is a discontinuity, and it is never sampled: `steps(1, end)` stays on the stop itself.
  AppendCssDecl(decls, "animation-timing-function", easeIt->second.toCss());
}

std::string EvaluateKeyframeCssDecls(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                                     const std::string& tagName, Frame t, bool& needsZeroOrigin,
                                     bool& movesExtent, const float* alphaOverride = nullptr,
                                     MatrixAngleState* matrixAngle = nullptr) {
  std::string decls;
  // A paused mount holds its first frame; every stop evaluates it, so a capture that drives
  // `currentTime` cannot advance the pose either.
  t = EvalFrameFor(chSet, t);
  // `propertyGroups` says which halves of this rule are active. A bundle normally drives both; when
  // opacity and the transform/paint group need different timing functions it is emitted as two rules
  // with disjoint properties, because one stop's timing function covers every property in its rule.
  const bool wantsOpacity = (chSet.propertyGroups & 1) != 0;
  const bool wantsRest = (chSet.propertyGroups & 2) != 0;
  const bool wantsStepped = (chSet.propertyGroups & 4) != 0;
  if (wantsOpacity && chSet.alphaCh != nullptr) {
    // `alphaOverride` carries a value from the original timeline (the left limit of a duplicate
    // key); a paused mount holds its frame, so that override must not outrank it.
    float a = (alphaOverride != nullptr && chSet.pausedFrame < 0)
                  ? *alphaOverride
                  : EvalFloatChannel(chSet.alphaCh, t, 1.0f);
    if (!chSet.fadeVarName.empty()) {
      // The paints read only the fading layers' variables, so the stop publishes this frame's
      // absolute alpha. A ratio against the authored value would divide by zero on a layer that
      // starts fully transparent.
      AppendCssDecl(decls, chSet.fadeVarName, CssFloatToString(a));
    } else {
      AppendCssDecl(decls, "opacity", CssFloatToString(a));
    }
  }
  if (chSet.blendModeCh != nullptr && bundle.primaryHost != nullptr &&
      bundle.primaryHost->nodeType() == NodeType::Layer) {
    auto* host = static_cast<const Layer*>(bundle.primaryHost);
    auto mode = static_cast<BlendMode>(
        EvalIntChannel(chSet.blendModeCh, t, static_cast<int>(host->blendMode)));
    auto css = BlendModeToMixBlendMode(mode);
    AppendCssDecl(decls, "mix-blend-mode", css != nullptr ? css : "normal");
  }
  if (wantsStepped && chSet.visibleCh != nullptr && bundle.primaryHost != nullptr &&
      bundle.primaryHost->nodeType() == NodeType::Layer) {
    bool visible =
        EvalBoolChannel(chSet.visibleCh, t, static_cast<const Layer*>(bundle.primaryHost)->visible);
    AppendCssDecl(decls, "visibility", visible ? "visible" : "hidden");
  }
  EmitShadowStyleCssAtFrame(bundle, chSet, t, decls);
  const Text* animatedText =
      (bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::Text)
          ? static_cast<const Text*>(bundle.primaryHost)
          : nullptr;
  if (animatedText != nullptr && chSet.fauxItalicCh != nullptr) {
    // A synthetic italic shears the glyph; `font-style: italic` would swap the face instead
    // (measured 0.84 vs 0.93). Both the angle and the pivot have to match tgfx's postSkew about
    // the baseline, otherwise the glyphs slide sideways as they tilt.
    bool italic = EvalBoolChannel(chSet.fauxItalicCh, t, animatedText->fauxItalic);
    AppendCssDecl(
        decls, "transform",
        italic ? "skewX(" + CssFloatToString(FauxItalicSkewDegrees()) + "deg)" : "skewX(0deg)");
    if (!italic && chSet.fontStyleCh == nullptr) {
      // The static span chose `font-style: italic` because the document authored `fauxItalic`, and a
      // keyframe that only resets `transform` leaves the italic face behind: the glyph stays slanted
      // (and shears again on any frame that still applies the skew). Put the real face back.
      auto authoredProps = ParseFontStyleToCSS(animatedText->fontStyle);
      AppendCssDecl(
          decls, "font-style",
          authoredProps.italic ? "italic" : (authoredProps.oblique ? "oblique" : "normal"));
    }
    float baselineOffset = 0.0f;
    if (italic && TextBaselineOffset(animatedText, &baselineOffset)) {
      AppendCssDecl(decls, "transform-origin", "0px " + CssFloatToString(baselineOffset) + "px");
    } else {
      AppendCssDecl(decls, "transform-origin", "left bottom");
    }
  }
  if (animatedText != nullptr && chSet.fontFamilyCh != nullptr) {
    std::string family = EvalStringChannel(chSet.fontFamilyCh, t, animatedText->fontFamily);
    // Same escaping the static path uses: a font name may legitimately contain a quote, and an
    // untrusted one must not be able to close the CSS string or the `<style>` raw-text element.
    AppendCssDecl(decls, "font-family", "'" + EscapeCssFontFamily(family) + "'");
  }
  if (animatedText != nullptr && chSet.fontStyleCh != nullptr) {
    // Same mapping the static text path uses: a simplified bold/normal split dropped the weights it
    // already handles (Light 300, Medium 500, SemiBold 600, Black 900) and flattened Oblique into
    // italic, so an animated fontStyle disagreed with the same face rendered statically.
    std::string style = EvalStringChannel(chSet.fontStyleCh, t, animatedText->fontStyle);
    auto fontProps = ParseFontStyleToCSS(style);
    AppendCssDecl(decls, "font-weight", fontProps.weightString());
    AppendCssDecl(decls, "font-style",
                  fontProps.italic ? "italic" : (fontProps.oblique ? "oblique" : "normal"));
  }
  if (wantsStepped && animatedText != nullptr && chSet.fauxBoldCh != nullptr) {
    auto* text = animatedText;
    bool bold = EvalBoolChannel(chSet.fauxBoldCh, t, text->fauxBold);
    // PAGX emboldens by stroking the outline, so the CSS stroke must use PAGX's stroke width
    // rather than an eyeballed constant: a measured 0.09em is almost 3x too wide for large sizes.
    float size = chSet.fontSizeCh != nullptr
                     ? EvalFloatChannel(chSet.fontSizeCh, t, text->renderFontSize())
                     : text->renderFontSize();
    float width = bold ? FauxBoldStrokeWidth(size) : 0.0f;
    if (chSet.hasFauxBoldBaseWidth) {
      // The span also paints a real Stroke: the emulation thickens that outline instead of owning
      // the width, so no stop can erase it. An animated stroke width still wins, because this
      // stepped rule is emitted before the continuous one in the animation list.
      width += chSet.fauxBoldBaseWidth;
    }
    // The emulated width rides the same registered variable as a real Stroke's width: both paint the
    // one CSS property, so the rule that comes later has to stay the winner.
    AppendCssDecl(decls, kTextStrokeWidthVar, CssFloatToString(width) + "px");
  }
  if (!wantsRest) {
    AppendStopTimingFunction(chSet, t, decls);
    // A stepped rule carries only its discrete property; pose and paint belong to the continuous one.
    return decls;
  }
  EmitTransformCssAtFrame(bundle, chSet, t, decls, needsZeroOrigin, matrixAngle);
  EmitGeometryCssAtFrame(bundle, chSet, tagName, t, decls, needsZeroOrigin, movesExtent);
  if ((chSet.trimEndCh != nullptr || chSet.trimStartCh != nullptr ||
       chSet.trimOffsetCh != nullptr) &&
      chSet.trimTarget != nullptr) {
    // The visible run is [start, end]; pathLength="1" keeps both in path fractions.
    float start = EvalFloatChannel(chSet.trimStartCh, t, chSet.trimTarget->start);
    float end = EvalFloatChannel(chSet.trimEndCh, t, chSet.trimTarget->end);
    float visibleLength = std::clamp(end - start, 0.0f, 1.0f);
    AppendCssDecl(decls, "stroke-dasharray",
                  CssFloatToString(visibleLength) + " " + CssFloatToString(1.0f - visibleLength));
    // The dash pattern starts at the path origin, so the shift places the visible run at `start`.
    // `offset` slides the whole run along the path and is authored in degrees (360 = one lap).
    float offsetFrac = EvalFloatChannel(chSet.trimOffsetCh, t, chSet.trimTarget->offset) / 360.0f;
    if (chSet.trimStartCh != nullptr || chSet.trimOffsetCh != nullptr || !FloatNearlyZero(start) ||
        !FloatNearlyZero(offsetFrac)) {
      AppendCssDecl(decls, "stroke-dashoffset", CssFloatToString(-(start + offsetFrac)));
    }
    // A zero-length dash still paints a dot with round caps. CSS visibility stays visible until
    // the end of a visible-to-hidden transition, so only the empty end frame is suppressed.
    AppendCssDecl(decls, "visibility", visibleLength == 0.0f ? "hidden" : "visible");
  }
  EmitPaintCssAtFrame(chSet, tagName, t, decls);
  EmitTextCssAtFrame(bundle, chSet, t, decls);
  EmitFilterCssAtFrame(bundle, chSet, t, decls);
  EmitFloodColorCssAtFrame(chSet, tagName, t, decls);
  EmitGradientCssAtFrame(chSet, tagName, t, decls);

  if (chSet.pointPath != nullptr) {
    std::string dStr = RebuildAnimatedPathSVGString(chSet.pointPath, chSet.pointX, chSet.pointY, t,
                                                    PathRebuildMatrix(chSet));
    // A contour mask is an outline the host clips to, so its moving geometry becomes a clip path.
    // Any other Path is painted geometry: the runtime moves the shape itself, so the frame rewrites
    // `d` and leaves the element's own clip alone.
    if (bundle.maskPathAsClip) {
      AppendCssDecl(decls, "clip-path", "path(\"" + dStr + "\")");
    } else {
      AppendCssDecl(decls, "d", "path(\"" + dStr + "\")");
      movesExtent = true;
    }
  }

  // A stop's timing function drives every property in its rule. When the channels behind this rule
  // disagree on the curve the stop is split into linear pieces instead (see the mixedEasingTimes
  // handling in EmitBundleKeyframeStops), so no easing goes here.
  AppendStopTimingFunction(chSet, t, decls);
  return decls;
}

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

std::string BuildAnimationShorthand(const Animation* anim, const std::string& kfName,
                                    const BundleTimingInfo& timing, int64_t evalOffsetFrames,
                                    bool compositionMount = false) {
  float durationSec = static_cast<float>(timing.effectiveDuration) / anim->frameRate;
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
    float delaySec = static_cast<float>(totalDelayFrames) / anim->frameRate;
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

// One registered custom property per scalar pose channel, composed by a single `transform`: each
// axis keeps its own keys and its own per-segment easing, which one `transform` keyframe cannot
// express (a stop's timing function covers every property in its rule, so two axes with different
// curves had to be sampled onto shared stops). This is step one of the per-channel model and covers
// a layer's own translation only.
struct PoseTrackOutput {
  std::string css = {};
  std::vector<std::string> shorthands = {};
  std::map<std::string, std::string> vars = {};
};

// True when every channel the bundle drives is one of a layer's two translation axes. The route is
// chosen from the source objects, before any stop text exists, so a rule that also drives a
// rotation, a paint or a geometry channel keeps the per-stop builder.
bool IsPureTranslationBundle(const DomTargetBundle& bundle) {
  if (bundle.repeaterIndex >= 0 || bundle.hasTextOrigin || bundle.maskPath != nullptr ||
      bundle.composedGlyph || bundle.hasShadowBox) {
    return false;
  }
  const Node* host = bundle.primaryHost;
  if (host == nullptr) {
    return false;
  }
  const NodeType hostType = host->nodeType();
  bool sawAxis = false;
  for (const auto* object : bundle.objects) {
    for (const auto* channel : object->channels) {
      if (channel == nullptr) {
        continue;
      }
      // A channel with no role never reaches the output (a z-plane scale, a cap style), so it must
      // not decide the route: the same document without it has to export the same way.
      const auto role = LookupChannelRole(hostType, channel->name);
      if (role == TargetChannelRole::Unknown) {
        continue;
      }
      if (role == TargetChannelRole::LayerX || role == TargetChannelRole::LayerY) {
        sawAxis = true;
        continue;
      }
      return false;
    }
  }
  return sawAxis;
}

// One axis track's CSS: the registered property's keyframes plus the shorthand that plays it. Keys
// that do not cover the window hold their first and last value outside the key range, so the edges
// get an explicit stop; without one the browser falls back to the element's static `transform`.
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

// The geometry node owns the tag its rule rewrites. A RoundCorner only points at that tag and renders
// none of its own, so it must never become the bundle's host - not even when its object is authored
// first, which used to leave the rule driven by a modifier.
void PreferGeometryPrimaryHost(DomTargetBundle& bundle, const Node* host) {
  if (bundle.primaryHost == nullptr || bundle.primaryHost->nodeType() == NodeType::RoundCorner) {
    bundle.primaryHost = host;
  }
}

// Two targets can share one DOM tag: a RoundCorner points its animation at the shape it rounds, so
// the shape's own geometry channels arrive as a second bundle with the same id. Merging them keeps
// one channel set per tag, which is what lets the geometry emitter rebuild `d` from both the shape
// channels and the modifier.
void MergeBundlesByDomId(std::vector<DomTargetBundle>& bundles) {
  std::vector<DomTargetBundle> merged = {};
  for (auto& bundle : bundles) {
    auto same = std::find_if(merged.begin(), merged.end(), [&bundle](const DomTargetBundle& other) {
      return !other.domId.empty() && other.domId == bundle.domId;
    });
    if (same == merged.end()) {
      merged.push_back(std::move(bundle));
      continue;
    }
    same->objects.insert(same->objects.end(), bundle.objects.begin(), bundle.objects.end());
    PreferGeometryPrimaryHost(*same, bundle.primaryHost);
  }
  bundles = std::move(merged);
}

template <typename T>
bool MixedKeysOrdered(const Channel* channel) {
  const auto& keys = static_cast<const TypedChannel<T>*>(channel)->keyframes;
  if (keys.empty() || keys.size() > kMaxKeysPerChannel) {
    return false;
  }
  for (size_t index = 1; index < keys.size(); ++index) {
    if (keys[index].time <= keys[index - 1].time) {
      return false;
    }
  }
  return true;
}

bool MixedObjectSupported(const AnimationObject* object, const Node* target) {
  for (const auto* channel : object->channels) {
    if (channel == nullptr) {
      continue;
    }
    if (LookupChannelRole(target->nodeType(), channel->name) == TargetChannelRole::Unknown) {
      return false;
    }
    bool color = channel->name == "fillColor" || channel->name == "strokeColor";
    if (color) {
      if (channel->valueType() != ChannelValueType::Color || !MixedKeysOrdered<Color>(channel)) {
        return false;
      }
    } else if (channel->valueType() != ChannelValueType::Float ||
               !MixedKeysOrdered<float>(channel)) {
      return false;
    }
  }
  return true;
}

std::vector<DomTargetBundle> GroupObjectsIntoDomBundles(
    PAGXDocument& doc, const Animation* anim, HTMLWriterContext& ctx,
    const std::unordered_map<const SolidColor*, const Node*>& solidToPainter,
    const std::unordered_map<const LayerFilter*, const Layer*>& filterToLayer,
    const std::unordered_map<const Path*, Layer*>& maskPathToLayer, size_t mountScope,
    const std::vector<AnimationObject*>* objectsOverride = nullptr) {
  std::vector<DomTargetBundle> bundles = {};
  std::unordered_map<std::string, size_t> bundleIndex = {};

  const auto& sourceObjects = objectsOverride != nullptr ? *objectsOverride : anim->objects;
  for (auto* obj : sourceObjects) {
    if (obj == nullptr || obj->channels.empty()) {
      continue;
    }
    Node* targetNode = ResolveTargetNode(doc, obj->target);
    if (targetNode == nullptr) {
      continue;
    }
    std::string domId;
    const Node* primaryHost = targetNode;
    const Path* maskPath = nullptr;
    bool maskPathAsClip = false;
    auto nType = targetNode->nodeType();
    bool composedTarget = false;
    for (size_t index = 0; index < ctx.animation.rangeSelectorGlyphs.size(); ++index) {
      const auto& glyph = ctx.animation.rangeSelectorGlyphs[index];
      if (!glyph.composed || (glyph.ownerText != targetNode && glyph.modifier != targetNode &&
                              glyph.selector != targetNode)) {
        continue;
      }
      if (!composedTarget && !MixedObjectSupported(obj, targetNode)) {
        ctx.animationError =
            "Mixed text animation has unsupported or unordered channels: " + targetNode->id;
        return {};
      }
      DomTargetBundle glyphBundle;
      glyphBundle.domId = glyph.id;
      glyphBundle.primaryHost = glyph.ownerText;
      glyphBundle.objects.push_back(obj);
      glyphBundle.rangeGlyphIndex = static_cast<int>(index);
      glyphBundle.composedGlyph = true;
      glyphBundle.glyphScope = glyph.scope;
      bundles.push_back(std::move(glyphBundle));
      composedTarget = true;
    }
    if (composedTarget && nType == NodeType::Text) {
      continue;
    }
    if (nType == NodeType::DropShadowStyle) {
      auto idIt = ctx.animation.elementIds.find(targetNode);
      auto boxIt = ctx.animation.shadowBoxes.find(targetNode);
      if (idIt != ctx.animation.elementIds.end() && boxIt != ctx.animation.shadowBoxes.end()) {
        DomTargetBundle shadowBundle;
        shadowBundle.domId = idIt->second;
        shadowBundle.primaryHost = targetNode;
        shadowBundle.objects.push_back(obj);
        shadowBundle.hasShadowBox = true;
        shadowBundle.shadowBox = boxIt->second;
        bundles.push_back(std::move(shadowBundle));
        continue;
      }
    }
    if (nType == NodeType::ColorStop) {
      auto idIt = ctx.animation.elementIds.find(targetNode);
      if (idIt != ctx.animation.elementIds.end()) {
        DomTargetBundle stopBundle;
        stopBundle.domId = idIt->second;
        stopBundle.primaryHost = targetNode;
        stopBundle.objects.push_back(obj);
        bundles.push_back(std::move(stopBundle));
        continue;
      }
    }
    if (nType == NodeType::LinearGradient || nType == NodeType::RadialGradient ||
        nType == NodeType::ConicGradient || nType == NodeType::DiamondGradient) {
      auto idIt = ctx.animation.elementIds.find(targetNode);
      if (idIt != ctx.animation.elementIds.end()) {
        DomTargetBundle gradientBundle;
        gradientBundle.domId = idIt->second;
        gradientBundle.primaryHost = targetNode;
        gradientBundle.objects.push_back(obj);
        bundles.push_back(std::move(gradientBundle));
        continue;
      }
    }
    if (nType == NodeType::InnerShadowFilter || nType == NodeType::BlendFilter ||
        nType == NodeType::InnerShadowStyle) {
      auto idIt = ctx.animation.elementIds.find(targetNode);
      if (idIt != ctx.animation.elementIds.end()) {
        DomTargetBundle floodBundle;
        floodBundle.domId = idIt->second;
        floodBundle.primaryHost = targetNode;
        floodBundle.objects.push_back(obj);
        bundles.push_back(std::move(floodBundle));
        continue;
      }
    }
    if (nType == NodeType::Text) {
      auto originIt = ctx.animation.textOrigins.find(targetNode);
      if (originIt != ctx.animation.textOrigins.end()) {
        DomTargetBundle textBundle;
        textBundle.domId = targetNode->id;
        textBundle.primaryHost = targetNode;
        textBundle.objects.push_back(obj);
        textBundle.hasTextOrigin = true;
        textBundle.textOriginX = originIt->second.first;
        textBundle.textOriginY = originIt->second.second;
        bundles.push_back(std::move(textBundle));
        continue;
      }
    }
    if (nType == NodeType::TextModifier) {
      const auto& glyphs = ctx.animation.rangeSelectorGlyphs;
      for (size_t index = 0; index < glyphs.size(); ++index) {
        if (glyphs[index].composed || glyphs[index].modifier != targetNode ||
            !glyphs[index].fromModifier) {
          continue;
        }
        DomTargetBundle glyphBundle;
        glyphBundle.domId = glyphs[index].id;
        glyphBundle.primaryHost = targetNode;
        glyphBundle.objects.push_back(obj);
        glyphBundle.rangeGlyphIndex = static_cast<int>(index);
        bundles.push_back(std::move(glyphBundle));
      }
      continue;
    }
    if (nType == NodeType::RangeSelector) {
      const auto& glyphs = ctx.animation.rangeSelectorGlyphs;
      for (size_t index = 0; index < glyphs.size(); ++index) {
        if (glyphs[index].composed || glyphs[index].selector != targetNode) {
          continue;
        }
        DomTargetBundle glyphBundle;
        glyphBundle.domId = glyphs[index].id;
        glyphBundle.primaryHost = targetNode;
        glyphBundle.objects.push_back(obj);
        glyphBundle.rangeGlyphIndex = static_cast<int>(index);
        bundles.push_back(std::move(glyphBundle));
      }
      continue;
    }
    if (nType == NodeType::Repeater) {
      for (const auto& copy : ctx.animation.repeaterCopies) {
        // Only the copies this mount rendered: the same source Repeater paints one set per mount,
        // and a copy id is unique per mount, so a foreign one would drive another instance.
        if (copy.repeater != targetNode || copy.scope != mountScope) {
          continue;
        }
        DomTargetBundle copyBundle;
        copyBundle.domId = copy.id;
        copyBundle.primaryHost = targetNode;
        copyBundle.objects.push_back(obj);
        copyBundle.repeaterIndex = copy.index;
        copyBundle.repeaterApplyDecay =
            ctx.animation.repeaterDecays.count(static_cast<const Repeater*>(targetNode)) > 0;
        bundles.push_back(std::move(copyBundle));
      }
      continue;
    }
    if (nType == NodeType::Layer) {
      domId = targetNode->id;
    } else if (nType == NodeType::Group || nType == NodeType::TextBox || nType == NodeType::Text ||
               nType == NodeType::Fill || nType == NodeType::Stroke ||
               nType == NodeType::Rectangle || nType == NodeType::Ellipse ||
               nType == NodeType::Polystar) {
      auto it = ctx.animation.elementIds.find(targetNode);
      if (it != ctx.animation.elementIds.end()) {
        domId = it->second;
      }
    } else if (nType == NodeType::SolidColor) {
      auto sIt = solidToPainter.find(static_cast<const SolidColor*>(targetNode));
      if (sIt != solidToPainter.end() && sIt->second != nullptr) {
        primaryHost = sIt->second;
        auto idIt = ctx.animation.elementIds.find(primaryHost);
        if (idIt != ctx.animation.elementIds.end()) {
          domId = idIt->second;
        }
      }
    } else if (nType == NodeType::TrimPath || nType == NodeType::RoundCorner) {
      auto idIt = ctx.animation.elementIds.find(targetNode);
      if (idIt != ctx.animation.elementIds.end()) {
        domId = idIt->second;
      }
    } else if (nType == NodeType::BlurFilter || nType == NodeType::DropShadowFilter) {
      auto fIt = filterToLayer.find(static_cast<const LayerFilter*>(targetNode));
      if (fIt != filterToLayer.end() && fIt->second != nullptr) {
        primaryHost = fIt->second;
        domId = primaryHost->id;
      }
    } else if (nType == NodeType::Path) {
      auto* pathNode = static_cast<const Path*>(targetNode);
      auto mIt = maskPathToLayer.find(pathNode);
      if (mIt != maskPathToLayer.end() && mIt->second != nullptr) {
        if (MaskPathHasOwnTag(mIt->second)) {
          // A coverage mask paints inside the masked element's inline <mask> on a tag of its own.
          // Keying that tag's bundle by the masked layer merged the layer's alpha / position /
          // filter channels into the mask rule, which only rewrites `d` and dropped them.
          maskPath = pathNode;
          auto idIt = ctx.animation.elementIds.find(pathNode);
          if (idIt != ctx.animation.elementIds.end()) {
            domId = idIt->second;
          }
        } else {
          // A contour mask is a clip outline, so its animated geometry lands on the masked element.
          maskPathAsClip = true;
          primaryHost = mIt->second;
          domId = primaryHost->id;
        }
      } else {
        auto idIt = ctx.animation.elementIds.find(pathNode);
        if (idIt != ctx.animation.elementIds.end()) {
          domId = idIt->second;
        }
      }
    }

    if (domId.empty()) {
      continue;
    }
    auto bIt = bundleIndex.find(domId);
    if (bIt == bundleIndex.end()) {
      bundleIndex[domId] = bundles.size();
      DomTargetBundle b;
      b.domId = domId;
      b.primaryHost = primaryHost;
      b.maskPath = maskPath;
      b.maskPathAsClip = maskPathAsClip;
      if (primaryHost != nullptr && primaryHost->nodeType() == NodeType::Layer) {
        auto residualIt = ctx.animation.residualFilterIds.find(primaryHost);
        if (residualIt != ctx.animation.residualFilterIds.end()) {
          b.residualFilterId = residualIt->second;
        }
      }
      b.objects.push_back(obj);
      bundles.push_back(std::move(b));
    } else {
      DomTargetBundle& existing = bundles[bIt->second];
      existing.objects.push_back(obj);
      PreferGeometryPrimaryHost(existing, primaryHost);
      if (existing.residualFilterId.empty() && primaryHost != nullptr &&
          primaryHost->nodeType() == NodeType::Layer) {
        auto residualIt = ctx.animation.residualFilterIds.find(primaryHost);
        if (residualIt != ctx.animation.residualFilterIds.end()) {
          existing.residualFilterId = residualIt->second;
        }
      }
    }
  }
  return bundles;
}

// True when every key of a float channel interpolates linearly or holds. Between two keys such a
// channel is then linear in time, which keeps a RangeSelector factor rational in time.
bool IsLinearOrHoldFloatChannel(const Channel* ch) {
  if (ch == nullptr || ch->valueType() != ChannelValueType::Float) {
    return false;
  }
  for (const auto& key : static_cast<const TypedChannel<float>*>(ch)->keyframes) {
    if (key.interpolation == KeyframeInterpolationType::Bezier) {
      return false;
    }
  }
  return true;
}

// Value of a linear / hold float channel at a fractional frame. A glyph's factor crosses the
// selector edges between keys, so its stops do not land on whole frames.
double EvalLinearFloatAt(const Channel* ch, double t, double fallback) {
  if (ch == nullptr || ch->valueType() != ChannelValueType::Float) {
    return fallback;
  }
  const auto& keys = static_cast<const TypedChannel<float>*>(ch)->keyframes;
  if (keys.empty()) {
    return fallback;
  }
  if (t <= static_cast<double>(keys.front().time)) {
    return keys.front().value;
  }
  for (size_t k = 0; k + 1 < keys.size(); ++k) {
    double t1 = static_cast<double>(keys[k + 1].time);
    if (t >= t1) {
      continue;
    }
    if (keys[k].interpolation != KeyframeInterpolationType::Linear) {
      return keys[k].value;
    }
    double t0 = static_cast<double>(keys[k].time);
    double u = t1 > t0 ? (t - t0) / (t1 - t0) : 1.0;
    return keys[k].value + (keys[k + 1].value - keys[k].value) * u;
  }
  return keys.back().value;
}

using RangeSelectorGlyph = HTMLWriterContext::AnimationState::RangeSelectorGlyph;

struct RangeValues {
  double start = 0.0;
  double end = 0.0;
  double offset = 0.0;
};

RangeValues RangeValuesAt(const BundleChannelSet& chSet, double t) {
  const RangeSelector* selector = chSet.rangeGlyph->selector;
  t = EvalFrameForAt(chSet, t);
  return {EvalLinearFloatAt(chSet.rangeStartCh, t, selector->start),
          EvalLinearFloatAt(chSet.rangeEndCh, t, selector->end),
          EvalLinearFloatAt(chSet.rangeOffsetCh, t, selector->offset)};
}

// The glyph's combined factor at time t, clamped exactly like the static export.
double RangeGlyphFactorAt(const BundleChannelSet& chSet, double t) {
  const RangeSelectorGlyph* glyph = chSet.rangeGlyph;
  RangeValues values = RangeValuesAt(chSet, t);
  const RangeSelector* selector = glyph->selector;
  float factor = ComputeRangeSelectorFactor(
      selector, glyph->glyphIndex, glyph->totalGlyphs, static_cast<float>(values.start),
      static_cast<float>(values.end), static_cast<float>(values.offset),
      EvalLinearFloatAt(chSet.rangeEaseInCh, t, selector->easeIn),
      EvalLinearFloatAt(chSet.rangeEaseOutCh, t, selector->easeOut),
      EvalLinearFloatAt(chSet.rangeWeightCh, t, selector->weight));
  return std::clamp(static_cast<double>(factor), -1.0, 1.0);
}

constexpr int kRangeGlyphEdgeCount = 7;

// The selector range edges against the glyph's own edges, as signed distances in text fractions.
// The factor only changes formula where one of them changes sign, and between keys each of them is
// linear in time, so their zeros are the only interior breakpoints.
void RangeGlyphEdgeDistances(const BundleChannelSet& chSet, double t,
                             double out[kRangeGlyphEdgeCount]) {
  const RangeSelectorGlyph* glyph = chSet.rangeGlyph;
  RangeValues values = RangeValuesAt(chSet, t);
  double count = static_cast<double>(glyph->totalGlyphs);
  double scale = glyph->selector->unit == SelectorUnit::Index ? 1.0 / count : 1.0;
  double rangeStart = (values.start + values.offset) * scale;
  double rangeEnd = (values.end + values.offset) * scale;
  double glyphStart = static_cast<double>(glyph->glyphIndex) / count;
  double glyphEnd = static_cast<double>(glyph->glyphIndex + 1) / count;
  double glyphCenter = (glyphStart + glyphEnd) * 0.5;
  out[0] = rangeStart - glyphStart;
  out[1] = rangeStart - glyphCenter;
  out[2] = rangeStart - glyphEnd;
  out[3] = rangeEnd - glyphStart;
  out[4] = rangeEnd - glyphCenter;
  out[5] = rangeEnd - glyphEnd;
  out[6] = rangeStart - rangeEnd;
}

// Which edge distances change the factor formula for a shape. A ramp is (center - start) /
// (end - start) clamped to [0, 1], so it only switches where a range edge passes the glyph center;
// Square measures the overlap of the glyph span, so it switches at the glyph's start and end.
bool RangeGlyphEdgeMatters(SelectorShape shape, int edge) {
  if (edge == 6) {
    return true;
  }
  if (shape == SelectorShape::Square) {
    return edge == 0 || edge == 2 || edge == 3 || edge == 5;
  }
  return edge == 1 || edge == 4;
}

// y of a CSS cubic-bezier(x1, y1, x2, y2) at progress x. x(s) is monotonic for x1, x2 in [0, 1],
// so Newton steps are kept inside a shrinking bisection bracket.
double CubicBezierEase(double x1, double y1, double x2, double y2, double x) {
  double lo = 0.0;
  double hi = 1.0;
  double s = x;
  for (int i = 0; i < 32; ++i) {
    double ms = 1.0 - s;
    double xs = 3.0 * ms * ms * s * x1 + 3.0 * ms * s * s * x2 + s * s * s - x;
    if (std::abs(xs) < 1e-10) {
      break;
    }
    if (xs > 0.0) {
      hi = s;
    } else {
      lo = s;
    }
    double dx = 3.0 * ms * ms * x1 + 6.0 * ms * s * (x2 - x1) + 3.0 * s * s * (1.0 - x2);
    double next = std::abs(dx) > 1e-9 ? s - xs / dx : (lo + hi) * 0.5;
    s = (next <= lo || next >= hi) ? (lo + hi) * 0.5 : next;
  }
  double ms = 1.0 - s;
  return 3.0 * ms * ms * s * y1 + 3.0 * ms * s * s * y2 + s * s * s;
}

struct CubicBezierCurve {
  double x1 = 0.0;
  double y1 = 0.0;
  double x2 = 1.0;
  double y2 = 1.0;
};

constexpr int kEaseSamples = 31;

// A monotonic rational piece normalized to [0, 1] on both axes is u / (u + r * (1 - u)): its slope
// is 1 / r at the start and r at the end. The easing keeps those two slopes and only searches the
// two handle lengths, a small deterministic 2D search.
double RationalEaseError(double r, double a, double b) {
  double worst = 0.0;
  for (int i = 1; i <= kEaseSamples; ++i) {
    double u = static_cast<double>(i) / (kEaseSamples + 1);
    double target = u / (u + r * (1.0 - u));
    worst = std::max(worst, std::abs(CubicBezierEase(a, a / r, 1.0 - b, 1.0 - b * r, u) - target));
  }
  return worst;
}

CubicBezierCurve FitRationalEase(double r) {
  double bestA = 1.0 / 3.0;
  double bestB = 1.0 / 3.0;
  double bestError = RationalEaseError(r, bestA, bestB);
  for (int i = 1; i <= 20; ++i) {
    for (int j = 1; j <= 20; ++j) {
      double a = i / 20.0;
      double b = j / 20.0;
      double error = RationalEaseError(r, a, b);
      if (error < bestError) {
        bestError = error;
        bestA = a;
        bestB = b;
      }
    }
  }
  const double moves[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  for (double step = 0.025; step > 1e-4; step *= 0.5) {
    bool improved = true;
    while (improved) {
      improved = false;
      for (const auto& move : moves) {
        double a = bestA + move[0] * step;
        double b = bestB + move[1] * step;
        if (a <= 0.0 || a > 1.0 || b <= 0.0 || b > 1.0) {
          continue;
        }
        double error = RationalEaseError(r, a, b);
        if (error < bestError) {
          bestError = error;
          bestA = a;
          bestB = b;
          improved = true;
        }
      }
    }
  }
  return {bestA, bestA / r, 1.0 - bestB, 1.0 - bestB * r};
}

struct RangeGlyphStop {
  double time = 0.0;
  double factor = 0.0;
  std::string easing = {};
};

// Turns a pixel (and opacity) tolerance into a factor tolerance from the largest change any emitted
// value makes per unit of factor.
double RangeGlyphFactorTolerance(const RangeSelectorGlyph& glyph) {
  constexpr double kPixelTolerance = 0.03;
  constexpr double kAlphaTolerance = 0.004;
  constexpr double kDegreesToRadians = 3.14159265358979323846 / 180.0;
  const TextModifier* modifier = glyph.modifier;
  double pixels = std::max({std::abs(modifier->position.x), std::abs(modifier->position.y),
                            std::abs(modifier->anchor.x), std::abs(modifier->anchor.y)});
  pixels += std::abs(modifier->rotation) * kDegreesToRadians * glyph.fontSize;
  pixels += std::max(std::abs(modifier->scale.x - 1.0f), std::abs(modifier->scale.y - 1.0f)) *
            glyph.fontSize;
  pixels += std::abs(modifier->skew) * kDegreesToRadians * glyph.fontSize;
  double tolerance = pixels > 0.0 ? kPixelTolerance / pixels : 1.0;
  if (modifier->alpha < 1.0f) {
    tolerance = std::min(tolerance, kAlphaTolerance / (1.0 - modifier->alpha));
  }
  return tolerance;
}

std::string FormatCubicBezier(const CubicBezierCurve& curve) {
  return "cubic-bezier(" + CssFloatToString(static_cast<float>(curve.x1)) + ", " +
         CssFloatToString(static_cast<float>(curve.y1)) + ", " +
         CssFloatToString(static_cast<float>(curve.x2)) + ", " +
         CssFloatToString(static_cast<float>(curve.y2)) + ")";
}

// Appends the stops covering [t0, t1]. A monotonic rational piece is one stop eased by a fitted
// cubic-bezier; a piece the fit cannot reach within the tolerance is split in half.
// A falloff shape that is not a ramp/square is not a rational function of time, so its bend has to
// come from the easing curve itself: fit all four bezier parameters to the piece instead of
// sampling the frame. Returns false when no curve gets within `tolerance`.
// Sample count for the generic-ease fit. Namespace scope rather than a local constant: the error
// lambda below reads it, and MSVC refuses to read an uncaptured local even when it is constexpr
// (C3493, which then cascades into "term does not evaluate to a function" at every call site).
constexpr int kEaseFitSamples = 20;

bool FitGenericEase(const BundleChannelSet& chSet, double t0, double t1, double f0, double f1,
                    double tolerance, CubicBezierCurve& out) {
  double targets[kEaseFitSamples + 1];
  double span = t1 - t0;
  for (int i = 0; i <= kEaseFitSamples; ++i) {
    double u = static_cast<double>(i) / kEaseFitSamples;
    double factor = RangeGlyphFactorAt(chSet, t0 + span * u);
    targets[i] = std::clamp((factor - f0) / (f1 - f0), 0.0, 1.0);
  }
  // A non-monotone piece cannot be an easing at all.
  for (int i = 1; i <= kEaseFitSamples; ++i) {
    if (targets[i] + 1e-6 < targets[i - 1]) {
      return false;
    }
  }
  auto error = [&targets](const CubicBezierCurve& curve) {
    double worst = 0.0;
    for (int i = 1; i < kEaseFitSamples; ++i) {
      double u = static_cast<double>(i) / kEaseFitSamples;
      worst = std::max(
          worst, std::abs(CubicBezierEase(curve.x1, curve.y1, curve.x2, curve.y2, u) - targets[i]));
    }
    return worst;
  };
  CubicBezierCurve best = {0.33, 0.33, 0.67, 0.67};
  double bestError = error(best);
  for (double x1 = 0.0; x1 <= 1.0001; x1 += 0.1) {
    for (double y1 = 0.0; y1 <= 1.0001; y1 += 0.1) {
      for (double x2 = 0.0; x2 <= 1.0001; x2 += 0.1) {
        for (double y2 = 0.0; y2 <= 1.0001; y2 += 0.1) {
          CubicBezierCurve candidate = {x1, y1, x2, y2};
          double e = error(candidate);
          if (e < bestError) {
            bestError = e;
            best = candidate;
          }
        }
      }
    }
  }
  for (double step = 0.02; step > 0.002; step *= 0.5) {
    bool improved = true;
    while (improved) {
      improved = false;
      const double moves[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
      (void)moves;
      for (int k = 0; k < 4; ++k) {
        for (double delta : {step, -step}) {
          CubicBezierCurve candidate = best;
          double* fields[4] = {&candidate.x1, &candidate.y1, &candidate.x2, &candidate.y2};
          *fields[k] += delta;
          if (candidate.x1 < 0.0 || candidate.x1 > 1.0 || candidate.x2 < 0.0 ||
              candidate.x2 > 1.0) {
            continue;
          }
          double e = error(candidate);
          if (e < bestError) {
            bestError = e;
            best = candidate;
            improved = true;
          }
        }
      }
    }
  }
  if (bestError > tolerance) {
    return false;
  }
  out = best;
  return true;
}

void AppendRangeGlyphPiece(const BundleChannelSet& chSet, double t0, double t1, double tolerance,
                           int depth, std::vector<RangeGlyphStop>& stops) {
  constexpr int kMaxDepth = 6;
  double span = t1 - t0;
  double f0 = RangeGlyphFactorAt(chSet, t0);
  // A hold key jumps at t1: the value just before it is what this piece shows.
  double f1 = RangeGlyphFactorAt(chSet, t1 - span * 1e-6);
  if (std::abs(f1 - f0) < 1e-9) {
    // Equal endpoints do not make a flat piece: a triangle falloff whose handles move can hump in
    // between, and collapsing it would emit a constant rule for a glyph the reference lifts.
    bool flat = true;
    for (double probe : {0.25, 0.5, 0.75}) {
      if (std::abs(RangeGlyphFactorAt(chSet, t0 + span * probe) - f0) > 1e-9) {
        flat = false;
        break;
      }
    }
    if (flat) {
      double after = RangeGlyphFactorAt(chSet, t1);
      stops.push_back({t0, f0, std::abs(after - f1) > 1e-9 ? "steps(1, end)" : "linear"});
      return;
    }
  }
  double h = (RangeGlyphFactorAt(chSet, t0 + span * 0.5) - f0) / (f1 - f0);
  if (h > 1e-6 && h < 1.0 - 1e-6) {
    double r = 1.0 / h - 1.0;
    bool linear = std::abs(r - 1.0) < 1e-6;
    CubicBezierCurve curve = {1.0 / 3.0, 1.0 / 3.0, 2.0 / 3.0, 2.0 / 3.0};
    if (!linear) {
      curve = FitRationalEase(r);
    }
    double worst = 0.0;
    for (int i = 1; i <= 16; ++i) {
      double u = i / 17.0;
      double eased = CubicBezierEase(curve.x1, curve.y1, curve.x2, curve.y2, u);
      double actual = RangeGlyphFactorAt(chSet, t0 + span * u);
      worst = std::max(worst, std::abs(f0 + (f1 - f0) * eased - actual));
    }
    if (worst <= tolerance) {
      stops.push_back({t0, f0, linear ? "linear" : FormatCubicBezier(curve)});
      return;
    }
    // Ramp/square pieces are rational; anything else (a triangle falloff whose handles move) is not,
    // and its bend has to come from a free bezier fit before falling back to splitting.
    CubicBezierCurve generic = {};
    if (FitGenericEase(chSet, t0, t1, f0, f1, tolerance, generic)) {
      stops.push_back({t0, f0, FormatCubicBezier(generic)});
      return;
    }
    if (depth >= kMaxDepth) {
      stops.push_back({t0, f0, linear ? "linear" : FormatCubicBezier(curve)});
      return;
    }
  }
  if (depth >= kMaxDepth) {
    stops.push_back({t0, f0, "linear"});
    return;
  }
  double split = t0 + span * 0.5;
  AppendRangeGlyphPiece(chSet, t0, split, tolerance, depth + 1, stops);
  AppendRangeGlyphPiece(chSet, split, t1, tolerance, depth + 1, stops);
}

// The glyph's style for one factor value. The function list depends only on which modifier
// properties are set, never on the factor, and every argument is linear in the factor, so CSS
// interpolates exactly what the runtime does and the easing is the only curve to reproduce.
std::string RangeGlyphDecls(const RangeSelectorGlyph& glyph, double factor) {
  const TextModifier* modifier = glyph.modifier;
  float f = static_cast<float>(factor);
  std::string transform = "translate(" + CssFloatToString(glyph.glyphX) + "px, " +
                          CssFloatToString(glyph.glyphY) + "px)";
  if (!FloatNearlyZero(modifier->position.x) || !FloatNearlyZero(modifier->position.y)) {
    transform += " translate(" + CssFloatToString(modifier->position.x * f) + "px, " +
                 CssFloatToString(modifier->position.y * f) + "px)";
  }
  bool hasRotation = !FloatNearlyZero(modifier->rotation);
  bool hasScale =
      !FloatNearlyZero(modifier->scale.x - 1.0f) || !FloatNearlyZero(modifier->scale.y - 1.0f);
  bool hasSkew = !FloatNearlyZero(modifier->skew);
  if (hasRotation || hasScale || hasSkew) {
    float pivotX = glyph.pivotX + modifier->anchor.x * f;
    float pivotY = modifier->anchor.y * f;
    transform +=
        " translate(" + CssFloatToString(pivotX) + "px, " + CssFloatToString(pivotY) + "px)";
    if (hasRotation) {
      transform += " rotate(" + CssFloatToString(modifier->rotation * f) + "deg)";
    }
    if (hasScale) {
      transform += " scale(" + CssFloatToString(1.0f + (modifier->scale.x - 1.0f) * f) + ", " +
                   CssFloatToString(1.0f + (modifier->scale.y - 1.0f) * f) + ")";
    }
    if (hasSkew) {
      // Both rotations are always emitted, even at axis 0: a keyframe list whose functions differ
      // between stops cannot be interpolated per function, so Chromium decomposes the matrices and
      // blends the axis rotation linearly instead of the authored R(-a)*K*R(a), which drifts mid-ramp. An
      // identity rotation costs nothing when the axis is 0.
      transform += " rotate(" + CssFloatToString(-modifier->skewAxis) + "deg)";
      transform += " skewX(" + CssFloatToString(-modifier->skew * f) + "deg)";
      transform += " rotate(" + CssFloatToString(modifier->skewAxis) + "deg)";
    }
    transform +=
        " translate(" + CssFloatToString(-pivotX) + "px, " + CssFloatToString(-pivotY) + "px)";
  }
  std::string decls = {};
  AppendCssDecl(decls, "transform", transform);
  if (modifier->alpha < 1.0f) {
    // The runtime scales the alpha by |factor| and never past the range it started from.
    float opacity = std::clamp(1.0f + (modifier->alpha - 1.0f) * std::abs(f), 0.0f, 1.0f);
    AppendCssDecl(decls, "opacity", CssFloatToString(opacity));
  }
  return decls;
}

// Rebuilds one glyph's pose from the modifier's channel values at `t`. The static exporter bakes
// `modifier value * factor` per glyph, so the frame does the same with the value taken at `t`.
std::string ModifierGlyphDecls(const RangeSelectorGlyph& glyph, const BundleChannelSet& chSet,
                               Frame t) {
  const TextModifier* modifier = glyph.modifier;
  t = EvalFrameFor(chSet, t);
  // The static writer baked `modifier value * selector factor` per glyph, where the factor is the
  // selector's value at the authored state. An animated selector changes that factor every frame,
  // so re-derive it here whenever the glyph carries its selector - not only on the composed path.
  // With no range channel bound the evaluation falls back to the selector's own attributes and
  // returns the same factor the static writer used.
  float f = glyph.factor;
  if (glyph.selector != nullptr) {
    const auto* selector = glyph.selector;
    f = ComputeRangeSelectorFactor(selector, glyph.glyphIndex, glyph.totalGlyphs,
                                   EvalFloatChannel(chSet.rangeStartCh, t, selector->start),
                                   EvalFloatChannel(chSet.rangeEndCh, t, selector->end),
                                   EvalFloatChannel(chSet.rangeOffsetCh, t, selector->offset),
                                   EvalFloatChannel(chSet.rangeEaseInCh, t, selector->easeIn),
                                   EvalFloatChannel(chSet.rangeEaseOutCh, t, selector->easeOut),
                                   EvalFloatChannel(chSet.rangeWeightCh, t, selector->weight));
  }
  float absF = std::abs(f);
  float posX = EvalFloatChannel(chSet.modPosXCh, t, modifier->position.x);
  float posY = EvalFloatChannel(chSet.modPosYCh, t, modifier->position.y);
  float rotation = EvalFloatChannel(chSet.modRotationCh, t, modifier->rotation);
  float scaleX = EvalFloatChannel(chSet.modScaleXCh, t, modifier->scale.x);
  float scaleY = EvalFloatChannel(chSet.modScaleYCh, t, modifier->scale.y);
  float skew = EvalFloatChannel(chSet.modSkewCh, t, modifier->skew);
  float skewAxis = EvalFloatChannel(chSet.modSkewAxisCh, t, modifier->skewAxis);
  float anchorX = EvalFloatChannel(chSet.modAnchorXCh, t, modifier->anchor.x);
  float anchorY = EvalFloatChannel(chSet.modAnchorYCh, t, modifier->anchor.y);
  float alpha = EvalFloatChannel(chSet.modAlphaCh, t, modifier->alpha);

  std::string transform = "translate(" + CssFloatToString(glyph.glyphX) + "px, " +
                          CssFloatToString(glyph.glyphY) + "px)";
  // Whether a function appears depends on the channels that drive it and on the authored values,
  // never on this frame's value: a list that changes between stops makes the browser decompose the
  // matrices instead of interpolating each function, which drifts the pivot (a rotation starting at
  // 0 used to lose its rotate() at the 0% stop).
  bool hasPosition = chSet.modPosXCh != nullptr || chSet.modPosYCh != nullptr ||
                     !FloatNearlyZero(modifier->position.x * f) ||
                     !FloatNearlyZero(modifier->position.y * f);
  if (hasPosition) {
    transform +=
        " translate(" + CssFloatToString(posX * f) + "px, " + CssFloatToString(posY * f) + "px)";
  }
  bool hasRotation = chSet.modRotationCh != nullptr || !FloatNearlyZero(modifier->rotation);
  bool hasScale = chSet.modScaleXCh != nullptr || chSet.modScaleYCh != nullptr ||
                  !FloatNearlyZero(modifier->scale.x - 1.0f) ||
                  !FloatNearlyZero(modifier->scale.y - 1.0f);
  bool hasSkew = chSet.modSkewCh != nullptr || !FloatNearlyZero(modifier->skew);
  if (hasRotation || hasScale || hasSkew) {
    float pivotX = glyph.pivotX + anchorX * absF;
    float pivotY = anchorY * absF;
    transform +=
        " translate(" + CssFloatToString(pivotX) + "px, " + CssFloatToString(pivotY) + "px)";
    if (hasRotation) {
      transform += " rotate(" + CssFloatToString(rotation * f) + "deg)";
    }
    if (hasScale) {
      transform += " scale(" + CssFloatToString(1.0f + (scaleX - 1.0f) * absF) + ", " +
                   CssFloatToString(1.0f + (scaleY - 1.0f) * absF) + ")";
    }
    if (hasSkew) {
      // Keep the function list identical at every stop (see the modifier branch above).
      transform += " rotate(" + CssFloatToString(-skewAxis) + "deg)";
      transform += " skewX(" + CssFloatToString(-skew * absF) + "deg)";
      transform += " rotate(" + CssFloatToString(skewAxis) + "deg)";
    }
    transform +=
        " translate(" + CssFloatToString(-pivotX) + "px, " + CssFloatToString(-pivotY) + "px)";
  }
  std::string decls = {};
  AppendCssDecl(decls, "transform", transform);
  // An HTML span paints its text with `color` (and -webkit-text-stroke for the outline), an SVG
  // <text> with `fill` / `stroke`.
  if (chSet.modFillColorCh != nullptr ||
      (modifier->fillColor.has_value() && (glyph.composed || glyph.selector != nullptr))) {
    Color tint = EvalColorChannel(chSet.modFillColorCh, t, modifier->fillColor.value_or(Color()));
    // The static writer blends the modifier colour into the text's own fill by the glyph factor and
    // paints the untouched base colour at factor 0 (HTMLWriterText.cpp:1779). Mirror both branches
    // with this frame's factor: painting the modifier colour at factor 0 would tint a glyph the
    // modifier does not reach.
    Color painted = glyph.hasBaseFillColor ? LerpColor(glyph.baseFillColor, tint, absF) : tint;
    if (glyph.htmlSpan) {
      AppendCssDecl(decls, "color", ColorToRGBA(painted));
    } else {
      AppendCssDecl(decls, "fill", ColorToSVGHex(painted));
    }
  }
  if (glyph.htmlSpan) {
    // A modifier only modulates a stroke the text already has: without a Stroke painter the runtime
    // draws nothing, so emitting one here would invent an outline (the reference has zero stroke
    // pixels for a text authored without one).
    // Width and colour are independent channels: a modifier that only animates the width still has
    // to reach the span, and one that only animates the colour keeps the glyph's own width.
    if ((chSet.modStrokeColorCh != nullptr || chSet.modStrokeWidthCh != nullptr) &&
        glyph.hasBaseStrokeWidth) {
      // Mirror the SVG outlet: the modifier is mixed in by the selector factor, so a glyph the
      // selector no longer reaches keeps its own outline instead of inheriting the modifier's
      // colour or a zero width.
      Color strokeColor = glyph.baseStrokeColor;
      if (chSet.modStrokeColorCh != nullptr) {
        Color tint = EvalColorChannel(chSet.modStrokeColorCh, t,
                                      modifier->strokeColor.value_or(glyph.baseStrokeColor));
        strokeColor = (glyph.hasBaseStrokeColor && absF > 0.0f)
                          ? LerpColor(glyph.baseStrokeColor, tint, absF)
                          : tint;
      }
      float width = EvalFloatChannel(chSet.modStrokeWidthCh, t, glyph.baseStrokeWidth);
      width = glyph.baseStrokeWidth + (width - glyph.baseStrokeWidth) * absF;
      // `-webkit-text-stroke` takes a single colour, so the painter's own alpha has to ride in it:
      // the static tag uses `ColorToRGBA(colour, stroke->alpha)` for the same reason.
      if (width > 0.0f) {
        AppendCssDecl(
            decls, "-webkit-text-stroke",
            CssFloatToString(width) + "px " + ColorToRGBA(strokeColor, glyph.baseStrokeAlpha));
      }
    }
  } else {
    if (chSet.modStrokeColorCh != nullptr && glyph.hasBaseStrokeColor) {
      Color tint =
          EvalColorChannel(chSet.modStrokeColorCh, t, modifier->strokeColor.value_or(Color()));
      // The glyph keeps its own outline and the modifier colour is mixed in by the selector factor:
      // scaling the alpha instead measured 0.917 against 0.971 for the mix.
      Color painted = (glyph.hasBaseStrokeColor && absF > 0.0f)
                          ? LerpColor(glyph.baseStrokeColor, tint, absF)
                          : tint;
      AppendCssDecl(decls, "stroke", ColorToSVGHex(painted));
    }
    if (chSet.modStrokeWidthCh != nullptr && glyph.hasBaseStrokeWidth) {
      float width =
          EvalFloatChannel(chSet.modStrokeWidthCh, t, modifier->strokeWidth.value_or(0.0f));
      // Same mix, against the text's own stroke width rather than zero.
      width = glyph.baseStrokeWidth + (width - glyph.baseStrokeWidth) * absF;
      // A negative width is not a valid CSS length: the declaration would be dropped and the tag's
      // authored width would paint an outline the runtime does not draw.
      AppendCssDecl(decls, "stroke-width", CssFloatToString(std::max(width, 0.0f)) + "px");
    }
  }
  // An animated modifier alpha owns the glyph's opacity for the whole rule, so the stop has to say
  // `1` as well: omitting it at 1 left the attribute's authored base showing through.
  if (glyph.composed || chSet.modAlphaCh != nullptr || alpha < 1.0f) {
    // The runtime scales the glyph's alpha by |factor|: a mirrored glyph keeps its opacity, and a
    // weight above 1 cannot push the value past the alpha it started from.
    float opacity = std::clamp(1.0f + (alpha - 1.0f) * absF, 0.0f, 1.0f);
    AppendCssDecl(decls, "opacity", CssFloatToString(opacity));
  }
  return decls;
}

// Only a hold segment changes its value at a key. Keep continuous channels evaluated at that key
// while replacing hold channels by their left-hand value in this temporary, export-local snapshot.
template <typename T>
void MixedHoldLeft(const Channel*& channel, Frame time,
                   std::vector<std::unique_ptr<Channel>>& storage) {
  if (channel == nullptr) {
    return;
  }
  const auto& keys = static_cast<const TypedChannel<T>*>(channel)->keyframes;
  size_t index = 0;
  while (index < keys.size() && keys[index].time < time) {
    ++index;
  }
  if (index == 0 || index == keys.size() || keys[index].time != time ||
      !IsHoldInterpolation(keys[index - 1].interpolation)) {
    return;
  }
  auto constant = std::make_unique<TypedChannel<T>>();
  constant->keyframes.push_back(keys[index - 1]);
  channel = constant.get();
  storage.push_back(std::move(constant));
}

BundleChannelSet MixedLeftState(const BundleChannelSet& channels, Frame time,
                                std::vector<std::unique_ptr<Channel>>& storage) {
  auto state = channels;
  const Channel** floats[] = {
      &state.fontSizeCh,    &state.letterSpacingCh, &state.rangeStartCh,     &state.rangeEndCh,
      &state.rangeOffsetCh, &state.rangeEaseInCh,   &state.rangeEaseOutCh,   &state.rangeWeightCh,
      &state.modPosXCh,     &state.modPosYCh,       &state.modRotationCh,    &state.modScaleXCh,
      &state.modScaleYCh,   &state.modSkewCh,       &state.modSkewAxisCh,    &state.modAnchorXCh,
      &state.modAnchorYCh,  &state.modAlphaCh,      &state.modStrokeWidthCh, &state.textAnchorXCh,
      &state.textAnchorYCh};
  for (auto slot : floats) {
    MixedHoldLeft<float>(*slot, time, storage);
  }
  MixedHoldLeft<Color>(state.modFillColorCh, time, storage);
  MixedHoldLeft<Color>(state.modStrokeColorCh, time, storage);
  return state;
}

struct MixedLayoutFrame {
  Frame time = 0;
  bool leftLimit = false;
  float fontSize = 0.0f;
  std::vector<tgfx::Point> positions = {};
};

struct MixedLayoutCache {
  const Channel* fontSizeChannel = nullptr;
  const Channel* spacingChannel = nullptr;
  std::vector<MixedLayoutFrame> frames = {};
};

bool BuildMixedLayoutFrames(PAGXDocument& doc, const BundleChannelSet& channels,
                            const BundleTimingInfo& timing, MixedLayoutCache& cache,
                            const HTMLWriterContext& ctx, std::string& error) {
  const auto& glyph = *channels.rangeGlyph;
  const auto* owner = glyph.ownerText;
  if (glyph.totalGlyphs > kMaxMixedGlyphs || timing.effectiveDuration > kMaxMixedDurationFrames ||
      static_cast<double>(glyph.totalGlyphs) * (timing.effectiveDuration + 1) >
          kMaxMixedGlyphFrames) {
    error = "Mixed text animation exceeds the glyph/frame budget: " + owner->id;
    return false;
  }
  if (channels.fontFamilyCh != nullptr || channels.fontStyleCh != nullptr ||
      channels.fauxBoldCh != nullptr || channels.fauxItalicCh != nullptr) {
    error = "Mixed text animation requires a stable font face and synthesis: " + owner->id;
    return false;
  }
  Text* text = nullptr;
  if (channels.fontSizeCh != nullptr || channels.letterSpacingCh != nullptr) {
    auto* node = ResolveTargetNode(doc, owner->id);
    if (node == nullptr || node != owner || node->nodeType() != NodeType::Text) {
      error = "Mixed text animation cannot resolve its layout owner: " + owner->id;
      return false;
    }
    text = static_cast<Text*>(node);
  }
  cache.fontSizeChannel = channels.fontSizeCh;
  cache.spacingChannel = channels.letterSpacingCh;
  std::set<Frame> times = channels.keyTimes;
  const Frame first = timing.bundleShiftFrames;
  const Frame last = first + timing.effectiveDuration;
  for (Frame frame = first; frame <= last; ++frame) {
    times.insert(frame);
  }
  std::set<std::pair<Frame, bool>> sides;
  for (Frame time : times) {
    if (time < first || time > last) {
      continue;
    }
    if (time > first && channels.holdEnds.count(time) > 0) {
      sides.insert({time, false});
    }
    sides.insert({time, true});
  }
  if (channels.pausedFrame >= 0) {
    // A paused mount holds one layout: the font size, the letter spacing, every glyph position and
    // the anchor come from that frame, so a capture that drives the timeline cannot reflow the text.
    sides.clear();
    sides.insert({channels.pausedFrame, true});
  }
  LayoutContext context(&doc.fontConfig());
  std::vector<tgfx::GlyphID> identity;
  for (const auto& side : sides) {
    Frame frame = side.first;
    std::vector<std::unique_ptr<Channel>> storage;
    auto state = side.second ? channels : MixedLeftState(channels, frame, storage);
    MixedLayoutFrame sample;
    sample.time = frame;
    sample.leftLimit = !side.second;
    sample.fontSize = owner->renderFontSize();
    const std::vector<TextLayoutGlyphRun>* runs = nullptr;
    TextLayoutResult result;
    if (text != nullptr) {
      auto params = MakeGlyphParams(text);
      params.fontSize = EvalFloatChannel(state.fontSizeCh, frame, params.fontSize);
      params.letterSpacing = EvalFloatChannel(state.letterSpacingCh, frame, params.letterSpacing);
      if (!std::isfinite(params.fontSize) || params.fontSize <= 0.0f ||
          !std::isfinite(params.letterSpacing)) {
        error = "Mixed text animation has invalid layout parameters: " + owner->id;
        return false;
      }
      auto layout = MakeStandaloneParams(text);
      result = TextLayout::Layout({{text, params}}, layout, &context);
      runs = result.getGlyphRuns(text);
      sample.fontSize = params.fontSize * layout.textScale;
    } else {
      auto found = ctx.animation.mixedTextPositions.find(owner);
      if (found == ctx.animation.mixedTextPositions.end() ||
          found->second.size() != glyph.totalGlyphs) {
        error = "Mixed text animation has no recorded glyph positions: " + owner->id;
        return false;
      }
      for (const auto& position : found->second) {
        sample.positions.push_back({position.x, position.y});
      }
      cache.frames.push_back(std::move(sample));
      continue;
    }
    if (runs == nullptr || runs->empty()) {
      error = "Mixed text animation produced no glyph layout: " + owner->id;
      return false;
    }
    std::vector<tgfx::GlyphID> current;
    const char* cursor = owner->text.c_str();
    size_t bytesLeft = owner->text.size();
    for (const auto& run : *runs) {
      if (!run.xforms.empty() || run.positions.size() != run.glyphs.size()) {
        error = "Mixed text animation does not support transformed glyph runs: " + owner->id;
        return false;
      }
      for (size_t index = 0; index < run.glyphs.size(); ++index) {
        int32_t codepoint = 0;
        size_t length = DecodeUTF8(cursor, bytesLeft, &codepoint);
        if (length == 0 || run.glyphs[index] == 0 ||
            run.font.getGlyphID(std::string(cursor, length)) != run.glyphs[index]) {
          error = "Mixed text animation requires one stable glyph per character: " + owner->id;
          return false;
        }
        cursor += length;
        bytesLeft -= length;
        current.push_back(run.glyphs[index]);
        sample.positions.push_back(run.positions[index]);
      }
    }
    if (bytesLeft != 0 || current.size() != glyph.totalGlyphs ||
        (!identity.empty() && identity != current)) {
      error = "Mixed text animation changed its glyph mapping: " + owner->id;
      return false;
    }
    identity = std::move(current);
    cache.frames.push_back(std::move(sample));
  }
  return true;
}

std::string MixedGlyphStops(const BundleChannelSet& channels, const BundleTimingInfo& timing,
                            const MixedLayoutCache& layout) {
  const auto& glyph = *channels.rangeGlyph;
  std::string stops;
  const bool paused = channels.pausedFrame >= 0;
  for (const auto& sample : layout.frames) {
    // A paused mount's single layout is evaluated at the paused frame; its stops below repeat that
    // one state across the window instead of following the output time.
    const Frame sampleTime = paused ? channels.pausedFrame : sample.time;
    std::vector<std::unique_ptr<Channel>> storage;
    auto state = sample.leftLimit ? MixedLeftState(channels, sampleTime, storage) : channels;
    std::string decls = ModifierGlyphDecls(glyph, state, sampleTime);
    AppendCssDecl(decls, "font-size", CssFloatToString(sample.fontSize) + "px");
    const auto position = sample.positions[glyph.glyphIndex];
    float originX = EvalFloatChannel(state.textAnchorXCh, sampleTime, glyph.ownerText->position.x) -
                    glyph.ownerText->position.x;
    float originY = EvalFloatChannel(state.textAnchorYCh, sampleTime, glyph.ownerText->position.y) -
                    glyph.ownerText->position.y;
    AppendCssDecl(decls, "left", CssFloatToString(position.x + originX) + "px");
    AppendCssDecl(decls, "top",
                  CssFloatToString(position.y - sample.positions.front().y + originY) + "px");
    if (paused) {
      // Two stops on the held frame keep every visible property constant for the rest of the
      // window; the timeline no longer has a second layout to move to.
      for (Frame held : {channels.pausedFrame, channels.pausedFrame + 1}) {
        stops += "  " + FormatPercent(held - timing.bundleShiftFrames, timing.effectiveDuration) +
                 " { " + decls + "; }\n";
      }
      continue;
    }
    auto percent = FormatPercent(sample.time - timing.bundleShiftFrames, timing.effectiveDuration);
    if (sample.leftLimit) {
      std::ostringstream boundary;
      boundary << std::fixed << std::setprecision(8)
               << 100.0 * (sample.time - timing.bundleShiftFrames) / timing.effectiveDuration -
                      0.000001;
      percent = boundary.str() + "%";
    }
    stops += "  " + percent + " { " + decls + "; }\n";
  }
  return stops;
}

// Stops for one glyph whose TextModifier channel animates. The pose is linear in every modifier
// channel, so the keys alone describe it; a bundle whose channels disagree on easing falls back to
// evenly spaced linear stops.
std::string EmitModifierGlyphStops(const BundleChannelSet& chSet, const BundleTimingInfo& timing,
                                   bool* outSampled = nullptr) {
  if (timing.effectiveDuration <= 0 || chSet.rangeGlyph == nullptr) {
    return {};
  }
  const RangeSelectorGlyph& glyph = *chSet.rangeGlyph;
  const Frame windowStart = timing.bundleShiftFrames;
  const Frame windowEnd = windowStart + timing.effectiveDuration;
  std::set<Frame> times = {};
  for (Frame t : chSet.keyTimes) {
    if (t >= windowStart && t <= windowEnd) {
      times.insert(t);
    }
  }
  times.insert(windowStart);
  times.insert(windowEnd);
  // A selector-driven factor is not linear in time: it bends where a range edge crosses a glyph
  // edge and is clamped to [0, 1] outside the range, so the keys alone would let the browser
  // interpolate straight across the bend. Cut the window at those crossings - the same edges the
  // composed path uses - and sample inside each cut, so every stop pair stays on one monotonic
  // stretch of the curve.
  const bool selectorDriven = IsSelectorDriven(chSet);
  if (selectorDriven) {
    std::vector<Frame> keyCuts(times.begin(), times.end());
    for (size_t k = 0; k + 1 < keyCuts.size(); ++k) {
      double from[kRangeGlyphEdgeCount];
      double to[kRangeGlyphEdgeCount];
      RangeGlyphEdgeDistances(chSet, keyCuts[k], from);
      RangeGlyphEdgeDistances(chSet, keyCuts[k + 1] - 1e-9, to);
      for (int e = 0; e < kRangeGlyphEdgeCount; ++e) {
        if (!RangeGlyphEdgeMatters(glyph.selector->shape, e)) {
          continue;
        }
        if ((from[e] < 0.0 && to[e] > 0.0) || (from[e] > 0.0 && to[e] < 0.0)) {
          double crossing =
              keyCuts[k] + (keyCuts[k + 1] - keyCuts[k]) * from[e] / (from[e] - to[e]);
          times.insert(static_cast<Frame>(std::llround(crossing)));
        }
      }
    }
  }
  if (!chSet.mixedEasingTimes.empty() || selectorDriven) {
    // A glyph whose channels disagree on easing is spread over a fixed three-frame grid; the caller
    // has to say so in the output.
    if (outSampled != nullptr) {
      *outSampled = true;
    }
    constexpr Frame kStep = 3;
    std::vector<Frame> cuts(times.begin(), times.end());
    for (size_t k = 0; k + 1 < cuts.size(); ++k) {
      for (Frame t = cuts[k] + kStep; t < cuts[k + 1]; t += kStep) {
        times.insert(t);
      }
    }
  }
  std::string stops = {};
  for (Frame t : times) {
    std::string decls = ModifierGlyphDecls(glyph, chSet, t);
    AppendStopTimingFunction(chSet, t, decls);
    Frame relTime = (t >= windowStart) ? (t - windowStart) : 0;
    stops += "  " + FormatPercent(relTime, timing.effectiveDuration) + " { " + decls + "; }\n";
  }
  return stops;
}

// Stops for one glyph of an animated RangeSelector. The timeline is cut at every key and wherever a
// range edge crosses a glyph edge; inside each cut the factor is one rational function of time, so
// it is a stop pair eased by a fitted cubic-bezier rather than a per-frame sample.
std::string EmitRangeSelectorGlyphStops(const BundleChannelSet& chSet,
                                        const BundleTimingInfo& timing) {
  if (timing.effectiveDuration <= 0) {
    return {};
  }
  const double windowStart = static_cast<double>(timing.bundleShiftFrames);
  const double windowEnd = windowStart + static_cast<double>(timing.effectiveDuration);
  std::set<double> cuts = {windowStart, windowEnd};
  for (Frame key : chSet.keyTimes) {
    double t = static_cast<double>(key);
    if (t > windowStart && t < windowEnd) {
      cuts.insert(t);
    }
  }
  const std::vector<double> keyCuts(cuts.begin(), cuts.end());
  for (size_t k = 0; k + 1 < keyCuts.size(); ++k) {
    double t0 = keyCuts[k];
    double t1 = keyCuts[k + 1];
    double d0[kRangeGlyphEdgeCount];
    double d1[kRangeGlyphEdgeCount];
    RangeGlyphEdgeDistances(chSet, t0, d0);
    RangeGlyphEdgeDistances(chSet, t1 - (t1 - t0) * 1e-9, d1);
    for (int e = 0; e < kRangeGlyphEdgeCount; ++e) {
      if (!RangeGlyphEdgeMatters(chSet.rangeGlyph->selector->shape, e)) {
        continue;
      }
      if ((d0[e] < 0.0 && d1[e] > 0.0) || (d0[e] > 0.0 && d1[e] < 0.0)) {
        cuts.insert(t0 + (t1 - t0) * d0[e] / (d0[e] - d1[e]));
      }
    }
  }
  const std::vector<double> times(cuts.begin(), cuts.end());

  const double tolerance = RangeGlyphFactorTolerance(*chSet.rangeGlyph);
  std::vector<RangeGlyphStop> pieces = {};
  for (size_t k = 0; k + 1 < times.size(); ++k) {
    if (times[k + 1] - times[k] < 1e-6) {
      continue;
    }
    AppendRangeGlyphPiece(chSet, times[k], times[k + 1], tolerance, 0, pieces);
  }
  pieces.push_back({windowEnd, RangeGlyphFactorAt(chSet, windowEnd), {}});
  // A stop whose value equals both neighbours only repeats a flat stretch.
  std::vector<RangeGlyphStop> kept = {};
  for (size_t k = 0; k < pieces.size(); ++k) {
    bool flatInterior = k > 0 && k + 1 < pieces.size() &&
                        std::abs(pieces[k].factor - kept.back().factor) < 1e-9 &&
                        std::abs(pieces[k].factor - pieces[k + 1].factor) < 1e-9;
    if (flatInterior) {
      kept.back().easing = "linear";
      continue;
    }
    kept.push_back(pieces[k]);
  }
  pieces = std::move(kept);

  std::string stops = {};
  const double duration = static_cast<double>(timing.effectiveDuration);
  for (const auto& piece : pieces) {
    double percent = std::clamp((piece.time - windowStart) * 100.0 / duration, 0.0, 100.0);
    std::string decls = RangeGlyphDecls(*chSet.rangeGlyph, piece.factor);
    if (!piece.easing.empty()) {
      AppendCssDecl(decls, "animation-timing-function", piece.easing);
    }
    stops += "  " + CssFloatToString(static_cast<float>(percent)) + "% { " + decls + "; }\n";
  }
  return stops;
}

std::string EmitBundleKeyframeStops(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                                    const BundleTimingInfo& timing, const std::string& tagName,
                                    bool& outNeedsZeroOrigin, bool& outMovesExtent,
                                    bool* outSampled = nullptr) {
  if (chSet.rangeGlyph != nullptr) {
    if (chSet.rangeGlyph->fromModifier) {
      return EmitModifierGlyphStops(chSet, timing, outSampled);
    }
    return EmitRangeSelectorGlyphStops(chSet, timing);
  }
  std::string stops = {};
  // PAGX holds the first/last key value outside the key range, whereas CSS synthesizes missing
  // 0%/100% stops from the element's static style. Always emit both boundary stops so the browser
  // holds the key values instead of interpolating from the static style.
  // Keys outside the playback window cannot become CSS stops: a percentage past 100% is invalid,
  // and a key before the window start is unreachable. The boundary stops below already carry the
  // value the runtime shows there, interpolated toward those keys.
  const Frame windowStart = timing.bundleShiftFrames;
  const Frame windowEnd = timing.bundleShiftFrames + timing.effectiveDuration;
  std::set<Frame> stopTimes = {};
  for (Frame t : chSet.keyTimes) {
    if (t >= windowStart && t <= windowEnd) {
      stopTimes.insert(t);
    }
  }
  // A hold that shares its rule with an interpolating channel is pinned at its last held frame, so
  // the rule can keep the other channel's curve and the jump happens inside the final frame.
  for (Frame pin : chSet.holdPinTimes) {
    if (pin > windowStart && pin <= windowEnd) {
      stopTimes.insert(pin);
    }
  }
  stopTimes.insert(windowStart);
  stopTimes.insert(windowEnd);
  if (!chSet.mixedEasingTimes.empty() && windowEnd > windowStart) {
    // Two channels in this rule want different curves (say opacity eased and a translation linear).
    // A CSS stop carries one timing function for every property in the rule, so the whole window is
    // rewritten as evenly spaced linear pieces: the eased channel is sampled, the linear ones stay
    // exact. Key times inside the window remain stops, they just carry no easing of their own.
    // Each conflicting segment is subdivided on its own span. Dividing the whole window instead
    // gave a 10-frame eased move inside a 6000-frame timeline no interior stop at all, so that
    // segment played linearly while the rest of the rule was sampled evenly.
    for (Frame mixed : chSet.mixedEasingTimes) {
      auto easeIt = chSet.stopEasings.find(mixed);
      if (easeIt == chSet.stopEasings.end() ||
          easeIt->second.type != KeyframeInterpolationType::Bezier) {
        continue;
      }
      const SegmentEasing& easing = easeIt->second;
      int count = 2;
      for (int candidate = 2; candidate <= 32; candidate *= 2) {
        count = candidate;
        double worst = 0.0;
        for (int i = 1; i < 32; ++i) {
          double u = static_cast<double>(i) / 32.0;
          double x = u * candidate;
          int cell = static_cast<int>(x);
          double frac = x - cell;
          double low = CubicBezierEase(easing.p1.x, easing.p1.y, easing.p2.x, easing.p2.y,
                                       static_cast<double>(cell) / candidate);
          double high = CubicBezierEase(easing.p1.x, easing.p1.y, easing.p2.x, easing.p2.y,
                                        static_cast<double>(cell + 1) / candidate);
          double actual = CubicBezierEase(easing.p1.x, easing.p1.y, easing.p2.x, easing.p2.y, u);
          worst = std::max(worst, std::abs(actual - (low + (high - low) * frac)));
        }
        if (worst <= 0.004) {
          break;
        }
      }
      // Sample the curve across its own segment. Another channel's key inside that segment only
      // adds a stop; it does not end the curve (a linear `y` key at frame 10 used to cut the `x` Bezier
      // that runs to frame 60, leaving the rest of the move linear).
      auto endIt = chSet.easingSegmentEnds.find(mixed);
      Frame ownerEnd = endIt != chSet.easingSegmentEnds.end() ? endIt->second : windowEnd;
      Frame segmentEnd = std::min(ownerEnd, windowEnd);
      if (segmentEnd <= mixed) {
        continue;
      }
      Frame span = segmentEnd - mixed;
      for (int k = 1; k < count; ++k) {
        stopTimes.insert(mixed +
                         static_cast<Frame>(std::llround(static_cast<double>(span) * k / count)));
      }
    }
  }
  // The stops are written in time order, so one state keeps a matrix channel's angle continuous
  // across them (see FormatDecomposedMatrixCss).
  MatrixAngleState matrixAngle = {};
  for (Frame t : stopTimes) {
    // A paused mount holds one pose: the boundary a future duplicate key would introduce is a jump
    // on the original timeline, and emitting it would let a seek to that instant change the alpha.
    if (chSet.pausedFrame < 0 && chSet.alphaCh != nullptr &&
        chSet.alphaCh->valueType() == ChannelValueType::Float && t > timing.bundleShiftFrames &&
        timing.effectiveDuration > 0) {
      const auto& keys = static_cast<const TypedChannel<float>*>(chSet.alphaCh)->keyframes;
      auto first =
          std::find_if(keys.begin(), keys.end(), [t](const auto& key) { return key.time == t; });
      if (first != keys.end()) {
        auto last = first;
        while (last != keys.end() && last->time == t) {
          ++last;
        }
        if (last - first > 1 && !FloatNearlyZero(first->value - (last - 1)->value)) {
          // PAGX uses the first duplicate as the value approached from the left and the last
          // duplicate at t. CSS merges equal-offset stops, so insert one just before t: preserve
          // the preceding ramp, then make the tiny final interval a discrete jump.
          auto previousTime = *std::prev(stopTimes.find(t));
          double delta = std::min(0.01, static_cast<double>(t - previousTime) * 0.25);
          double percent = (static_cast<double>(t - timing.bundleShiftFrames) - delta) * 100.0 /
                           static_cast<double>(timing.effectiveDuration);
          std::ostringstream offset;
          offset << std::fixed << std::setprecision(8) << percent << '%';
          float beforeJump = first->value;
          MatrixAngleState angleBefore = matrixAngle;
          auto beforeDecls = EvaluateKeyframeCssDecls(
              bundle, chSet, tagName, t, outNeedsZeroOrigin, outMovesExtent, &beforeJump, &matrixAngle);
          matrixAngle = angleBefore;
          AppendCssDecl(beforeDecls, "animation-timing-function", "steps(1, end)");
          stops += "  " + offset.str() + " { " + beforeDecls + "; }\n";
        }
      }
    }
    std::string decls = EvaluateKeyframeCssDecls(bundle, chSet, tagName, t, outNeedsZeroOrigin,
                                                 outMovesExtent, nullptr, &matrixAngle);
    Frame relTime = (t >= timing.bundleShiftFrames) ? (t - timing.bundleShiftFrames) : 0;
    stops += "  " + FormatPercent(relTime, timing.effectiveDuration) + " { " + decls + "; }\n";
  }
  return stops;
}

struct BundleElement {
  std::string id = {};
  std::string tagName = {};
};

bool IsHtmlSpace(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

// Reverses HTMLBuilder::EscapeAttr for the five entities it emits. The index has to be keyed by the
// id the document holds: an authored `a&b` reaches the markup as `a&amp;b`, and looking that up
// verbatim finds nothing, so the animation silently detaches from its element.
std::string UnescapeAttr(const std::string& escaped) {
  std::string out = {};
  out.reserve(escaped.size());
  for (size_t i = 0; i < escaped.size(); ++i) {
    if (escaped[i] != '&') {
      out += escaped[i];
      continue;
    }
    if (escaped.compare(i, 5, "&amp;") == 0) {
      out += '&';
      i += 4;
    } else if (escaped.compare(i, 6, "&quot;") == 0) {
      out += '"';
      i += 5;
    } else if (escaped.compare(i, 5, "&#39;") == 0) {
      out += '\'';
      i += 4;
    } else if (escaped.compare(i, 4, "&lt;") == 0) {
      out += '<';
      i += 3;
    } else if (escaped.compare(i, 4, "&gt;") == 0) {
      out += '>';
      i += 3;
    } else {
      out += escaped[i];
    }
  }
  return out;
}

// Reads the id attribute of the opening tag spanning [`tagStart`, `tagEnd`), starting the attribute
// search at `nameEnd` so the tag name itself is never matched.
std::string ReadTagId(const std::string& html, size_t tagStart, size_t tagEnd, size_t nameEnd) {
  size_t searchFrom = nameEnd;
  while (searchFrom < tagEnd) {
    auto idPos = html.find("id=\"", searchFrom);
    if (idPos == std::string::npos || idPos >= tagEnd) {
      return {};
    }
    // A standalone attribute is preceded by whitespace; `data-id="..."` and text content are not.
    if (idPos > tagStart && IsHtmlSpace(html[idPos - 1])) {
      auto idEnd = html.find('"', idPos + 4);
      if (idEnd != std::string::npos && idEnd < tagEnd) {
        return UnescapeAttr(html.substr(idPos + 4, idEnd - idPos - 4));
      }
      return {};
    }
    searchFrom = idPos + 4;
  }
  return {};
}

// Every id emitted into the body, resolved once: its tag name and the byte range of its opening tag.
// Looking an id up with a fresh scan of the whole body costs O(targets x bodyLength) on documents
// with many animated elements, and matching raw text mistakes a literal `id="..."` in content for an
// element, so the scan walks tags instead.
struct BodyTagIndex {
  std::unordered_map<std::string, std::string> nameById = {};
  std::unordered_map<std::string, std::pair<size_t, size_t>> rangeById = {};
};

BodyTagIndex BuildTagIndex(const std::string& html) {
  BodyTagIndex index = {};
  size_t pos = 0;
  while ((pos = html.find('<', pos)) != std::string::npos) {
    auto tagEnd = html.find('>', pos);
    if (tagEnd == std::string::npos) {
      break;
    }
    // Closing tags, comments and declarations carry no attributes.
    if (pos + 1 >= html.size() || html[pos + 1] == '/' || html[pos + 1] == '!' ||
        html[pos + 1] == '?') {
      pos = tagEnd + 1;
      continue;
    }
    size_t nameStart = pos + 1;
    size_t nameEnd = nameStart;
    while (nameEnd < tagEnd && !IsHtmlSpace(html[nameEnd]) && html[nameEnd] != '/' &&
           html[nameEnd] != '>') {
      nameEnd++;
    }
    std::string tagName = html.substr(nameStart, nameEnd - nameStart);
    for (char& c : tagName) {
      if (c >= 'A' && c <= 'Z') {
        c = static_cast<char>(c - 'A' + 'a');
      }
    }
    std::string id = ReadTagId(html, pos, tagEnd, nameEnd);
    if (!id.empty()) {
      index.nameById.emplace(id, std::move(tagName));
      index.rangeById.emplace(id, std::make_pair(pos, tagEnd));
    }
    pos = tagEnd + 1;
  }
  return index;
}

// Lists every tag rendering the bundle's target: the base id plus the "<base>__N" copies that
// HTMLWriterContext::claimAnimatedDomId hands out when one node renders into several tags.
std::vector<BundleElement> FindBundleElements(
    const std::unordered_map<std::string, std::string>& tagIndex, const std::string& domId) {
  std::vector<BundleElement> elements = {};
  for (size_t copyIndex = 0;; ++copyIndex) {
    BundleElement element = {};
    element.id = copyIndex == 0 ? domId : domId + "__" + std::to_string(copyIndex);
    auto it = tagIndex.find(element.id);
    if (it == tagIndex.end()) {
      break;
    }
    element.tagName = it->second;
    elements.push_back(std::move(element));
  }
  return elements;
}

// Resolves the tags a bundle must be woven into. A node can render into several tags (Repeater
// copies, a Fill shared by a box and a span), and one tag can be shared by several animated nodes
// (a shape, its Fill, its Stroke and its TrimPath), so resolve through the ids recorded for the
// node when a claim was made: searching only for its own base id would miss the tag that a sibling
// candidate claimed. Layers, layer filters and mask paths keep their own id instead.
// Animated tags grouped by the node they render, so a bundle does not have to scan every tag.
using AnimatedTagIndex =
    std::unordered_map<const Node*, std::vector<std::pair<size_t, std::string>>>;

AnimatedTagIndex BuildAnimatedTagIndex(const HTMLWriterContext& ctx) {
  AnimatedTagIndex index = {};
  for (const auto& tag : ctx.animation.tags) {
    index[tag.node].push_back({tag.scope, tag.id});
  }
  return index;
}

std::vector<BundleElement> FindBundleElementsForNode(
    const std::unordered_map<std::string, std::string>& tagIndex,
    const AnimatedTagIndex& tagIndexByNode, const DomTargetBundle& bundle, size_t scope,
    const std::map<std::pair<const Path*, size_t>, std::string>& maskPathIds) {
  std::vector<BundleElement> elements = {};
  std::set<std::string> addedIds = {};
  if (bundle.maskPath != nullptr) {
    // A mask source renders once per mount inside the masked element's inline <mask>, and its id
    // carries the mount scope, so only the id the writer recorded for this exact mount is a match.
    auto idIt = maskPathIds.find({bundle.maskPath, scope});
    if (idIt == maskPathIds.end()) {
      return {};
    }
    auto nameIt = tagIndex.find(idIt->second);
    if (nameIt == tagIndex.end()) {
      return {};
    }
    elements.push_back({idIt->second, nameIt->second});
    return elements;
  }
  if (bundle.composedGlyph) {
    if (scope == bundle.glyphScope) {
      return FindBundleElements(tagIndex, bundle.domId);
    }
    return {};
  }
  if (bundle.repeaterIndex >= 0) {
    // A copy bundle names exactly one copy, and copy ids are unique in the document (they carry the
    // mount scope). Matching by node and scope would return every copy of the repeater at once, and
    // inside a Composition the copies are not registered under that key at all.
    return FindBundleElements(tagIndex, bundle.domId);
  }
  auto it = tagIndexByNode.find(bundle.primaryHost);
  if (it != tagIndexByNode.end()) {
    for (const auto& entry : it->second) {
      if (entry.first != scope || !addedIds.insert(entry.second).second) {
        continue;
      }
      auto nameIt = tagIndex.find(entry.second);
      if (nameIt != tagIndex.end()) {
        elements.push_back({entry.second, nameIt->second});
      }
    }
  }
  if (elements.empty() && scope == 0) {
    return FindBundleElements(tagIndex, bundle.domId);
  }
  return elements;
}

}  // namespace

HTMLAnimationSession::HTMLAnimationSession(PAGXDocument& doc, HTMLWriterContext& ctx, bool enabled)
    : _doc(doc), _ctx(ctx) {
  if (!enabled) {
    return;
  }
  auto index = BuildDocumentIndex(doc);
  if (index.animations.empty()) {
    return;
  }
  _active = true;
  _ctx.animationsActive = true;

  _solidToPainter = std::move(index.solidToPainter);
  _filterToLayer = std::move(index.filterToLayer);
  _maskPathToLayer = std::move(index.maskPathToLayer);
  _timelineOffsets = std::move(index.timelineOffsets);

  ResolveAnimationTargets(index.animations);
}

// Resolves every animated object target to the DOM id its tag will carry. Layer and Group targets
// may need an id assigned; a Path used by a mask registers as coverage-mask geometry instead.
// Collects the shapes a RoundCorner rounds: every shape declared before it in the same element list.
// A nested Group opens its own scope, so the scan only looks at direct children.
bool CollectShapesBeforeRoundCorner(const std::vector<Element*>& elements,
                                    const RoundCorner* target,
                                    std::vector<const Element*>& shapes) {
  for (auto* element : elements) {
    if (element == target) {
      return true;
    }
    if (element == nullptr) {
      continue;
    }
    auto type = element->nodeType();
    if (type == NodeType::Rectangle || type == NodeType::Ellipse || type == NodeType::Path ||
        type == NodeType::Polystar) {
      shapes.push_back(element);
    }
  }
  return false;
}

bool FindRoundCornerShapesInElements(const std::vector<Element*>& elements,
                                     const RoundCorner* target, std::vector<const Element*>& shapes,
                                     int depth) {
  // Same ceiling the writers use, so a pathological group tree cannot recurse without bound.
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return false;
  }
  for (auto* element : elements) {
    if (element == nullptr || element->nodeType() != NodeType::Group) {
      continue;
    }
    auto* group = static_cast<const Group*>(element);
    // Collect into a scratch list: a container that does not own the modifier must not contribute
    // its shapes to the result.
    std::vector<const Element*> groupShapes = {};
    if (CollectShapesBeforeRoundCorner(group->elements, target, groupShapes)) {
      shapes.insert(shapes.end(), groupShapes.begin(), groupShapes.end());
      return true;
    }
    if (FindRoundCornerShapesInElements(group->elements, target, shapes, depth + 1)) {
      return true;
    }
  }
  return false;
}

bool FindRoundCornerShapes(const std::vector<Layer*>& layers, const RoundCorner* target,
                           std::vector<const Element*>& shapes) {
  for (auto* layer : layers) {
    if (layer == nullptr) {
      continue;
    }
    std::vector<const Element*> layerShapes = {};
    if (CollectShapesBeforeRoundCorner(layer->contents, target, layerShapes)) {
      shapes.insert(shapes.end(), layerShapes.begin(), layerShapes.end());
      return true;
    }
    if (FindRoundCornerShapesInElements(layer->contents, target, shapes, 1)) {
      return true;
    }
    if (layer->composition != nullptr &&
        FindRoundCornerShapes(layer->composition->layers, target, shapes)) {
      return true;
    }
    if (FindRoundCornerShapes(layer->children, target, shapes)) {
      return true;
    }
  }
  return false;
}

std::string HTMLAnimationSession::ensureNodeId(const Node* node, const char* prefix) {
  if (node == nullptr) {
    return {};
  }
  if (!node->id.empty()) {
    return node->id;
  }
  // The session writes the id and restores it on destruction, so it needs the mutable node the
  // document owns; the index only ever hands out const pointers to those same objects.
  auto* mutableNode = const_cast<Node*>(node);
  _restoredNodeIds.emplace_back(mutableNode, mutableNode->id);
  mutableNode->id = GenerateUnusedNodeId(_doc, _ctx, prefix);
  return mutableNode->id;
}

void HTMLAnimationSession::ResolveAnimationTargets(
    const std::vector<const Animation*>& animations) {
  for (auto* anim : animations) {
    for (auto* obj : anim->objects) {
      if (obj == nullptr || obj->channels.empty()) {
        continue;
      }
      Node* targetNode = ResolveTargetNode(_doc, obj->target);
      if (targetNode == nullptr) {
        continue;
      }
      for (auto* ch : obj->channels) {
        // A layer that fades its children one by one cannot share one opacity for the draws of a
        // single paint: the overlap would lose the extra opacity the second paint adds. Only a
        // channel that actually binds as `opacity` reaches the paints, though: registering an
        // unbound one would drop the layer's authored alpha instead of animating it.
        if (ch != nullptr && ch->valueType() == ChannelValueType::Float &&
            LookupChannelRole(targetNode->nodeType(), ch->name) == TargetChannelRole::Opacity) {
          _ctx.animation.alphaAnimatedNodes.insert(targetNode);
          break;
        }
      }
      auto nType = targetNode->nodeType();
      if (nType == NodeType::InnerShadowFilter || nType == NodeType::BlendFilter) {
        for (auto* ch : obj->channels) {
          if (ch != nullptr &&
              LookupChannelRole(nType, ch->name) == TargetChannelRole::FilterFloodColor) {
            // The filter def is written while the body is emitted, so decide the id here, before it;
            // the def emitter picks it up from this map.
            std::string floodId = GenerateUnusedNodeId(_doc, _ctx, "flood");
            _ctx.animation.filterFloodIds[targetNode] = floodId;
            _ctx.animation.elementIds[targetNode] = floodId;
          }
        }
      }
      if (nType == NodeType::Layer) {
        auto* layer = static_cast<Layer*>(targetNode);
        _ctx.animation.elementIds[layer] = ensureNodeId(layer, "animL");
        for (auto* ch : obj->channels) {
          if (ch == nullptr) {
            continue;
          }
          auto role = LookupChannelRole(nType, ch->name);
          // A pose channel makes the frame emit a full transform list that also carries the
          // authored x/y, so the tag drops its left/top. A pure x/y or matrix animation keeps the
          // previous split (left/top plus a delta translate), so those roles are excluded.
          if (role == TargetChannelRole::Rotation || role == TargetChannelRole::ScaleX ||
              role == TargetChannelRole::ScaleY || role == TargetChannelRole::LayerSkewX ||
              role == TargetChannelRole::LayerSkewY || role == TargetChannelRole::AnchorX ||
              role == TargetChannelRole::AnchorY || role == TargetChannelRole::AnchorZ ||
              role == TargetChannelRole::LayerRotationX ||
              role == TargetChannelRole::LayerRotationY || role == TargetChannelRole::LayerZ ||
              role == TargetChannelRole::LayerPerspective ||
              role == TargetChannelRole::LayerMatrix3D) {
            _ctx.animation.poseDrivenLayers.insert(layer);
          }
          if (role == TargetChannelRole::LayerMatrix) {
            // The runtime lets a matrix channel own the translation, so the tag must not carry the
            // layer's x/y as well; see LayerPositionForCSS.
            _ctx.animation.matrixDrivenLayers.insert(layer);
          }
          if (role == TargetChannelRole::LayerVisibility &&
              ch->valueType() == ChannelValueType::Bool) {
            _ctx.animation.visibleLayers.insert(layer);
          }
          if (role == TargetChannelRole::Opacity && !layer->groupOpacity) {
            // The authored `groupOpacity` is left alone: flipping it to true turned per-child alpha
            // into one layer-wide opacity, which composites overlapping children differently from
            // the runtime (0.5 over 0.5 instead of 0.75 in the overlap). The alpha animation is
            // written to the layer's own box either way; distributing it to the paint hosts is the
            // follow-up this flag records.
            _ctx.animation.groupedAlphaLayers.insert(layer);
          }
        }
      } else if (nType == NodeType::RangeSelector) {
        auto* selector = static_cast<RangeSelector*>(targetNode);
        bool bound = false;
        bool exact = true;
        for (auto* ch : obj->channels) {
          if (ch == nullptr) {
            continue;
          }
          auto role = LookupChannelRole(nType, ch->name);
          if (role == TargetChannelRole::RangeSelectorStart ||
              role == TargetChannelRole::RangeSelectorEnd ||
              role == TargetChannelRole::RangeSelectorOffset ||
              role == TargetChannelRole::RangeEaseIn || role == TargetChannelRole::RangeEaseOut ||
              role == TargetChannelRole::RangeWeight) {
            bound = true;
            exact = exact && IsLinearOrHoldFloatChannel(ch);
          }
        }
        // Eased keys would compose the bezier with the rational factor curve, which one fitted
        // easing per piece cannot reproduce; such a selector keeps its static pose.
        if (bound && exact) {
          _ctx.animation.animatedRangeSelectors.insert(selector);
          ensureNodeId(selector, "animRS");
        }
      } else if (nType == NodeType::Repeater) {
        auto* repeater = static_cast<Repeater*>(targetNode);
        for (auto* ch : obj->channels) {
          if (ch == nullptr) {
            continue;
          }
          auto repeaterRole = LookupChannelRole(nType, ch->name);
          // Every repeater channel is fanned out per copy, so any bound one makes the node animated.
          if (IsRepeaterRole(repeaterRole)) {
            // The repeater itself renders nothing: its copies do. Record the node so writeRepeater
            // hands every copy an id, and keep the base id stable across mounts.
            _ctx.animation.animatedRepeaters.insert(repeater);
            ensureNodeId(repeater, "animRep");
            if (repeaterRole == TargetChannelRole::RepeaterCopies &&
                ch->valueType() == ChannelValueType::Float) {
              float maxCopies = std::isfinite(repeater->copies) ? repeater->copies : 0.0f;
              const auto& copiesKeys = static_cast<const TypedChannel<float>*>(ch)->keyframes;
              for (const auto& key : copiesKeys) {
                if (std::isfinite(key.value)) {
                  maxCopies = std::max(maxCopies, key.value);
                }
              }
              // A Bezier easing may overshoot past both endpoints, so the peak copy count can sit
              // inside a segment: sample the curve instead of trusting only the keys, or the DOM
              // runs out of copies mid-playback.
              constexpr int kCopiesSamples = 32;
              for (size_t k = 0; k + 1 < copiesKeys.size(); ++k) {
                if (copiesKeys[k].interpolation != KeyframeInterpolationType::Bezier) {
                  continue;
                }
                // Same rule as the stop emitter: a segment reads its own two keys' handles. The
                // borrowed-fallback this used to copy was removed, and duplicating it here
                // would bound the copies with a different curve than the one that plays.
                Point out = copiesKeys[k].bezierOut;
                Point in = copiesKeys[k + 1].bezierIn;
                if (FloatNearlyZero(out.x) && FloatNearlyZero(out.y) && FloatNearlyZero(in.x) &&
                    FloatNearlyZero(in.y)) {
                  continue;
                }
                float v0 = copiesKeys[k].value;
                float v1 = copiesKeys[k + 1].value;
                for (int sample = 1; sample < kCopiesSamples; ++sample) {
                  double u = static_cast<double>(sample) / kCopiesSamples;
                  double eased = CubicBezierEase(out.x, out.y, in.x, in.y, u);
                  auto sampled = static_cast<float>(v0 + (v1 - v0) * eased);
                  if (std::isfinite(sampled)) {
                    maxCopies = std::max(maxCopies, sampled);
                  }
                }
              }
              int emitted = static_cast<int>(std::ceil(std::max(maxCopies, 0.0f)));
              auto& slot = _ctx.animation.repeaterMaxCopies[repeater];
              slot = std::max(slot, emitted);
            }
          }
        }
      } else if (nType == NodeType::TextModifier) {
        for (auto* channel : obj->channels) {
          if (channel != nullptr &&
              LookupChannelRole(nType, channel->name) != TargetChannelRole::Unknown) {
            auto* modifier = static_cast<TextModifier*>(targetNode);
            if (!modifier->id.empty()) {
              _ctx.animation.animatedModifiers.insert(modifier);
            }
            break;
          }
        }
      } else if (nType == NodeType::InnerShadowStyle) {
        for (auto* channel : obj->channels) {
          if (channel != nullptr &&
              LookupChannelRole(nType, channel->name) == TargetChannelRole::FilterFloodColor) {
            std::string floodId = GenerateUnusedNodeId(_doc, _ctx, "flood");
            _ctx.animation.filterFloodIds[targetNode] = floodId;
            _ctx.animation.elementIds[targetNode] = floodId;
          }
        }
      } else if (nType == NodeType::DropShadowStyle) {
        for (auto* channel : obj->channels) {
          auto role = channel != nullptr ? LookupChannelRole(nType, channel->name)
                                         : TargetChannelRole::Unknown;
          if (role == TargetChannelRole::ShadowOffsetX ||
              role == TargetChannelRole::ShadowOffsetY || role == TargetChannelRole::ShadowColor ||
              role == TargetChannelRole::ShadowSpread) {
            std::string id = GenerateUnusedNodeId(_doc, _ctx, "shadow");
            _ctx.animation.shadowStyleIds[targetNode] = id;
            _ctx.animation.elementIds[targetNode] = id;
            break;
          }
        }
      } else if (nType == NodeType::ColorStop) {
        for (auto* channel : obj->channels) {
          if (channel != nullptr &&
              LookupChannelRole(nType, channel->name) == TargetChannelRole::StopColor) {
            std::string id = GenerateUnusedNodeId(_doc, _ctx, "stopAnim");
            _ctx.animation.colorStopIds[targetNode] = id;
            _ctx.animation.elementIds[targetNode] = id;
          }
        }
      } else if (nType == NodeType::LinearGradient || nType == NodeType::RadialGradient ||
                 nType == NodeType::ConicGradient || nType == NodeType::DiamondGradient) {
        bool hasGradientChannel = false;
        for (auto* channel : obj->channels) {
          auto role = channel != nullptr ? LookupChannelRole(nType, channel->name)
                                         : TargetChannelRole::Unknown;
          if (role != TargetChannelRole::Unknown) {
            hasGradientChannel = true;
            break;
          }
        }
        if (hasGradientChannel) {
          // The gradient element is written while the body is emitted, so the id has to exist by
          // then; the def emitter picks it up from this map.
          std::string id = GenerateUnusedNodeId(_doc, _ctx, "gradAnim");
          _ctx.animation.gradientIds[targetNode] = id;
          _ctx.animation.elementIds[targetNode] = id;
        }
      } else if (nType == NodeType::Rectangle || nType == NodeType::Ellipse ||
                 nType == NodeType::Polystar) {
        bool hasGeometryChannel = false;
        for (auto* channel : obj->channels) {
          if (channel != nullptr &&
              LookupChannelRole(nType, channel->name) != TargetChannelRole::Unknown) {
            hasGeometryChannel = true;
            break;
          }
        }
        if (hasGeometryChannel) {
          if (_ctx.animation.elementIds.find(targetNode) == _ctx.animation.elementIds.end()) {
            _ctx.animation.elementIds[targetNode] =
                TargetDomId(targetNode, obj->target, _doc, _ctx, "animGeo");
          }
        }
      } else if (nType == NodeType::TrimPath) {
        auto* trim = static_cast<const TrimPath*>(targetNode);
        // The host is claimed for exactly the channels the binder accepts, so a trim that binds can
        // never end up without a DOM target. An animated `offset` only needs a separate trim: the
        // authored start/end become the dash window it shifts.
        if (trim->type == TrimType::Separate) {
          for (auto* channel : obj->channels) {
            auto role = channel != nullptr ? LookupChannelRole(nType, channel->name)
                                           : TargetChannelRole::Unknown;
            const bool binds =
                role == TargetChannelRole::TrimOffset ||
                (role == TargetChannelRole::TrimStart && trim->offset == 0.0f) ||
                (role == TargetChannelRole::TrimEnd && trim->start == 0.0f && trim->offset == 0.0f);
            if (!binds) {
              continue;
            }
            _ctx.animation.elementIds[trim] =
                TargetDomId(trim, obj->target, _doc, _ctx, "animTrim");
            break;
          }
        }
      } else if (nType == NodeType::RoundCorner) {
        auto* roundCorner = static_cast<RoundCorner*>(targetNode);
        std::vector<const Element*> shapes = {};
        if (FindRoundCornerShapes(_doc.layers, roundCorner, shapes) && shapes.size() == 1) {
          // The rounded geometry has to be emitted as an inline <path> the keyframes can rewrite,
          // so it claims an id like an animated geometry node.
          const Element* shape = shapes.front();

          _ctx.animation.roundCornerShapes[roundCorner] = shape;
          // The modifier renders no tag of its own: it rewrites the shape's tag, so both have to
          // carry one id. The modifier's own id names the tag when it has one, otherwise the id the
          // shape already claimed (its own, or one generated for its geometry) stays. Deciding here
          // and never in the geometry branch keeps the object order from picking a different tag.
          std::string id = roundCorner->id;
          if (id.empty()) {
            auto shapeId = _ctx.animation.elementIds.find(shape);
            if (shapeId != _ctx.animation.elementIds.end()) {
              id = shapeId->second;
            } else {
              id = !shape->id.empty() ? shape->id : GenerateUnusedNodeId(_doc, _ctx, "animGeo");
            }
          }
          _ctx.animation.elementIds[shape] = id;
          _ctx.animation.elementIds[roundCorner] = id;
        }
      } else if (nType == NodeType::Group || nType == NodeType::TextBox) {
        auto* group = static_cast<Group*>(targetNode);
        _ctx.animation.elementIds[group] = TargetDomId(group, obj->target, _doc, _ctx, "animG");
      } else if (nType == NodeType::SolidColor) {
        auto* solid = static_cast<const SolidColor*>(targetNode);
        auto it = _solidToPainter.find(solid);
        if (it != _solidToPainter.end() && it->second != nullptr) {
          _ctx.animation.elementIds[it->second] =
              TargetDomId(solid, obj->target, _doc, _ctx, "animC");
        }
      } else if (nType == NodeType::Fill || nType == NodeType::Stroke) {
        _ctx.animation.elementIds[targetNode] =
            TargetDomId(targetNode, obj->target, _doc, _ctx, "animP");
      } else if (nType == NodeType::BlurFilter || nType == NodeType::DropShadowFilter) {
        auto* filter = static_cast<const LayerFilter*>(targetNode);
        auto it = _filterToLayer.find(filter);
        if (it != _filterToLayer.end() && it->second != nullptr) {
          ensureNodeId(it->second, "animF");
        }
      } else if (nType == NodeType::Text) {
        auto* text = static_cast<Text*>(targetNode);
        // A Text renders as a span that can carry font-size / letter-spacing keyframes. The id is
        // not restored afterwards: it only has to be unique within this export.
        _ctx.animation.elementIds[text] = TargetDomId(text, obj->target, _doc, _ctx, "animT");
        for (const auto* channel : obj->channels) {
          if (channel != nullptr &&
              (channel->name == "fontSize" || channel->name == "letterSpacing")) {
            _ctx.animation.layoutAnimatedTexts.insert(text);
          }
        }
      } else if (nType == NodeType::Path) {
        auto* pathNode = static_cast<const Path*>(targetNode);
        auto maskIt = _maskPathToLayer.find(pathNode);
        if (maskIt != _maskPathToLayer.end() && maskIt->second != nullptr) {
          auto* hostLayer = maskIt->second;
          if (!MaskPathHasOwnTag(hostLayer)) {
            // A contour mask is a clip outline: the animated geometry lands on the masked element's
            // own `clip-path`, so that element carries the id its bundle is keyed by.
            _ctx.animation.elementIds.emplace(hostLayer, ensureNodeId(hostLayer, "animM"));
          } else {
            // The mask geometry animates on its own tag inside the inline <mask>, so that tag
            // carries the id, not the masked layer. The id is generated rather than authored: it
            // reaches the CSS text, where an authored id could break the rule or close the <style>
            // element, and it has to survive the escaping an id attribute applies.
            _ctx.animation.elementIds[pathNode] = GenerateUnusedNodeId(_doc, _ctx, "maskPath");
            // Coverage masks keep their paint, so they are emitted as an inline <mask> whose
            // geometry is animated instead of being reduced to a clip polygon.
            _ctx.animation.maskPaths.insert(pathNode);
            _ctx.animation.animatedMaskHosts.insert(hostLayer);
          }
        } else {
          _ctx.animation.elementIds[pathNode] =
              TargetDomId(pathNode, obj->target, _doc, _ctx, "animPath");
        }
      }
    }
  }
}

HTMLAnimationSession::~HTMLAnimationSession() {
  for (auto& kv : _restoredNodeIds) {
    kv.first->id = kv.second;
  }

  // The whole animation state belongs to this session; dropping it as one unit cannot leave a
  // half-cleared scope or registry behind for the next export.
  _ctx.animation.Reset();
}

std::vector<HTMLAnimationSession::AnimationMount> HTMLAnimationSession::CollectAnimationMounts()
    const {
  std::vector<AnimationMount> mounts = {};
  for (auto* node : _doc.animations) {
    if (node == nullptr || node->nodeType() != NodeType::Animation) {
      continue;
    }
    auto* anim = static_cast<const Animation*>(node);
    int64_t offset = 0;
    auto it = _timelineOffsets.find(anim->id);
    if (it != _timelineOffsets.end()) {
      offset = it->second;
    }
    mounts.push_back({anim, 0, offset, true});
  }
  // Each Composition slot creates a distinct timeline. Preserve its scope, offset and play state
  // instead of collapsing mounts by Animation id: siblings can share the same source Composition.
  for (const auto& instance : _ctx.animation.instances) {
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
        _ctx.animation.objectOwner.emplace(obj, mount.animation);
      }
    }
  }
  return mounts;
}

std::string HTMLAnimationSession::emitKeyframesAndWeave(std::string& bodyHtml) {
  if (!_active) {
    return {};
  }

  std::string keyframesCss;
  int animCounter = 0;

  ElementEdits edits;

  const auto mounts = CollectAnimationMounts();

  // All indexes are built once: resolving every animated tag per bundle would otherwise rescan the
  // whole body for each target.
  const auto tagIndex = BuildTagIndex(bodyHtml);
  const auto tagIndexByNode = BuildAnimatedTagIndex(_ctx);
  std::map<std::pair<const Text*, size_t>, std::pair<const Animation*, Frame>> mixedMounts;

  // Mounts that share a timeline (duration, frame rate, loop mode, offset, scope and play state) are
  // grouped before bundling. Two separate animations driving one element each produced their own
  // rule, and two rules that both write `transform` do not compose: CSS keeps the last one, so a
  // slide and a spin authored as two animations lost the slide entirely. Merging the object lists
  // lets the bundle see every channel of that element at once and emit one transform list.
  struct MountGroup {
    const Animation* animation = nullptr;
    size_t scope = 0;
    int64_t offset = 0;
    bool playing = true;
    std::vector<AnimationObject*> objects = {};
    std::unordered_set<const AnimationObject*> seen = {};
    // Index of the last authored mount that joined this group. Rules have to be emitted in this
    // order: a group created early can still own the later writer, and CSS applies the claim of the
    // last `animation` in the list (mounts of 60, 120 and 60 frames can interleave).
    size_t lastMountIndex = 0;
  };
  std::vector<MountGroup> groups = {};
  std::map<std::tuple<int64_t, float, int, size_t, int64_t, bool>, size_t> groupIndex = {};
  size_t mountIndex = 0;
  int64_t unmergeableSerial = 0;
  for (const auto& mount : mounts) {
    size_t thisMountIndex = mountIndex++;
    const auto* anim = mount.animation;
    if (anim->duration <= 0 || anim->frameRate <= 0.0f || anim->objects.empty()) {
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
    auto key = std::make_tuple(mergeKey, anim->frameRate, static_cast<int>(anim->loop), mount.scope,
                               mount.offset, mount.playing);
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
  std::stable_sort(groups.begin(), groups.end(), [](const MountGroup& a, const MountGroup& b) {
    return a.lastMountIndex < b.lastMountIndex;
  });

  for (const auto& mount : groups) {
    const auto* anim = mount.animation;
    auto bundles = GroupObjectsIntoDomBundles(_doc, anim, _ctx, _solidToPainter, _filterToLayer,
                                              _maskPathToLayer, mount.scope, &mount.objects);
    MergeBundlesByDomId(bundles);
    for (auto& bundle : bundles) {
      if (bundle.primaryHost == nullptr || bundle.primaryHost->nodeType() != NodeType::Layer) {
        continue;
      }
      const auto* hostLayerNode = static_cast<const Layer*>(bundle.primaryHost);
      bundle.primaryHostPlacedByFlex = _ctx.animation.flexItems.count(hostLayerNode) > 0;
      bundle.primaryHostPositionZeroed = _ctx.animation.poseDrivenLayers.count(hostLayerNode) > 0 ||
                                         _ctx.animation.matrixDrivenLayers.count(hostLayerNode) > 0;
    }
    // Identical stops share one rule, even across bundles: a per-glyph fan-out where every glyph
    // ends up with the same keyframes (a uniform modifier colour, say) must not emit N copies.
    std::vector<std::pair<std::string, std::string>> emittedRules = {};
    std::unordered_map<std::string, int> dashOffsetSources = {};
    std::set<std::string> emittedRepeaterScale = {};
    std::unordered_map<const Text*, MixedLayoutCache> mixedLayouts;
    for (const auto& bundle : bundles) {
      auto elements = FindBundleElementsForNode(tagIndex.nameById, tagIndexByNode, bundle,
                                                mount.scope, _ctx.animation.maskPathIds);
      if (elements.empty()) {
        continue;
      }
      // A paused mount still has to publish the pose it holds: omitting the rule fell back to the
      // authored static value, which differs from the paused frame whenever the first key does
      //. Every rule below collapses onto that frame.
      const bool pausedMount = !mount.playing;
      BundleChannelSet chSet =
          CollectBundleChannels(_doc, bundle, _solidToPainter, _maskPathToLayer, anim->duration,
                                _ctx.animation.objectOwner);
      if (bundle.rangeGlyphIndex >= 0) {
        chSet.rangeGlyph = &_ctx.animation.rangeSelectorGlyphs[bundle.rangeGlyphIndex];
      }
      if (chSet.roundCornerTarget != nullptr) {
        auto shapeIt = _ctx.animation.roundCornerShapes.find(chSet.roundCornerTarget);
        if (shapeIt != _ctx.animation.roundCornerShapes.end()) {
          // Record the rounded box either way: the CSS route needs its size, the `d` route needs
          // its geometry.
          chSet.roundCornerShape = shapeIt->second;
        }
      }
      // Every route that rebuilds `d` needs the matrix a flattened Group baked into the static path:
      // the modifier's shape, a Polystar outline, or a Path whose own points move.
      const Element* rebuiltShape = chSet.roundCornerShape;
      if (rebuiltShape == nullptr && bundle.primaryHost != nullptr &&
          bundle.primaryHost->nodeType() == NodeType::Polystar) {
        rebuiltShape = static_cast<const Element*>(bundle.primaryHost);
      }
      if (rebuiltShape == nullptr && chSet.pointPath != nullptr) {
        rebuiltShape = chSet.pointPath;
      }
      auto matrixIt = rebuiltShape != nullptr ? _ctx.animation.bakedShapeMatrices.find(rebuiltShape)
                                              : _ctx.animation.bakedShapeMatrices.end();
      if (matrixIt != _ctx.animation.bakedShapeMatrices.end()) {
        chSet.hasShapeMatrix = true;
        chSet.shapeMatrix = matrixIt->second;
      }
      if (chSet.keyTimes.empty()) {
        continue;
      }
      BundleTimingInfo timing = ComputeBundleTiming(anim, mount.offset, chSet);
      if (pausedMount) {
        // Layout and every keyed output must evaluate the same held frame.

        chSet.pausedFrame = PausedPoseFrame(timing);
      }
      const MixedLayoutCache* mixedLayout = nullptr;
      if (bundle.composedGlyph && timing.effectiveDuration > 0) {
        const auto* owner = chSet.rangeGlyph->ownerText;
        auto key = std::make_pair(owner, mount.scope);
        auto identity = std::make_pair(anim, mount.offset);
        auto previous = mixedMounts.find(key);
        if (previous != mixedMounts.end() && previous->second != identity) {
          _ctx.animationError = "Mixed text channels must share one animation mount: " + owner->id;
          return {};
        }
        mixedMounts[key] = identity;
        auto found = mixedLayouts.find(owner);
        if (found == mixedLayouts.end()) {
          MixedLayoutCache layout;
          if (!BuildMixedLayoutFrames(_doc, chSet, timing, layout, _ctx, _ctx.animationError)) {
            return {};
          }
          found = mixedLayouts.emplace(owner, std::move(layout)).first;
        } else if (found->second.fontSizeChannel != chSet.fontSizeCh ||
                   found->second.spacingChannel != chSet.letterSpacingCh) {
          _ctx.animationError =
              "Mixed text animation has conflicting layout channels: " + owner->id;
          return {};
        }
        mixedLayout = &found->second;
        chSet.crossGroupConflict = false;
        chSet.steppedConflict = false;
      }

      if (bundle.maskPath != nullptr) {
        // A mask source renders inside the masked element's inline <mask>: its geometry animates on
        // its own tag, with the same inline declaration every other target uses. A coverage mask
        // must never be rewritten as a clip polygon, which would drop its paint.
        const Frame windowStart = timing.bundleShiftFrames;
        const Frame windowEnd = windowStart + timing.effectiveDuration;
        std::set<Frame> stopTimes = {};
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
        std::string stops = {};
        for (Frame t : stopTimes) {
          // The tag already carries the mask's ancestor transform; d stays in its own frame.
          std::string d = RebuildAnimatedPathSVGString(bundle.maskPath, chSet.pointX, chSet.pointY,
                                                       EvalFrameFor(chSet, t));
          Frame relTime = (t >= windowStart) ? (t - windowStart) : 0;
          // The mask writes `d` directly instead of going through the CSS emitters, so it has to
          // carry its own timing: a hold key on a mask point used to be sampled like any other and
          // the vertex crept toward the next key instead of jumping at the key after the hold.
          std::string timingDecl = {};
          AppendStopTimingFunction(chSet, t, timingDecl);
          std::string body = "d: path(\"" + d + "\");";
          if (!timingDecl.empty()) {
            body += " " + timingDecl + ";";
          }
          stops += "  " + FormatPercent(relTime, timing.effectiveDuration) + " { " + body + " }\n";
        }
        // The mask path resolves to exactly one tag, so every rule of this bundle lands on it.
        const std::string& maskId = elements.front().id;
        std::string kfName = MakeSafeKeyframesName(maskId, animCounter++);
        keyframesCss += "@keyframes " + kfName + " {\n" + stops + "}\n";
        if (edits.animDecls.find(maskId) == edits.animDecls.end()) {
          edits.idOrder.push_back(maskId);
        }
        edits.animDecls[maskId].push_back(
            BuildAnimationShorthand(anim, kfName, timing, mount.offset, mount.scope != 0));
        continue;
      }

      // One animated node can render into tags of different kinds (a Fill painting both a box and
      // a text span), and paint channels map to a different CSS property per kind. Keyframes are
      // therefore generated per tag name, and kinds that produce identical stops share one rule.
      bool needsZeroOrigin = false;
      // Set while the stops are generated when any of them rewrites the outline or the box, which
      // can paint outside the static bounding box the hosting <svg> is sized for.
      bool movesExtent = false;
      // One rule normally. Two when the opacity group and the transform/paint group want different
      // timing functions: a stop's timing function covers every property in its rule, so each group
      // gets its own rule (and its own entry in the element's comma-separated animation list).
      std::vector<BundleChannelSet> ruleSets = {};
      std::vector<BundleTimingInfo> ruleTimings = {};
      auto addRule = [&](const BundleChannelSet& set) {
        if (set.keyTimes.empty()) {
          return;
        }
        ruleSets.push_back(set);
        ruleTimings.push_back(ComputeBundleTiming(anim, mount.offset, set));
      };
      if (!chSet.crossGroupConflict && !chSet.steppedConflict) {
        BundleChannelSet single = chSet;
        if (!chSet.steppedGroupTimes.empty()) {
          single.propertyGroups |= 4;
        }
        ruleSets.push_back(single);
        ruleTimings.push_back(timing);
      } else {
        if (chSet.steppedConflict) {
          BundleChannelSet steppedSet = chSet;
          steppedSet.propertyGroups = 4;
          steppedSet.keyTimes = chSet.steppedGroupTimes;
          steppedSet.stopEasings = chSet.steppedGroupEasings;
          steppedSet.mixedEasingTimes = chSet.steppedGroupMixed;
          steppedSet.easingSegmentEnds = chSet.steppedGroupEasingEnds;
          addRule(steppedSet);
          // The stepped channels got their own rule; everything else in the bundle still has to be
          // emitted. Without this the transform (or paint) group disappeared entirely whenever a
          // hold key sat next to a linear channel - a sliding box simply stopped moving.
          BundleChannelSet restAfterStepped = chSet;
          restAfterStepped.propertyGroups = 2;
          restAfterStepped.holdPinTimes = chSet.transformGroupHoldPinTimes;
          if (!chSet.transformGroupTimes.empty()) {
            restAfterStepped.keyTimes = chSet.transformGroupTimes;
            restAfterStepped.stopEasings = chSet.transformGroupEasings;
            restAfterStepped.mixedEasingTimes = chSet.transformGroupMixed;
            restAfterStepped.easingSegmentEnds = chSet.transformGroupEasingEnds;
          }
          addRule(restAfterStepped);
        }
        if (chSet.crossGroupConflict) {
          BundleChannelSet opacitySet = chSet;
          opacitySet.propertyGroups = 1;
          opacitySet.keyTimes = chSet.opacityGroupTimes;
          opacitySet.stopEasings = chSet.opacityGroupEasings;
          opacitySet.mixedEasingTimes = chSet.opacityGroupMixed;
          opacitySet.easingSegmentEnds = chSet.opacityGroupEasingEnds;
          opacitySet.holdPinTimes = {};
          addRule(opacitySet);
          BundleChannelSet restSet = chSet;
          restSet.propertyGroups = 2;
          restSet.keyTimes = chSet.transformGroupTimes;
          restSet.stopEasings = chSet.transformGroupEasings;
          restSet.mixedEasingTimes = chSet.transformGroupMixed;
          restSet.easingSegmentEnds = chSet.transformGroupEasingEnds;
          restSet.holdPinTimes = chSet.transformGroupHoldPinTimes;
          addRule(restSet);
        } else {
          // Opacity agrees with the rest on the curve, so it stays in the same rule.
          BundleChannelSet restSet = chSet;
          restSet.propertyGroups = 3;
          restSet.keyTimes = chSet.transformGroupTimes;
          restSet.stopEasings = chSet.transformGroupEasings;
          restSet.mixedEasingTimes = chSet.transformGroupMixed;
          restSet.easingSegmentEnds = chSet.transformGroupEasingEnds;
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
          for (Frame frame : chSet.opacityGroupMixed) {
            restSet.mixedEasingTimes.insert(frame);
          }
          addRule(restSet);
        }
      }
      // A paused mount shows its first frame and never advances. Encoding that as a paused CSS
      // animation only holds in a browser: a capture that drives every animation's currentTime
      // advances it anyway, so the rule is left out and the authored state shows through.
      for (const auto& element : elements) {
        for (size_t ruleIndex = 0; ruleIndex < ruleSets.size(); ++ruleIndex) {
          const BundleChannelSet& ruleSet = ruleSets[ruleIndex];
          const BundleTimingInfo& ruleTiming = ruleTimings[ruleIndex];
          // `groupOpacity=false` means the runtime multiplies the alpha into every child, not into
          // one group surface: two overlapping children at 0.5 composite to 0.75 that way and to
          // 0.5 through a container opacity. The opacity half of the rule therefore reaches the
          // paints inside the layer instead of the layer itself.
          // A rule that writes nothing but `opacity` is the alpha half; with an empty rest group it
          // is the only thing the bundle drives.
          const auto* alphaHost =
              bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::Layer
                  ? static_cast<const Layer*>(bundle.primaryHost)
                  : nullptr;
          // A `groupOpacity=false` layer multiplies its alpha into every paint, not into one group
          // surface: two overlapping paints at 0.5 composite to 0.75 that way and to 0.5 through a
          // container opacity. The rule therefore publishes the registered variable the paints read,
          // which keeps one rule for the layer and needs no selector to find them.
          BundleChannelSet stopSet = ruleSet;
          const bool drivesDashOffset =
              stopSet.dashOffsetCh != nullptr || stopSet.trimStartCh != nullptr ||
              stopSet.trimEndCh != nullptr || stopSet.trimOffsetCh != nullptr;
          if (drivesDashOffset && ++dashOffsetSources[element.id] > 1) {
            _ctx.animationError =
                "a trim path and a stroke dash offset both drive stroke-dashoffset on one element";
            return {};
          }
          const bool drivesTrim = stopSet.trimStartCh != nullptr || stopSet.trimEndCh != nullptr ||
                                  stopSet.trimOffsetCh != nullptr;
          if (drivesTrim && bundle.primaryHost != nullptr) {
            // An authored dash pattern on the same painted shape shares the very declaration the trim
            // window writes; there is no CSS form that carries both. The fact comes from the tag the
            // writer emitted, not from walking the document.
            const Node* painted = bundle.primaryHost;
            auto shapeIt = _ctx.animation.trimShapes.find(painted);
            if (shapeIt != _ctx.animation.trimShapes.end()) {
              painted = shapeIt->second;
            }
            auto dashIt = _ctx.animation.pathHasDashes.find(painted);
            if (dashIt != _ctx.animation.pathHasDashes.end() && dashIt->second) {
              _ctx.animationError = "a trim path and a dashed stroke share stroke-dashoffset";
              return {};
            }
          }
          if (ruleSet.fauxBoldCh != nullptr) {
            // The emulation and a real Stroke write the same width variable. When the span has a
            // real outline the emulation adds to its width instead of replacing it; when that width
            // is animated the stroke owns the variable and the emulation stands down.
            // The width is the one the span recorded when it wrote the outline, not a value read
            // back from the markup.
            auto factIt = _ctx.animation.tagFacts.find(element.id);
            if (factIt != _ctx.animation.tagFacts.end() && factIt->second.textStrokeWidth >= 0.0f) {
              stopSet.hasFauxBoldBaseWidth = true;
              stopSet.fauxBoldBaseWidth = factIt->second.textStrokeWidth;
            }
          }
          if (!bundle.residualFilterId.empty()) {
            // Exactly one of the two routes carries the stage: the wrapper, or this element's own
            // filter list. A host with no record is not a candidate for the wrapper, so the stage
            // stays inline rather than being applied twice.
            stopSet.residualInline = !ResidualWrapperAvailable(_ctx.animation.tagFacts, element.id);
          }
          const bool fadeOnPaints = ruleSet.alphaCh != nullptr && LayerFadesOnPaints(alphaHost);
          if (fadeOnPaints) {
            auto fadeNameIt = _ctx.fadeVarNames.find(alphaHost);
            if (fadeNameIt != _ctx.fadeVarNames.end()) {
              stopSet.fadeVarName = fadeNameIt->second;
              edits.fadeVariable = true;
              edits.fadeVariableNames.insert(fadeNameIt->second);
            }
          }
          std::string poseBaseDecl = {};
          std::vector<std::string> poseTrackDecls = {};
          if (IsPureTranslationBundle(bundle) &&
              EmitPoseTrackRules(bundle, stopSet, ruleTiming, element.tagName, ruleSets.size() == 1,
                                 mount.offset, mount.scope != 0, anim, animCounter, keyframesCss,
                                 poseTrackDecls, poseBaseDecl, edits.registeredVars)) {
            if (edits.animDecls.find(element.id) == edits.animDecls.end()) {
              edits.idOrder.push_back(element.id);
            }
            for (const auto& decl : poseTrackDecls) {
              edits.animDecls[element.id].push_back(decl);
            }
            if (!poseBaseDecl.empty()) {
              edits.baseDecls[element.id] = poseBaseDecl;
            }
            continue;
          }
          bool glyphSampled = false;
          std::string stops =
              mixedLayout != nullptr
                  ? MixedGlyphStops(stopSet, ruleTiming, *mixedLayout)
                  : EmitBundleKeyframeStops(bundle, stopSet, ruleTiming, element.tagName,
                                            needsZeroOrigin, movesExtent, &glyphSampled);
          if (!StopsDeclareSomething(stops)) {
            continue;
          }
          if (glyphSampled || mixedLayout != nullptr) {
            stopSet.sampledStops = true;
          }
          const std::string scaleKey = stopSet.repeaterScaleVarX + stopSet.repeaterScaleVarY +
                                       stopSet.repeaterOffsetVar + stopSet.repeaterRotationVar;
          if (!scaleKey.empty()) {
            const bool firstCopy = emittedRepeaterScale.insert(scaleKey).second;
            std::vector<std::string> scaleDecls = {};
            if (EmitRepeaterScaleTracks(stopSet, ruleTiming, mount.offset, mount.scope != 0, anim,
                                        firstCopy, keyframesCss, scaleDecls, edits.registeredVars,
                                        edits.registeredVarInitials)) {
              if (edits.animDecls.find(element.id) == edits.animDecls.end()) {
                edits.idOrder.push_back(element.id);
              }
              for (const auto& decl : scaleDecls) {
                edits.animDecls[element.id].push_back(decl);
              }
            }
          }
          std::string kfName = {};
          {
            for (const auto& rule : emittedRules) {
              if (rule.first == stops) {
                kfName = rule.second;
                break;
              }
            }
            if (kfName.empty()) {
              kfName = MakeSafeKeyframesName(bundle.domId, animCounter++);
              // The other two sampling routes: a rule that rewrites the outline per stop (the `d`
              // string changes with every frame) and one that lays out mixed text per stop. Both
              // recompute the whole geometry each frame, so both are declared approximations.
              if (movesExtent || mixedLayout != nullptr) {
                stopSet.sampledStops = true;
              }
              if (stopSet.sampledStops) {
                // Declared approximation: the stops below are a 4-frame grid, not source events.
                keyframesCss +=
                    "/* approximated: sampled every 4 frames (step=4), not a source event */\n";
              }
              keyframesCss += "@keyframes " + kfName + " {\n" + stops + "}\n";
              emittedRules.emplace_back(stops, kfName);
            }
          }
          const std::string shorthand =
              BuildAnimationShorthand(anim, kfName, ruleTiming, mount.offset, mount.scope != 0);

          if (edits.animDecls.find(element.id) == edits.animDecls.end()) {
            edits.idOrder.push_back(element.id);
          }
          edits.animDecls[element.id].push_back(shorthand);
          if (!IsSvgShapeTag(element.tagName)) {
            unsigned drivers = 0;
            if (chSet.strokeWidthCh != nullptr) {
              drivers |= ElementEdits::RealStrokeWidth;
            }
            if (chSet.fauxBoldCh != nullptr) {
              drivers |= ElementEdits::FauxBoldWidth;
            }
            if (drivers != 0) {
              edits.textStrokeWidthVars[element.id] |= drivers;
            }
          }
          // Only an element whose own filter is animated gets the wrapper: the reference must leave
          // the animated declaration, and without an animated declaration the static filter already
          // holds the full chain (wrapping then would blend twice).
          if (chSet.hasFilterAnim && !bundle.residualFilterId.empty() && !stopSet.residualInline) {
            // Only the wrapper route produces a wrap request: the inline route already carries the
            // stage in the element's own filter list, and re-testing that decision here is how the
            // two sides drifted apart.
            const auto factIt2 = _ctx.animation.tagFacts.find(element.id);
            // An inner box can only move the whole residual group to the front, and only when it sits
            // exactly on the host's box. A split chain, or a host whose own padding would offset the
            // box, keeps the outer route instead of silently reordering the authored chain.
            const bool residualFirst =
                factIt2 != _ctx.animation.tagFacts.end() &&
                factIt2->second.residualPrecedesAnimated && !factIt2->second.residualChainSplit &&
                !factIt2->second.hasPadding && !factIt2->second.isLayoutContainer;
            if (residualFirst) {
              edits.residualInnerWrappers[element.id] = bundle.residualFilterId;
            } else {
              edits.residualFilterWrappers[element.id] = bundle.residualFilterId;
            }
          }
        }
      }
      if (needsZeroOrigin) {
        for (const auto& element : elements) {
          edits.needsZeroOrigin[element.id] = true;
        }
      }
      // Two things can expand SVG paint beyond its static viewBox: a wider stroke, and a geometry
      // rewrite the emitter reported (`d`, size or position). Other paint channels (color, opacity,
      // dash offset) do not change the viewport-sized extent.
      if (chSet.strokeWidthCh != nullptr || movesExtent) {
        for (const auto& element : elements) {
          edits.liftsSvgClip[element.id] = true;
        }
      }
    }
  }

  if (!ApplyElementEdits(bodyHtml, tagIndex.rangeById, edits, &_ctx.animationError)) {
    return {};
  }

  for (const auto& entry : edits.registeredVars) {
    // A `<length>` track starts at 0px, a `<number>` scale at 1 (the identity factor). One copy of
    // the declaration serves both, so the initial value follows the syntax it registers.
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
    keyframesCss = std::string("@property ") + kTextStrokeWidthVar +
                   " {\n  syntax: '<length>';\n  inherits: false;\n  initial-value: 0px;\n}\n" +
                   keyframesCss;
  }
  return keyframesCss;
}

// One replacement of a byte range in the body, collected while resolving the recorded ids.
struct TextEdit {
  size_t start = 0;
  size_t end = 0;
  std::string text = {};
};

bool TextEditStartsBefore(const TextEdit& a, const TextEdit& b) {
  if (a.start != b.start) {
    return a.start < b.start;
  }
  // An insertion at an element's start has to be ordered before the edit that rewrites that same
  // tag: the rewrite advances the cursor past the insertion point, which would drop the insertion.
  return a.end == a.start && b.end != b.start;
}

std::string ReadTagName(const std::string& html, size_t tagStart) {
  size_t nameStart = tagStart + 1;
  if (nameStart < html.size() && html[nameStart] == '/') {
    nameStart++;
  }
  size_t nameEnd = nameStart;
  while (nameEnd < html.size() && !IsHtmlSpace(html[nameEnd]) && html[nameEnd] != '/' &&
         html[nameEnd] != '>') {
    nameEnd++;
  }
  std::string tagName = html.substr(nameStart, nameEnd - nameStart);
  for (char& c : tagName) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return tagName;
}

// Returns the offset just past the closing tag of the `tagName` element that opens at `tagStart`,
// or npos when the document is unbalanced. Attribute values are quoted by HTMLBuilder, but a
// `</div>` inside a data attribute or a text run must not be counted, so this walks tags and skips
// quoted runs instead of counting raw occurrences.
size_t FindElementEnd(const std::string& html, size_t tagStart, const std::string& tagName) {
  size_t pos = tagStart;
  int depth = 0;
  while ((pos = html.find('<', pos)) != std::string::npos) {
    if (html.compare(pos, 4, "<!--") == 0) {
      auto commentEnd = html.find("-->", pos + 4);
      if (commentEnd == std::string::npos) {
        return std::string::npos;
      }
      pos = commentEnd + 3;
      continue;
    }
    size_t scan = pos + 1;
    bool closing = scan < html.size() && html[scan] == '/';
    size_t nameStart = closing ? scan + 1 : scan;
    size_t nameEnd = nameStart;
    while (nameEnd < html.size() && !IsHtmlSpace(html[nameEnd]) && html[nameEnd] != '/' &&
           html[nameEnd] != '>') {
      nameEnd++;
    }
    std::string name = html.substr(nameStart, nameEnd - nameStart);
    for (char& c : name) {
      if (c >= 'A' && c <= 'Z') {
        c = static_cast<char>(c - 'A' + 'a');
      }
    }
    char quote = 0;
    bool selfClosing = false;
    size_t tagEndPos = std::string::npos;
    for (size_t i = nameEnd; i < html.size(); i++) {
      char c = html[i];
      if (quote != 0) {
        if (c == quote) {
          quote = 0;
        }
        continue;
      }
      if (c == '"' || c == '\'') {
        quote = c;
        continue;
      }
      if (c == '>') {
        selfClosing = i > 0 && html[i - 1] == '/';
        tagEndPos = i;
        break;
      }
    }
    if (tagEndPos == std::string::npos) {
      return std::string::npos;
    }
    if (name == tagName) {
      if (closing) {
        depth--;
        if (depth == 0) {
          return tagEndPos + 1;
        }
      } else if (!selfClosing) {
        depth++;
      }
    }
    pos = tagEndPos + 1;
  }
  return std::string::npos;
}

// Applies every recorded declaration and rebuilds the body once. Applying one declaration at a time
// and letting std::string::replace shift the tail costs O(targets x bodyLength).
bool HTMLAnimationSession::ApplyElementEdits(
    std::string& bodyHtml,
    const std::unordered_map<std::string, std::pair<size_t, size_t>>& tagRanges,
    const ElementEdits& edits, std::string* errorMsg) {
  std::vector<TextEdit> textEdits = {};
  std::unordered_set<size_t> liftedSvgStarts = {};
  for (const auto& elementId : edits.idOrder) {
    auto rangeIt = tagRanges.find(elementId);
    if (rangeIt == tagRanges.end()) {
      continue;
    }
    auto declIt = edits.animDecls.find(elementId);
    if (declIt == edits.animDecls.end()) {
      continue;
    }
    const auto& decls = declIt->second;
    std::string combined;
    for (size_t i = 0; i < decls.size(); ++i) {
      if (i > 0) {
        combined += ", ";
      }
      combined += decls[i];
    }
    auto zeroIt = edits.needsZeroOrigin.find(elementId);
    bool needsZeroOrigin = zeroIt != edits.needsZeroOrigin.end() && zeroIt->second;
    auto liftIt = edits.liftsSvgClip.find(elementId);
    bool liftsSvgClip = liftIt != edits.liftsSvgClip.end() && liftIt->second;
    size_t tagStart = rangeIt->second.first;
    size_t tagEnd = rangeIt->second.second;
    auto baseDeclIt = edits.baseDecls.find(elementId);
    const std::string baseDecl = baseDeclIt != edits.baseDecls.end() ? baseDeclIt->second : "";
    auto strokeVarIt = edits.textStrokeWidthVars.find(elementId);
    unsigned strokeDrivers =
        strokeVarIt != edits.textStrokeWidthVars.end() ? strokeVarIt->second : 0u;
    textEdits.push_back({tagStart, tagEnd,
                         BuildWovenTag(bodyHtml.substr(tagStart, tagEnd - tagStart), combined,
                                       baseDecl, needsZeroOrigin, strokeDrivers != 0,
                                       (strokeDrivers & ElementEdits::FauxBoldWidth) != 0)});
    // The SVG viewport is sized for the static paint, so a shape whose animation widens its painted
    // extent would be clipped; lift the clipping on the hosting <svg> while keeping its viewport.
    if (liftsSvgClip) {
      auto svgStart = FindEnclosingSvgStart(bodyHtml, tagStart);
      if (svgStart != std::string::npos && liftedSvgStarts.insert(svgStart).second) {
        auto svgEnd = bodyHtml.find('>', svgStart);
        if (svgEnd != std::string::npos) {
          auto liftedTag = BuildLiftedSvgTag(bodyHtml.substr(svgStart, svgEnd - svgStart));
          if (!liftedTag.empty()) {
            textEdits.push_back({svgStart, svgEnd, std::move(liftedTag)});
          }
        }
      }
    }
  }

  // A residual filter reference cannot live in an animated `filter` list (Chromium steps the whole
  // list), so it gets one wrapper div around the element. The id stays on the element itself: the
  // keyframes target it by id. The wrapper reuses the same def and adds nothing but the geometry
  // and the reference, so it becomes the containing block without touching flow or clipping.
  for (const auto& entry : edits.residualFilterWrappers) {
    auto rangeIt = tagRanges.find(entry.first);
    if (rangeIt == tagRanges.end()) {
      // The route was already chosen; dropping the request here would leave the element with neither
      // a wrapper nor an inline stage. Fail the export instead, so the caller sees it.
      if (errorMsg != nullptr) {
        *errorMsg = "residual filter wrapper: no tag for id '" + entry.first + "'";
      }
      return false;
    }
    size_t tagStart = rangeIt->second.first;
    // Every entry here was routed to the wrapper when the frame was decided; the applier only builds
    // it. `inset:0` reproduces the containing block exactly, which is layout-neutral because the
    // writer only routes absolutely positioned hosts here.
    std::string tagName = ReadTagName(bodyHtml, tagStart);
    size_t elementEnd = FindElementEnd(bodyHtml, tagStart, tagName);
    if (elementEnd == std::string::npos) {
      if (errorMsg != nullptr) {
        *errorMsg =
            "residual filter wrapper: unterminated <" + tagName + "> for id '" + entry.first + "'";
      }
      return false;
    }
    size_t lineStart = tagStart;
    while (lineStart > 0 && (bodyHtml[lineStart - 1] == ' ' || bodyHtml[lineStart - 1] == '\t')) {
      lineStart--;
    }
    std::string indent = bodyHtml.substr(lineStart, tagStart - lineStart);
    textEdits.push_back(
        {lineStart, lineStart,
         indent + "<div style=\"position:absolute;inset:0;filter:" + entry.second + "\">\n"});
    textEdits.push_back({elementEnd, elementEnd, "\n" + indent + "</div>"});
  }

  for (const auto& entry : edits.residualInnerWrappers) {
    auto rangeIt = tagRanges.find(entry.first);
    if (rangeIt == tagRanges.end()) {
      if (errorMsg != nullptr) {
        *errorMsg = "residual filter wrapper (inner): no tag for id '" + entry.first + "'";
      }
      return false;
    }
    // `rangeById` stores the index of the tag's closing '>', so the content starts after it.
    size_t openEnd = rangeIt->second.second + 1;
    std::string tagName = ReadTagName(bodyHtml, rangeIt->second.first);
    size_t elementEnd = FindElementEnd(bodyHtml, rangeIt->second.first, tagName);
    if (elementEnd == std::string::npos) {
      if (errorMsg != nullptr) {
        *errorMsg = "residual filter wrapper (inner): unterminated <" + tagName + "> for id '" +
                    entry.first + "'";
      }
      return false;
    }
    textEdits.push_back(
        {openEnd, openEnd,
         "\n<div style=\"position:absolute;inset:0;filter:" + entry.second + "\">"});
    textEdits.push_back({elementEnd, elementEnd, "</div>"});
  }

  if (!textEdits.empty()) {
    std::sort(textEdits.begin(), textEdits.end(), TextEditStartsBefore);
    std::string rebuilt;
    rebuilt.reserve(bodyHtml.size() + textEdits.size() * 64);
    size_t cursor = 0;
    for (const auto& edit : textEdits) {
      if (edit.start < cursor) {
        continue;
      }
      rebuilt.append(bodyHtml, cursor, edit.start - cursor);
      rebuilt += edit.text;
      cursor = edit.end;
    }
    rebuilt.append(bodyHtml, cursor, std::string::npos);
    bodyHtml = std::move(rebuilt);
  }
  return true;
}

}  // namespace pagx
