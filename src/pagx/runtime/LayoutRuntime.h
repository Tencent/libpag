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
#include <string>
#include <unordered_map>
#include <vector>
#include "pagx/LayoutContext.h"
#include "pagx/nodes/KeyValue.h"
#include "pagx/nodes/LayoutResult.h"

namespace pagx {

class Composition;
class Layer;
class PAGXDocument;
struct RuntimeBinding;

/**
 * Owns the sparse effective size inputs and the layout result workspace for one composition
 * instance. Source PAGX nodes are never mutated during playback: the shared LayoutContext solves
 * the source tree into the workspace and RuntimeBinding publishes the results to this instance's
 * tgfx objects.
 */
class LayoutRuntime {
 public:
  LayoutRuntime(RuntimeBinding* binding, PAGXDocument* document, const Composition* composition);

  // Returns true when a Layer absolute width / height axis can be driven by animation.
  // inFlexFlow indicates the parent ignores positional constraints for this layer.
  static bool CanAnimateLayerSize(const Layer* layer, bool widthAxis, bool inFlexFlow = false);

  // Applies a width / height channel write from `source` to this instance's effective input.
  // Returns true when the channel was recognized as a layout size channel.
  bool writeLayerSize(const Layer* layer, const std::string& channel, const KeyValue& value,
                      float mix, const void* source = nullptr);

  // Releases `source`'s ownership of a size axis. When no writer remains the override reverts to
  // the authored dimension and the restored geometry is published on the next flush.
  void releaseSizeSource(const Layer* layer, const std::string& channel, const void* source);

  bool hasPendingLayout() const {
    return forceSolve || hasPendingInput();
  }

  bool hasPublishedLayout() const {
    return published;
  }

  void clearPublishedLayout() {
    published = false;
  }

  // Returns true when any layer size axis currently has a registered writer, even when its value
  // equals the authored dimension.
  bool hasActiveLayoutDrivers() const;

  void flush();
  // Re-validates inputs against current authored fields and forces a re-solve / re-publish when
  // targets or layout geometry were rebuilt, preserving still-valid inputs.
  void invalidate();
  // Re-solves with the current effective size inputs when text shaping changed under a layout
  // driven by size inputs (including while the size animation is holding a constant value).
  void invalidateText();
  // Forces the next flush to re-publish layout geometry, used after a visual override is removed.
  void invalidateGeometry();
  // Releases inputs for targets removed from the binding and forces a re-solve / re-publish even
  // when the effective inputs are unchanged, so rebuilt tgfx targets receive their geometry.
  void onTargetsRebuilt();

 private:
  const std::vector<Layer*>* sourceRoots() const;
  bool hasPendingInput() const;
  void revalidateInputs();
  void logIgnoredWrite(const Layer* layer, const std::string& channel, const char* reason);

  RuntimeBinding* binding = nullptr;
  PAGXDocument* document = nullptr;
  const Composition* composition = nullptr;
  std::unordered_map<const Layer*, LayoutInput> inputs = {};
  std::unordered_map<const Layer*, uint32_t> warned = {};
  std::unordered_map<const LayoutNode*, LayoutResult> results = {};
  std::unordered_map<const Text*, TextResult> textResults = {};
  bool forceSolve = false;
  bool published = false;

 public:
  // Bookkeeping for tests: number of full layout solves and text layout calls they performed.
  int solveCount = 0;
  int textLayoutCount = 0;
};

}  // namespace pagx
