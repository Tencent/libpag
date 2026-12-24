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

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "pagx/TextLayout.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGCoverageLedger.h"
#include "pagx/svg/SVGDocumentTypes.h"
#include "pagx/svg/SVGTrackCompiler.h"
#include "pagx/types/Matrix.h"
#include "pagx/types/PathVerb.h"
#include "pagx/types/Rect.h"

namespace pagx {

class ColorSource;
class ColorStop;
class Element;
class Ellipse;
class Fill;
class Group;
class Image;
class ImagePattern;
class Layer;
class ModifierResolver;
class Node;
class PAGXDocument;
class Path;
class Repeater;
class RoundCorner;
class Stroke;
class SVGAnimationPlan;
class TextModifier;
class TrimPath;
class XMLBuilder;

class Animation;
class AnimationTimeline;

/** SMIL timing shared by every sampled leaf track, taken from the source animation clock. */
struct SVGLeafTiming {
  double durationSeconds = 0;
  std::string begin = {};
  bool repeatIndefinite = false;
  bool mirror = false;
  bool paused = false;
};

/** How an animated Stroke.width interacts with the shared square-cap dash normalization. */
enum class SVGStrokeDashWidthChange : uint8_t {
  None,
  AdaptiveConflict,
  FixedNative,
  FixedUnsupported,
};

/**
 * One animated Group on the path from a Layer to a geometry element. `prefix` is the accumulated
 * transform right before the group's own matrix, captured during the element walk so the total
 * transform can be recomputed per frame with the group's matrix swapped out.
 */
struct SVGGroupTransformStep {
  const Group* group = nullptr;
  Matrix prefix = {};
  /** When set, this step is one pre-built Repeater copy instead of an authored Group. */
  const Repeater* repeater = nullptr;
  size_t copyIndex = 0;
};

/**
 * A `d` track built by re-resolving the source's scope at sampled frames. `baked` is the Path the
 * track belongs to; `source` is the authored Rectangle / Ellipse / Path node.
 */
struct SVGSampledDataTrack {
  const Path* baked = nullptr;
  const Node* source = nullptr;
  const Animation* animation = nullptr;
  const AnimationTimeline* timeline = nullptr;
  std::vector<std::string> values = {};
  std::vector<double> keyTimes = {};
  bool discrete = false;
  /** Interior samples added beyond the source key frames, for sampling diagnostics. */
  size_t addedSamples = 0;
  std::string sampledReason = {};
};

/** One animated channel feeding a baked shape frame, with the node it targets. */
struct SVGSampledShapeBinding {
  const Node* target = nullptr;
  const SVGAnimationBinding* binding = nullptr;
};

/** One re-baked shape frame: the serialized `d`, its points and its command structure. */
struct SVGShapeFrame {
  std::string d = {};
  std::vector<Point> points = {};
  std::vector<PathVerb> verbs = {};
};

/** Immutable inputs shared by every frame of one baked shape track. */
struct SVGShapeBakeContext {
  ModifierResolver* resolver = nullptr;
  const std::vector<Element*>* scope = nullptr;
  const std::vector<const Element*>* sources = nullptr;
  const std::vector<SVGSampledShapeBinding>* sampled = nullptr;
  const std::vector<TrimPath*>* trims = nullptr;
  const std::vector<RoundCorner*>* corners = nullptr;
};

/** Authored keyframe times normalized to one source clock period for an inset key span. */
struct SVGSourceKeySpan {
  bool valid = false;
  std::vector<double> times = {};
};

/** One pre-shaped Text.text hold value and whether its visibility track switches keys. */
struct SVGTextVariant {
  std::string text = {};
  std::vector<TextLayoutGlyphRun> layoutRuns = {};
  bool empty = false;
  bool mixed = false;
};

/** Finite pre-shaped Text.text variants plus their shared discrete schedule. */
struct SVGTextVariantAnimation {
  const Text* source = nullptr;
  std::string instancePath = {};
  std::vector<SVGTextVariant> variants = {};
  std::vector<double> keyTimes = {};
  std::vector<size_t> activeVariant = {};
  double durationSeconds = 0;
  int64_t durationUs = 0;
  bool valid = false;
};

/** Simplified numeric transform operations that can be emitted inline or into independent hosts. */
struct SVGTransformTrackPlan {
  SVGCompiledNumericTrack track = {};
  std::vector<SVGCompiledTransformPart> parts = {};
  SVGSourceKeySpan sourceKeySpan = {};
};

/** Document id pools that generated SMIL clocks, tracks and preludes must avoid and reserve into. */
struct SVGClockIdPool {
  const std::unordered_set<std::string>* reserved = nullptr;
  std::unordered_set<std::string>* used = nullptr;
};

/** Formats integer microseconds as exact SVG seconds without exponent notation. */
std::string FormatMicroseconds(int64_t microseconds);

/**
 * SVGAnimationWriter turns the channel bindings collected by SVGAnimationPlan into SMIL elements.
 * Every Write* method appends children to an element the caller has already opened, and returns
 * false when the target carries no exportable animation so the caller can keep using the terse
 * self-closing form.
 */
class SVGAnimationWriter {
 public:
  explicit SVGAnimationWriter(const SVGAnimationPlan* plan,
                              std::vector<std::string>* warnings = nullptr,
                              size_t maxSamplesPerTrack = 4096);

