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
#include <utility>
#include "pagx/html/importer/HTMLPaintTargets.h"
#include "pagx/html/importer/HTMLTransform3D.h"
#include "pagx/nodes/Animation.h"

namespace pagx {

class HTMLDiagnosticSink;
class HTMLIdAllocator;
class HTMLValueParser;
class Layer;
class PAGXDocument;

namespace html {
struct CssKeyframesRule;
}

/**
 * Maps the HTML animation subset (`@keyframes` + the `animation` shorthand, see
 * `spec/html_subset.md` §13) onto the PAGX animation model. For each animated element the builder
 * emits an `Animation` -> `AnimationObject` -> `Channel` -> `Keyframe` graph into
 * `PAGXDocument::animations`, restricted to the channels the runtime can play back
 * (`alpha` / `x` / `y` on the element's Layer for opacity and pure translation; the full affine
 * `matrix` channel for scale / rotate / skew transforms; the `matrix3D` channel for poses with depth
 * or perspective; and `color` on the Layer's solid Fill). None of the transform channels carries the
 * pivot: `transform-origin` stays on the layer as `anchor`.
 *
 * The builder borrows the importer's diagnostic sink, value parser and id allocator; the document
 * handle and the `@keyframes` registry are bound after the document and cascade exist.
 */
class HTMLAnimationBuilder {
 public:
  /** Whether the first supported animation overrides inherited text color. */
  static bool AnimatesTextColor(
      const std::unordered_map<std::string, std::string>& style,
      const std::unordered_map<std::string, html::CssKeyframesRule>& keyframes);

  HTMLAnimationBuilder(HTMLDiagnosticSink& sink, HTMLValueParser& valueParser,
                       HTMLIdAllocator& idAllocator);

  void bindDocument(PAGXDocument* document);

  /** Wires the `@keyframes` registry collected by the cascade. Pointer must outlive the builder. */
  void setKeyframes(const std::unordered_map<std::string, html::CssKeyframesRule>* keyframes);

  /**
   * Builds and registers an animation for `layer` from the element's resolved `animation`
   * shorthand / longhand declarations. No-op (returns false) when the element declares no
   * animation, the referenced `@keyframes` is unknown, or no playable channel could be produced.
   * `layer` receives a generated `id` when it has none so the emitted `Object target` can
   * reference it.
   */
  bool buildForElement(const std::unordered_map<std::string, std::string>& resolvedStyle,
                       Layer* layer, const HTMLPaintTargets& paints = {},
                       const HTMLTransformReference& reference = {});

  /**
   * Builds and registers animations for a single inline-SVG shape (`<path>`, `<rect>`, …) that
   * declares one or more CSS animations. The SVG importer materialises the shape as its own `Layer`
   * (keyed by the shape's DOM `id`, passed here as `shapeTargetId`) whose `Fill` / `Stroke` painters
   * get the derived ids `<id>__fill` / `<id>__stroke`. Painter-space properties (`fill`,
   * `fill-opacity`, `stroke`, `stroke-opacity`, `stroke-dashoffset`) target those painter ids;
   * layer-space properties (`opacity` -> `alpha`, pure translations -> `x` / `y` when the static
   * transform is identity, otherwise `matrix`) target the shape's `Layer` directly. A pure
   * fixed-origin rotation without a static transform targets `rotationTargetId`, a Group
   * synthesised by the SVG resolver, through its scalar `rotation` channel so matrix interpolation
   * cannot move the pivot. Captured transform matrices map in SVG user (view-box) space; other
   * animated transforms apply the captured `transform-origin`, while fill-mode restores the raw
   * static SVG transform. Honours the full comma-separated `animation` list (each entry becomes
   * its own `Animation`). `dashScale` (real path length / author `pathLength`) rescales
   * `stroke-dashoffset` keyframes into user units, mirroring the static dash scaling the SVG
   * importer applies. Returns true when at least one channel was emitted.
   */
  bool buildForInlineSvgShape(const std::unordered_map<std::string, std::string>& style,
                              const std::string& shapeTargetId, const std::string& rotationTargetId,
                              const std::string& fillTargetId, const std::string& strokeTargetId,
                              float dashScale);

  /** Collects provisional group origins before building channels, including SVG animation lists. */
  void prepareTiming(const std::unordered_map<std::string, std::string>& style, bool inlineSvg);

  /** Removes any excess shift caused by candidates that emitted no playable objects. */
  void finalizeTiming();

  /** Returns the original grouping length, before the timeline is shifted to remove negative times. */
  Frame coalescingLength(const Animation* animation) const;

 private:
  Frame resolveDelayFrames(float delaySeconds, Frame durationFrames, LoopMode loopMode,
                           bool needsTrailingBaseline);
  void setAnimationTiming(Animation* animation, LoopMode loopMode, Frame durationFrames,
                          Frame delayFrames, bool needsTrailingBaseline, Frame originalDelayFrames);
  void emitColor(Animation* animation, std::vector<Keyframe<Color>>& keys, SolidColor* target,
                 const char* property, const std::string& fillMode, bool loopOnce, Frame activeEnd);
  void addAnimation(Animation* animation, Frame originalDelayFrames);

  HTMLDiagnosticSink& _diagnostics;
  HTMLValueParser& _valueParser;
  HTMLIdAllocator& _idAllocator;
  PAGXDocument* _document = nullptr;
  const std::unordered_map<std::string, html::CssKeyframesRule>* _keyframes = nullptr;
  std::unordered_map<const Animation*, Frame> _coalescingLengths;
  std::unordered_map<const Animation*, Frame> _originalDelays;
  std::map<std::pair<LoopMode, Frame>, Frame> _groupStarts;
};

}  // namespace pagx
