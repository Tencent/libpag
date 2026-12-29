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

#include <array>
#include <memory>
#include <unordered_map>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Element.h"
#include "pagx/types/Matrix.h"
#include "pagx/types/Point.h"
#include "pagx/types/Size.h"
#include "tgfx/core/Path.h"

namespace pagx {

class Path;
class PathData;
class Repeater;
class RoundCorner;
class Text;
class TextModifier;
class TrimPath;
struct ResolverScopeSlotHost;
struct ResolverScopeMergeHost;

/**
 * Per-frame geometry values for one authored shape. The resolver substitutes these values when it
 * converts the target to a tgfx::Path, so sampling never mutates the document or its resolved
 * layout. Unset fields fall back to the node's current values.
 */
struct PolystarGeometryOverride {
  float pointCount = 0.0f;
  float outerRadius = 0.0f;
  float innerRadius = 0.0f;
  float rotation = 0.0f;
  float outerRoundness = 0.0f;
  float innerRoundness = 0.0f;
};

struct ShapeGeometryOverride {
  const Element* target = nullptr;
  bool hasPosition = false;
  Point position = {};
  bool hasSize = false;
  Size size = {};
  bool hasRoundness = false;
  float roundness = 0.0f;
  bool hasPoints = false;
  std::vector<Point> points = {};
  bool hasPolystar = false;
  PolystarGeometryOverride polystar = {};
};

enum class ResolveStatus { Valid, ValidEmpty, Failed };

struct RepeaterIdentity {
  const Element* repeater = nullptr;
  size_t copyIndex = 0;
};

/** Converts one shape element with the same primitive geometry used by the runtime renderer. */
bool ShapeElementToTGFXPath(const Element* element,
                            const std::vector<ShapeGeometryOverride>& overrides,
                            tgfx::Path* result);

struct ShapeProvenance {
  const Element* source = nullptr;
  const Element* geometry = nullptr;
  std::vector<RepeaterIdentity> copies = {};
  Matrix transform = {};
};

/**
 * Bakes modifiers into resolver-owned geometry without registering temporary nodes in the source
 * document. Every returned node remains alive until this resolver is destroyed.
 */
class ModifierResolver {
 public:
  explicit ModifierResolver(const PAGXDocument* doc, size_t maxGeneratedElements = 200000)
      : _storage(PAGXDocument::Make(doc->width, doc->height)),
        _maxGeneratedElements(maxGeneratedElements) {
  }

  /**
   * Returns a normalized copy of elements. Failed resolutions return no partial output; status()
   * distinguishes failure from a valid empty scope. Nested scopes share the generation budget.
   */
  std::vector<Element*> resolve(const std::vector<Element*>& elements);

  /**
   * Resolves with ShapeGeometryOverride applied to its target. The override has no effect on any
   * other element and is cleared before returning.
   */
  std::vector<Element*> resolveWithOverride(const std::vector<Element*>& elements,
                                            const ShapeGeometryOverride& override);

  /**
   * Resolves with one override per animated shape, so a merged scope can move several sources in
   * the same frame. Both lists are cleared before returning.
   */
  std::vector<Element*> resolveWithOverrides(const std::vector<Element*>& elements,
                                             const std::vector<ShapeGeometryOverride>& overrides);

  /**
   * Overrides the copy count used when expanding `repeater`. The animated export pre-builds every
   * copy the timeline can reach, then hides the inactive ones with per-copy opacity tracks.
   */
  void setRepeaterCopiesOverride(const Repeater* repeater, float copies);

  /**
   * Substitutes one TrimPath / RoundCorner parameter for the next resolutions, so sampling a
   * modifier track never rewrites the authored node.
   */
  void setTrimOverride(const TrimPath* trim, float start, float end, float offset);

  /** Substitutes a sampled RoundCorner radius for the next resolutions. */
  void setCornerRadiusOverride(const RoundCorner* corner, float radius);

  /** Drops every modifier parameter substitution. */
  void clearModifierOverrides();

  /**
   * Reports whether `element` is a synthesized Repeater copy group and which copy it is.
   */
  bool repeaterCopyOf(const Element* element, const Repeater** repeater, size_t* copyIndex) const;

  /**
   * Returns true when every TextModifier inside `elements` can be baked into its target Texts
   * through GlyphRun channels alone, i.e. resolve() drops them instead of leaving them for a
   * rasterized fallback. Identity modifiers and modifiers with no target Text count as bakeable.
   * The walk mirrors resolve(), including nested Group / TextBox element lists.
   */
  bool CanBakeTextModifiers(const std::vector<Element*>& elements) const;

  /**
   * Returns the single authored source of a baked element, or null for merged copy instances or
   * geometry with multiple contributors.
   */
  const Element* sourceOf(const Element* baked) const;

  /**
   * Returns every authored shape contributing to an element, including merged and repeated shapes.
   */
  std::vector<const Element*> sourcesOf(const Element* baked) const;

  /**
   * Returns contributing geometry snapshots with authored sources, nested copy identities, and
   * their transforms in the resolved scope. Snapshots remain valid across later resolutions.
   */
  std::vector<ShapeProvenance> provenanceOf(const Element* baked) const;

  /**
   * Returns the status of the most recent outer resolution, including budget or geometry failure.
   */
  ResolveStatus status() const {
    return _status;
  }

 private:
  friend struct ResolverScopeSlotHost;
  friend struct ResolverScopeMergeHost;

  struct GeometrySlot {
    std::vector<Element*>* elements = nullptr;
    size_t index = 0;
  };

  std::shared_ptr<PAGXDocument> _storage;
  size_t _generatedElements = 0;
  size_t _generatedSegments = 0;
  size_t _maxGeneratedElements = 200000;
  size_t _resolveDepth = 0;
  ResolveStatus _status = ResolveStatus::ValidEmpty;

  bool consumeElements(size_t count);
  Element* makePathFromTGFX(const tgfx::Path& path);
  Element* makePathFromData(PathData* data);
  std::vector<Element*> resolveElements(const std::vector<Element*>& elements);
  Element* applyTrimToElement(Element* shape, const TrimPath* trim);
  void applyContinuousTrim(const std::vector<GeometrySlot>& shapeSlots, const TrimPath* trim);
  Element* applyRoundCornerToElement(Element* shape, const RoundCorner* corner);

  void trimValues(const TrimPath* trim, float* start, float* end, float* offset) const;

  float cornerRadius(const RoundCorner* corner) const;
  Text* bakeTextModifier(const Text* text, const TextModifier* modifier, size_t baseIndex,
                         size_t totalCount);
  TextModifier* makePaintOnlyModifier(const TextModifier* modifier);
  void RecordBake(const Element* before, const Element* after);

  std::unordered_map<const Element*, std::vector<const Element*>> bakedSources = {};
  std::unordered_map<const Element*, std::vector<ShapeProvenance>> bakedProvenance = {};
  std::unordered_map<const Element*, RepeaterIdentity> repeaterIdentities = {};
  std::unordered_map<const Repeater*, float> repeaterCopiesOverrides = {};
  std::unordered_map<const TrimPath*, std::array<float, 3>> trimOverrides = {};
  std::unordered_map<const RoundCorner*, float> cornerRadiusOverrides = {};
  // Lossless tgfx::Path snapshots for resolver-created Path nodes, so chained modifier passes keep
  // conics that PathData cannot store without approximation. Authored PathData stays untouched.
  std::unordered_map<const Path*, tgfx::Path> pathSidecars = {};
  std::vector<ShapeGeometryOverride> shapeOverrides = {};
};

}  // namespace pagx