  using NumericSerializer = bool (*)(const std::vector<double>& values, std::string* result,
                                     void* context);
  using NumericParser = bool (*)(const std::string& value, std::vector<double>* result,
                                 void* context);
  using ImageHrefResolver = bool (*)(const Image* image, std::string* href, std::string* reason,
                                     void* context);

  /** Emits a validated typed track outside its already closed target leaf. */
  bool WriteCompiledTrack(XMLBuilder& out, const SVGCompiledTrack& track, const char* attributeName,
                          const std::string& targetId, const char* transformType = nullptr,
                          bool replace = true);

  /** Serializes a proved numeric track using its actual output topology and target identity. */
  bool WriteCompiledNumericTrack(XMLBuilder& out, const SVGCompiledNumericTrack& track,
                                 const char* attributeName, const std::string& targetId,
                                 NumericSerializer serialize, NumericParser parse, void* context,
                                 const char* transformType = nullptr, bool replace = true);

  const SVGAnimationPlan* plan() const {
    return _plan;
  }

  /**
   * Installs the exporter's static image encoder so ImageRef tracks resolve each referenced Image
   * through the same decode / encode path as a static pattern. Without a resolver, ImageRef tracks
   * are rejected instead of emitting an empty href.
   */
  void SetImageHrefResolver(ImageHrefResolver resolver, void* context) {
    _imageHrefResolver = resolver;
    _imageHrefContext = context;
  }

  /** Selects one actual layer slot so normal writes never animate other copies of the same node. */
  void SetLayerContext(const SVGDocumentLayerContext* layer);

  /** Reports whether the active instance scope animates a node's visibility. */
  bool HasVisibilityAnimation(const Node* node) const;

  /** Reports whether the active instance scope animates any affine transform channel. */
  bool HasTransformAnimation(const Node* node) const;

  /** Reports whether the active instance scope animates a node's alpha. */
  bool HasAlphaAnimation(const Node* node) const;

  /** Configures the shared output and continuous proof budgets before emitting tracks. */
  void ConfigureBudget(std::shared_ptr<SVGExportBudget> shared, double positionTolerance,
                       double alphaTolerance);

  /** Shares the document's reserved and emitted ids so generated clocks never shadow user ids. */
  void SetIdPools(const std::unordered_set<std::string>* reserved,
                  std::unordered_set<std::string>* used) {
    _clockIdPool.reserved = reserved;
    _clockIdPool.used = used;
  }

  /** Sets the geometry radius one layer transform error acts on, in document pixels. */
  void SetTransformExtent(double extent) {
    if (!std::isfinite(extent) || extent < 0) {
      _budget.reject("transform extent lacks a finite document-space certificate");
      return;
    }
    _transformExtent = std::max(extent, 1.0);
  }

  /** Selects whether an unrepresentable effective dependency must fail the whole export. */
  void SetStrictPolicy(bool strict) {
    _strict = strict;
    _budget.strict = strict;
  }

  /** Retains the diagnostic sink so rejected and frozen tracks report their first cause. */
  void SetDiagnostics(std::vector<SVGDiagnostic>* diagnostics) {
    _diagnostics = diagnostics;
  }

  bool HasDiagnostics() const {
    return _diagnostics != nullptr;
  }

  /** Reports a mandatory track compilation failure so the exporter can fail atomically. */
  bool failed() const {
    return _budget.failed || (_budget.shared != nullptr && _budget.shared->failed());
  }

  /** Returns the configured proof budget so effect attributes compile under the same limits. */
  const SVGTrackBudget& TrackBudget() const {
    return _budget;
  }

  /**
   * Resolves the source clock of one binding into the timing a sampled leaf track must carry, so
   * offsets, loop repetition, ping-pong mirroring and paused state reach every output track.
   */
  bool ResolveLeafTiming(const SVGAnimationBinding& binding, SVGLeafTiming* timing) const;

