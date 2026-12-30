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

#include <memory>
#include <string>
#include <vector>
#include "pagx/TextLayout.h"
#include "pagx/TextLayoutParams.h"
#include "pagx/nodes/Channel.h"
#include "tgfx/core/Matrix.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/vectors/Text.h"
#include "tgfx/layers/vectors/VectorGroup.h"

namespace tgfx {
class ShapePath;
}  // namespace tgfx

namespace pagx {

class FontConfig;
class LayoutContext;
class Node;
struct RuntimeTarget;
class Text;
class TextBox;

enum class TextBlobState { None, Empty, LayoutRuns, Embedded };

// One Text node driven by a TextHolder: its runtime target (tgfx::Text or a decorative ShapePath)
// and the current glyph attributes (document values with ViewModel overrides applied).
struct TextHolderEntry {
  Text* node = nullptr;
  RuntimeTarget* target = nullptr;
  TextGlyphParams glyph = {};
  std::shared_ptr<tgfx::ShapePath> shapePath = nullptr;
  // Set when the Text had no glyphs at build time: the tgfx::Text is created on the first
  // non-empty reshape and replaces the placeholder in its parent container, preserving source
  // order for both VectorGroup and VectorLayer parents.
  std::shared_ptr<tgfx::VectorGroup> parentGroup = nullptr;
  std::shared_ptr<tgfx::VectorLayer> parentLayer = nullptr;
  std::shared_ptr<tgfx::VectorElement> placeholder = nullptr;
  bool hasPendingX = false;
  bool hasPendingY = false;
  float pendingX = 0.0f;
  float pendingY = 0.0f;
  // State of the blob most recently applied to the target, used to skip duplicate rebuilds.
  TextBlobState blobState = TextBlobState::None;
  uint64_t blobSignature = 0;
  bool hasBlobState = false;
};

// Owns the runtime text objects for one text layout source (a standalone Text, or a TextBox with
// its child Texts) and rebuilds them when layout or ViewModel drives text-shaping channels.
// The pagx document is never mutated: overrides are applied to per-entry TextGlyphParams held here,
// which act as the runtime current state. Shaping is deferred: apply() only records the change and
// marks dirty; flush() reshapes once per draw or consumes the current runtime layout solve.
class TextHolder {
 public:
  // box is non-null when this holder owns a TextBox's children; nullptr for a standalone Text.
  // params supplies the container-level layout parameters outside a runtime solve.
  explicit TextHolder(TextLayoutParams params, const TextBox* box = nullptr)
      : params(std::move(params)), box(box) {
  }

  void addEntry(Text* node, RuntimeTarget* target, const TextGlyphParams& glyph,
                std::shared_ptr<tgfx::VectorGroup> parentGroup,
                std::shared_ptr<tgfx::VectorLayer> parentLayer,
                std::shared_ptr<tgfx::VectorElement> placeholder,
                std::shared_ptr<tgfx::ShapePath> shapePath);

  // Returns the active runtime glyph override for a node.
  bool getGlyph(const Text* node, TextGlyphParams* out) const;

  // ViewModel/Animation -> target. Updates the entry's glyph attribute for the channel (continuous
  // fontSize/letterSpacing mix from the current value; discrete text/font/faux overwrite) and marks
  // the holder dirty. Returns true when the attribute actually changed. mix follows the existing
  // writer convention: discrete channels ignore it.
  bool apply(Text* node, const std::string& channel, const KeyValue& value, float mix);

  // target -> ViewModel. Reads the entry's current effective attribute for the channel.
  bool read(Text* node, const std::string& channel, KeyValue* out) const;

  // When context is non-null, consumes the text results of that runtime layout solve without
  // running a second layout; otherwise reshapes dirty holders using the static layout result.
  // fontConfig is borrowed for the duration of a local reshape.
  void flush(FontConfig* fontConfig, const LayoutContext* context = nullptr);

  // Returns true if apply() has recorded a change since the last flush(). Callers (PAGScene's
  // content-changed check) use this to avoid skipping a frame that would otherwise drop the reshape
  // before flush runs.
  bool isDirty() const {
    return dirty;
  }

  // Records an x / y position override applied before the Text had a tgfx object.
  void applyPendingPosition(Text* node, const std::string& channel, const KeyValue& value,
                            float mix);
  void clearPendingPosition(Text* node, const std::string& channel);

  // Drops the entry for the given node (called when its runtime target is being removed from the
  // binding, so a later flush never dereferences a freed target). Returns true if the holder has
  // no entries left, letting the binding drop the now-empty holder.
  bool removeNode(const Node* node);
  bool removeTarget(RuntimeTarget* target);

 private:
  TextHolderEntry* findEntry(Text* node);
  const TextHolderEntry* findEntry(const Text* node) const;
  TextLayoutParams currentParams() const;

  TextLayoutParams params = {};
  const TextBox* box = nullptr;
  std::vector<TextHolderEntry> entries = {};
  bool dirty = false;
};

}  // namespace pagx
