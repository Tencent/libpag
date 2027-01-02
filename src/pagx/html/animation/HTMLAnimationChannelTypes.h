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

#include <map>
#include <string>
#include <unordered_map>
#include <vector>
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/types/Matrix.h"

namespace pagx {

class AnimationObject;
class Channel;
class ColorSource;
class Element;
class Fill;
class LayerFilter;
class Node;
class Path;
class Repeater;
class RoundCorner;
class Stroke;
class TrimPath;

namespace html_animation {

// The selector glyph the RangeSelector / TextModifier channels fan out to. The animation state owns
// the instance; the CSS modules only read it.
using RangeSelectorGlyph = HTMLWriterContext::AnimationState::RangeSelectorGlyph;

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
  const Channel* topLeftRadiusCh = nullptr;
  const Channel* topRightRadiusCh = nullptr;
  const Channel* bottomRightRadiusCh = nullptr;
  const Channel* bottomLeftRadiusCh = nullptr;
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
  // Set for the <path> inside an outside-stroke <clipPath>: the frame prepends the animated padded
  // bounds to the shape outline so the evenodd contour keeps clipping to the exterior.
  bool strokeClipOutside = false;
  float strokeClipPad = 0.0f;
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
  // Frame rate of the animation that owns this rule. Channel evaluation converts frame positions
  // with this rate so physical springs use the real-time segment span.
  float frameRate = 60.0f;
  // A Once animation freezes on its last key at the end of its rule window; channel evaluation at
  // or past this frame suppresses a trailing physical spring tail.
  Frame trailingSpringTailWindowEnd = 0;
  bool suppressTrailingSpringTailAtEnd = false;
  std::unordered_map<Frame, SegmentEasing> stopEasings = {};
  // Times where a stop must be split into linear sub-stops: two channels disagree on the curve, or
  // a spring segment starts there (CSS has no spring timing function).
  std::set<Frame> mixedEasingTimes = {};
  // Start time -> sampled range of spring segments in this rule. Spring easing has no CSS timing
  // function, so each segment is sampled into linear stops across its span.
  std::map<Frame, SpringSegmentRange> springSegments = {};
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
  std::map<Frame, SpringSegmentRange> steppedGroupSpringSegments = {};
  std::map<Frame, SpringSegmentRange> opacityGroupSpringSegments = {};
  std::map<Frame, SpringSegmentRange> transformGroupSpringSegments = {};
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

}  // namespace html_animation
}  // namespace pagx