  const std::string& failureReason() const {
    return _budget.shared != nullptr && _budget.shared->failed() ? _budget.shared->failureReason()
                                                                 : _budget.failureReason;
  }

  /** Selects one actual instance scope without recreating or coalescing its ordered drivers. */
  void BeginInstance(const std::string& instancePath);
  /**
   * Pops the most recently pushed instance.
   */
  void EndInstance();

  /**
   * Instance-aware binding lookup. Checks the active instance overlays first, then the base plan.
   */
  const SVGAnimationBinding* FindBinding(const Node* node, const char* channelName) const;

  /** Checks the actual emission route against the bound channel's single capability descriptor. */
  bool ValidateOutput(const Node* node, const char* channelName, SVGChannelConsumer consumer,
                      SVGChannelRepresentation representation);

  /**
   * Instance-aware binding list for a node.
   */
  const std::vector<SVGAnimationBinding>* BindingsFor(const Node* node) const;

  ~SVGAnimationWriter();

  SVGAnimationWriter(const SVGAnimationWriter&) = delete;
  SVGAnimationWriter& operator=(const SVGAnimationWriter&) = delete;

  /**
   * Writes the Layer channels that live on the group that carries the mask / filter / blend
   * attributes: opacity and visibility. Must be called right after that <g> was opened.
   */
  bool WriteLayerOuterAnimates(XMLBuilder& out, const Layer* layer, bool includeAlpha = true);

  /** Emits discrete style gates for an animated Layer.blendMode. */
  bool WriteLayerBlendModeAnimates(XMLBuilder& out, const Layer* layer);

  /**
   * Writes the Layer transform animation. Must be called right after the <g> that carries the
   * layer transform was opened, which is the inner <g> of a masked layer and the outer one
   * otherwise.
   */
  bool WriteLayerTransformAnimates(XMLBuilder& out, const Layer* layer);

  /** Compiles the layer transform before its group attributes decide where the base matrix lives. */
  bool PrepareLayerTransform(const Layer* layer, bool* hosted);

  /** Opens independent transform hosts for a layer; the caller closes the reported open elements. */
  bool WriteLayerTransformHosts(XMLBuilder& out, const Layer* layer, size_t* hostCount);

  /**
   * Writes the Fill / Stroke paint animations inside the geometry element that carries them.
   * `alphaMultiplier` is the accumulated Layer / Group alpha already applied to the static
   * emission, so the animated opacity values stay on the same scale.
   */
  bool WritePainterAnimates(XMLBuilder& out, const Fill* fill, const Stroke* stroke,
                            float alphaMultiplier);

  /**
   * Returns true when the layer needs an SMIL host <g> beyond what its static properties require.
   */
  bool HasLayerAnimates(const Layer* layer) const;

  /** Returns the actual t=0 slot matrix; missing source identity or projection locks a failure. */
  Matrix LayerTransformBaseMatrix(const Layer* layer);

  /**
   * Returns true when the Fill or Stroke painter carries at least one exportable animation.
   */
  bool HasPainterAnimates(const Fill* fill, const Stroke* stroke) const;

  /**
   * Classifies whether an animated Stroke.width changes the square-cap dash pattern resolved by the
   * shared normalization, including the initial NoCutout to Pattern transition. Exact native
   * dasharray keys require one finite linear/hold width binding on a forward once clock; adaptive
   * changes and other width clocks report the conflict policies.
   */
  SVGStrokeDashWidthChange ClassifyStrokeDashWidth(const Stroke* stroke) const;

  /**
   * Returns true when the ImagePattern's `image` channel selects between typed image resources.
   */
  bool HasImagePatternAnimates(const Node* pattern) const;

  /**
   * Emits the discrete href track inside the pattern's <image> element. Every reachable ImageRef is
   * resolved to a real resource URI first; a missing or undecodable resource rejects the track
   * instead of freezing the authored image.
   */
  bool WriteImagePatternAnimates(XMLBuilder& out, const ImagePattern* pattern);

  /**
   * Returns true when the Group owns an animated transform channel.
   */
  bool HasGroupAnimates(const Group* group) const;

  /**
   * Emits the transform animation for a geometry element that sits under animated Groups. Group
   * transforms are flattened into each descendant element, so their animation is pushed down to the
   * element instead of being hosted by a wrapper <g>, which the deferred painter scope could not
   * contain. `steps` describes the animated ancestor chain captured during the walk.
   */
  bool WriteElementTransformAnimates(XMLBuilder& out, const SVGGroupTransformStep* steps,
                                     size_t count, const Matrix& staticTransform);

