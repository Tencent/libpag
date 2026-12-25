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

#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "pagx/SVGExporter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Node.h"

namespace pagx {

class Animation;
class AnimationTimeline;
class Repeater;
class Text;
class PAGXDocument;
struct RuntimeBinding;
struct LayerBuildResult;

/** One actual animation actor, scoped to a concrete root or Composition slot binding. */
struct SVGAnimationDriver {
  Animation* animation = nullptr;
  const AnimationTimeline* timeline = nullptr;
  PAGXDocument* contextDoc = nullptr;
  RuntimeBinding* runtimeBinding = nullptr;
  const LayerBuildResult* actors = nullptr;
  std::string instancePath = {};
  size_t driverOrdinal = 0;
  int64_t offsetUs = 0;
  bool playing = true;
};

/** One channel write in actual actor and object order; duplicate channel names remain ordered. */
struct SVGAnimationBinding {
  const Channel* channel = nullptr;
  const Animation* animation = nullptr;
  const AnimationTimeline* timeline = nullptr;
  const PAGXDocument* contextDoc = nullptr;
  std::string instancePath = {};
  size_t driverOrdinal = 0;
  size_t writeOrdinal = 0;
  size_t targetLayerCopy = std::numeric_limits<size_t>::max();
  int64_t offsetUs = 0;
  bool playing = true;
};

/** Validates the single Text.text hold driver rules shared by the plan and the SVG writer. */
bool ValidateSVGTextTextHold(const Text* target, const SVGAnimationBinding& binding,
                             std::string* reason);

/** Resolves actual runtime actor scopes into ordered per-node animation dependencies. */
class SVGAnimationPlan {
 public:
  using NodeBindings = std::unordered_map<const Node*, std::vector<SVGAnimationBinding>>;

  /** Selects source root drivers; binding may be null before actor creation and is only retained. */
  static bool SelectRootDrivers(PAGXDocument* document, RuntimeBinding* binding,
                                const SVGAnimationOptions& options,
                                std::vector<std::string>* warnings,
                                std::vector<SVGAnimationDriver>* drivers,
                                std::vector<SVGDiagnostic>* diagnostics = nullptr);

  /** Builds selected root bindings; callers supply actual nested drivers to the vector overload. */
  static std::unique_ptr<SVGAnimationPlan> Build(PAGXDocument* document,
                                                 std::vector<std::string>* warnings,
                                                 const SVGAnimationOptions& options = {},
                                                 std::vector<SVGDiagnostic>* diagnostics = nullptr);

  /** Validates and records only targets contained by each actual actor's runtime binding. */
  static std::unique_ptr<SVGAnimationPlan> Build(const std::vector<SVGAnimationDriver>& drivers,
                                                 std::vector<std::string>* warnings,
                                                 const SVGAnimationOptions& options = {},
                                                 std::vector<SVGDiagnostic>* diagnostics = nullptr);

  bool empty() const {
    return _bindingCount == 0;
  }

  /** Returns bindings in the root scope; nested copies are queried by their instance path. */
  const NodeBindings& AllBindings() const;

  /** Returns every scope without collapsing shared authored nodes or independent clocks. */
  const std::unordered_map<std::string, NodeBindings>& InstanceBindings() const {
    return _instanceBindings;
  }

  /**
   * Effective writes retained for dependency and timing analysis when they are not emitted as
   * SMIL tracks (for example Baked backdrop/noise/gradient channels or frozen text/structural
   * writes). Closed composite planning must treat these like emitted bindings so an animated
   * dependency is never baked as a static frame.
   */
  const std::unordered_map<std::string, NodeBindings>& InstanceCandidates() const {
    return _instanceCandidates;
  }

  /** Returns candidate bindings in the root scope; nested scopes are queried by instance path. */
  const NodeBindings& AllCandidateBindings() const;

  /** Returns ordered non-emitted candidate writes for node in the specified scope, or nullptr. */
  const std::vector<SVGAnimationBinding>* CandidateBindingsFor(const std::string& instancePath,
                                                               const Node* node) const;

  /**
   * Returns deferred diagnostics for Baked candidates on node. They are reported only when the
   * final output (or a closed composite) does not consume the candidate; malformed payloads,
   * unresolved targets and unsupported dependencies are still rejected immediately.
   */
  const std::vector<SVGDiagnostic>* DeferredDiagnosticsFor(const std::string& instancePath,
                                                           const Node* node) const;

  /** Reports whether any Baked candidate had its final rejection/degradation deferred. */
  bool hasDeferredCandidates() const {
    return _deferredCandidateCount > 0;
  }

  bool rejected() const {
    return _rejected;
  }

  size_t SkippedAnimationCount() const {
    return _skippedAnimations;
  }

  /** Returns ordered writes for node in the root scope, or nullptr when none contribute. */
  const std::vector<SVGAnimationBinding>* BindingsFor(const Node* node) const;

  /** Returns ordered writes for node in the specified concrete runtime scope. */
  const std::vector<SVGAnimationBinding>* BindingsFor(const std::string& instancePath,
                                                      const Node* node) const;

  /** Returns the last write of a channel in the root scope, without deleting earlier writes. */
  const SVGAnimationBinding* Find(const Node* node, const char* channelName) const;

  /** Returns the last write of a channel in the specified concrete runtime scope. */
  const SVGAnimationBinding* Find(const std::string& instancePath, const Node* node,
                                  const char* channelName) const;

  /**
   * Returns the copy count a Repeater must be pre-built with so every animated frame has its copies:
   * the static value raised to the track maximum and rounded up. Negative or non-finite maxima return
   * -1 so the caller can reject instead of guessing a count.
   */
  float MaxRepeaterCopies(const std::string& instancePath, const Repeater* repeater) const;

  bool HasVisibilityAnimation(const std::string& instancePath, const Node* node) const;
  bool HasTransformAnimation(const std::string& instancePath, const Node* node) const;
  bool HasAlphaAnimation(const std::string& instancePath, const Node* node) const;
  bool HasPainterAnimation(const std::string& instancePath, const Node* fill,
                           const Node* stroke) const;

  /** Reports whether channelName contributes to the node type's affine transform. */
  static bool IsTransformChannel(NodeType nodeType, const std::string& channelName);

  /** Reports type-level output support; actual target scope and typed values are checked in Build. */
  static bool SupportsChannel(NodeType nodeType, const std::string& channelName);

 private:
  SVGAnimationPlan() = default;

  std::unordered_map<std::string, NodeBindings> _instanceBindings = {};
  std::unordered_map<std::string, NodeBindings> _instanceCandidates = {};
  std::unordered_map<std::string, std::unordered_map<const Node*, std::vector<SVGDiagnostic>>>
      _deferredDiagnostics = {};
  size_t _deferredCandidateCount = 0;
  size_t _bindingCount = 0;
  size_t _skippedAnimations = 0;
  bool _rejected = false;
};

}  // namespace pagx
