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

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "pagx/PAGXDocument.h"

namespace pagx {

class HTMLWriterContext;
class Animation;
class Layer;
class SolidColor;
class LayerFilter;
class Path;

/**
 * RAII session that manages PAGX-to-HTML keyframe animation export (`<Animation>` -> CSS
 * `@keyframes` + inline `animation` declarations).
 *
 * When `enabled` is false or neither the document nor a reachable Composition contains playable
 * `<Animation>` nodes, the session is a pure no-op (`isActive() == false`) and leaves
 * `HTMLWriterContext` and `PAGXDocument` completely untouched.
 */
class HTMLAnimationSession {
 public:
  HTMLAnimationSession(PAGXDocument& doc, HTMLWriterContext& ctx, bool enabled);
  ~HTMLAnimationSession();

  HTMLAnimationSession(const HTMLAnimationSession&) = delete;
  HTMLAnimationSession& operator=(const HTMLAnimationSession&) = delete;

  bool isActive() const {
    return _active;
  }

  /**
   * Compiles all active `<Animation>` nodes into CSS `@keyframes` rules and weaves the
   * corresponding `animation: ...` declarations into the target elements in `bodyHtml`.
   * Returns the `@keyframes` CSS text to be appended to the `<style>` block.
   */
  std::string emitKeyframesAndWeave(std::string& bodyHtml);

 private:
  // One <Animation> mount: a document-level animation, or one Composition slot's timeline. Both
  // carry their own timeline offset, so siblings that share a source Composition stay independent.
  struct AnimationMount {
    const Animation* animation = nullptr;
    size_t scope = 0;
    int64_t offset = 0;
    bool playing = true;
  };

  // Resolves every animation object target to the DOM id its tag will carry, claiming and
  // remembering ids for the nodes that need one.
  void ResolveAnimationTargets(const std::vector<const Animation*>& animations);

  // Returns the node's id, naming it first when it has none. The original (empty) value is restored
  // when the session ends, so the export never leaves generated ids in the caller's document. Takes a
  // const node because the indices hand out const pointers for nodes the document owns mutably.
  std::string ensureNodeId(const Node* node, const char* prefix);
  // Lists the document-level animations and the timelines mounted by Composition slots.
  std::vector<AnimationMount> CollectAnimationMounts() const;

  // Declarations collected per target element while weaving. They are applied to the body in one
  // pass at the end instead of rewriting the body once per target.
  struct ElementEdits {
    std::vector<std::string> idOrder = {};
    std::unordered_map<std::string, std::vector<std::string>> animDecls = {};
    std::unordered_map<std::string, bool> needsZeroOrigin = {};
    std::unordered_map<std::string, bool> liftsSvgClip = {};
    // Elements whose text stroke width is animated, and which of the two semantics drives it: a real
    // Stroke, or the faux-bold emulation that strokes the glyph with the current colour. Their
    // `-webkit-text-stroke-width` has to read the registered custom property the keyframes animate,
    // because Chromium does not interpolate the width itself.
    enum TextStrokeWidthDriver : unsigned {
      RealStrokeWidth = 1,
      FauxBoldWidth = 2,
    };
    std::unordered_map<std::string, unsigned> textStrokeWidthVars = {};
    // Declarations the element needs for a per-channel track model — the `transform` that composes
    // its registered variables. Applied before `animation:` so the shorthand stays the last word.
    std::unordered_map<std::string, std::string> baseDecls = {};
    // Registered custom properties the track keyframes animate: name -> syntax, emitted in order.
    std::map<std::string, std::string> registeredVars = {};
    // Initial value per registered property, when the syntax default (0px / 1) is not the authored
    // one - an offset or a rotation starts at its own value, not at the identity.
    std::map<std::string, std::string> registeredVarInitials = {};
    // Set once any distributing layer publishes its alpha through the registered `--pagx-fade`
    // property, so the rule is emitted only when something reads it.
    bool fadeVariable = false;
    // One custom property per fading layer, so a nested fade multiplies with its parent (R16).
    std::set<std::string> fadeVariableNames = {};
    // Elements whose animated `filter` would otherwise carry a residual SVG reference (a blend, an
    // inner shadow). Value is the ready-made `url(#id)` reference that goes on the wrapper. Chromium
    // treats a filter list containing a `url()` as non-interpolable and steps the whole list, so the
    // reference is emitted on one extra wrapper div around the element instead.
    std::unordered_map<std::string, std::string> residualFilterWrappers = {};
    // Same reference, but the residual stage comes *first* in the authored chain. An outer wrapper
    // can only apply a stage after the host's own filter, so this group rides on an inner wrapper
    // around the element's content instead.
    std::unordered_map<std::string, std::string> residualInnerWrappers = {};
  };

  // `tagRanges` maps an element id to the byte range of its opening tag in `bodyHtml`.
  static bool ApplyElementEdits(
      std::string& bodyHtml,
      const std::unordered_map<std::string, std::pair<size_t, size_t>>& tagRanges,
      const ElementEdits& edits, std::string* errorMsg);

  PAGXDocument& _doc;
  HTMLWriterContext& _ctx;
  bool _active = false;

  std::vector<std::pair<Node*, std::string>> _restoredNodeIds = {};
  std::vector<std::pair<Layer*, bool>> _restoredGroupOpacity = {};

  std::unordered_map<const SolidColor*, const Node*> _solidToPainter = {};
  std::unordered_map<const LayerFilter*, const Layer*> _filterToLayer = {};
  std::unordered_map<const Path*, Layer*> _maskPathToLayer = {};
  std::unordered_map<std::string, int64_t> _timelineOffsets = {};
};

}  // namespace pagx