  /** Returns true when any flattened group step owns an animated transform channel. */
  bool HasElementTransformAnimates(const SVGGroupTransformStep* steps, size_t count) const;

  /** Compiles flattened group steps into a reusable simplified transform plan. */
  bool BuildElementTransformPlan(const SVGGroupTransformStep* steps, size_t count,
                                 const Matrix& staticTransform, SVGTransformTrackPlan* plan);

  /** Writes a transform plan with zero or one operation inside the already-open target element. */
  bool WriteElementTransformPlan(XMLBuilder& out, const SVGTransformTrackPlan& plan);

  /**
   * Returns true when the gradient color stop owns an exportable offset or colour animation.
   */
  bool HasStopAnimates(const ColorStop* stop) const;

  /**
   * Returns true when the stop's colour channel is animated, which means the stop's `stop-color`
   * and `stop-opacity` are driven by SMIL instead of a static declaration.
   */
  bool HasStopColorAnimates(const ColorStop* stop) const;

  /**
   * Returns true when the stop colour track mixes sRGB and Display P3 keyframes. A single colour
   * space keeps the static serialization, but SMIL has no per-segment colour space switch.
   */
  bool StopColorTrackMixesColorSpaces(const ColorStop* stop) const;

  /**
   * Emits the SMIL children of a <stop> element: the `offset` track plus the `stop-color` /
   * `stop-opacity` pair. Returns false when the stop has no exportable animation.
   */
  bool WriteStopAnimates(XMLBuilder& out, const ColorStop* stop);

  /**
   * Returns true when a linear or radial gradient drives at least one geometry channel
   * (endpoints, centre, radius).
   */
  bool HasGradientGeometryAnimates(const Node* gradient) const;

  /**
   * Emits the geometry tracks of a linear gradient (`x1` / `y1` / `x2` / `y2`) or a radial
   * gradient (`cx` / `cy` / `r`). Must be called inside the open gradient def, before its stops.
   */
  bool WriteGradientGeometryAnimates(XMLBuilder& out, const Node* gradient);

  /**
   * Returns true when the Path carries at least one `point{N}.x` / `point{N}.y` channel. These
   * channels are a table-external family: they address the PathData point array directly and are
   * not part of the reflective node channel registry.
   */
  bool HasPathPointAnimates(const Node* path) const;

  /**
   * Emits the `d` track for a Path whose point channels are animated. `renderPosition` and
   * `renderScale` are the static placement the exporter bakes into every frame, matching the
   * authored-point coordinate space the keyframe values live in.
   */
  bool WritePathDataAnimates(XMLBuilder& out, const Node* path, const Point& renderPosition,
                             float renderScale);

  /** Reports whether the active instance scope binds the Text.text channel. */
  bool HasTextContentAnimates(const Node* text) const;

  /**
   * Pre-shapes every hold key value of a validated Text.text driver in a private layout pass.
   * Returns a cached plan, or null when the animation is rejected (strict) or frozen (best-effort).
   */
  const SVGTextVariantAnimation* PrepareTextVariantAnimation(const Text* text);

  /**
   * Emits the single discrete opacity animate that gates one pre-shaped variant.
   */
  bool WriteTextVariantOpacityAnimate(XMLBuilder& out, const SVGTextVariantAnimation& animation,
                                      size_t variantIndex);

  /**
   * Reports a Text.text scope rejection using the actual animation policy.
   */
  bool RejectTextVariantScope(const Text* text, const std::string& reason);

  /**
   * Returns true when the Text drives an `x` / `y` channel. Those channels translate the shaped
   * run without reshaping it.
   */
  bool HasTextPositionAnimates(const Node* text) const;

  /**
   * Emits a translate track that carries the animated Text position relative to its authored
   * position. The caller hosts it on a throwaway <g> wrapping the emitted text.
   */
  bool WriteTextPositionAnimates(XMLBuilder& out, const Node* text);

  /**
   * Reports whether a fixed-glyph TextModifier position track is exactly representable as one
   * relative per-glyph translation: selectors are static, the named modifier is the only active
   * modifier in the scope vector, only its position.x/position.y channels are bound, its selector
   * weight is `factor`, all other geometry fields are static defaults, and no painter channel is
   * bound. Returns false without side effects when any condition fails.
   */
  bool HasTextModifierTranslationAnimates(const std::vector<const TextModifier*>& modifiers,
                                          const TextModifier* modifier, float factor,
                                          const Fill* fill, const Stroke* stroke) const;

  /**
   * Emits a standard `animateTransform type="translate" additive="replace"` for the relative
   * per-glyph delta `(position(t) - modifier->position) * factor` into the caller's outer glyph
   * translation host. The inner emitter keeps the glyph base matrix and painting, so the value is
   * independent of the glyph placement matrix. Source keys, easing and clock semantics are
   * preserved; returns false without writing bytes when the preconditions or sequence construction
   * fail.
   */
  bool WriteTextModifierTranslationAnimates(XMLBuilder& out,
                                            const std::vector<const TextModifier*>& modifiers,
                                            const TextModifier* modifier, float factor,
                                            const Fill* fill, const Stroke* stroke);

  /**
   * Returns true when every channel bound to the Polystar is a roundness track, which is the
   * geometry subset whose content bounds (and therefore layout placement) stay static.
   */
  bool HasPolystarDataAnimates(const Node* polystar) const;

  /**
   * Emits a `d` track for a Polystar whose inner/outer roundness is animated. Every frame uses the
   * same cubic verb list (zero-roundness cubics collapse onto the straight edge) so SMIL can
   * interpolate the path.
   */
  bool WritePolystarDataAnimates(XMLBuilder& out, const Node* polystar);

  /**
   * Returns true when the NoiseFilter drives a `seed` track.
   */
  bool HasNoiseSeedAnimates(const Node* noise) const;

  /**
   * Returns true when a shadow filter / style animates its colour, which is baked into the
   * feColorMatrix constant column.
   */
  bool HasShadowColorAnimates(const Node* owner) const;

  /**
   * Emits the `values` track of the feColorMatrix that colors a drop / inner shadow.
   */
  bool WriteShadowColorAnimates(XMLBuilder& out, const Node* owner);

  /**
   * Returns true when a shadow filter / style animates its spread.
   */
  bool HasSpreadAnimates(const Node* owner) const;

  /**
   * Sign shared by every sampled spread value: 1 (dilate), -1 (erode) or 0 when the values
   * straddle zero and the feMorphology operator cannot be animated.
   */
  int SpreadDirection(const Node* owner) const;

  /**
   * Emits the non-negative `radius` track of the feMorphology that implements spread.
   */
  bool WriteSpreadRadiusAnimates(XMLBuilder& out, const Node* owner);

  /**
   * Emits the `seed` animation inside the current feTurbulence element.
   */
  bool WriteNoiseSeedAnimates(XMLBuilder& out, const Node* noise);

  /**
   * Returns true when a noise filter / style animates its authoring size, which drives the
   * feTurbulence baseFrequency.
   */
  bool HasNoiseSizeAnimates(const Node* noise) const;

  /**
   * Emits the baseFrequency track derived from the animated size (frequency = 1 / size).
   */
  bool WriteNoiseSizeAnimates(XMLBuilder& out, const Node* noise);

  /**
   * Returns true when every channel bound to a Rectangle / Ellipse / Path source is a geometry
   * channel the exporter can re-bake through the document's modifiers per frame.
   */
  bool HasBakedShapeAnimates(const Node* source) const;

  /**
   * Returns true when the modifier (TrimPath / RoundCorner) only drives channels the exporter
   * bakes into a sibling shape's `d` track.
   */
  static bool CanBakeModifier(const Node* modifier);

  /**
   * Returns true when the scope contains a TrimPath or RoundCorner with bakeable channels.
   */
  bool HasAnimatedModifierScope(const std::vector<Element*>& scope) const;

  /**
   * Samples the source through the modifier chain by writing each frame's channel values onto the
   * source, re-running the resolver and reading the baked Path back. Restores the source before
   * returning. Returns false when the source is not re-bakeable or a frame fails.
   */
  bool BuildBakedShapeDataTrack(const Path* baked, ModifierResolver* resolver,
                                const std::vector<Element*>& scope, SVGSampledDataTrack* track);

  /** Samples the final prepared shape through its source modifiers for a prepared leaf host. */
  bool BuildShapeDataTrack(const Element* source, const std::vector<Element*>& scope,
                           ModifierResolver* resolver, SVGSampledDataTrack* track);

  /**
   * Emits transform tracks for a wrapper <g> around content that already bakes `staticMatrix`
   * (the TextBox native path). The tracks carry `animated * inverse(static)` so the wrapped
   * children land on the animated transform.
   */
  bool WriteWrapTransformAnimates(XMLBuilder& out, const Node* group, const Matrix& parent,
                                  const Matrix& staticMatrix);

  /** Opens independent hosts for a wrapped transform; the caller closes the reported elements. */
  bool WriteWrapTransformHosts(XMLBuilder& out, const Node* group, const Matrix& parent,
                               const Matrix& staticMatrix, size_t* hostCount);

  /** Opens one SVG host per proved transform operation and leaves them open for the caller. */
  bool OpenTransformHosts(XMLBuilder& out, const SVGTransformTrackPlan& plan,
                          const std::string& baseTransform, size_t* hostCount);

  /** Opens transform hosts with stable ids so a descendant leaf can own their animations. */
  bool OpenTransformHostElements(XMLBuilder& out, const SVGTransformTrackPlan& plan,
                                 const std::string& baseTransform,
                                 const std::vector<std::string>& hostIds);

  /** Writes transform animations targeting the named host elements into the current element. */
  bool WriteTransformHostAnimates(XMLBuilder& out, const SVGTransformTrackPlan& plan,
                                  const std::vector<std::string>& hostIds);

  /** Drops identity constants and merges provably equivalent adjacent transform operations. */
  static bool SimplifyTransformTrack(const SVGCompiledNumericTrack& source,
                                     const std::vector<SVGCompiledTransformPart>& parts,
                                     SVGTransformTrackPlan* plan);

  /**
   * Emits a `d` track from geometry the exporter sampled by re-resolving the source's scope at
   * each frame. `keyTimes` are normalized to the animation duration.
   */
  bool WriteSampledDataAnimates(XMLBuilder& out, const SVGSampledDataTrack& track);

  /**
   * Reports one adaptive sampled output over the pre-mirror single-pass range in seconds when the
   * diagnostics sink exists and addedSamples is non-zero.
   */
  void ReportSampledRange(const Node* source, const char* output, double startSeconds,
                          double endSeconds, size_t addedSamples, const char* reason);

  /** Emits the complete Group alpha product with an explicitly ungrouped constant multiplier. */
  bool WriteElementOpacityAnimates(XMLBuilder& out, const SVGGroupTransformStep* steps,
                                   size_t count, float nonGroupAlphaMultiplier,
                                   const char* attributeName);

  /**
   * Returns true when any Group on the path drives an alpha channel.
   */
  bool HasElementOpacityAnimates(const SVGGroupTransformStep* steps, size_t count) const;

  /**
   * Returns true when the painter's opacity (its own alpha or the color's alpha) is animated, which
   * means an ancestor Group opacity animation cannot share the same attribute.
   */
  bool HasPainterOpacityAnimates(const Fill* fill, const Stroke* stroke) const;

  /**
   * Returns true when the shape's own geometry channels (position / size / roundness) are animated.
   */
  bool HasShapeGeometryAnimates(const Node* element) const;

  /**
   * Returns true when a Rectangle or Ellipse is driven only by certified position.x / position.y
   * geometry bindings, so the materialized contour moves by translation only.
   */
  bool HasShapeTranslationAnimates(const Node* element) const;

  /**
   * Emits the position delta from the static shape position as an animateTransform translate.
   * Returns false when HasShapeTranslationAnimates(element) does not hold or the track fails.
   */
  bool WriteShapeTranslationAnimates(XMLBuilder& out, const Node* element);

  /**
   * Returns the union of an ellipse's static bounds and the continuous bounds covered by its
   * animated position / size channels, so clip and mask rects can cover every frame.
   */
  Rect EllipseAnimationBounds(const Ellipse* ellipse) const;

  /**
   * Returns the union of a Rectangle or Ellipse static bounds and the continuous axis bounds of
   * its animated geometry channels, using SVGTrackCompiler::Range on every key interval.
   * Returns false when a channel range cannot be proved.
   */
  bool ShapeAnimationBounds(const Node* shape, Rect* bounds) const;

  /**
   * Returns the continuous value range of a float channel over [0, duration]. Every key interval
   * goes through SVGTrackCompiler::Range, whose curve hull encloses Bezier control extrema and
   * time-mapping error; returns false when the range cannot be proved.
   */
  static bool ChannelValueRange(const Channel* channel, double duration, SVGInterval* range);
  bool ChannelValueRange(const Node* node, const char* channelName, SVGInterval* range) const;

  /**
   * Returns true when the Repeater has at least one animated channel that changes a copy's actual
   * output (copies, offset, transform components or the alpha ramp).
   */
  bool HasRepeaterCopyAnimates(const Repeater* repeater) const;

  /**
   * Returns true when a Repeater channel changes the per-copy transform instead of only the copy
   * count or alpha ramp.
   */
  bool HasRepeaterTransformAnimates(const Repeater* repeater) const;

  /**
   * Returns true when the Repeater's `copies` channel animates and every other channel is static.
   */
  bool HasRepeaterCopiesAnimates(const Repeater* repeater) const;

  /**
   * Returns the largest copy count the timeline reaches (rounded up), or the authored count when
   * the channel is not animated. Returns a negative value when the animation leaves the supported
   * non-negative range.
   */
  float MaxRepeaterCopies(const Repeater* repeater) const;

  /**
   * Returns the effective alpha of one pre-built copy at the beginning of the timeline.
   */
  float RepeaterCopyAlphaAtStart(const Repeater* repeater, size_t copyIndex) const;

  /**
   * Emits discrete fill-opacity / stroke-opacity tracks for one pre-built copy so copies appear
   * and disappear as `copies` crosses integer values, including the last-copy ramp factor.
   */
  /** Builds the exact copy-alpha factor in an existing complete draw expression. */
  bool BuildRepeaterAlphaExpression(const Repeater* repeater, size_t copyIndex,
                                    SVGExpressionEvaluator* expression, size_t* value);

  /** Appends the complete actual Group transform coefficients to a document-clock expression. */
  bool BuildGroupMatrixExpression(const Group* group, SVGExpressionEvaluator* expression,
                                  std::vector<size_t>* matrix);

  /** Appends one actual copy's transform coefficients without recovering from a static inverse. */
  bool BuildRepeaterMatrixExpression(const Repeater* repeater, size_t copyIndex,
                                     SVGExpressionEvaluator* expression,
                                     std::vector<size_t>* matrix);

  bool WriteRepeaterCopyOpacityAnimates(XMLBuilder& out, const Repeater* repeater, size_t copyIndex,
                                        float fillBaseAlpha, float strokeBaseAlpha, bool hasFill,
                                        bool hasStroke);

  /**
   * Emits the geometry attribute animations for a Rectangle or Ellipse (x / y / width / height /
   * rx / ry / cx / cy / r). `stroke` carries the stroke-alignment inset the static writer applies,
   * so the animated values land on the same geometry.
   */
  bool WriteShapeGeometryAnimates(XMLBuilder& out, const Node* element, const Stroke* stroke);

  /**
   * Emits the SMIL children for the filter / style primitive that is currently open in <defs>:
   * `feGaussianBlur` (stdDeviation), `feOffset` (dx / dy) and `feFlood` (flood-color /
   * flood-opacity). Each returns false when the node has no animation for that primitive.
   */
  bool WriteFilterBlurAnimates(XMLBuilder& out, const Node* node);

  bool WriteFilterOffsetAnimates(XMLBuilder& out, const Node* node);

  bool WriteFilterColorAnimates(XMLBuilder& out, const Node* node);

  /**
   * Returns true when `node` animates the colour channel that feeds a feFlood.
   */
  bool HasFloodColorAnimates(const Node* node, const char* channelName) const;

  /**
   * Emits flood-color / flood-opacity tracks for the named colour channel.
   */
  bool WriteFloodColorAnimates(XMLBuilder& out, const Node* node, const char* channelName);

  /**
   * True when the filter / style node drives at least one of the primitives above, so the caller
   * must open the element instead of self-closing it.
   */
  bool HasFilterAnimates(const Node* node) const;

  bool HasFilterBlurAnimates(const Node* node) const;

  /** Reports whether one axis of a split feGaussianBlur primitive owns an exportable blur track. */
  bool HasFilterBlurAxisAnimates(const Node* node, bool yAxis) const;

  /**
   * Emits one axis of a split feGaussianBlur as a paired stdDeviation track ("x 0" or "0 y").
   * The caller owns the second blur primitive and any separability proof. Returns false when the
   * named axis has no binding.
   */
  bool WriteFilterBlurAxisAnimates(XMLBuilder& out, const Node* node, bool yAxis);

  bool HasFilterOffsetAnimates(const Node* node) const;

  /**
   * Largest value the channel reaches across its keyframes, or `fallback` when the channel is not
   * animated. Filter regions are emitted once for the whole element, so they must cover the whole
   * animation rather than only frame 0.
   */
  float MaxChannelValue(const Node* node, const char* channelName, float fallback) const;

  /**
   * Largest absolute value the channel reaches across its keyframes, used for offsets whose sign
   * decides which side of the bbox grows.
   */
  float MaxChannelMagnitude(const Node* node, const char* channelName, float fallback) const;

 private:
  struct LayerTransformPlan;

  const SVGAnimationPlan* _plan = nullptr;
  const Layer* _activeLayerSource = nullptr;
  std::string _activeLayerPath = {};
  std::string _activeLayerInstancePath = {};
  bool _activeLayerIsBindingTarget = true;
  std::vector<std::string> _instancePaths = {};
  std::vector<std::string>* _warnings = nullptr;
  std::vector<SVGDiagnostic>* _diagnostics = nullptr;
  ImageHrefResolver _imageHrefResolver = nullptr;
  void* _imageHrefContext = nullptr;
  size_t _maxSamplesPerTrack = 4096;
  SVGTrackBudget _budget = {};
  SVGClockIdPool _clockIdPool = {};
  bool _strict = true;
  double _transformExtent = 1.0;
  double _positionTolerance = 0.25;
  std::unique_ptr<LayerTransformPlan> _pendingLayerTransform;
  std::vector<std::unique_ptr<SVGTextVariantAnimation>> _textVariantAnimations = {};

  size_t MaxSamplesForTrack() const;

  bool OwnsLayerContext(const Node* node) const;

  double ToleranceForMetric(SVGErrorMetric metric) const;

  std::string ActiveInstancePath() const {
    return _instancePaths.empty() ? std::string("root") : _instancePaths.back();
  }

  bool BuildSampledShapeDataTrack(const std::vector<const Element*>& sources,
                                  const std::vector<SVGSampledShapeBinding>& sampled,
                                  const std::vector<Element*>& scope,
                                  const std::vector<TrimPath*>& animatedTrims,
                                  const std::vector<RoundCorner*>& animatedCorners,
                                  ModifierResolver* resolver, const Path* baked,
                                  SVGSampledDataTrack* track);
  bool BakeShapeFrame(const SVGShapeBakeContext& context, double frame, SVGShapeFrame* result);

  bool AppendRefinedShapeInterval(const SVGShapeBakeContext& context, double startFrame,
                                  const SVGShapeFrame& start, double endFrame,
                                  const SVGShapeFrame& end, int depth, std::vector<double>* frames,
                                  std::vector<SVGShapeFrame>* shapes);

  bool BuildLayerTransformPlan(const Layer* layer, LayerTransformPlan* plan);

  bool BuildLayerComponentTransformPlan(const Layer* layer, LayerTransformPlan* plan);

  bool BuildLayerMatrixTransformPlan(const Layer* layer, LayerTransformPlan* plan);

  bool BuildLayerOrderedTransformPlan(const Layer* layer, LayerTransformPlan* plan);

  bool BuildTextVariantAnimation(const Text* text, SVGTextVariantAnimation* animation,
                                 std::string* failure);

  bool EmitLayerTransformHosts(XMLBuilder& out, const LayerTransformPlan& plan, size_t* hostCount);

  bool WriteVisibilityAnimate(XMLBuilder& out, const Node* target);

  bool WriteChannelAnimate(XMLBuilder& out, const Node* target, const char* channelName,
                           const char* attributeName);

  bool WriteChannelAnimateClamped(XMLBuilder& out, const Node* target, const char* channelName,
                                  const char* attributeName, float minValue, float maxValue);

  bool WriteStrokeDashArrayAnimates(XMLBuilder& out, const Stroke* stroke);

  bool WritePaintAnimates(XMLBuilder& out, const Node* painter, const char* paintAttribute,
                          float alphaMultiplier);

  bool ResolveImageReference(const SVGAnimationBinding& binding, const ImageRef& reference,
                             std::unordered_map<std::string, std::string>* dictionary,
                             std::string* href);

  static float StaticColorAlpha(const ColorSource* source);

  static bool IsSolidColorPainter(const Node* painter);

  void AddWarning(std::string message) const;

  // Latches a failure for an effective dependency that has no equivalent output, so a Strict
  // export cannot silently emit the static template instead of the animation.
  void RejectTrack(const std::string& message, const Node* source = nullptr);

  void RejectTrack(const std::string& message, const Node* source, const char* channelName);

  // Fatal track failures are never a BestEffort loss: a track that cannot identify its actual
  // resources or preserve its discrete boundaries must fail instead of emitting a wrong reference.
  void RejectFatalTrack(const std::string& message, const char* reasonCode = "animation-rejected",
                        const Node* source = nullptr);

  void ReportTrackSubdivision(const Node* source, const char* output,
                              const SVGCompiledNumericTrack& track, const char* reason);

  void ReportTrackSubdivision(const Node* source, const char* output, const SVGCompiledTrack& track,
                              const char* reason);
};

}  // namespace pagx
